# Jobs and schedules

## Work for later

Put a job into the queue, and answer the visitor at once:

```c
// @Endpoint("POST", "/api/letters")
LynVal *api_letters(void) {
    LynVal *values = lyn_obj(), *out = lyn_obj();
    lyn_obj_set_str(values, "month", "December");
    lyn_obj_set_int(out, "job", queue_push("write_letters", values, 0, ""));
    Page_status(202);
    return out;
}

// @Job("write_letters")
LynVal *write_letters(const LynVal *payload, int64_t job_id, const char *lease) {
    for (int i = 1; i <= 4; i++) queue_progress(job_id, lease, i * 25, "Writing");
    return lyn_str(lyn_fmt("Letters for %s", lyn_obj_get_str(payload, "month", "")));
}
```

- The third value of `queue_push` is the priority: a higher number goes first. The fourth is the account whose job it is.
- `lyn_throw` makes the job fail. It is tried 3 times, with 10 and then 20 seconds between. After that it is `dead`.
- A job whose data can't be read any more, because its row was damaged or changed by hand, fails without your function being called.
- A job can run twice, for example after a crash. Write it so that this does no harm.
- A job has 300 seconds; every `queue_progress` starts them anew.

With a delay, a name that keeps a second one from being added, and another number of tries:

```c
// @Endpoint("POST", "/api/letters/later")
LynVal *api_letters_later(void) {
    LynVal *out = lyn_obj();
    int priority = 5, seconds = 3600, tries = 1;
    lyn_obj_set_int(out, "job", lyn_queue_push(&lyn_cur_rc()->app->queue, "write_letters", lyn_obj(), priority, seconds, "letters", "", tries));
    return out;
}
```

## What is in the queue

`queue_get(id)` gives a job to the account it belongs to, and to admins: `status`, `progress`, `progress_msg`, `result`,
`last_error`. What went wrong is in `last_error` when you wrote it for the page, with `lyn_throw` and a status from 400 to 499
(`lyn_throw(422, "Line 7 has no price")`). For everything else it says only `The job failed`: a reason may quote an address, a
password or somebody's data. [Studio](studio.md#activity) and the terminal have it.

```c
// ui/pages/joblist.lync

// @Auth
LynNode JobList(void) {
    LynQueue *queue = &lyn_cur_rc()->app->queue;
    LynVal *stats = lyn_p(lyn_queue_stats(queue)), *jobs = lyn_p(lyn_queue_list(queue, 30));
    return (
        <main>
            <p>{stats.pending} wait, {stats.running} run, {stats.dead} failed</p>
            <ul>{jobs.map((j) => <li key={j.id}>{j.type}: {j.status} {j.progress}%</li>)}</ul>
        </main>
    );
}
```

`lyn_queue_list` gives the jobs of everybody: show it to staff only. What begins with `lyn_queue_`, `lyn_schedule_` or
`lyn_perms_` gives values that are yours: `lyn_p` lets them go with the request.

```bash
lync queue:stats
```

## By the clock

```c
// @Scheduled("30 8 * * 1-5")
void sweep_notes(void) { db_exec("DELETE FROM notes WHERE title = ''", NULL); }
```

Minute, hour, day, month, day of the week: 8:30 from Monday to Friday, in the time zone of the server.

| | |
|---|---|
| `0 2 * * *` | at 2:00 every night |
| `*/15 * * * *` | every 15 minutes |
| `0 9 1 * *` | at 9:00 on the first of the month |

A time that can't be read (`61 * * * *`, or a month that isn't there) doesn't stop the app: the server and `lync check` name the
file and the line, Studio shows it at the task, and that function doesn't run. The others do.

A function that crashes ends the server's worker, and another one starts. That one doesn't run the function again in the
same minute, and [waits a little](deploying.md#3-keep-it-running) before it runs jobs and scheduled functions again.

`lync schedule:list` shows them, and [Studio](studio.md#activity) when each runs next and how it went; **Run now** runs one at once. Each server runs the schedule: with two servers, a function runs twice.

## Long jobs

App code runs one at a time, so **visitors wait while a job runs in the server**. Give long work a process of its own:

```bash
LYN_JOBS=off lync serve
lync queue:work
```

- `queue:work` runs jobs only. With `LYN_JOBS=off` nothing runs `@Scheduled` functions.
- `lync queue:work --once` ends when nothing waits.
- It needs a database in a file, not `:memory:`.
