#define _POSIX_C_SOURCE 200809L
#include "kanban.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void fmt_date_offset(int days, char *out, size_t cap) {
    time_t t = time(NULL) + (time_t)days * 86400;
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(out, cap, "%Y-%m-%d", &tm);
}

static void fmt_ts_short(int64_t ts, char *out, size_t cap) {
    time_t t = (time_t)ts;
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(out, cap, "%b %d, %H:%M", &tm);
}

static void initials_of(const char *name, char out[4]) {
    if (!name || !*name) { strcpy(out, "?"); return; }
    out[0] = (char)toupper((unsigned char)name[0]);
    out[1] = name[1] ? (char)toupper((unsigned char)name[1]) : '\0';
    out[2] = '\0';
}

static void upper_str(const char *s, char *out, size_t cap) {
    size_t i = 0;
    for (; s && s[i] && i + 1 < cap; i++) out[i] = (char)toupper((unsigned char)s[i]);
    out[i] = '\0';
}

static void lower_str(const char *s, char *out, size_t cap) {
    size_t i = 0;
    for (; s && s[i] && i + 1 < cap; i++) out[i] = (char)tolower((unsigned char)s[i]);
    out[i] = '\0';
}

/* =========================================================================
 * Bootstrap: Schema, Seed Data, RBAC, Live Channels, Cron Schedule
 * ========================================================================= */

static void seed_kanban_if_empty(LynApp *app) {
    LynDb *db = app->db;
    LynVal *cnt = lyn_db_query_one(db, "SELECT COUNT(*) AS c FROM users", NULL);
    int64_t n = cnt ? lyn_obj_get_int(cnt, "c", 0) : 0;
    lyn_free(cnt);
    if (n > 0) return;

    int64_t now = (int64_t)time(NULL);
    char *pw = lyn_password_hash("demo1234");

    struct { const char *name, *email, *role, *title, *color; int cap; } users[] = {
        { "Maya Lin",     "maya@sprintflow.io",   "admin",  "VP of Engineering",   "#6366f1", 18 },
        { "Jordan Cruz",  "jordan@sprintflow.io", "lead",   "Staff Backend Eng",   "#0ea5e9", 24 },
        { "Aisha Patel",  "aisha@sprintflow.io",  "lead",   "Design Systems Lead", "#ec4899", 20 },
        { "Lucas Meyer",  "lucas@sprintflow.io",  "member", "Full-Stack Engineer", "#10b981", 22 },
        { "Nadia Kim",    "nadia@sprintflow.io",  "member", "Platform & SRE",      "#f59e0b", 20 },
        { "Rafael Silva", "rafael@sprintflow.io", "member", "QA & Automation",     "#8b5cf6", 16 },
    };
    int64_t uid[6];
    for (int i = 0; i < 6; i++) {
        LynVal *a = lyn_arr();
        lyn_arr_push(a, lyn_str(users[i].name));
        lyn_arr_push(a, lyn_str(users[i].email));
        lyn_arr_push(a, lyn_str(pw));
        lyn_arr_push(a, lyn_str(users[i].role));
        lyn_arr_push(a, lyn_str(users[i].title));
        lyn_arr_push(a, lyn_str(users[i].color));
        lyn_arr_push(a, lyn_int(users[i].cap));
        lyn_db_exec(db, "INSERT INTO users (name,email,password_hash,role,title,avatar_color,capacity_pts) VALUES (?,?,?,?,?,?,?)", a);
        lyn_free(a);
        uid[i] = lyn_db_last_insert_id(db);
    }
    free(pw);

    /* Projects */
    struct { const char *code, *name, *desc, *color; int lead; int seq; int age_days; } projs[] = {
        { "SFL", "SprintFlow Core",    "Core web platform, Kanban board, realtime sync, and billing workflows.",            "#6366f1", 0, 117, 30 },
        { "API", "Realtime API & Edge","High-throughput pub-sub gateway, OAuth PKCE, and durable background workers.",      "#0ea5e9", 1, 209, 20 },
        { "MOB", "Mobile Companion",   "Offline-first PWA, push notifications, and quick sprint triage.",                   "#10b981", 2, 305, 10 },
    };
    int64_t pid[3];
    int64_t cols[3][5]; /* 0:backlog, 1:todo, 2:in_progress, 3:review, 4:done */
    struct { const char *slug, *name, *color; int wip, pos, done; } cdefs[5] = {
        { "backlog",     "Backlog",     "#64748b", 0, 10, 0 },
        { "todo",        "Ready",       "#3b82f6", 5, 20, 0 },
        { "in_progress", "In Progress", "#f59e0b", 3, 30, 0 },
        { "review",      "In Review",   "#8b5cf6", 3, 40, 0 },
        { "done",        "Done",        "#10b981", 0, 50, 1 },
    };
    for (int i = 0; i < 3; i++) {
        LynVal *a = lyn_arr();
        lyn_arr_push(a, lyn_str(projs[i].code));
        lyn_arr_push(a, lyn_str(projs[i].name));
        lyn_arr_push(a, lyn_str(projs[i].desc));
        lyn_arr_push(a, lyn_str(projs[i].color));
        lyn_arr_push(a, lyn_int(uid[projs[i].lead]));
        lyn_arr_push(a, lyn_int(projs[i].seq));
        lyn_arr_push(a, lyn_int(now - 86400 * projs[i].age_days));
        lyn_db_exec(db, "INSERT INTO projects (code,name,description,color,lead_id,next_seq,created_at) VALUES (?,?,?,?,?,?,?)", a);
        lyn_free(a);
        pid[i] = lyn_db_last_insert_id(db);
        for (int c = 0; c < 5; c++) {
            LynVal *ca = lyn_arr();
            lyn_arr_push(ca, lyn_int(pid[i]));
            lyn_arr_push(ca, lyn_str(cdefs[c].slug));
            lyn_arr_push(ca, lyn_str(cdefs[c].name));
            lyn_arr_push(ca, lyn_str(cdefs[c].color));
            lyn_arr_push(ca, lyn_int(cdefs[c].wip));
            lyn_arr_push(ca, lyn_int(cdefs[c].pos));
            lyn_arr_push(ca, lyn_int(cdefs[c].done));
            lyn_db_exec(db, "INSERT INTO columns (project_id,slug,name,color,wip_limit,position,is_done) VALUES (?,?,?,?,?,?,?)", ca);
            lyn_free(ca);
            cols[i][c] = lyn_db_last_insert_id(db);
        }
    }

    /* Sprints */
    char d1[32], d2[32];
    int64_t sp[5];
    struct { int p; const char *name, *goal, *status; int s_off, e_off; } sdefs[5] = {
        { 0, "Sprint 13 · Foundations",      "Ship auth, migrations, and dark theme",                               "completed", -21, -8 },
        { 0, "Sprint 14 · Drag-and-Drop v1", "Zero-JS Kanban DnD, live WIP limits & attachment uploads",            "active",     -7,  6 },
        { 0, "Sprint 15 · Enterprise Scale", "S3 presigned uploads, OAuth SSO & custom workflows",                  "planned",     7, 20 },
        { 1, "Edge Sprint 4 · Live Push",    "Sub-50ms realtime fan-out and SSE cursor resumption",                 "active",     -5,  8 },
        { 2, "Mobile Sprint 2 · Triage UI",  "Quick swipe actions & push digest",                                   "active",     -4,  9 },
    };
    for (int i = 0; i < 5; i++) {
        fmt_date_offset(sdefs[i].s_off, d1, sizeof(d1));
        fmt_date_offset(sdefs[i].e_off, d2, sizeof(d2));
        LynVal *a = lyn_arr();
        lyn_arr_push(a, lyn_int(pid[sdefs[i].p]));
        lyn_arr_push(a, lyn_str(sdefs[i].name));
        lyn_arr_push(a, lyn_str(sdefs[i].goal));
        lyn_arr_push(a, lyn_str(d1));
        lyn_arr_push(a, lyn_str(d2));
        lyn_arr_push(a, lyn_str(sdefs[i].status));
        lyn_db_exec(db, "INSERT INTO sprints (project_id,name,goal,start_date,end_date,status) VALUES (?,?,?,?,?,?)", a);
        lyn_free(a);
        sp[i] = lyn_db_last_insert_id(db);
    }

    /* 26 tasks to start with */
    struct {
        int p, c, s; /* s=-1 => NULL */
        const char *code, *title, *desc, *prio, *type;
        int pts, asg, rep, due_off; /* asg=-1 => NULL */
        const char *labels; int pos; const char *check;
    } tasks[] = {
        { 0,0,-1, "SFL-101","Custom column color & WIP alert thresholds","Allow project leads to customize column colors and configure soft vs hard WIP warnings.","medium","feature",5,-1,0,10,"ux,kanban",10,"[{\"text\":\"Design color palette picker\",\"done\":true},{\"text\":\"Persist WIP threshold rule\",\"done\":false}]" },
        { 0,0, 2, "SFL-102","SAML / OIDC workspace SSO provisioning","Support Okta and Microsoft Entra ID group mapping via Lyn OAuth PKCE.","high","feature",8,-1,0,14,"auth,enterprise",20,"[{\"text\":\"Configure PKCE S256 verifier\",\"done\":true},{\"text\":\"Map group claims to roles\",\"done\":false}]" },
        { 0,0,-1, "SFL-103","Keyboard shortcuts cheat sheet modal","Press ? to show quick navigation & card triage shortcuts.","low","chore",2,-1,2,12,"ux,a11y",30,"[]" },
        { 0,1, 1, "SFL-104","Live attachment progress bar in task drawer","Stream upload status during multipart file uploads.","high","feature",5,3,0,2,"uploads,frontend",10,"[{\"text\":\"Add file validation\",\"done\":true},{\"text\":\"Render live progress bar\",\"done\":true},{\"text\":\"Add download route\",\"done\":false}]" },
        { 0,1, 1, "SFL-105","Fix duplicate history step on double-click filter","Ensure clicking an already active priority chip replaces instead of pushing duplicate URL.","urgent","bug",3,2,5,1,"routing,bugfix",20,"[{\"text\":\"Reproduce in Chrome\",\"done\":true},{\"text\":\"Add regression test\",\"done\":false}]" },
        { 0,1, 1, "SFL-106","Scheduled overdue task digest via Mailer","Send daily 08:30 summary email to team leads listing tasks due within 24h.","medium","chore",3,-1,0,4,"mail,cron",30,"[]" },
        { 0,1, 1, "SFL-107","Audit trail filter by actor and action type","Let admins filter Insights activity stream by task moves, uploads, and sprint completions.","low","feature",3,5,1,5,"analytics",40,"[]" },
        { 0,2, 1, "SFL-108","Cross-column & vertical drag-and-drop reordering","HTML5 draggable cards with drop insertion indicators and atomic SQLite position re-indexing.","urgent","feature",8,3,0,1,"kanban,core",10,"[{\"text\":\"Column drop targets\",\"done\":true},{\"text\":\"Card-over-card insertion line\",\"done\":true},{\"text\":\"Atomic DB transaction re-index\",\"done\":true},{\"text\":\"Browser E2E drag test\",\"done\":false}]" },
        { 0,2, 1, "SFL-109","Prevent SQLite busy lock under concurrent drags","Use BEGIN IMMEDIATE transaction + WAL mode when multiple users reorder cards simultaneously.","high","bug",5,1,4,-1,"database,perf",20,"[{\"text\":\"Benchmark 32 concurrent workers\",\"done\":true},{\"text\":\"Verify 0 lock errors\",\"done\":false}]" },
        { 0,2, 1, "SFL-110","Dark mode token contrast audit (WCAG AA)","Verify badges, drop highlights, and priority indicators exceed 4.5:1 contrast in dark theme.","medium","chore",3,2,2,3,"design,a11y",30,"[{\"text\":\"Check card surfaces\",\"done\":true},{\"text\":\"Tune amber WIP badge\",\"done\":false}]" },
        { 0,3, 1, "SFL-111","Sprint capacity auto-balancer background job","Queue handler that assigns unassigned tasks to the least-utilized engineer with live progress.","high","feature",5,1,0,2,"queue,planning",10,"[{\"text\":\"Write balancing algorithm\",\"done\":true},{\"text\":\"Stream job progress to UI\",\"done\":true}]" },
        { 0,3, 1, "SFL-112","CSV export job with signed download link","Generate RFC 4180 CSV in background queue and store on LocalDisk.","medium","feature",3,4,0,3,"export,storage",20,"[{\"text\":\"CSV builder\",\"done\":true},{\"text\":\"Download endpoint\",\"done\":true}]" },
        { 0,4, 1, "SFL-113","Reactive Page title & dark theme tokens","Update tab title with active filter and swap dark CSS tokens cleanly.","medium","feature",3,2,0,-2,"core,ui",10,"[{\"text\":\"Title binding\",\"done\":true},{\"text\":\"Theme-color meta tag\",\"done\":true}]" },
        { 0,4, 1, "SFL-114","Native C11 .lync compiler & zero-JS islands","Compile .lync components directly to C11 shared libraries with fine-grained DOM reactivity.","high","spike",5,1,0,-3,"compiler",20,"[{\"text\":\"C11 JSX compiler\",\"done\":true},{\"text\":\"Zero-JS static pages\",\"done\":true}]" },
        { 0,4, 0, "SFL-115","Subtask checklist & threaded comments","Add inline checklists and live-synced task discussion inside the drawer.","medium","feature",5,3,2,-9,"collaboration",30,"[{\"text\":\"Checklist JSON schema\",\"done\":true},{\"text\":\"Live comments feed\",\"done\":true}]" },
        { 0,4, 0, "SFL-116","End-to-end HTTP, RPC & Browser verification suite","Automated SSR, upload, RPC, and hydrated DOM regression checks.","high","chore",5,5,0,-8,"testing,ci",40,"[{\"text\":\"HTTP & RPC assertions\",\"done\":true},{\"text\":\"Headless DOM clicks\",\"done\":true}]" },
        /* API Project (6) */
        { 1,0,-1, "API-201","Rate-limit burst headers (X-RateLimit-Remaining)","Expose remaining quota and reset epoch on all public REST endpoints.","medium","feature",3,-1,1,8,"api,security",10,"[]" },
        { 1,1, 3, "API-202","Pub/Sub transport soak test at 10k msg/s","Verify zero dropped cursor events under sustained live channel load.","high","spike",5,4,1,3,"realtime,perf",10,"[{\"text\":\"Write load generator\",\"done\":true},{\"text\":\"Capture p99 latency\",\"done\":false}]" },
        { 1,2, 3, "API-203","Signed token JWT key rotation","Support dual verification keys during zero-downtime secret rotation.","urgent","feature",5,1,0,1,"tokens,security",10,"[{\"text\":\"Sign subscriber JWT\",\"done\":true},{\"text\":\"Rotate key safely\",\"done\":false}]" },
        { 1,3, 3, "API-204","AWS SigV4 presigned PUT upload verification","Validate Content-Length & expiry on direct-to-R2 presigned URLs.","high","feature",5,4,1,2,"s3,storage",10,"[]" },
        { 1,4, 3, "API-205","Native SSE stream mode on /_lyn/live?stream=1","Return text/event-stream with Last-Event-ID cursor resumption.","medium","feature",3,1,0,-1,"sse,realtime",10,"[]" },
        { 1,4, 3, "API-206","OAuth 2.0 PKCE S256 for GitHub & Google","Stateless signed state cookie + private email fallback.","high","feature",5,3,0,-2,"oauth,auth",20,"[]" },
        /* MOB Project (4) */
        { 2,1, 4, "MOB-301","Touch-friendly quick move buttons on mobile cards","Allow single-tap column transitions alongside desktop drag-and-drop.","high","feature",3,2,0,4,"mobile,ux",10,"[]" },
        { 2,2, 4, "MOB-302","Compact sprint burn widget for small viewports","Collapse KPI strip cleanly into a 2x2 grid below 720px.","medium","feature",3,2,2,2,"responsive",10,"[]" },
        { 2,3, 4, "MOB-303","PWA manifest & theme-color sync","Match dynamic light/dark theme-color meta tag on iOS & Android.","low","chore",2,3,2,5,"pwa",10,"[]" },
        { 2,4, 4, "MOB-304","Offline empty-state banner","Surface clear retry button when network fails.","medium","bug",2,5,2,-1,"offline",10,"[]" },
    };
    size_t nt = sizeof(tasks) / sizeof(tasks[0]);
    int64_t tid_108 = 0, tid_109 = 0;
    for (size_t i = 0; i < nt; i++) {
        char due[32];
        fmt_date_offset(tasks[i].due_off, due, sizeof(due));
        LynVal *a = lyn_arr();
        lyn_arr_push(a, lyn_int(pid[tasks[i].p]));
        lyn_arr_push(a, lyn_int(cols[tasks[i].p][tasks[i].c]));
        lyn_arr_push(a, tasks[i].s >= 0 ? lyn_int(sp[tasks[i].s]) : lyn_null());
        lyn_arr_push(a, lyn_str(tasks[i].code));
        lyn_arr_push(a, lyn_str(tasks[i].title));
        lyn_arr_push(a, lyn_str(tasks[i].desc));
        lyn_arr_push(a, lyn_str(tasks[i].prio));
        lyn_arr_push(a, lyn_str(tasks[i].type));
        lyn_arr_push(a, lyn_int(tasks[i].pts));
        lyn_arr_push(a, tasks[i].asg >= 0 ? lyn_int(uid[tasks[i].asg]) : lyn_null());
        lyn_arr_push(a, lyn_int(uid[tasks[i].rep]));
        lyn_arr_push(a, lyn_str(due));
        lyn_arr_push(a, lyn_str(tasks[i].labels));
        lyn_arr_push(a, lyn_int(tasks[i].pos));
        lyn_arr_push(a, lyn_str(tasks[i].check));
        lyn_arr_push(a, lyn_int(now - 86400 * 5));
        lyn_arr_push(a, lyn_int(now - 3600 * (int64_t)(i + 1)));
        lyn_db_exec(db, "INSERT INTO tasks (project_id,column_id,sprint_id,code,title,description,priority,type,story_points,assignee_id,reporter_id,due_date,labels,position,checklist_json,created_at,updated_at) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)", a);
        lyn_free(a);
        int64_t id = lyn_db_last_insert_id(db);
        if (strcmp(tasks[i].code, "SFL-108") == 0) tid_108 = id;
        if (strcmp(tasks[i].code, "SFL-109") == 0) tid_109 = id;
    }

    /* Seed sample comments & activity */
    if (tid_108 > 0) {
        LynVal *c1 = lyn_arr();
        lyn_arr_push(c1, lyn_int(tid_108)); lyn_arr_push(c1, lyn_int(uid[0]));
        lyn_arr_push(c1, lyn_str("Drop indicators feel super snappy! Let's add WIP limit warning badges next."));
        lyn_arr_push(c1, lyn_int(now - 7200));
        lyn_db_exec(db, "INSERT INTO task_comments (task_id,user_id,body,created_at) VALUES (?,?,?,?)", c1);
        lyn_free(c1);

        LynVal *c2 = lyn_arr();
        lyn_arr_push(c2, lyn_int(tid_108)); lyn_arr_push(c2, lyn_int(uid[3]));
        lyn_arr_push(c2, lyn_str("Atomic SQLite position re-indexing is wired up and tested across all 5 columns."));
        lyn_arr_push(c2, lyn_int(now - 3600));
        lyn_db_exec(db, "INSERT INTO task_comments (task_id,user_id,body,created_at) VALUES (?,?,?,?)", c2);
        lyn_free(c2);
    }
    if (tid_109 > 0) {
        LynVal *c3 = lyn_arr();
        lyn_arr_push(c3, lyn_int(tid_109)); lyn_arr_push(c3, lyn_int(uid[1]));
        lyn_arr_push(c3, lyn_str("WAL mode + busy_timeout=5000 eliminated lock contention completely."));
        lyn_arr_push(c3, lyn_int(now - 5400));
        lyn_db_exec(db, "INSERT INTO task_comments (task_id,user_id,body,created_at) VALUES (?,?,?,?)", c3);
        lyn_free(c3);
    }

    const char *acts[][3] = {
        { "Maya Lin",    "started_sprint", "Started Sprint 14 · Drag-and-Drop v1 (52 story points)" },
        { "Lucas Meyer", "moved_task",     "Moved SFL-108 (Cross-column drag-and-drop) to In Progress" },
        { "Jordan Cruz", "moved_task",     "Moved SFL-111 (Sprint capacity auto-balancer) to In Review" },
        { "Aisha Patel", "moved_task",     "Completed SFL-113 (Reactive Page title & dark tokens)" },
    };
    for (int i = 0; i < 4; i++) {
        LynVal *a = lyn_arr();
        lyn_arr_push(a, lyn_int(pid[0])); lyn_arr_push(a, lyn_null());
        lyn_arr_push(a, lyn_str(acts[i][0])); lyn_arr_push(a, lyn_str(acts[i][1]));
        lyn_arr_push(a, lyn_str(acts[i][2])); lyn_arr_push(a, lyn_int(now - (4 - i) * 3600));
        lyn_db_exec(db, "INSERT INTO activities (project_id,task_id,actor_name,action,summary,created_at) VALUES (?,?,?,?,?,?)", a);
        lyn_free(a);
    }
}

static void seed_kanban_rbac(LynApp *app) {
    LynPermissions *p = app->perms;
    if (!p) return;
    lyn_perms_define_role(p, "admin",  "Full unrestricted access to all workspace features and admin endpoints");
    lyn_perms_define_role(p, "lead",   "Manage board columns, create/edit/delete tasks, export CSV, and run cron");
    lyn_perms_define_role(p, "member", "Create and edit tasks, view insights, and export CSV reports");
    lyn_perms_define_role(p, "viewer", "Browse boards and insights without write permissions");

    const char *pdefs[][3] = {
        { "tasks.create",         "Tasks",    "Create new tasks on board" },
        { "tasks.edit",           "Tasks",    "Edit and move tasks" },
        { "tasks.delete",         "Tasks",    "Delete tasks" },
        { "board.manage_columns", "Board",    "Add and edit columns & WIP limits" },
        { "sprints.manage",       "Sprints",  "Create, start and complete sprints, balance the team" },
        { "insights.view",        "Insights", "View sprint insights & activity" },
        { "insights.export_csv",  "Insights", "Export project CSV via Queue" },
        { "insights.run_cron",    "Insights", "Trigger scheduled cron tasks" },
        { "users.manage",         "Users",    "Create and manage workspace users" },
        { "admin.access",         "Admin",    "Access /_lyn/admin console" },
    };
    for (size_t i = 0; i < sizeof(pdefs)/sizeof(pdefs[0]); i++) {
        lyn_perms_define_perm(p, pdefs[i][0], pdefs[i][1], pdefs[i][2]);
    }
    lyn_perms_grant_role(p, "admin", "*");
    const char *lead_p[] = { "tasks.create","tasks.edit","tasks.delete","board.manage_columns","sprints.manage","insights.view","insights.export_csv","insights.run_cron","users.manage" };
    for (size_t i = 0; i < sizeof(lead_p)/sizeof(lead_p[0]); i++) lyn_perms_grant_role(p, "lead", lead_p[i]);
    const char *mem_p[]  = { "tasks.create","tasks.edit","insights.view","insights.export_csv" };
    for (size_t i = 0; i < sizeof(mem_p)/sizeof(mem_p[0]); i++) lyn_perms_grant_role(p, "member", mem_p[i]);
    lyn_perms_grant_role(p, "viewer", "insights.view");

    LynVal *us = lyn_db_query(app->db, "SELECT id, role FROM users ORDER BY id ASC", NULL);
    for (size_t i = 0; i < lyn_arr_len(us); i++) {
        LynVal *u = lyn_arr_get(us, i);
        char idb[32];
        snprintf(idb, sizeof(idb), "%lld", (long long)lyn_obj_get_int(u, "id", 0));
        lyn_perms_assign_user_role(p, idb, lyn_obj_get_str(u, "role", "member"));
    }
    lyn_free(us);
}

void lyn_app_bootstrap(LynApp *app) {
    if (!app || !app->db) return;

    lyn_db_exec(app->db,
        "CREATE TABLE IF NOT EXISTS users ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL, email TEXT UNIQUE NOT NULL,"
        "  password_hash TEXT NOT NULL, role TEXT NOT NULL DEFAULT 'member', title TEXT NOT NULL DEFAULT '',"
        "  avatar_color TEXT NOT NULL DEFAULT '#6366f1', capacity_pts INTEGER NOT NULL DEFAULT 20);"
        "CREATE TABLE IF NOT EXISTS projects ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, code TEXT UNIQUE NOT NULL, name TEXT NOT NULL,"
        "  description TEXT NOT NULL DEFAULT '', color TEXT NOT NULL DEFAULT '#6366f1',"
        "  lead_id INTEGER, next_seq INTEGER NOT NULL DEFAULT 101, created_at INTEGER NOT NULL);"
        "CREATE TABLE IF NOT EXISTS columns ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, project_id INTEGER NOT NULL, slug TEXT NOT NULL,"
        "  name TEXT NOT NULL, color TEXT NOT NULL DEFAULT '#64748b', wip_limit INTEGER NOT NULL DEFAULT 0,"
        "  position INTEGER NOT NULL DEFAULT 0, is_done INTEGER NOT NULL DEFAULT 0);"
        "CREATE TABLE IF NOT EXISTS sprints ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, project_id INTEGER NOT NULL, name TEXT NOT NULL,"
        "  goal TEXT NOT NULL DEFAULT '', start_date TEXT NOT NULL, end_date TEXT NOT NULL,"
        "  status TEXT NOT NULL DEFAULT 'planned');"
        "CREATE TABLE IF NOT EXISTS tasks ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, project_id INTEGER NOT NULL, column_id INTEGER NOT NULL,"
        "  sprint_id INTEGER, code TEXT UNIQUE NOT NULL, title TEXT NOT NULL, description TEXT NOT NULL DEFAULT '',"
        "  priority TEXT NOT NULL DEFAULT 'medium', type TEXT NOT NULL DEFAULT 'feature',"
        "  story_points INTEGER NOT NULL DEFAULT 3, assignee_id INTEGER, reporter_id INTEGER,"
        "  due_date TEXT, labels TEXT NOT NULL DEFAULT '', position INTEGER NOT NULL DEFAULT 0,"
        "  checklist_json TEXT NOT NULL DEFAULT '[]', created_at INTEGER NOT NULL, updated_at INTEGER NOT NULL);"
        "CREATE TABLE IF NOT EXISTS task_comments ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, task_id INTEGER NOT NULL, user_id INTEGER NOT NULL,"
        "  body TEXT NOT NULL, created_at INTEGER NOT NULL);"
        "CREATE TABLE IF NOT EXISTS task_attachments ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, task_id INTEGER NOT NULL, user_id INTEGER NOT NULL,"
        "  file_name TEXT NOT NULL, storage_path TEXT NOT NULL, mime_type TEXT NOT NULL,"
        "  size_bytes INTEGER NOT NULL DEFAULT 0, created_at INTEGER NOT NULL);"
        "CREATE TABLE IF NOT EXISTS activities ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, project_id INTEGER NOT NULL, task_id INTEGER,"
        "  actor_name TEXT NOT NULL, action TEXT NOT NULL, summary TEXT NOT NULL, created_at INTEGER NOT NULL);",
        NULL);

    seed_kanban_if_empty(app);
    seed_kanban_rbac(app);

    /* Authorize Live Channels (H-19 deny-by-default) */
    const char *chs[] = { "projects","columns","sprints","tasks","users","task_comments","task_attachments","activities","job:*",NULL };
    for (int i = 0; chs[i]; i++) lyn_live_allow_channel(&app->live, chs[i], "auth");

    /* Mail log in data/mail.log */
    char mlog[512];
    snprintf(mlog, sizeof(mlog), "%s/data/mail.log", app->root_dir);
    lyn_mailer_free(&app->mailer);
    lyn_mailer_init_log(&app->mailer, mlog);

    /* Cron schedule definitions */
    lyn_schedule_add(&app->schedule, "prune-live-events", "0 * * * *");
    lyn_schedule_add(&app->schedule, "overdue-task-audit", "30 8 * * 1-5");
}

/* =========================================================================
 * Domain Helpers
 * ========================================================================= */

void kanban_log_activity(int64_t project_id, int64_t task_id, const char *actor, const char *action, const char *summary) {
    LynVal *a = lyn_arr6(
        lyn_int(project_id),
        task_id > 0 ? lyn_int(task_id) : lyn_null(),
        lyn_str(actor ? actor : "System"),
        lyn_str(action ? action : "update"),
        lyn_str(summary ? summary : ""),
        lyn_int((int64_t)time(NULL))
    );
    db_exec("INSERT INTO activities (project_id,task_id,actor_name,action,summary,created_at) VALUES (?,?,?,?,?,?)", a);
}

LynVal *kanban_current_user(void) {
    LynVal *u = auth_user();
    if (u) return u;
    LynReqCtx *rc = lyn_cur_rc();
    if (!rc) return NULL;
    LynVal *so = lyn_session_get(&rc->session, "kanban_signed_out");
    if (so && lyn_is_truthy(so)) return NULL;
    /* While developing, the demo starts signed in as Maya Lin (admin) until Sign Out */
    if (!is_dev()) return NULL;
    LynVal *first = db_query_one("SELECT id,name,email,role,title,avatar_color,capacity_pts FROM users WHERE role='admin' ORDER BY id ASC LIMIT 1", NULL);
    if (!first) first = db_query_one("SELECT id,name,email,role,title,avatar_color,capacity_pts FROM users ORDER BY id ASC LIMIT 1", NULL);
    if (first) {
        auth_login(first);
        return auth_user();
    }
    return NULL;
}

LynVal *kanban_require_user(void) {
    LynVal *u = kanban_current_user();
    if (!u) { lyn_throw(401, "Please sign in first."); return NULL; }
    return u;
}

LynVal *kanban_demo_users(void) {
    return db_query("SELECT id,name,email,role,title,avatar_color,capacity_pts FROM users ORDER BY id ASC", NULL);
}

LynVal *kanban_list_projects(void) {
    LynVal *projs = db_query("SELECT id,code,name,description,color,lead_id,next_seq,created_at FROM projects ORDER BY id ASC", NULL);
    for (size_t i = 0; i < lyn_arr_len(projs); i++) {
        LynVal *p = lyn_arr_get(projs, i);
        int64_t pid = lyn_obj_get_int(p, "id", 0);
        LynVal *oc = db_query_one(
            "SELECT COUNT(*) AS open_c, (SELECT COUNT(*) FROM tasks WHERE project_id=?) AS tot_c "
            "FROM tasks t JOIN columns c ON c.id=t.column_id WHERE t.project_id=? AND c.is_done=0",
            lyn_arr2(lyn_int(pid), lyn_int(pid)));
        lyn_obj_set_int(p, "open_count", oc ? lyn_obj_get_int(oc, "open_c", 0) : 0);
        lyn_obj_set_int(p, "total_count", oc ? lyn_obj_get_int(oc, "tot_c", 0) : 0);
    }
    return projs;
}

LynVal *kanban_switch_user(int64_t user_id) {
    LynVal *u = db_query_one("SELECT id,name,email,role,title,avatar_color,capacity_pts FROM users WHERE id=?", lyn_arr1(lyn_int(user_id)));
    if (!u) { lyn_throw(404, "User account not found."); return NULL; }
    LynReqCtx *rc = lyn_cur_rc();
    if (rc) lyn_session_del(&rc->session, "kanban_signed_out");
    auth_login(u);
    return lyn_clone(u);
}

LynVal *kanban_sign_in(const char *email, const char *password) {
    if (!email || !*email || !password || strlen(password) < 4) {
        lyn_throw(422, "Email and password (min 4 chars) are required.");
        return NULL;
    }
    char le[256]; lower_str(email, le, sizeof(le));
    LynVal *u = db_query_one("SELECT id,name,email,password_hash,role,title,avatar_color,capacity_pts FROM users WHERE LOWER(email)=?", lyn_arr1(lyn_str(le)));
    const char *hash = u ? lyn_obj_get_str(u, "password_hash", "") : "";
    bool ok = lyn_password_verify(password, hash);
    if (!u || !ok) {
        lyn_throw(401, "Invalid email or password (demo password is demo1234).");
        return NULL;
    }
    return kanban_switch_user(lyn_obj_get_int(u, "id", 0));
}

bool kanban_sign_out(void) {
    auth_logout();
    LynReqCtx *rc = lyn_cur_rc();
    if (rc) lyn_session_set(&rc->session, "kanban_signed_out", lyn_bool(true));
    return true;
}

static LynVal *resolve_project(const char *project_code) {
    char code[32] = "SFL";
    if (project_code && *project_code) upper_str(project_code, code, sizeof(code));
    LynVal *p = db_query_one("SELECT id,code,name,description,color,lead_id,next_seq,created_at FROM projects WHERE code=?", lyn_arr1(lyn_str(code)));
    if (!p) p = db_query_one("SELECT id,code,name,description,color,lead_id,next_seq,created_at FROM projects ORDER BY id ASC LIMIT 1", NULL);
    return p;
}

LynVal *kanban_load_board(const char *project_code) {
    LynVal *projects = kanban_list_projects();
    LynVal *project = resolve_project(project_code);
    LynVal *out = lyn_obj();
    lyn_obj_set(out, "projects", lyn_clone(projects));
    if (!project) {
        lyn_obj_set(out, "project", lyn_null());
        lyn_obj_set(out, "columns", lyn_arr());
        lyn_obj_set(out, "sprints", lyn_arr());
        lyn_obj_set_int(out, "activeSprintId", 0);
        lyn_obj_set(out, "tasks", lyn_arr());
        lyn_obj_set(out, "users", lyn_arr());
        return lyn_p(out);
    }
    int64_t pid = lyn_obj_get_int(project, "id", 1);
    LynVal *users = kanban_demo_users();
    LynVal *cols = db_query("SELECT id,slug,name,color,wip_limit,position,is_done FROM columns WHERE project_id=? ORDER BY position ASC, id ASC", lyn_arr1(lyn_int(pid)));
    LynVal *sprints = db_query("SELECT id,name,goal,start_date,end_date,status FROM sprints WHERE project_id=? ORDER BY id DESC", lyn_arr1(lyn_int(pid)));

    int64_t active_sid = 0;
    for (size_t i = 0; i < lyn_arr_len(sprints); i++) {
        LynVal *s = lyn_arr_get(sprints, i);
        if (strcmp(lyn_obj_get_str(s, "status", ""), "active") == 0) {
            active_sid = lyn_obj_get_int(s, "id", 0);
            break;
        }
    }

    LynVal *norm_cols = lyn_arr();
    size_t nc = lyn_arr_len(cols);
    for (size_t i = 0; i < nc; i++) {
        LynVal *c = lyn_arr_get(cols, i);
        LynVal *o = lyn_clone(c);
        lyn_obj_set_bool(o, "is_done", lyn_obj_get_int(c, "is_done", 0) != 0);
        lyn_obj_set_int(o, "prev_col_id", i > 0 ? lyn_obj_get_int(lyn_arr_get(cols, i - 1), "id", 0) : 0);
        lyn_obj_set_int(o, "next_col_id", i + 1 < nc ? lyn_obj_get_int(lyn_arr_get(cols, i + 1), "id", 0) : 0);
        lyn_arr_push(norm_cols, o);
    }

    char today[32]; fmt_date_offset(0, today, sizeof(today));
    LynVal *raw = db_query(
        "SELECT t.*, u.name AS aname, u.avatar_color AS acolor,"
        "  (SELECT COUNT(*) FROM task_comments tc WHERE tc.task_id=t.id) AS ccnt,"
        "  (SELECT COUNT(*) FROM task_attachments ta WHERE ta.task_id=t.id) AS acnt "
        "FROM tasks t LEFT JOIN users u ON u.id=t.assignee_id "
        "WHERE t.project_id=? ORDER BY t.position ASC, t.id ASC",
        lyn_arr1(lyn_int(pid)));

    LynVal *tasks = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(raw); i++) {
        LynVal *t = lyn_arr_get(raw, i);
        LynVal *o = lyn_obj();
        const char *aname = lyn_obj_get_str(t, "aname", "");
        char ini[4]; initials_of(*aname ? aname : "?", ini);
        const char *due = lyn_obj_get_str(t, "due_date", "");
        const char *lcsv = lyn_obj_get_str(t, "labels", "");
        const char *cjson = lyn_obj_get_str(t, "checklist_json", "[]");
        LynVal *chk = lyn_json_parse(cjson, NULL, 0);
        if (!chk || chk->type != LYN_ARR) { lyn_free(chk); chk = lyn_arr(); }
        int64_t cdone = 0;
        for (size_t k = 0; k < lyn_arr_len(chk); k++) {
            if (lyn_obj_get_bool(lyn_arr_get(chk, k), "done", false)) cdone++;
        }
        LynVal *labels = lyn_arr();
        char *lcopy = lyn_strdup(lcsv);
        for (char *tok = strtok(lcopy, ","); tok; tok = strtok(NULL, ",")) {
            char *tr = lyn_trim_alloc(tok);
            if (*tr) lyn_arr_push(labels, lyn_str(tr));
            free(tr);
        }
        free(lcopy);

        lyn_obj_set_int(o, "id", lyn_obj_get_int(t, "id", 0));
        lyn_obj_set_int(o, "project_id", pid);
        lyn_obj_set_int(o, "column_id", lyn_obj_get_int(t, "column_id", 0));
        lyn_obj_set_int(o, "sprint_id", lyn_obj_get_int(t, "sprint_id", 0));
        lyn_obj_set_str(o, "code", lyn_obj_get_str(t, "code", ""));
        lyn_obj_set_str(o, "title", lyn_obj_get_str(t, "title", ""));
        lyn_obj_set_str(o, "description", lyn_obj_get_str(t, "description", ""));
        lyn_obj_set_str(o, "priority", lyn_obj_get_str(t, "priority", "medium"));
        lyn_obj_set_str(o, "type", lyn_obj_get_str(t, "type", "feature"));
        lyn_obj_set_int(o, "story_points", lyn_obj_get_int(t, "story_points", 0));
        lyn_obj_set_int(o, "assignee_id", lyn_obj_get_int(t, "assignee_id", 0));
        lyn_obj_set_str(o, "assignee_name", *aname ? aname : "Unassigned");
        lyn_obj_set_str(o, "assignee_initials", ini);
        lyn_obj_set_str(o, "assignee_color", *aname ? lyn_obj_get_str(t, "acolor", "#64748b") : "#64748b");
        lyn_obj_set_str(o, "due_date", due);
        lyn_obj_set_str(o, "due_short", strlen(due) >= 10 ? due + 5 : due);
        lyn_obj_set_bool(o, "is_overdue", *due && strcmp(due, today) < 0);
        lyn_obj_set(o, "labels", labels);
        lyn_obj_set_str(o, "labels_csv", lcsv);
        lyn_obj_set_int(o, "position", lyn_obj_get_int(t, "position", 0));
        lyn_obj_set(o, "checklist", chk);
        lyn_obj_set_int(o, "check_total", (int64_t)lyn_arr_len(chk));
        lyn_obj_set_int(o, "check_done", cdone);
        lyn_obj_set_int(o, "comments_count", lyn_obj_get_int(t, "ccnt", 0));
        lyn_obj_set_int(o, "attachments_count", lyn_obj_get_int(t, "acnt", 0));
        lyn_arr_push(tasks, o);
    }

    lyn_obj_set(out, "project", lyn_clone(project));
    lyn_obj_set(out, "columns", norm_cols);
    lyn_obj_set(out, "sprints", lyn_clone(sprints));
    lyn_obj_set_int(out, "activeSprintId", active_sid);
    lyn_obj_set(out, "tasks", tasks);
    lyn_obj_set(out, "users", lyn_clone(users));
    return lyn_p(out);
}

LynVal *kanban_project_metrics(const char *project_code) {
    LynVal *proj = resolve_project(project_code);
    if (!proj) { lyn_throw(404, "No project found"); return NULL; }
    int64_t pid = lyn_obj_get_int(proj, "id", 1);
    LynVal *cols = db_query("SELECT id,name,color,wip_limit,is_done FROM columns WHERE project_id=? ORDER BY position ASC", lyn_arr1(lyn_int(pid)));
    LynVal *col_stats = lyn_arr();
    int64_t wip_alerts = 0;
    for (size_t i = 0; i < lyn_arr_len(cols); i++) {
        LynVal *c = lyn_arr_get(cols, i);
        int64_t cid = lyn_obj_get_int(c, "id", 0);
        int64_t wip = lyn_obj_get_int(c, "wip_limit", 0);
        LynVal *cr = db_query_one("SELECT COUNT(*) AS n FROM tasks WHERE column_id=?", lyn_arr1(lyn_int(cid)));
        int64_t cnt = cr ? lyn_obj_get_int(cr, "n", 0) : 0;
        if (wip > 0 && cnt > wip) wip_alerts++;
        LynVal *cs = lyn_obj();
        lyn_obj_set_int(cs, "id", cid);
        lyn_obj_set_str(cs, "name", lyn_obj_get_str(c, "name", ""));
        lyn_obj_set_str(cs, "color", lyn_obj_get_str(c, "color", ""));
        lyn_obj_set_int(cs, "count", cnt);
        lyn_obj_set_int(cs, "wipLimit", wip);
        lyn_obj_set_bool(cs, "exceeded", wip > 0 && cnt > wip);
        lyn_arr_push(col_stats, cs);
    }

    char today[32]; fmt_date_offset(0, today, sizeof(today));
    LynVal *tasks = db_query(
        "SELECT t.story_points, t.assignee_id, t.due_date, c.is_done "
        "FROM tasks t JOIN columns c ON c.id=t.column_id WHERE t.project_id=?",
        lyn_arr1(lyn_int(pid)));
    int64_t tot_pts = 0, done_pts = 0, open_cnt = 0, done_cnt = 0, over_cnt = 0, unasg_cnt = 0;
    for (size_t i = 0; i < lyn_arr_len(tasks); i++) {
        LynVal *t = lyn_arr_get(tasks, i);
        int64_t pts = lyn_obj_get_int(t, "story_points", 0);
        tot_pts += pts;
        if (lyn_obj_get_int(t, "is_done", 0) != 0) { done_pts += pts; done_cnt++; }
        else {
            open_cnt++;
            if (lyn_obj_get_int(t, "assignee_id", 0) == 0) unasg_cnt++;
            const char *due = lyn_obj_get_str(t, "due_date", "");
            if (*due && strcmp(due, today) < 0) over_cnt++;
        }
    }
    LynVal *res = lyn_obj();
    lyn_obj_set_str(res, "projectCode", lyn_obj_get_str(proj, "code", "SFL"));
    lyn_obj_set_str(res, "projectName", lyn_obj_get_str(proj, "name", ""));
    lyn_obj_set_int(res, "totalTasks", (int64_t)lyn_arr_len(tasks));
    lyn_obj_set_int(res, "openTasks", open_cnt);
    lyn_obj_set_int(res, "doneTasks", done_cnt);
    lyn_obj_set_int(res, "totalPoints", tot_pts);
    lyn_obj_set_int(res, "donePoints", done_pts);
    lyn_obj_set_int(res, "completionPct", tot_pts > 0 ? (int64_t)llround((double)done_pts * 100.0 / (double)tot_pts) : 0);
    lyn_obj_set_int(res, "overdueTasks", over_cnt);
    lyn_obj_set_int(res, "unassignedTasks", unasg_cnt);
    lyn_obj_set_int(res, "wipAlerts", wip_alerts);
    lyn_obj_set(res, "columns", col_stats);
    return lyn_p(res);
}

LynVal *kanban_move_task(int64_t task_id, int64_t target_col_id, int64_t before_task_id) {
    LynVal *user = kanban_require_user();
    if (!user) return NULL;
    LynVal *task = db_query_one("SELECT id,project_id,column_id,code,title FROM tasks WHERE id=?", lyn_arr1(lyn_int(task_id)));
    if (!task) { lyn_throw(404, "Task not found."); return NULL; }
    LynVal *col = db_query_one("SELECT id,project_id,name,wip_limit FROM columns WHERE id=?", lyn_arr1(lyn_int(target_col_id)));
    if (!col || lyn_obj_get_int(col, "project_id", -1) != lyn_obj_get_int(task, "project_id", -2)) {
        lyn_throw(400, "Invalid target column for this project.");
        return NULL;
    }

    int64_t src_col = lyn_obj_get_int(task, "column_id", 0);
    int64_t pid = lyn_obj_get_int(task, "project_id", 0);
    int64_t now = (int64_t)time(NULL);

    db_begin();
    LynVal *dest = db_query("SELECT id FROM tasks WHERE column_id=? ORDER BY position ASC, id ASC", lyn_arr1(lyn_int(target_col_id)));
    int64_t ids[512]; size_t nid = 0;
    for (size_t i = 0; i < lyn_arr_len(dest) && nid < 510; i++) {
        int64_t rid = lyn_obj_get_int(lyn_arr_get(dest, i), "id", 0);
        if (rid != task_id) ids[nid++] = rid;
    }
    size_t ins = nid;
    if (before_task_id > 0 && before_task_id != task_id) {
        for (size_t i = 0; i < nid; i++) if (ids[i] == before_task_id) { ins = i; break; }
    }
    memmove(&ids[ins + 1], &ids[ins], (nid - ins) * sizeof(int64_t));
    ids[ins] = task_id;
    nid++;

    for (size_t i = 0; i < nid; i++) {
        int64_t pos = (int64_t)(i + 1) * 10;
        if (ids[i] == task_id) {
            db_exec("UPDATE tasks SET column_id=?, position=?, updated_at=? WHERE id=?",
                    lyn_arr4(lyn_int(target_col_id), lyn_int(pos), lyn_int(now), lyn_int(ids[i])));
        } else {
            db_exec("UPDATE tasks SET position=? WHERE id=?", lyn_arr2(lyn_int(pos), lyn_int(ids[i])));
        }
    }
    if (src_col != target_col_id) {
        LynVal *src = db_query("SELECT id FROM tasks WHERE column_id=? ORDER BY position ASC, id ASC", lyn_arr1(lyn_int(src_col)));
        for (size_t i = 0; i < lyn_arr_len(src); i++) {
            db_exec("UPDATE tasks SET position=? WHERE id=?",
                    lyn_arr2(lyn_int((int64_t)(i + 1) * 10), lyn_int(lyn_obj_get_int(lyn_arr_get(src, i), "id", 0))));
        }
    }
    db_commit();

    const char *cname = lyn_obj_get_str(col, "name", "");
    const char *verb = src_col == target_col_id ? "Reordered" : "Moved";
    kanban_log_activity(pid, task_id, lyn_obj_get_str(user, "name", "User"),
        src_col == target_col_id ? "reordered_task" : "moved_task",
        lyn_fmt("%s %s (%s) in %s", verb, lyn_obj_get_str(task, "code", ""), lyn_obj_get_str(task, "title", ""), cname));
    live_emit("tasks", lyn_p(lyn_obj()));

    int64_t wip = lyn_obj_get_int(col, "wip_limit", 0);
    LynVal *res = lyn_obj();
    lyn_obj_set_bool(res, "moved", true);
    lyn_obj_set_bool(res, "wipExceeded", wip > 0 && (int64_t)nid > wip);
    lyn_obj_set_int(res, "wipLimit", wip);
    lyn_obj_set_int(res, "columnCount", (int64_t)nid);
    lyn_obj_set_str(res, "columnName", cname);
    return lyn_p(res);
}

LynVal *kanban_quick_create(int64_t project_id, int64_t column_id, const char *title, int64_t sprint_id) {
    LynVal *user = kanban_require_user();
    if (!user) return NULL;
    char *tr = lyn_pstr(lyn_trim_alloc(title ? title : ""));
    if (strlen(tr) < 2) { lyn_throw(422, "Task title must be at least 2 characters."); return NULL; }
    LynVal *proj = db_query_one("SELECT id,code,next_seq FROM projects WHERE id=?", lyn_arr1(lyn_int(project_id)));
    if (!proj) { lyn_throw(404, "Project not found."); return NULL; }

    int64_t seq = lyn_obj_get_int(proj, "next_seq", 101);
    const char *code = lyn_fmt("%s-%lld", lyn_obj_get_str(proj, "code", "SFL"), (long long)seq);
    db_exec("UPDATE projects SET next_seq=? WHERE id=?", lyn_arr2(lyn_int(seq + 1), lyn_int(project_id)));

    LynVal *mp = db_query_one("SELECT COALESCE(MAX(position),0) AS m FROM tasks WHERE column_id=?", lyn_arr1(lyn_int(column_id)));
    int64_t next_pos = (mp ? lyn_obj_get_int(mp, "m", 0) : 0) + 10;
    int64_t now = (int64_t)time(NULL);

    LynVal *a = lyn_arr();
    lyn_arr_push(a, lyn_int(project_id));
    lyn_arr_push(a, lyn_int(column_id));
    lyn_arr_push(a, sprint_id > 0 ? lyn_int(sprint_id) : lyn_null());
    lyn_arr_push(a, lyn_str(code));
    lyn_arr_push(a, lyn_str(tr));
    lyn_arr_push(a, lyn_int(lyn_obj_get_int(user, "id", 1)));
    lyn_arr_push(a, lyn_int(next_pos));
    lyn_arr_push(a, lyn_int(now));
    lyn_arr_push(a, lyn_int(now));
    db_exec("INSERT INTO tasks (project_id,column_id,sprint_id,code,title,description,priority,type,story_points,assignee_id,reporter_id,due_date,labels,position,checklist_json,created_at,updated_at) "
            "VALUES (?,?,?,?,?,'','medium','feature',3,NULL,?,NULL,'',?,'[]',?,?)", lyn_p(a));
    int64_t id = db_last_id();

    kanban_log_activity(project_id, id, lyn_obj_get_str(user, "name", "User"), "created_task", lyn_fmt("Created %s (%s)", code, tr));
    live_emit("tasks", lyn_p(lyn_obj()));

    LynVal *res = lyn_obj();
    lyn_obj_set_int(res, "id", id);
    lyn_obj_set_str(res, "code", code);
    return lyn_p(res);
}

LynVal *kanban_get_task_detail(int64_t task_id) {
    LynVal *t = db_query_one("SELECT * FROM tasks WHERE id=?", lyn_arr1(lyn_int(task_id)));
    if (!t) { lyn_throw(404, "Task not found."); return NULL; }

    LynVal *raw_c = db_query(
        "SELECT c.id, c.body, c.created_at, u.name AS author, u.avatar_color "
        "FROM task_comments c LEFT JOIN users u ON u.id=c.user_id WHERE c.task_id=? ORDER BY c.created_at ASC",
        lyn_arr1(lyn_int(task_id)));
    LynVal *comments = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(raw_c); i++) {
        LynVal *c = lyn_arr_get(raw_c, i);
        char at[32]; fmt_ts_short(lyn_obj_get_int(c, "created_at", 0), at, sizeof(at));
        LynVal *co = lyn_obj();
        lyn_obj_set_int(co, "id", lyn_obj_get_int(c, "id", 0));
        lyn_obj_set_str(co, "author", lyn_obj_get_str(c, "author", "Member"));
        lyn_obj_set_str(co, "avatar_color", lyn_obj_get_str(c, "avatar_color", "#64748b"));
        lyn_obj_set_str(co, "body", lyn_obj_get_str(c, "body", ""));
        lyn_obj_set_str(co, "at", at);
        lyn_arr_push(comments, co);
    }

    LynVal *raw_a = db_query("SELECT id,file_name,mime_type,size_bytes FROM task_attachments WHERE task_id=? ORDER BY created_at DESC", lyn_arr1(lyn_int(task_id)));
    LynVal *atts = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(raw_a); i++) {
        LynVal *a = lyn_arr_get(raw_a, i);
        int64_t aid = lyn_obj_get_int(a, "id", 0);
        int64_t kb = (lyn_obj_get_int(a, "size_bytes", 0) + 512) / 1024;
        if (kb < 1) kb = 1;
        LynVal *ao = lyn_obj();
        lyn_obj_set_int(ao, "id", aid);
        lyn_obj_set_str(ao, "file_name", lyn_obj_get_str(a, "file_name", ""));
        lyn_obj_set_str(ao, "mime_type", lyn_obj_get_str(a, "mime_type", ""));
        lyn_obj_set_int(ao, "size_kb", kb);
        lyn_obj_set_str(ao, "download_url", lyn_fmt("/api/attachments/%lld/download", (long long)aid));
        lyn_arr_push(atts, ao);
    }

    LynVal *chk = lyn_json_parse(lyn_obj_get_str(t, "checklist_json", "[]"), NULL, 0);
    if (!chk || chk->type != LYN_ARR) { lyn_free(chk); chk = lyn_arr(); }

    LynVal *out = lyn_obj();
    lyn_obj_set_int(out, "id", lyn_obj_get_int(t, "id", 0));
    lyn_obj_set_str(out, "code", lyn_obj_get_str(t, "code", ""));
    lyn_obj_set_int(out, "project_id", lyn_obj_get_int(t, "project_id", 0));
    lyn_obj_set_int(out, "column_id", lyn_obj_get_int(t, "column_id", 0));
    lyn_obj_set_int(out, "sprint_id", lyn_obj_get_int(t, "sprint_id", 0));
    lyn_obj_set_str(out, "title", lyn_obj_get_str(t, "title", ""));
    lyn_obj_set_str(out, "description", lyn_obj_get_str(t, "description", ""));
    lyn_obj_set_str(out, "priority", lyn_obj_get_str(t, "priority", "medium"));
    lyn_obj_set_str(out, "type", lyn_obj_get_str(t, "type", "feature"));
    lyn_obj_set_int(out, "story_points", lyn_obj_get_int(t, "story_points", 0));
    lyn_obj_set_int(out, "assignee_id", lyn_obj_get_int(t, "assignee_id", 0));
    lyn_obj_set_str(out, "due_date", lyn_obj_get_str(t, "due_date", ""));
    lyn_obj_set_str(out, "labels", lyn_obj_get_str(t, "labels", ""));
    lyn_obj_set(out, "checklist", chk);
    lyn_obj_set(out, "comments", comments);
    lyn_obj_set(out, "attachments", atts);
    return lyn_p(out);
}

bool kanban_save_task_detail(int64_t task_id, const char *title, const char *desc, int64_t col_id,
                             int64_t sprint_id, const char *priority, const char *type,
                             int64_t pts, int64_t assignee_id, const char *due_date, const char *labels) {
    LynVal *user = kanban_require_user();
    if (!user) return false;
    LynVal *task = db_query_one("SELECT project_id,code FROM tasks WHERE id=?", lyn_arr1(lyn_int(task_id)));
    if (!task) { lyn_throw(404, "Task not found."); return false; }
    char *tr = lyn_pstr(lyn_trim_alloc(title ? title : ""));
    if (strlen(tr) < 2) { lyn_throw(422, "Title must be at least 2 characters."); return false; }
    if (pts < 0) pts = 0;
    if (pts > 40) pts = 40;

    LynVal *a = lyn_arr();
    lyn_arr_push(a, lyn_str(tr));
    lyn_arr_push(a, lyn_str(desc ? desc : ""));
    lyn_arr_push(a, lyn_int(col_id));
    lyn_arr_push(a, sprint_id > 0 ? lyn_int(sprint_id) : lyn_null());
    lyn_arr_push(a, lyn_str(priority && *priority ? priority : "medium"));
    lyn_arr_push(a, lyn_str(type && *type ? type : "feature"));
    lyn_arr_push(a, lyn_int(pts));
    lyn_arr_push(a, assignee_id > 0 ? lyn_int(assignee_id) : lyn_null());
    lyn_arr_push(a, due_date && *due_date ? lyn_str(due_date) : lyn_null());
    lyn_arr_push(a, lyn_str(labels ? labels : ""));
    lyn_arr_push(a, lyn_int((int64_t)time(NULL)));
    lyn_arr_push(a, lyn_int(task_id));
    db_exec("UPDATE tasks SET title=?,description=?,column_id=?,sprint_id=?,priority=?,type=?,story_points=?,assignee_id=?,due_date=?,labels=?,updated_at=? WHERE id=?", lyn_p(a));

    kanban_log_activity(lyn_obj_get_int(task, "project_id", 1), task_id, lyn_obj_get_str(user, "name", "User"),
        "updated_task", lyn_fmt("Updated %s (%s)", lyn_obj_get_str(task, "code", ""), tr));
    live_emit("tasks", lyn_p(lyn_obj()));
    return true;
}

bool kanban_delete_task(int64_t task_id) {
    LynVal *user = kanban_require_user();
    if (!user) return false;
    if (!is_allowed("tasks.delete")) { lyn_throw(403, "Admin or Lead role required to delete tasks."); return false; }
    LynVal *task = db_query_one("SELECT project_id,code,title FROM tasks WHERE id=?", lyn_arr1(lyn_int(task_id)));
    if (!task) return false;
    db_exec("DELETE FROM task_comments WHERE task_id=?", lyn_arr1(lyn_int(task_id)));
    db_exec("DELETE FROM task_attachments WHERE task_id=?", lyn_arr1(lyn_int(task_id)));
    db_exec("DELETE FROM tasks WHERE id=?", lyn_arr1(lyn_int(task_id)));
    kanban_log_activity(lyn_obj_get_int(task, "project_id", 1), 0, lyn_obj_get_str(user, "name", "User"),
        "deleted_task", lyn_fmt("Deleted %s (%s)", lyn_obj_get_str(task, "code", ""), lyn_obj_get_str(task, "title", "")));
    live_emit("tasks", lyn_p(lyn_obj()));
    return true;
}

LynVal *kanban_add_checklist(int64_t task_id, const char *text) {
    if (!kanban_require_user()) return NULL;
    char *tr = lyn_pstr(lyn_trim_alloc(text ? text : ""));
    if (!*tr) { lyn_throw(422, "Subtask text cannot be empty."); return NULL; }
    LynVal *t = db_query_one("SELECT checklist_json FROM tasks WHERE id=?", lyn_arr1(lyn_int(task_id)));
    if (!t) { lyn_throw(404, "Task not found."); return NULL; }
    LynVal *chk = lyn_json_parse(lyn_obj_get_str(t, "checklist_json", "[]"), NULL, 0);
    if (!chk || chk->type != LYN_ARR) { lyn_free(chk); chk = lyn_arr(); }
    LynVal *it = lyn_obj();
    lyn_obj_set_str(it, "text", tr);
    lyn_obj_set_bool(it, "done", false);
    lyn_arr_push(chk, it);
    char *js = lyn_pstr(lyn_json_stringify(chk));
    db_exec("UPDATE tasks SET checklist_json=?, updated_at=? WHERE id=?", lyn_arr3(lyn_str(js), lyn_int((int64_t)time(NULL)), lyn_int(task_id)));
    live_emit("tasks", lyn_p(lyn_obj()));
    return lyn_p(chk);
}

LynVal *kanban_toggle_checklist(int64_t task_id, int64_t idx) {
    if (!kanban_require_user()) return NULL;
    LynVal *t = db_query_one("SELECT checklist_json FROM tasks WHERE id=?", lyn_arr1(lyn_int(task_id)));
    if (!t) { lyn_throw(404, "Task not found."); return NULL; }
    LynVal *chk = lyn_json_parse(lyn_obj_get_str(t, "checklist_json", "[]"), NULL, 0);
    if (!chk || chk->type != LYN_ARR) { lyn_free(chk); chk = lyn_arr(); }
    if (idx >= 0 && (size_t)idx < lyn_arr_len(chk)) {
        LynVal *it = lyn_arr_get(chk, (size_t)idx);
        lyn_obj_set_bool(it, "done", !lyn_obj_get_bool(it, "done", false));
    }
    char *js = lyn_pstr(lyn_json_stringify(chk));
    db_exec("UPDATE tasks SET checklist_json=?, updated_at=? WHERE id=?", lyn_arr3(lyn_str(js), lyn_int((int64_t)time(NULL)), lyn_int(task_id)));
    live_emit("tasks", lyn_p(lyn_obj()));
    return lyn_p(chk);
}

LynVal *kanban_add_comment(int64_t task_id, const char *body) {
    LynVal *user = kanban_require_user();
    if (!user) return NULL;
    char *tr = lyn_pstr(lyn_trim_alloc(body ? body : ""));
    if (!*tr) { lyn_throw(422, "Comment cannot be empty."); return NULL; }
    LynVal *t = db_query_one("SELECT project_id,code FROM tasks WHERE id=?", lyn_arr1(lyn_int(task_id)));
    if (!t) { lyn_throw(404, "Task not found."); return NULL; }
    db_exec("INSERT INTO task_comments (task_id,user_id,body,created_at) VALUES (?,?,?,?)",
            lyn_arr4(lyn_int(task_id), lyn_int(lyn_obj_get_int(user, "id", 1)), lyn_str(tr), lyn_int((int64_t)time(NULL))));
    kanban_log_activity(lyn_obj_get_int(t, "project_id", 1), task_id, lyn_obj_get_str(user, "name", "User"),
        "commented", lyn_fmt("Commented on %s", lyn_obj_get_str(t, "code", "")));
    live_emit("tasks", lyn_p(lyn_obj()));
    LynVal *det = kanban_get_task_detail(task_id);
    return lyn_p(lyn_clone(lyn_obj_get(det, "comments")));
}

LynVal *kanban_save_column(int64_t project_id, int64_t col_id, const char *name, const char *color, int64_t wip_limit) {
    LynVal *user = kanban_require_user();
    if (!user) return NULL;
    if (!is_allowed("board.manage_columns")) { lyn_throw(403, "Lead or Admin role required to manage columns."); return NULL; }
    char *tr = lyn_pstr(lyn_trim_alloc(name ? name : ""));
    if (strlen(tr) < 2) { lyn_throw(422, "Column name must be at least 2 characters."); return NULL; }
    if (wip_limit < 0) wip_limit = 0;
    const char *col_color = (color && color[0] == '#') ? color : "#6366f1";
    if (col_id > 0) {
        db_exec("UPDATE columns SET name=?, color=?, wip_limit=? WHERE id=? AND project_id=?",
                lyn_arr5(lyn_str(tr), lyn_str(col_color), lyn_int(wip_limit), lyn_int(col_id), lyn_int(project_id)));
    } else {
        LynVal *mp = db_query_one("SELECT COALESCE(MAX(position),0) AS m FROM columns WHERE project_id=?", lyn_arr1(lyn_int(project_id)));
        int64_t pos = (mp ? lyn_obj_get_int(mp, "m", 0) : 0) + 10;
        char slug[64]; lower_str(tr, slug, sizeof(slug));
        for (char *q = slug; *q; q++) if (!isalnum((unsigned char)*q)) *q = '_';
        db_exec("INSERT INTO columns (project_id,slug,name,color,wip_limit,position,is_done) VALUES (?,?,?,?,?,?,0)",
                lyn_arr6(lyn_int(project_id), lyn_str(slug), lyn_str(tr), lyn_str(col_color), lyn_int(wip_limit), lyn_int(pos)));
        col_id = db_last_id();
    }
    kanban_log_activity(project_id, 0, lyn_obj_get_str(user, "name", "User"), "saved_column", lyn_fmt("Saved board column %s", tr));
    live_emit("tasks", lyn_p(lyn_obj()));
    LynVal *res = lyn_obj(); lyn_obj_set_int(res, "id", col_id);
    return lyn_p(res);
}

/* =========================================================================
 * Sprints, Team, Insights, Cron & Queue Jobs
 * ========================================================================= */

LynVal *kanban_load_sprints(const char *project_code) {
    LynVal *projects = kanban_list_projects();
    LynVal *proj = resolve_project(project_code);
    int64_t pid = proj ? lyn_obj_get_int(proj, "id", 1) : 1;
    LynVal *sprints = db_query("SELECT id,name,goal,start_date,end_date,status FROM sprints WHERE project_id=? ORDER BY id DESC", lyn_arr1(lyn_int(pid)));
    LynVal *tasks = db_query(
        "SELECT t.id,t.sprint_id,t.code,t.title,t.priority,t.story_points,c.is_done,COALESCE(u.name,'Unassigned') AS assignee_name "
        "FROM tasks t JOIN columns c ON c.id=t.column_id LEFT JOIN users u ON u.id=t.assignee_id "
        "WHERE t.project_id=? ORDER BY t.position ASC, t.id ASC",
        lyn_arr1(lyn_int(pid)));

    int64_t active_sid = 0;
    LynVal *sp_out = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(sprints); i++) {
        LynVal *s = lyn_arr_get(sprints, i);
        int64_t sid = lyn_obj_get_int(s, "id", 0);
        if (strcmp(lyn_obj_get_str(s, "status", ""), "active") == 0) active_sid = sid;
        LynVal *stasks = lyn_arr();
        int64_t tot = 0, done = 0;
        for (size_t k = 0; k < lyn_arr_len(tasks); k++) {
            LynVal *t = lyn_arr_get(tasks, k);
            if (lyn_obj_get_int(t, "sprint_id", 0) == sid) {
                LynVal *tc = lyn_clone(t);
                bool d = lyn_obj_get_int(t, "is_done", 0) != 0;
                lyn_obj_set_bool(tc, "is_done", d);
                int64_t pts = lyn_obj_get_int(t, "story_points", 0);
                tot += pts; if (d) done += pts;
                lyn_arr_push(stasks, tc);
            }
        }
        LynVal *so = lyn_clone(s);
        lyn_obj_set(so, "tasks", stasks);
        lyn_obj_set_int(so, "total_pts", tot);
        lyn_obj_set_int(so, "done_pts", done);
        lyn_obj_set_int(so, "pct", tot > 0 ? (int64_t)llround((double)done * 100.0 / (double)tot) : 0);
        lyn_arr_push(sp_out, so);
    }

    LynVal *backlog = lyn_arr();
    for (size_t k = 0; k < lyn_arr_len(tasks); k++) {
        LynVal *t = lyn_arr_get(tasks, k);
        if (lyn_obj_get_int(t, "sprint_id", 0) == 0) {
            LynVal *tc = lyn_clone(t);
            lyn_obj_set_bool(tc, "is_done", lyn_obj_get_int(t, "is_done", 0) != 0);
            lyn_arr_push(backlog, tc);
        }
    }

    LynVal *out = lyn_obj();
    lyn_obj_set(out, "project", proj ? lyn_clone(proj) : lyn_null());
    lyn_obj_set(out, "projects", lyn_clone(projects));
    lyn_obj_set(out, "sprints", sp_out);
    lyn_obj_set(out, "backlog", backlog);
    lyn_obj_set_int(out, "activeSprintId", active_sid);
    return lyn_p(out);
}

bool kanban_assign_sprint(int64_t task_id, int64_t sprint_id) {
    LynVal *user = kanban_require_user();
    if (!user) return false;
    LynVal *t = db_query_one("SELECT project_id,code FROM tasks WHERE id=?", lyn_arr1(lyn_int(task_id)));
    if (!t) { lyn_throw(404, "Task not found."); return false; }
    db_exec("UPDATE tasks SET sprint_id=?, updated_at=? WHERE id=?",
            lyn_arr3(sprint_id > 0 ? lyn_int(sprint_id) : lyn_null(), lyn_int((int64_t)time(NULL)), lyn_int(task_id)));
    kanban_log_activity(lyn_obj_get_int(t, "project_id", 1), task_id, lyn_obj_get_str(user, "name", "User"),
        "sprint_assigned", lyn_fmt("Reassigned %s to %s", lyn_obj_get_str(t, "code", ""), sprint_id > 0 ? "sprint" : "backlog"));
    live_emit("sprints", lyn_p(lyn_obj()));
    live_emit("tasks", lyn_p(lyn_obj()));
    return true;
}

LynVal *kanban_create_sprint(int64_t project_id, const char *name, const char *goal, const char *start_date, const char *end_date) {
    LynVal *user = kanban_require_user();
    if (!user) return NULL;
    char *tr = lyn_pstr(lyn_trim_alloc(name ? name : ""));
    if (strlen(tr) < 2) { lyn_throw(422, "Sprint name is required."); return NULL; }
    char d1[32], d2[32];
    fmt_date_offset(0, d1, sizeof(d1)); fmt_date_offset(14, d2, sizeof(d2));
    db_exec("INSERT INTO sprints (project_id,name,goal,start_date,end_date,status) VALUES (?,?,?,?,?,'planned')",
            lyn_arr5(lyn_int(project_id), lyn_str(tr), lyn_str(goal ? goal : ""),
                     lyn_str(start_date && *start_date ? start_date : d1),
                     lyn_str(end_date && *end_date ? end_date : d2)));
    int64_t sid = db_last_id();
    kanban_log_activity(project_id, 0, lyn_obj_get_str(user, "name", "User"), "created_sprint", lyn_fmt("Planned sprint %s", tr));
    live_emit("sprints", lyn_p(lyn_obj()));
    LynVal *r = lyn_obj(); lyn_obj_set_int(r, "id", sid);
    return lyn_p(r);
}

LynVal *kanban_transition_sprint(int64_t sprint_id, const char *status) {
    LynVal *user = kanban_require_user();
    if (!user) return NULL;
    LynVal *s = db_query_one("SELECT project_id,name FROM sprints WHERE id=?", lyn_arr1(lyn_int(sprint_id)));
    if (!s) { lyn_throw(404, "Sprint not found."); return NULL; }
    int64_t pid = lyn_obj_get_int(s, "project_id", 1);
    int64_t rolled = 0;
    if (strcmp(status, "active") == 0) {
        db_exec("UPDATE sprints SET status='completed' WHERE project_id=? AND status='active'", lyn_arr1(lyn_int(pid)));
        db_exec("UPDATE sprints SET status='active' WHERE id=?", lyn_arr1(lyn_int(sprint_id)));
    } else if (strcmp(status, "completed") == 0) {
        db_exec("UPDATE sprints SET status='completed' WHERE id=?", lyn_arr1(lyn_int(sprint_id)));
        LynVal *unf = db_query(
            "SELECT t.id FROM tasks t JOIN columns c ON c.id=t.column_id WHERE t.sprint_id=? AND c.is_done=0",
            lyn_arr1(lyn_int(sprint_id)));
        rolled = (int64_t)lyn_arr_len(unf);
        for (size_t i = 0; i < lyn_arr_len(unf); i++) {
            db_exec("UPDATE tasks SET sprint_id=NULL WHERE id=?", lyn_arr1(lyn_int(lyn_obj_get_int(lyn_arr_get(unf, i), "id", 0))));
        }
    }
    kanban_log_activity(pid, 0, lyn_obj_get_str(user, "name", "User"), "sprint_status",
        lyn_fmt("Marked %s as %s", lyn_obj_get_str(s, "name", ""), status));
    live_emit("sprints", lyn_p(lyn_obj()));
    LynVal *r = lyn_obj(); lyn_obj_set_int(r, "rolledOver", rolled);
    return lyn_p(r);
}

LynVal *kanban_load_team(void) {
    LynVal *users = kanban_demo_users();
    LynVal *tasks = db_query(
        "SELECT t.assignee_id,t.story_points,t.priority,t.type,c.is_done "
        "FROM tasks t JOIN columns c ON c.id=t.column_id", NULL);
    int64_t unasg_cnt = 0, unasg_pts = 0;
    for (size_t i = 0; i < lyn_arr_len(tasks); i++) {
        LynVal *t = lyn_arr_get(tasks, i);
        if (lyn_obj_get_int(t, "is_done", 0) == 0 && lyn_obj_get_int(t, "assignee_id", 0) == 0) {
            unasg_cnt++; unasg_pts += lyn_obj_get_int(t, "story_points", 0);
        }
    }

    LynVal *members = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(users); i++) {
        LynVal *u = lyn_arr_get(users, i);
        int64_t uid = lyn_obj_get_int(u, "id", 0);
        int64_t cap = lyn_obj_get_int(u, "capacity_pts", 20); if (cap < 1) cap = 1;
        int64_t open_pts = 0, done_pts = 0, open_tasks = 0, urgent = 0, bugs = 0;
        for (size_t k = 0; k < lyn_arr_len(tasks); k++) {
            LynVal *t = lyn_arr_get(tasks, k);
            if (lyn_obj_get_int(t, "assignee_id", 0) != uid) continue;
            int64_t pts = lyn_obj_get_int(t, "story_points", 0);
            if (lyn_obj_get_int(t, "is_done", 0) != 0) done_pts += pts;
            else {
                open_pts += pts; open_tasks++;
                if (strcmp(lyn_obj_get_str(t, "priority", ""), "urgent") == 0) urgent++;
                if (strcmp(lyn_obj_get_str(t, "type", ""), "bug") == 0) bugs++;
            }
        }
        int64_t pct = (int64_t)llround((double)open_pts * 100.0 / (double)cap);
        const char *st = pct > 100 ? "overloaded" : (pct >= 55 ? "optimal" : "available");
        char ini[4]; initials_of(lyn_obj_get_str(u, "name", "?"), ini);
        LynVal *m = lyn_clone(u);
        lyn_obj_set_str(m, "initials", ini);
        lyn_obj_set_int(m, "open_pts", open_pts);
        lyn_obj_set_int(m, "done_pts", done_pts);
        lyn_obj_set_int(m, "open_tasks", open_tasks);
        lyn_obj_set_int(m, "urgent", urgent);
        lyn_obj_set_int(m, "bugs", bugs);
        lyn_obj_set_int(m, "utilization_pct", pct);
        lyn_obj_set_int(m, "bar_pct", pct > 100 ? 100 : pct);
        lyn_obj_set_str(m, "status", st);
        lyn_arr_push(members, m);
    }

    LynReqCtx *rc = lyn_cur_rc();
    int64_t sent_cnt = 0;
    char *last_digest = lyn_strdup("");
    if (rc && rc->app && rc->app->mailer.log_path) {
        size_t ml = 0; char *raw = lyn_read_file_alloc(rc->app->mailer.log_path, &ml);
        if (raw) {
            for (const char *p = raw; (p = strstr(p, "Subject:")) != NULL; p += 8) sent_cnt++;
            free(last_digest);
            last_digest = ml > 900 ? lyn_strdup(raw + ml - 900) : lyn_strdup(raw);
            free(raw);
        }
    }

    LynVal *out = lyn_obj();
    lyn_obj_set(out, "members", members);
    lyn_obj_set_int(out, "unassignedCount", unasg_cnt);
    lyn_obj_set_int(out, "unassignedPts", unasg_pts);
    lyn_obj_set_int(out, "sentDigestsCount", sent_cnt);
    lyn_obj_set_str(out, "lastDigest", last_digest);
    free(last_digest);
    return lyn_p(out);
}

LynVal *kanban_send_digest(const char *recipient) {
    LynVal *user = kanban_require_user();
    if (!user) return NULL;
    if (!recipient || !strchr(recipient, '@')) { lyn_throw(422, "Valid recipient email is required."); return NULL; }
    LynVal *team = kanban_load_team();
    LynBuf body; lynbuf_init(&body);
    lynbuf_appendf(&body, "SprintFlow Team Capacity Digest\nUnassigned: %lld task(s) (%lld pts)\n\n",
                   (long long)lyn_obj_get_int(team, "unassignedCount", 0),
                   (long long)lyn_obj_get_int(team, "unassignedPts", 0));
    LynVal *ms = lyn_obj_get(team, "members");
    for (size_t i = 0; i < lyn_arr_len(ms); i++) {
        LynVal *m = lyn_arr_get(ms, i);
        lynbuf_appendf(&body, "- %s (%s): %lld/%lld pts (%lld%%)\n",
                       lyn_obj_get_str(m, "name", ""), lyn_obj_get_str(m, "status", ""),
                       (long long)lyn_obj_get_int(m, "open_pts", 0),
                       (long long)lyn_obj_get_int(m, "capacity_pts", 0),
                       (long long)lyn_obj_get_int(m, "utilization_pct", 0));
    }
    LynReqCtx *rc = lyn_cur_rc();
    if (rc && rc->app) {
        lyn_mailer_send(&rc->app->mailer, "digest@sprintflow.io", recipient, "SprintFlow Weekly Capacity Digest", body.data, false);
    }
    lynbuf_free(&body);
    kanban_log_activity(1, 0, lyn_obj_get_str(user, "name", "User"), "sent_digest", lyn_fmt("Sent sprint digest email to %s", recipient));
    live_emit("users", lyn_p(lyn_obj()));
    LynVal *res = lyn_obj();
    lyn_obj_set_str(res, "to", recipient);
    lyn_obj_set_int(res, "jobId", (int64_t)time(NULL) % 10000);
    return lyn_p(res);
}

LynVal *kanban_load_insights(const char *project_code) {
    LynVal *projects = kanban_list_projects();
    LynVal *proj = resolve_project(project_code);
    int64_t pid = proj ? lyn_obj_get_int(proj, "id", 1) : 1;

    LynVal *tasks = db_query("SELECT priority FROM tasks WHERE project_id=?", lyn_arr1(lyn_int(pid)));
    int64_t p_u = 0, p_h = 0, p_m = 0, p_l = 0;
    for (size_t i = 0; i < lyn_arr_len(tasks); i++) {
        const char *pr = lyn_obj_get_str(lyn_arr_get(tasks, i), "priority", "medium");
        if (strcmp(pr, "urgent") == 0) p_u++;
        else if (strcmp(pr, "high") == 0) p_h++;
        else if (strcmp(pr, "low") == 0) p_l++;
        else p_m++;
    }
    int64_t tot = (int64_t)lyn_arr_len(tasks);
    if (tot < 1) tot = 1;
    LynVal *pbar = lyn_arr();
    struct { const char *k, *label; int64_t v; } pb[4] = {
        { "urgent","Urgent",p_u }, { "high","High",p_h }, { "medium","Medium",p_m }, { "low","Low",p_l }
    };
    for (int i = 0; i < 4; i++) {
        LynVal *o = lyn_obj();
        lyn_obj_set_str(o, "key", pb[i].k);
        lyn_obj_set_str(o, "label", pb[i].label);
        lyn_obj_set_int(o, "count", pb[i].v);
        lyn_obj_set_int(o, "pct", (int64_t)llround((double)pb[i].v * 100.0 / (double)tot));
        lyn_arr_push(pbar, o);
    }

    LynVal *raw_act = db_query("SELECT id,actor_name,summary,created_at FROM activities WHERE project_id=? ORDER BY id DESC LIMIT 12", lyn_arr1(lyn_int(pid)));
    LynVal *acts = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(raw_act); i++) {
        LynVal *a = lyn_arr_get(raw_act, i);
        char at[32]; fmt_ts_short(lyn_obj_get_int(a, "created_at", 0), at, sizeof(at));
        LynVal *o = lyn_obj();
        lyn_obj_set_int(o, "id", lyn_obj_get_int(a, "id", 0));
        lyn_obj_set_str(o, "actor", lyn_obj_get_str(a, "actor_name", ""));
        lyn_obj_set_str(o, "summary", lyn_obj_get_str(a, "summary", ""));
        lyn_obj_set_str(o, "at", at);
        lyn_arr_push(acts, o);
    }

    LynVal *sched = lyn_arr();
    LynVal *s1 = lyn_obj();
    lyn_obj_set_str(s1, "name", "prune-live-events"); lyn_obj_set_str(s1, "expression", "0 * * * *");
    lyn_obj_set_str(s1, "description", "Prune expired realtime live() cursor events"); lyn_obj_set_str(s1, "nextRun", "Top of next hour");
    lyn_arr_push(sched, s1);
    LynVal *s2 = lyn_obj();
    lyn_obj_set_str(s2, "name", "overdue-task-audit"); lyn_obj_set_str(s2, "expression", "30 8 * * 1-5");
    lyn_obj_set_str(s2, "description", "Log weekday morning overdue-task audit"); lyn_obj_set_str(s2, "nextRun", "Next weekday 08:30");
    lyn_arr_push(sched, s2);

    LynVal *jobs = lyn_arr();
    LynReqCtx *rc = lyn_cur_rc();
    if (rc && rc->app) {
        LynVal *ql = lyn_queue_list(&rc->app->queue, 8);
        for (size_t i = 0; i < lyn_arr_len(ql); i++) {
            LynVal *j = lyn_arr_get(ql, i);
            LynVal *jo = lyn_obj();
            lyn_obj_set_int(jo, "jobId", lyn_obj_get_int(j, "id", 0));
            lyn_obj_set_str(jo, "type", lyn_obj_get_str(j, "type", ""));
            lyn_obj_set_str(jo, "status", lyn_obj_get_str(j, "status", "queued"));
            lyn_obj_set_int(jo, "progress", lyn_obj_get_int(j, "progress", 0));
            lyn_obj_set_str(jo, "step", lyn_obj_get_str(j, "message", lyn_obj_get_str(j, "status", "queued")));
            lyn_arr_push(jobs, jo);
        }
        lyn_free(ql);
    }

    LynVal *out = lyn_obj();
    lyn_obj_set(out, "project", proj ? lyn_clone(proj) : lyn_null());
    lyn_obj_set(out, "projects", lyn_clone(projects));
    lyn_obj_set_int(out, "totalTasks", (int64_t)lyn_arr_len(tasks));
    lyn_obj_set(out, "priorityBars", pbar);
    lyn_obj_set(out, "scheduledTasks", sched);
    lyn_obj_set(out, "activities", acts);
    lyn_obj_set(out, "recentJobs", jobs);
    return lyn_p(out);
}

LynVal *kanban_run_cron(void) {
    LynVal *user = kanban_require_user();
    if (!user) return NULL;
    char today[32]; fmt_date_offset(0, today, sizeof(today));
    LynVal *ov = db_query_one("SELECT COUNT(*) AS n FROM tasks t JOIN columns c ON c.id=t.column_id WHERE t.due_date IS NOT NULL AND t.due_date < ? AND c.is_done=0", lyn_arr1(lyn_str(today)));
    int64_t n = ov ? lyn_obj_get_int(ov, "n", 0) : 0;
    kanban_log_activity(1, 0, "Cron Scheduler", "cron_check", lyn_fmt("Scheduled overdue audit found %lld task(s) past due date", (long long)n));
    LynReqCtx *rc = lyn_cur_rc();
    if (rc && rc->app) lyn_live_prune(&rc->app->live, 200);
    live_emit("activities", lyn_p(lyn_obj()));
    LynVal *ran = lyn_arr2(lyn_str("prune-live-events"), lyn_str("overdue-task-audit"));
    LynVal *res = lyn_obj();
    lyn_obj_set(res, "ran", lyn_clone(ran));
    lyn_obj_set_int(res, "overdue", n);
    return lyn_p(res);
}

LynVal *kanban_dispatch_auto_balance(int64_t project_id) {
    LynVal *user = kanban_require_user();
    if (!user) return NULL;
    LynVal *payload = lyn_obj();
    lyn_obj_set_int(payload, "project_id", project_id);
    lyn_obj_set_str(payload, "actor", lyn_obj_get_str(user, "name", "Auto-Balancer"));
    char uid[32]; snprintf(uid, sizeof(uid), "%lld", (long long)lyn_obj_get_int(user, "id", 1));
    int64_t jid = queue_push("auto_balance_sprint", lyn_p(payload), 10, uid);
    kanban_process_jobs(3);
    LynVal *res = lyn_obj();
    lyn_obj_set_int(res, "jobId", jid);
    return lyn_p(res);
}

LynVal *kanban_dispatch_export_csv(int64_t project_id) {
    LynVal *user = kanban_require_user();
    if (!user) return NULL;
    LynVal *payload = lyn_obj();
    lyn_obj_set_int(payload, "project_id", project_id);
    lyn_obj_set_str(payload, "actor", lyn_obj_get_str(user, "name", "System"));
    char uid[32]; snprintf(uid, sizeof(uid), "%lld", (long long)lyn_obj_get_int(user, "id", 1));
    int64_t jid = queue_push("export_project_csv", lyn_p(payload), 10, uid);
    kanban_process_jobs(3);
    LynVal *res = lyn_obj();
    lyn_obj_set_int(res, "jobId", jid);
    return lyn_p(res);
}

LynVal *kanban_process_jobs(int64_t max_jobs) {
    LynReqCtx *rc = lyn_cur_rc();
    int64_t ran = 0;
    if (rc && rc->app) {
        if (max_jobs < 1) max_jobs = 1;
        if (max_jobs > 10) max_jobs = 10;
        for (int64_t i = 0; i < max_jobs; i++) {
            LynVal *job = lyn_queue_pop(&rc->app->queue, LYN_QUEUE_LEASE);
            if (!job) break;
            int64_t jid = lyn_obj_get_int(job, "id", 0);
            const char *lease = lyn_obj_get_str(job, "lease", "");
            char err[256] = "";
            LynVal *res = lyn_run_job(rc, job, err, sizeof(err));
            if (res) {
                lyn_queue_complete(&rc->app->queue, jid, lease, res);
                lyn_free(res);
            } else {
                lyn_queue_fail(&rc->app->queue, jid, lease, err[0] ? err : "Job failed");
            }
            lyn_free(job);
            ran++;
        }
    }
    LynVal *out = lyn_obj(); lyn_obj_set_int(out, "processed", ran);
    return lyn_p(out);
}

LynVal *kanban_get_job(int64_t job_id) {
    return queue_get(job_id);
}

LynVal *kanban_run_auto_balance_job(const LynVal *payload, int64_t job_id, const char *lease) {
    int64_t pid = lyn_obj_get_int(payload, "project_id", 1);
    const char *actor = lyn_obj_get_str(payload, "actor", "Auto-Balancer");
    queue_progress(job_id, lease, 15, "Loading sprint workload & member capacities...");

    LynVal *users = db_query("SELECT id,name,capacity_pts FROM users ORDER BY id ASC", NULL);
    LynVal *act_sp = db_query_one("SELECT id FROM sprints WHERE project_id=? AND status='active' LIMIT 1", lyn_arr1(lyn_int(pid)));
    int64_t act_sid = act_sp ? lyn_obj_get_int(act_sp, "id", 0) : 0;

    int64_t load[64] = {0}, cap[64] = {0}, uids[64] = {0};
    const char *unames[64] = {0};
    size_t nu = lyn_arr_len(users); if (nu > 64) nu = 64;
    for (size_t i = 0; i < nu; i++) {
        LynVal *u = lyn_arr_get(users, i);
        uids[i] = lyn_obj_get_int(u, "id", 0);
        cap[i] = lyn_obj_get_int(u, "capacity_pts", 20); if (cap[i] < 1) cap[i] = 1;
        unames[i] = lyn_obj_get_str(u, "name", "");
        LynVal *ld = db_query_one(
            "SELECT COALESCE(SUM(t.story_points),0) AS s FROM tasks t JOIN columns c ON c.id=t.column_id "
            "WHERE t.project_id=? AND t.assignee_id=? AND c.is_done=0",
            lyn_arr2(lyn_int(pid), lyn_int(uids[i])));
        load[i] = ld ? lyn_obj_get_int(ld, "s", 0) : 0;
    }

    LynVal *unasg = db_query(
        "SELECT t.id,t.code,t.story_points,t.sprint_id FROM tasks t JOIN columns c ON c.id=t.column_id "
        "WHERE t.project_id=? AND t.assignee_id IS NULL AND c.is_done=0 ORDER BY t.id ASC",
        lyn_arr1(lyn_int(pid)));

    int64_t assigned = 0;
    for (size_t i = 0; i < lyn_arr_len(unasg) && nu > 0; i++) {
        LynVal *t = lyn_arr_get(unasg, i);
        int64_t tid = lyn_obj_get_int(t, "id", 0);
        int64_t pts = lyn_obj_get_int(t, "story_points", 3);
        size_t best = 0; double best_r = 1e9;
        for (size_t u = 0; u < nu; u++) {
            double r = (double)(load[u] + pts) / (double)cap[u];
            if (r < best_r) { best_r = r; best = u; }
        }
        int64_t sid = lyn_obj_get_int(t, "sprint_id", 0);
        if (sid == 0 && act_sid > 0) sid = act_sid;
        db_exec("UPDATE tasks SET assignee_id=?, sprint_id=?, updated_at=? WHERE id=?",
                lyn_arr4(lyn_int(uids[best]), sid > 0 ? lyn_int(sid) : lyn_null(), lyn_int((int64_t)time(NULL)), lyn_int(tid)));
        load[best] += pts;
        assigned++;
        queue_progress(job_id, lease, 20 + (int)((i + 1) * 75 / lyn_arr_len(unasg)),
                       lyn_fmt("Assigned %s to %s", lyn_obj_get_str(t, "code", ""), unames[best]));
    }

    const char *summary = assigned > 0
        ? lyn_fmt("Balanced %lld unassigned task(s) across team capacity.", (long long)assigned)
        : "All open tasks already have assignees.";
    if (assigned > 0) kanban_log_activity(pid, 0, actor, "auto_balance", summary);
    queue_progress(job_id, lease, 100, summary);
    live_emit("sprints", lyn_p(lyn_obj()));
    live_emit("tasks", lyn_p(lyn_obj()));

    LynVal *res = lyn_obj();
    lyn_obj_set_int(res, "assigned", assigned);
    lyn_obj_set_int(res, "projectId", pid);
    lyn_obj_set_str(res, "summary", summary);
    return res; /* caller owns */
}

LynVal *kanban_run_export_csv_job(const LynVal *payload, int64_t job_id, const char *lease) {
    int64_t pid = lyn_obj_get_int(payload, "project_id", 1);
    const char *actor = lyn_obj_get_str(payload, "actor", "System");
    LynVal *proj = db_query_one("SELECT code FROM projects WHERE id=?", lyn_arr1(lyn_int(pid)));
    const char *code = proj ? lyn_obj_get_str(proj, "code", "SFL") : "SFL";

    queue_progress(job_id, lease, 25, lyn_fmt("Querying %s tasks & statuses...", code));
    LynVal *rows = db_query(
        "SELECT t.code,t.title,c.name AS col,COALESCE(s.name,'Backlog') AS sprint,t.type,t.priority,"
        "t.story_points,COALESCE(u.name,'Unassigned') AS assignee,COALESCE(t.due_date,'') AS due,t.labels "
        "FROM tasks t JOIN columns c ON c.id=t.column_id "
        "LEFT JOIN sprints s ON s.id=t.sprint_id LEFT JOIN users u ON u.id=t.assignee_id "
        "WHERE t.project_id=? ORDER BY t.column_id ASC, t.position ASC",
        lyn_arr1(lyn_int(pid)));

    queue_progress(job_id, lease, 65, "Building RFC 4180 CSV with formula neutralization (H-30)...");
    char *csv = lyn_csv_from_rows(rows);

    char lc[32]; lower_str(code, lc, sizeof(lc));
    const char *rel = lyn_fmt("exports/project_%s_job_%lld.csv", lc, (long long)job_id);
    LynReqCtx *rc = lyn_cur_rc();
    if (rc && rc->app && csv) lyn_disk_put(&rc->app->disk, rel, csv, strlen(csv));
    free(csv);

    kanban_log_activity(pid, 0, actor, "export_csv", lyn_fmt("Exported %s CSV report (%zu tasks)", code, lyn_arr_len(rows)));
    const char *summary = lyn_fmt("Exported %s CSV (%zu tasks).", code, lyn_arr_len(rows));
    queue_progress(job_id, lease, 100, "Export ready for download.");

    LynVal *res = lyn_obj();
    lyn_obj_set_str(res, "projectCode", code);
    lyn_obj_set_int(res, "rows", (int64_t)lyn_arr_len(rows));
    lyn_obj_set_str(res, "storagePath", rel);
    lyn_obj_set_str(res, "downloadUrl", lyn_fmt("/api/exports/%lld/download", (long long)job_id));
    lyn_obj_set_str(res, "summary", summary);
    return res; /* caller owns */
}
