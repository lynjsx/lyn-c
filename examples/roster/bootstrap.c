#define _POSIX_C_SOURCE 200809L
#include "roster.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* =========================================================================
 * Calendar & Shift Math Helpers
 * ========================================================================= */

static time_t parse_iso_date(const char *iso) {
    struct tm tm;
    memset(&tm, 0, sizeof(tm));
    if (iso && strlen(iso) >= 10 && sscanf(iso, "%d-%d-%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday) == 3) {
        tm.tm_year -= 1900;
        tm.tm_mon -= 1;
        tm.tm_hour = 12;
        tm.tm_isdst = -1;
        return mktime(&tm);
    }
    time_t now = time(NULL);
    localtime_r(&now, &tm);
    tm.tm_hour = 12; tm.tm_min = 0; tm.tm_sec = 0; tm.tm_isdst = -1;
    return mktime(&tm);
}

static void monday_of(const char *iso, char out[16]) {
    time_t t = parse_iso_date(iso);
    struct tm tm; localtime_r(&t, &tm);
    int dow = tm.tm_wday == 0 ? 7 : tm.tm_wday; /* 1=Mon .. 7=Sun */
    t -= (time_t)(dow - 1) * 86400;
    localtime_r(&t, &tm);
    strftime(out, 16, "%Y-%m-%d", &tm);
}

static void add_days(const char *iso, int days, char out[16]) {
    time_t t = parse_iso_date(iso) + (time_t)days * 86400;
    struct tm tm; localtime_r(&t, &tm);
    strftime(out, 16, "%Y-%m-%d", &tm);
}

static void week_range_label(const char *monday, char out[64]) {
    time_t t0 = parse_iso_date(monday);
    time_t t1 = t0 + 6 * 86400;
    struct tm a, b;
    localtime_r(&t0, &a);
    localtime_r(&t1, &b);
    char s1[32], s2[32];
    strftime(s1, sizeof(s1), "%b %d", &a);
    if (a.tm_mon == b.tm_mon && a.tm_year == b.tm_year) strftime(s2, sizeof(s2), "%d, %Y", &b);
    else strftime(s2, sizeof(s2), "%b %d, %Y", &b);
    snprintf(out, 64, "%s – %s", s1, s2);
}

static int time_to_mins(const char *hhmm) {
    int h = 0, m = 0;
    if (!hhmm || sscanf(hhmm, "%d:%d", &h, &m) != 2) return 0;
    if (h < 0) h = 0; if (h > 23) h = 23;
    if (m < 0) m = 0; if (m > 59) m = 59;
    return h * 60 + m;
}

static double paid_hours(const char *start, const char *end, int brk) {
    int s = time_to_mins(start), e = time_to_mins(end);
    if (e <= s) e += 1440;
    int worked = (e - s) - (brk > 0 ? brk : 0);
    if (worked < 0) worked = 0;
    return floor(((double)worked / 60.0) * 100.0 + 0.5) / 100.0;
}

static void shift_interval(const char *iso, const char *start, const char *end, int64_t *s_out, int64_t *e_out) {
    struct tm tm; memset(&tm, 0, sizeof(tm));
    if (iso && sscanf(iso, "%d-%d-%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday) == 3) {
        tm.tm_year -= 1900; tm.tm_mon -= 1; tm.tm_isdst = -1;
    }
    int64_t base_min = (int64_t)mktime(&tm) / 60;
    int sm = time_to_mins(start), em = time_to_mins(end);
    if (em <= sm) em += 1440;
    *s_out = base_min + sm;
    *e_out = base_min + em;
}

static void fmt_ts(int64_t ts, char out[32]) {
    time_t t = (time_t)ts;
    struct tm tm; localtime_r(&t, &tm);
    strftime(out, 32, "%b %d, %H:%M", &tm);
}

static void initials_of(const char *name, char out[4]) {
    if (!name || !*name) { strcpy(out, "?"); return; }
    out[0] = (char)toupper((unsigned char)name[0]);
    out[1] = name[1] ? (char)toupper((unsigned char)name[1]) : '\0';
    out[2] = '\0';
}

/* =========================================================================
 * Bootstrap: Schema, Realistic Seed Data, RBAC, Live Channels
 * ========================================================================= */

static void seed_roster_if_empty(LynApp *app) {
    LynDb *db = app->db;
    LynVal *c = lyn_db_query_one(db, "SELECT COUNT(*) AS n FROM departments", NULL);
    int64_t n = c ? lyn_obj_get_int(c, "n", 0) : 0;
    lyn_free(c);
    if (n > 0) return;

    char *pw = lyn_password_hash("demo1234");
    char mon[16]; monday_of(NULL, mon);
    int64_t now = (int64_t)time(NULL);

    struct { const char *code, *name, *color; int min_s; double budget; } depts[5] = {
        { "ER",    "Emergency Care",       "#ef4444", 3, 6200.0 },
        { "ICU",   "Intensive Care",       "#6366f1", 2, 5400.0 },
        { "DESK",  "Front Desk & Intake",  "#0ea5e9", 2, 3200.0 },
        { "PHARM", "Pharmacy",             "#10b981", 2, 4400.0 },
        { "OPS",   "Logistics & Dispatch", "#f59e0b", 1, 2800.0 },
    };
    int64_t did[5];
    for (int i = 0; i < 5; i++) {
        LynVal *a = lyn_arr();
        lyn_arr_push(a, lyn_str(depts[i].code)); lyn_arr_push(a, lyn_str(depts[i].name));
        lyn_arr_push(a, lyn_str(depts[i].color)); lyn_arr_push(a, lyn_int(depts[i].min_s));
        lyn_arr_push(a, lyn_double(depts[i].budget));
        lyn_db_exec(db, "INSERT INTO departments (code,name,color,min_daily_staff,weekly_budget) VALUES (?,?,?,?,?)", a);
        lyn_free(a);
        did[i] = lyn_db_last_insert_id(db);
    }

    struct { int d; const char *name, *email, *role, *title; double rate; int maxh; const char *skills; } staff[12] = {
        { 0, "Elena Vance",   "elena@shiftgrid.io",  "manager", "Operations Manager",    48.0, 40, "ACLS,Triage,Scheduling" },
        { 0, "Marcus Reyes",  "marcus@shiftgrid.io", "lead",    "Charge Nurse",          42.0, 40, "ACLS,Trauma,PALS" },
        { 0, "Priya Nair",    "priya@shiftgrid.io",  "staff",   "ER RN",                 36.0, 36, "ACLS,Triage" },
        { 0, "Devon Brooks",  "devon@shiftgrid.io",  "staff",   "ER Paramedic",          31.0, 40, "BLS,Trauma" },
        { 1, "Hannah Lind",   "hannah@shiftgrid.io", "lead",    "ICU Lead RN",           44.0, 40, "CCRN,Ventilator,ACLS" },
        { 1, "Kenji Sato",    "kenji@shiftgrid.io",  "staff",   "Critical Care RN",      39.0, 36, "CCRN,ACLS" },
        { 1, "Sofia Morales", "sofia@shiftgrid.io",  "staff",   "Respiratory Therapist", 35.0, 40, "Ventilator,BLS" },
        { 2, "Liam O'Connor", "liam@shiftgrid.io",   "staff",   "Intake Coordinator",    24.0, 40, "Bilingual,EHR" },
        { 2, "Amara Okafor",  "amara@shiftgrid.io",  "staff",   "Patient Access Lead",   27.0, 40, "EHR,Insurance" },
        { 3, "Claire Chen",   "claire@shiftgrid.io", "lead",    "Clinical Pharmacist",   56.0, 40, "PharmD,Compounding" },
        { 3, "Mateo Silva",   "mateo@shiftgrid.io",  "staff",   "Pharmacy Tech",         26.0, 40, "CPhT,Inventory" },
        { 4, "Noah Keller",   "noah@shiftgrid.io",   "staff",   "Supply Dispatcher",     25.0, 40, "ColdChain,Forklift" },
    };
    int64_t eid[12];
    for (int i = 0; i < 12; i++) {
        LynVal *a = lyn_arr();
        lyn_arr_push(a, lyn_int(did[staff[i].d])); lyn_arr_push(a, lyn_str(staff[i].name));
        lyn_arr_push(a, lyn_str(staff[i].email)); lyn_arr_push(a, lyn_str(pw));
        lyn_arr_push(a, lyn_str(staff[i].role)); lyn_arr_push(a, lyn_str(staff[i].title));
        lyn_arr_push(a, lyn_double(staff[i].rate)); lyn_arr_push(a, lyn_int(staff[i].maxh));
        lyn_arr_push(a, lyn_str(staff[i].skills));
        lyn_db_exec(db, "INSERT INTO employees (department_id,name,email,password_hash,role,title,hourly_rate,max_hours_week,skills,active) VALUES (?,?,?,?,?,?,?,?,?,1)", a);
        lyn_free(a);
        eid[i] = lyn_db_last_insert_id(db);
    }
    free(pw);

    struct { int e, d, off; const char *st, *en, *type, *status, *notes; } shifts[] = {
        { 0,0,0,"07:00","15:30","morning","published","Ops review" },
        { 0,0,1,"07:00","15:30","morning","published","" },
        { 0,0,2,"08:00","16:30","morning","published","" },
        { 0,0,3,"07:00","15:30","morning","draft","" },
        { 1,0,0,"07:00","19:30","morning","published","12h Trauma" },
        { 1,0,1,"07:00","19:30","morning","published","12h Trauma" },
        { 1,0,2,"07:00","19:30","morning","published","" },
        { 1,0,4,"07:00","15:30","morning","draft","Overtime alert" },
        { 2,0,0,"15:00","23:30","afternoon","published","" },
        { 2,0,1,"15:00","23:30","afternoon","published","" },
        { 2,0,3,"15:00","23:30","afternoon","published","" },
        { 2,0,5,"07:00","15:30","morning","draft","" },
        { 3,0,0,"23:00","07:30","night","published","Night ER" },
        { 3,0,2,"23:00","07:30","night","published","Night ER" },
        { 3,0,4,"23:00","07:30","night","draft","Night ER" },
        { 4,1,0,"07:00","19:30","morning","published","ICU Lead" },
        { 4,1,2,"07:00","19:30","morning","published","" },
        { 4,1,4,"07:00","19:30","morning","draft","" },
        { 5,1,1,"19:00","07:30","night","published","ICU Night" },
        { 5,1,3,"19:00","07:30","night","published","ICU Night" },
        { 5,1,5,"19:00","07:30","night","draft","" },
        { 6,1,0,"08:00","16:30","morning","published","Vent rounds" },
        { 6,1,2,"08:00","16:30","morning","published","" },
        { 6,1,3,"08:00","16:30","morning","draft","" },
        { 7,2,0,"07:00","15:30","morning","published","" },
        { 7,2,1,"07:00","15:30","morning","published","" },
        { 7,2,2,"07:00","15:30","morning","published","" },
        { 8,2,1,"13:00","21:30","afternoon","published","" },
        { 8,2,3,"07:00","15:30","morning","draft","" },
        { 8,2,4,"07:00","15:30","morning","draft","" },
        { 9,3,0,"08:00","16:30","morning","published","" },
        { 9,3,1,"08:00","16:30","morning","published","" },
        { 9,3,2,"08:00","16:30","morning","published","" },
        { 9,3,3,"08:00","16:30","morning","draft","" },
        { 10,3,0,"10:00","18:30","afternoon","published","" },
        { 10,3,2,"10:00","18:30","afternoon","published","" },
        { 10,3,4,"10:00","18:30","afternoon","draft","" },
        { 11,4,0,"06:00","14:30","morning","published","Cold-chain delivery" },
        { 11,4,1,"06:00","14:30","morning","published","" },
        { 11,4,3,"06:00","14:30","morning","draft","" },
        { 11,4,4,"06:00","14:30","morning","draft","" },
        /* 5 Open shifts ready to claim or auto-fill */
        { -1,0,2,"15:00","23:30","afternoon","open","Urgent triage coverage" },
        { -1,0,5,"15:00","23:30","afternoon","open","Weekend ER" },
        { -1,1,6,"07:00","19:30","morning","open","Sunday ICU" },
        { -1,2,5,"08:00","16:30","morning","open","Saturday intake" },
        { -1,3,5,"09:00","17:30","morning","open","Weekend pharmacy" },
    };
    int64_t sid[64];
    size_t ns = sizeof(shifts)/sizeof(shifts[0]);
    for (size_t i = 0; i < ns; i++) {
        char dt[16]; add_days(mon, shifts[i].off, dt);
        LynVal *a = lyn_arr();
        lyn_arr_push(a, shifts[i].e >= 0 ? lyn_int(eid[shifts[i].e]) : lyn_null());
        lyn_arr_push(a, lyn_int(did[shifts[i].d]));
        lyn_arr_push(a, lyn_str(dt)); lyn_arr_push(a, lyn_str(shifts[i].st));
        lyn_arr_push(a, lyn_str(shifts[i].en)); lyn_arr_push(a, lyn_int(30));
        lyn_arr_push(a, lyn_str(shifts[i].type)); lyn_arr_push(a, lyn_str(shifts[i].status));
        lyn_arr_push(a, lyn_str(shifts[i].notes));
        lyn_db_exec(db, "INSERT INTO shifts (employee_id,department_id,work_date,start_time,end_time,break_mins,shift_type,status,notes) VALUES (?,?,?,?,?,?,?,?,?)", a);
        lyn_free(a);
        sid[i] = lyn_db_last_insert_id(db);
    }

    char d4[16], d5[16], d6[16], d8[16], d9[16];
    add_days(mon, 4, d4); add_days(mon, 5, d5); add_days(mon, 6, d6); add_days(mon, 8, d8); add_days(mon, 9, d9);

    LynVal *t1 = lyn_arr();
    lyn_arr_push(t1, lyn_int(eid[7])); lyn_arr_push(t1, lyn_str(d4)); lyn_arr_push(t1, lyn_str(d5));
    lyn_arr_push(t1, lyn_str("pto")); lyn_arr_push(t1, lyn_str("Family wedding out of town"));
    lyn_arr_push(t1, lyn_str("approved")); lyn_arr_push(t1, lyn_str("Elena Vance")); lyn_arr_push(t1, lyn_int(now - 86400 * 3));
    lyn_db_exec(db, "INSERT INTO time_off (employee_id,start_date,end_date,type,reason,status,reviewed_by,created_at) VALUES (?,?,?,?,?,?,?,?)", t1);
    lyn_free(t1);

    LynVal *t2 = lyn_arr();
    lyn_arr_push(t2, lyn_int(eid[6])); lyn_arr_push(t2, lyn_str(d5)); lyn_arr_push(t2, lyn_str(d6));
    lyn_arr_push(t2, lyn_str("pto")); lyn_arr_push(t2, lyn_str("Personal weekend travel"));
    lyn_arr_push(t2, lyn_str("pending")); lyn_arr_push(t2, lyn_null()); lyn_arr_push(t2, lyn_int(now - 7200));
    lyn_db_exec(db, "INSERT INTO time_off (employee_id,start_date,end_date,type,reason,status,reviewed_by,created_at) VALUES (?,?,?,?,?,?,?,?)", t2);
    lyn_free(t2);

    LynVal *t3 = lyn_arr();
    lyn_arr_push(t3, lyn_int(eid[10])); lyn_arr_push(t3, lyn_str(d8)); lyn_arr_push(t3, lyn_str(d9));
    lyn_arr_push(t3, lyn_str("sick")); lyn_arr_push(t3, lyn_str("Dental surgery follow-up"));
    lyn_arr_push(t3, lyn_str("pending")); lyn_arr_push(t3, lyn_null()); lyn_arr_push(t3, lyn_int(now - 3600));
    lyn_db_exec(db, "INSERT INTO time_off (employee_id,start_date,end_date,type,reason,status,reviewed_by,created_at) VALUES (?,?,?,?,?,?,?,?)", t3);
    lyn_free(t3);

    LynVal *sw1 = lyn_arr();
    lyn_arr_push(sw1, lyn_int(sid[10])); lyn_arr_push(sw1, lyn_int(eid[2])); lyn_arr_push(sw1, lyn_int(eid[3]));
    lyn_arr_push(sw1, lyn_str("Childcare conflict Thursday evening")); lyn_arr_push(sw1, lyn_int(now - 5400));
    lyn_db_exec(db, "INSERT INTO swap_requests (shift_id,requester_id,target_employee_id,reason,status,reviewed_by,created_at) VALUES (?,?,?,?,'pending',NULL,?)", sw1);
    lyn_free(sw1);

    LynVal *sw2 = lyn_arr();
    lyn_arr_push(sw2, lyn_int(sid[27])); lyn_arr_push(sw2, lyn_int(eid[8])); lyn_arr_push(sw2, lyn_int(eid[7]));
    lyn_arr_push(sw2, lyn_str("Evening certification class")); lyn_arr_push(sw2, lyn_int(now - 1800));
    lyn_db_exec(db, "INSERT INTO swap_requests (shift_id,requester_id,target_employee_id,reason,status,reviewed_by,created_at) VALUES (?,?,?,?,'pending',NULL,?)", sw2);
    lyn_free(sw2);

    LynVal *au = lyn_arr();
    lyn_arr_push(au, lyn_str("Elena Vance")); lyn_arr_push(au, lyn_str("seed"));
    lyn_arr_push(au, lyn_str("Initialized ShiftGrid workspace with 5 departments, 12 staff, and weekly schedule."));
    lyn_arr_push(au, lyn_int(now));
    lyn_db_exec(db, "INSERT INTO audit_logs (actor_name,action,summary,created_at) VALUES (?,?,?,?)", au);
    lyn_free(au);
}

void lyn_app_bootstrap(LynApp *app) {
    if (!app || !app->db) return;
    lyn_db_exec(app->db,
        "CREATE TABLE IF NOT EXISTS departments ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, code TEXT UNIQUE NOT NULL, name TEXT NOT NULL,"
        "  color TEXT NOT NULL DEFAULT '#3b82f6', min_daily_staff INTEGER NOT NULL DEFAULT 2, weekly_budget REAL NOT NULL DEFAULT 4500.0);"
        "CREATE TABLE IF NOT EXISTS employees ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, department_id INTEGER NOT NULL, name TEXT NOT NULL,"
        "  email TEXT UNIQUE NOT NULL, password_hash TEXT NOT NULL, role TEXT NOT NULL DEFAULT 'staff',"
        "  title TEXT NOT NULL DEFAULT '', hourly_rate REAL NOT NULL DEFAULT 28.0, max_hours_week INTEGER NOT NULL DEFAULT 40,"
        "  skills TEXT NOT NULL DEFAULT '', active INTEGER NOT NULL DEFAULT 1);"
        "CREATE TABLE IF NOT EXISTS shifts ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, employee_id INTEGER, department_id INTEGER NOT NULL,"
        "  work_date TEXT NOT NULL, start_time TEXT NOT NULL, end_time TEXT NOT NULL,"
        "  break_mins INTEGER NOT NULL DEFAULT 30, shift_type TEXT NOT NULL DEFAULT 'morning',"
        "  status TEXT NOT NULL DEFAULT 'draft', notes TEXT NOT NULL DEFAULT '');"
        "CREATE TABLE IF NOT EXISTS swap_requests ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, shift_id INTEGER NOT NULL, requester_id INTEGER NOT NULL,"
        "  target_employee_id INTEGER, reason TEXT NOT NULL DEFAULT '', status TEXT NOT NULL DEFAULT 'pending',"
        "  reviewed_by TEXT, created_at INTEGER NOT NULL);"
        "CREATE TABLE IF NOT EXISTS time_off ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, employee_id INTEGER NOT NULL, start_date TEXT NOT NULL,"
        "  end_date TEXT NOT NULL, type TEXT NOT NULL DEFAULT 'pto', reason TEXT NOT NULL DEFAULT '',"
        "  status TEXT NOT NULL DEFAULT 'pending', reviewed_by TEXT, created_at INTEGER NOT NULL);"
        "CREATE TABLE IF NOT EXISTS audit_logs ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, actor_name TEXT NOT NULL, action TEXT NOT NULL,"
        "  summary TEXT NOT NULL, created_at INTEGER NOT NULL);",
        NULL);

    seed_roster_if_empty(app);

    /* RBAC */
    if (app->perms) {
        lyn_perms_define_perm(app->perms, "roster.view",    "Roster",  "See the week, requests and colleagues; claim and swap own shifts");
        lyn_perms_define_perm(app->perms, "roster.manage",  "Roster",  "Plan, publish and delete shifts");
        lyn_perms_define_perm(app->perms, "roster.approve", "Roster",  "Decide about swaps and time off");
        lyn_perms_define_perm(app->perms, "staff.manage",   "Staff",   "Add and edit employees, pay rates and roles");
        lyn_perms_define_perm(app->perms, "payroll.export", "Payroll", "Export and download the payroll");
        lyn_perms_define_role(app->perms, "manager", "Operations Manager (full access)");
        lyn_perms_define_role(app->perms, "lead",    "Department Lead (manage roster & approvals)");
        lyn_perms_define_role(app->perms, "staff",   "Staff Member (view schedule, claim open shifts, request swaps)");
        lyn_perms_grant_role(app->perms, "manager", "*");
        lyn_perms_grant_role(app->perms, "lead", "roster.*");
        lyn_perms_grant_role(app->perms, "lead", "payroll.export");
        lyn_perms_grant_role(app->perms, "staff", "roster.view");
        LynVal *emps = lyn_db_query(app->db, "SELECT id,role FROM employees WHERE active=1", NULL);
        for (size_t i = 0; i < lyn_arr_len(emps); i++) {
            LynVal *e = lyn_arr_get(emps, i);
            char idb[32]; snprintf(idb, sizeof(idb), "%lld", (long long)lyn_obj_get_int(e, "id", 0));
            lyn_perms_assign_user_role(app->perms, idb, lyn_obj_get_str(e, "role", "staff"));
        }
        lyn_free(emps);
    }

    const char *chs[] = { "shifts","swap_requests","time_off","employees","departments","audit_logs","job:*",NULL };
    for (int i = 0; chs[i]; i++) lyn_live_allow_channel(&app->live, chs[i], "auth");
}

/* =========================================================================
 * Auth & Domain Actions
 * ========================================================================= */

void roster_audit(const char *actor, const char *action, const char *summary) {
    db_exec("INSERT INTO audit_logs (actor_name,action,summary,created_at) VALUES (?,?,?,?)",
            lyn_arr4(lyn_str(actor ? actor : "System"), lyn_str(action ? action : "update"),
                     lyn_str(summary ? summary : ""), lyn_int((int64_t)time(NULL))));
}

LynVal *roster_current_user(void) {
    LynVal *u = auth_user();
    if (u) return u;
    /* While developing, the demo starts signed in as the first manager until Sign Out */
    LynReqCtx *rc = lyn_cur_rc();
    if (!rc || !is_dev()) return NULL;
    LynVal *so = lyn_session_get(&rc->session, "roster_signed_out");
    if (so && lyn_is_truthy(so)) return NULL;
    LynVal *first = db_query_one("SELECT id,department_id,name,email,role,title,hourly_rate,max_hours_week,skills,active FROM employees WHERE role='manager' ORDER BY id ASC LIMIT 1", NULL);
    if (!first) first = db_query_one("SELECT id,department_id,name,email,role,title,hourly_rate,max_hours_week,skills,active FROM employees ORDER BY id ASC LIMIT 1", NULL);
    if (first) { auth_login(first); return auth_user(); }
    return NULL;
}

LynVal *roster_require_user(void) {
    LynVal *u = roster_current_user();
    if (!u) { lyn_throw(401, "Please sign in first."); return NULL; }
    return u;
}

static bool is_manager_user(const LynVal *u) {
    if (!u) return false;
    const char *r = lyn_obj_get_str(u, "role", "");
    return strcmp(r, "manager") == 0 || strcmp(r, "lead") == 0;
}

LynVal *roster_demo_accounts(void) {
    return db_query("SELECT id,department_id,name,email,role,title,hourly_rate,max_hours_week,skills,active FROM employees ORDER BY id ASC", NULL);
}

int64_t roster_pending_count(void) {
    LynVal *r = db_query_one("SELECT (SELECT COUNT(*) FROM swap_requests WHERE status='pending') + (SELECT COUNT(*) FROM time_off WHERE status='pending') AS c", NULL);
    return r ? lyn_obj_get_int(r, "c", 0) : 0;
}

LynVal *roster_switch_user(int64_t emp_id) {
    LynVal *u = db_query_one("SELECT id,department_id,name,email,role,title,hourly_rate,max_hours_week,skills,active FROM employees WHERE id=? AND active=1", lyn_arr1(lyn_int(emp_id)));
    if (!u) { lyn_throw(404, "Employee not found."); return NULL; }
    LynReqCtx *rc = lyn_cur_rc();
    if (rc) lyn_session_del(&rc->session, "roster_signed_out");
    auth_login(u);
    return lyn_clone(u);
}

LynVal *roster_sign_in(const char *email, const char *password) {
    if (!email || !*email || !password || strlen(password) < 4) { lyn_throw(422, "Email and password required."); return NULL; }
    LynVal *u = db_query_one("SELECT id,password_hash FROM employees WHERE LOWER(email)=LOWER(?) AND active=1", lyn_arr1(lyn_str(email)));
    bool ok = lyn_password_verify(password, u ? lyn_obj_get_str(u, "password_hash", "") : "");
    if (!u || !ok) { lyn_throw(401, "Invalid email or password (demo password is demo1234)."); return NULL; }
    return roster_switch_user(lyn_obj_get_int(u, "id", 0));
}

bool roster_sign_out(void) {
    auth_logout();
    LynReqCtx *rc = lyn_cur_rc();
    if (rc) lyn_session_set(&rc->session, "roster_signed_out", lyn_bool(true));
    return true;
}

LynVal *roster_preview_conflicts(int64_t emp_id, const char *work_date, const char *start_time,
                                 const char *end_time, int64_t break_mins, int64_t ignore_id) {
    LynVal *hard = lyn_arr(), *warn = lyn_arr();
    double hrs = paid_hours(start_time, end_time, (int)break_mins);
    if (emp_id > 0) {
        LynVal *emp = db_query_one("SELECT id,name,max_hours_week,active FROM employees WHERE id=?", lyn_arr1(lyn_int(emp_id)));
        if (!emp) lyn_arr_push(hard, lyn_str("Employee not found."));
        else {
            const char *ename = lyn_obj_get_str(emp, "name", "Staff");
            if (lyn_obj_get_int(emp, "active", 1) != 1) lyn_arr_push(hard, lyn_str(lyn_fmt("%s is marked inactive.", ename)));

            LynVal *off = db_query_one("SELECT type,start_date,end_date FROM time_off WHERE employee_id=? AND status='approved' AND start_date<=? AND end_date>=?",
                                       lyn_arr3(lyn_int(emp_id), lyn_str(work_date), lyn_str(work_date)));
            if (off) {
                lyn_arr_push(hard, lyn_str(lyn_fmt("%s has approved %s (%s to %s).", ename, lyn_obj_get_str(off, "type", "PTO"),
                                                   lyn_obj_get_str(off, "start_date", ""), lyn_obj_get_str(off, "end_date", ""))));
            }

            char prev[16], next[16]; add_days(work_date, -1, prev); add_days(work_date, 1, next);
            int64_t ns = 0, ne = 0; shift_interval(work_date, start_time, end_time, &ns, &ne);
            LynVal *near = db_query("SELECT id,work_date,start_time,end_time FROM shifts WHERE employee_id=? AND work_date>=? AND work_date<=?",
                                    lyn_arr3(lyn_int(emp_id), lyn_str(prev), lyn_str(next)));
            for (size_t i = 0; i < lyn_arr_len(near); i++) {
                LynVal *s = lyn_arr_get(near, i);
                if (ignore_id > 0 && lyn_obj_get_int(s, "id", 0) == ignore_id) continue;
                int64_t ss = 0, se = 0;
                shift_interval(lyn_obj_get_str(s, "work_date", ""), lyn_obj_get_str(s, "start_time", ""), lyn_obj_get_str(s, "end_time", ""), &ss, &se);
                if (ns < se && ss < ne) {
                    lyn_arr_push(hard, lyn_str(lyn_fmt("Overlaps existing shift on %s (%s–%s).",
                                                       lyn_obj_get_str(s, "work_date", ""), lyn_obj_get_str(s, "start_time", ""), lyn_obj_get_str(s, "end_time", ""))));
                } else {
                    int64_t gap_m = ns >= se ? (ns - se) : (ss - ne);
                    double gap_h = (double)gap_m / 60.0;
                    if (gap_h < 10.0) {
                        lyn_arr_push(warn, lyn_str(lyn_fmt("Short turnaround (%.1fh rest vs 10h policy) near %s.", gap_h, lyn_obj_get_str(s, "work_date", ""))));
                    }
                }
            }

            char mon[16], sun[16]; monday_of(work_date, mon); add_days(mon, 6, sun);
            LynVal *ws = db_query("SELECT id,start_time,end_time,break_mins FROM shifts WHERE employee_id=? AND work_date>=? AND work_date<=?",
                                  lyn_arr3(lyn_int(emp_id), lyn_str(mon), lyn_str(sun)));
            double wk_h = hrs;
            for (size_t i = 0; i < lyn_arr_len(ws); i++) {
                LynVal *s = lyn_arr_get(ws, i);
                if (ignore_id > 0 && lyn_obj_get_int(s, "id", 0) == ignore_id) continue;
                wk_h += paid_hours(lyn_obj_get_str(s, "start_time", ""), lyn_obj_get_str(s, "end_time", ""), (int)lyn_obj_get_int(s, "break_mins", 0));
            }
            int64_t cap = lyn_obj_get_int(emp, "max_hours_week", 40);
            if (wk_h > (double)cap) {
                lyn_arr_push(warn, lyn_str(lyn_fmt("Exceeds %s's %lldh weekly cap by %.1fh (1.5x overtime applies).", ename, (long long)cap, wk_h - (double)cap)));
            }
        }
    }
    LynVal *res = lyn_obj();
    lyn_obj_set(res, "hard", hard);
    lyn_obj_set(res, "warnings", warn);
    lyn_obj_set_double(res, "hours", hrs);
    return lyn_p(res);
}

LynVal *roster_holidays(int year, const char *country) {
    if (year < 2000 || year > 2100) year = 2026;
    const char *c = (country && *country) ? country : "US";
    LynVal *list = lyn_arr();
    struct day { const char *md, *name; } us[] = {
        {"01-01","New Year's Day"},{"05-25","Memorial Day"},{"06-19","Juneteenth"},{"07-04","Independence Day"},
        {"09-07","Labor Day"},{"11-11","Veterans Day"},{"11-26","Thanksgiving Day"},{"12-25","Christmas Day"},{NULL,NULL}
    };
    struct day ph[] = {
        {"01-01","New Year's Day"},{"04-09","Araw ng Kagitingan"},{"05-01","Labor Day"},{"06-12","Independence Day"},
        {"11-30","Bonifacio Day"},{"12-25","Christmas Day"},{"12-30","Rizal Day"},{NULL,NULL}
    };
    struct day gb[] = {
        {"01-01","New Year's Day"},{"05-04","Early May Bank Holiday"},{"08-31","Summer Bank Holiday"},
        {"12-25","Christmas Day"},{"12-26","Boxing Day"},{NULL,NULL}
    };
    struct day *src = (lyn_strcasecmp(c, "PH") == 0) ? ph : (lyn_strcasecmp(c, "GB") == 0 ? gb : us);
    for (int i = 0; src[i].md; i++) {
        LynVal *h = lyn_obj();
        lyn_obj_set_str(h, "date", lyn_fmt("%d-%s", year, src[i].md));
        lyn_obj_set_str(h, "localName", src[i].name);
        lyn_obj_set_str(h, "name", src[i].name);
        lyn_arr_push(list, h);
    }
    char mon[16], wed[16]; monday_of(NULL, mon); add_days(mon, 2, wed);
    LynVal *saf = lyn_obj();
    lyn_obj_set_str(saf, "date", wed);
    lyn_obj_set_str(saf, "localName", "Facility Safety Day (1.5x)");
    lyn_obj_set_str(saf, "name", "Facility Safety Day");
    lyn_arr_push(list, saf);
    return lyn_p(list);
}

LynVal *roster_list_week(const char *week_date) {
    char mon[16], sun[16], prevW[16], nextW[16], label[64], today[16];
    monday_of(week_date, mon);
    add_days(mon, 6, sun);
    add_days(mon, -7, prevW);
    add_days(mon, 7, nextW);
    week_range_label(mon, label);
    add_days(NULL, 0, today);

    LynVal *depts = db_query("SELECT id,code,name,color,min_daily_staff,weekly_budget FROM departments ORDER BY id ASC", NULL);
    LynVal *emps = db_query(
        "SELECT e.id,e.department_id,e.name,e.email,e.role,e.title,e.hourly_rate,e.max_hours_week,e.skills,e.active,"
        " d.code AS dept_code,d.name AS dept_name,d.color AS dept_color "
        "FROM employees e JOIN departments d ON d.id=e.department_id WHERE e.active=1 ORDER BY e.department_id ASC, e.id ASC", NULL);
    LynVal *shifts = db_query(
        "SELECT s.*, d.code AS dept_code, d.color AS dept_color "
        "FROM shifts s JOIN departments d ON d.id=s.department_id "
        "WHERE s.work_date>=? AND s.work_date<=? ORDER BY s.work_date ASC, s.start_time ASC",
        lyn_arr2(lyn_str(mon), lyn_str(sun)));
    LynVal *offs = db_query(
        "SELECT employee_id,start_date,end_date,type FROM time_off WHERE status='approved' AND end_date>=? AND start_date<=?",
        lyn_arr2(lyn_str(mon), lyn_str(sun)));

    int year = atoi(mon);
    LynVal *hols = roster_holidays(year, "US");

    /* Build 7 day objects with coverage count + holiday label */
    LynVal *days = lyn_arr();
    for (int i = 0; i < 7; i++) {
        char dt[16]; add_days(mon, i, dt);
        time_t t = parse_iso_date(dt);
        struct tm tm; localtime_r(&t, &tm);
        char dow[16], dnum[16], lbl[32];
        strftime(dow, sizeof(dow), "%a", &tm);
        strftime(dnum, sizeof(dnum), "%e", &tm);
        strftime(lbl, sizeof(lbl), "%a, %b %d", &tm);
        const char *hname = "";
        for (size_t k = 0; k < lyn_arr_len(hols); k++) {
            if (strcmp(lyn_obj_get_str(lyn_arr_get(hols, k), "date", ""), dt) == 0) {
                hname = lyn_obj_get_str(lyn_arr_get(hols, k), "localName", "");
                break;
            }
        }
        int64_t assigned_d = 0, open_d = 0;
        for (size_t k = 0; k < lyn_arr_len(shifts); k++) {
            LynVal *sh = lyn_arr_get(shifts, k);
            if (strcmp(lyn_obj_get_str(sh, "work_date", ""), dt) == 0) {
                if (lyn_obj_get_int(sh, "employee_id", 0) > 0) assigned_d++; else open_d++;
            }
        }
        LynVal *d = lyn_obj();
        lyn_obj_set_str(d, "date", dt);
        lyn_obj_set_str(d, "dow", dow);
        lyn_obj_set_str(d, "dayNum", lyn_pstr(lyn_trim_alloc(dnum)));
        lyn_obj_set_str(d, "label", lbl);
        lyn_obj_set_bool(d, "isWeekend", i >= 5);
        lyn_obj_set_bool(d, "isToday", strcmp(dt, today) == 0);
        lyn_obj_set_str(d, "holiday", hname);
        lyn_obj_set_int(d, "assignedCount", assigned_d);
        lyn_obj_set_int(d, "openCount", open_d);
        lyn_arr_push(days, d);
    }

    /* Enrich shifts & compute summary */
    double tot_hours = 0.0, tot_ot = 0.0, tot_cost = 0.0;
    int64_t tot_open = 0, tot_draft = 0, tot_pub = 0, tot_asg = 0;
    LynVal *norm_shifts = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(shifts); i++) {
        LynVal *s = lyn_arr_get(shifts, i);
        LynVal *o = lyn_clone(s);
        int64_t eid = lyn_obj_get_int(s, "employee_id", 0);
        lyn_obj_set_int(o, "employee_id", eid);
        double hrs = paid_hours(lyn_obj_get_str(s, "start_time", ""), lyn_obj_get_str(s, "end_time", ""), (int)lyn_obj_get_int(s, "break_mins", 30));
        lyn_obj_set_double(o, "hours", hrs);
        if (eid == 0) tot_open++; else { tot_asg++; tot_hours += hrs; }
        const char *st = lyn_obj_get_str(s, "status", "draft");
        if (strcmp(st, "draft") == 0) tot_draft++;
        else if (strcmp(st, "published") == 0) tot_pub++;
        lyn_arr_push(norm_shifts, o);
    }

    /* Enrich employees with weekly hours, overtime, utilization, and off days */
    LynVal *emp_out = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(emps); i++) {
        LynVal *e = lyn_arr_get(emps, i);
        int64_t eid = lyn_obj_get_int(e, "id", 0);
        double rate = lyn_obj_get_double(e, "hourly_rate", 28.0);
        int64_t cap = lyn_obj_get_int(e, "max_hours_week", 40); if (cap < 1) cap = 40;
        double eh = 0.0;
        for (size_t k = 0; k < lyn_arr_len(norm_shifts); k++) {
            LynVal *sh = lyn_arr_get(norm_shifts, k);
            if (lyn_obj_get_int(sh, "employee_id", 0) == eid) eh += lyn_obj_get_double(sh, "hours", 0.0);
        }
        double ot = eh > (double)cap ? eh - (double)cap : 0.0;
        double reg = eh - ot;
        double cost = reg * rate + ot * rate * 1.5;
        tot_ot += ot; tot_cost += cost;
        int64_t util = (int64_t)llround((eh / (double)cap) * 100.0);

        LynVal *off_dates = lyn_arr();
        for (int d = 0; d < 7; d++) {
            const char *iso = lyn_obj_get_str(lyn_arr_get(days, (size_t)d), "date", "");
            for (size_t k = 0; k < lyn_arr_len(offs); k++) {
                LynVal *of = lyn_arr_get(offs, k);
                if (lyn_obj_get_int(of, "employee_id", 0) == eid &&
                    strcmp(iso, lyn_obj_get_str(of, "start_date", "")) >= 0 &&
                    strcmp(iso, lyn_obj_get_str(of, "end_date", "")) <= 0) {
                    lyn_arr_push(off_dates, lyn_str(iso));
                    break;
                }
            }
        }

        LynVal *eo = lyn_clone(e);
        lyn_obj_set_double(eo, "week_hours", floor(eh * 10.0 + 0.5) / 10.0);
        lyn_obj_set_double(eo, "overtime_hours", floor(ot * 10.0 + 0.5) / 10.0);
        lyn_obj_set_double(eo, "week_cost", floor(cost * 100.0 + 0.5) / 100.0);
        lyn_obj_set_int(eo, "util_pct", util);
        lyn_obj_set_int(eo, "bar_pct", util > 100 ? 100 : util);
        lyn_obj_set(eo, "off_dates", off_dates);
        lyn_arr_push(emp_out, eo);
    }

    LynVal *sum = lyn_obj();
    lyn_obj_set_double(sum, "hours", floor(tot_hours * 10.0 + 0.5) / 10.0);
    lyn_obj_set_double(sum, "overtime", floor(tot_ot * 10.0 + 0.5) / 10.0);
    lyn_obj_set_double(sum, "cost", floor(tot_cost * 100.0 + 0.5) / 100.0);
    lyn_obj_set_str(sum, "costFormatted", lyn_fmt_money_sym(tot_cost, "$"));
    lyn_obj_set_int(sum, "open", tot_open);
    lyn_obj_set_int(sum, "draft", tot_draft);
    lyn_obj_set_int(sum, "published", tot_pub);
    lyn_obj_set_int(sum, "assigned", tot_asg);

    LynVal *out = lyn_obj();
    lyn_obj_set_str(out, "week", mon);
    lyn_obj_set_str(out, "weekLabel", label);
    lyn_obj_set_int(out, "year", year);
    lyn_obj_set_str(out, "prevWeek", prevW);
    lyn_obj_set_str(out, "nextWeek", nextW);
    lyn_obj_set(out, "days", days);
    lyn_obj_set(out, "departments", lyn_clone(depts));
    lyn_obj_set(out, "employees", emp_out);
    lyn_obj_set(out, "shifts", norm_shifts);
    lyn_obj_set(out, "summary", sum);
    return lyn_p(out);
}

LynVal *roster_save_shift(int64_t shift_id, int64_t emp_id, int64_t dept_id, const char *work_date,
                          const char *start_time, const char *end_time, int64_t break_mins,
                          const char *shift_type, const char *status, const char *notes) {
    LynVal *user = roster_require_user();
    if (!user) return NULL;
    if (!is_manager_user(user)) { lyn_throw(403, "Manager or Lead role required."); return NULL; }
    LynVal *chk = roster_preview_conflicts(emp_id, work_date, start_time, end_time, break_mins, shift_id);
    LynVal *hard = lyn_obj_get(chk, "hard");
    if (hard && lyn_arr_len(hard) > 0) {
        lyn_throw(422, lyn_as_str(lyn_arr_get(hard, 0), "Shift conflict detected."));
        return NULL;
    }
    const char *st = emp_id == 0 ? "open" : (status && *status ? status : "draft");
    if (shift_id > 0) {
        LynVal *a = lyn_arr();
        lyn_arr_push(a, emp_id > 0 ? lyn_int(emp_id) : lyn_null());
        lyn_arr_push(a, lyn_int(dept_id)); lyn_arr_push(a, lyn_str(work_date));
        lyn_arr_push(a, lyn_str(start_time)); lyn_arr_push(a, lyn_str(end_time));
        lyn_arr_push(a, lyn_int(break_mins)); lyn_arr_push(a, lyn_str(shift_type && *shift_type ? shift_type : "morning"));
        lyn_arr_push(a, lyn_str(st)); lyn_arr_push(a, lyn_str(notes ? notes : ""));
        lyn_arr_push(a, lyn_int(shift_id));
        db_exec("UPDATE shifts SET employee_id=?,department_id=?,work_date=?,start_time=?,end_time=?,break_mins=?,shift_type=?,status=?,notes=? WHERE id=?", lyn_p(a));
    } else {
        LynVal *a = lyn_arr();
        lyn_arr_push(a, emp_id > 0 ? lyn_int(emp_id) : lyn_null());
        lyn_arr_push(a, lyn_int(dept_id)); lyn_arr_push(a, lyn_str(work_date));
        lyn_arr_push(a, lyn_str(start_time)); lyn_arr_push(a, lyn_str(end_time));
        lyn_arr_push(a, lyn_int(break_mins)); lyn_arr_push(a, lyn_str(shift_type && *shift_type ? shift_type : "morning"));
        lyn_arr_push(a, lyn_str(st)); lyn_arr_push(a, lyn_str(notes ? notes : ""));
        db_exec("INSERT INTO shifts (employee_id,department_id,work_date,start_time,end_time,break_mins,shift_type,status,notes) VALUES (?,?,?,?,?,?,?,?,?)", lyn_p(a));
        shift_id = db_last_id();
    }
    roster_audit(lyn_obj_get_str(user, "name", "Manager"), "save_shift", lyn_fmt("Scheduled shift #%lld on %s (%s–%s)", (long long)shift_id, work_date, start_time, end_time));
    live_emit("shifts", lyn_p(lyn_obj()));
    LynVal *res = lyn_obj();
    lyn_obj_set_int(res, "id", shift_id);
    lyn_obj_set(res, "warnings", lyn_clone(lyn_obj_get(chk, "warnings")));
    return lyn_p(res);
}

bool roster_delete_shift(int64_t shift_id) {
    LynVal *user = roster_require_user();
    if (!user || !is_manager_user(user)) { lyn_throw(403, "Manager or Lead role required."); return false; }
    db_exec("DELETE FROM swap_requests WHERE shift_id=?", lyn_arr1(lyn_int(shift_id)));
    db_exec("DELETE FROM shifts WHERE id=?", lyn_arr1(lyn_int(shift_id)));
    roster_audit(lyn_obj_get_str(user, "name", "Manager"), "delete_shift", lyn_fmt("Deleted shift #%lld", (long long)shift_id));
    live_emit("shifts", lyn_p(lyn_obj()));
    return true;
}

int64_t roster_publish_week(const char *week_date) {
    LynVal *user = roster_require_user();
    if (!user || !is_manager_user(user)) { lyn_throw(403, "Manager or Lead role required."); return 0; }
    char mon[16], sun[16]; monday_of(week_date, mon); add_days(mon, 6, sun);
    int64_t ch = db_exec("UPDATE shifts SET status='published' WHERE work_date>=? AND work_date<=? AND status='draft' AND employee_id IS NOT NULL",
                         lyn_arr2(lyn_str(mon), lyn_str(sun)));
    if (ch > 0) {
        roster_audit(lyn_obj_get_str(user, "name", "Manager"), "publish_week", lyn_fmt("Published %lld draft shift(s) for week of %s", (long long)ch, mon));
        live_emit("shifts", lyn_p(lyn_obj()));
    }
    return ch;
}

LynVal *roster_copy_prev_week(const char *week_date) {
    LynVal *user = roster_require_user();
    if (!user || !is_manager_user(user)) { lyn_throw(403, "Manager or Lead role required."); return NULL; }
    char mon[16], pmon[16], psun[16];
    monday_of(week_date, mon); add_days(mon, -7, pmon); add_days(pmon, 6, psun);
    LynVal *prev = db_query("SELECT * FROM shifts WHERE work_date>=? AND work_date<=?", lyn_arr2(lyn_str(pmon), lyn_str(psun)));
    int64_t copied = 0, skipped = 0;
    for (size_t i = 0; i < lyn_arr_len(prev); i++) {
        LynVal *s = lyn_arr_get(prev, i);
        char ndate[16]; add_days(lyn_obj_get_str(s, "work_date", mon), 7, ndate);
        int64_t eid = lyn_obj_get_int(s, "employee_id", 0);
        LynVal *chk = roster_preview_conflicts(eid, ndate, lyn_obj_get_str(s, "start_time", "08:00"),
                                               lyn_obj_get_str(s, "end_time", "16:30"), lyn_obj_get_int(s, "break_mins", 30), 0);
        if (lyn_arr_len(lyn_obj_get(chk, "hard")) > 0) { skipped++; continue; }
        LynVal *a = lyn_arr();
        lyn_arr_push(a, eid > 0 ? lyn_int(eid) : lyn_null());
        lyn_arr_push(a, lyn_int(lyn_obj_get_int(s, "department_id", 1)));
        lyn_arr_push(a, lyn_str(ndate));
        lyn_arr_push(a, lyn_str(lyn_obj_get_str(s, "start_time", "08:00")));
        lyn_arr_push(a, lyn_str(lyn_obj_get_str(s, "end_time", "16:30")));
        lyn_arr_push(a, lyn_int(lyn_obj_get_int(s, "break_mins", 30)));
        lyn_arr_push(a, lyn_str(lyn_obj_get_str(s, "shift_type", "morning")));
        lyn_arr_push(a, lyn_str(eid > 0 ? "draft" : "open"));
        lyn_arr_push(a, lyn_str(lyn_obj_get_str(s, "notes", "")));
        db_exec("INSERT INTO shifts (employee_id,department_id,work_date,start_time,end_time,break_mins,shift_type,status,notes) VALUES (?,?,?,?,?,?,?,?,?)", lyn_p(a));
        copied++;
    }
    roster_audit(lyn_obj_get_str(user, "name", "Manager"), "copy_week", lyn_fmt("Copied %lld shift(s) into week of %s", (long long)copied, mon));
    live_emit("shifts", lyn_p(lyn_obj()));
    LynVal *res = lyn_obj();
    lyn_obj_set_int(res, "copied", copied);
    lyn_obj_set_int(res, "skipped", skipped);
    return lyn_p(res);
}

bool roster_claim_open_shift(int64_t shift_id) {
    LynVal *user = roster_require_user();
    if (!user) return false;
    int64_t uid = lyn_obj_get_int(user, "id", 0);
    LynVal *s = db_query_one("SELECT * FROM shifts WHERE id=? AND employee_id IS NULL", lyn_arr1(lyn_int(shift_id)));
    if (!s) { lyn_throw(409, "Shift is no longer open."); return false; }
    LynVal *chk = roster_preview_conflicts(uid, lyn_obj_get_str(s, "work_date", ""), lyn_obj_get_str(s, "start_time", ""),
                                           lyn_obj_get_str(s, "end_time", ""), lyn_obj_get_int(s, "break_mins", 30), shift_id);
    LynVal *hard = lyn_obj_get(chk, "hard");
    if (hard && lyn_arr_len(hard) > 0) { lyn_throw(422, lyn_as_str(lyn_arr_get(hard, 0), "Conflict.")); return false; }
    if (db_exec("UPDATE shifts SET employee_id=?, status='published' WHERE id=? AND employee_id IS NULL", lyn_arr2(lyn_int(uid), lyn_int(shift_id))) < 1) {
        lyn_throw(409, "Shift is no longer open."); return false;
    }
    roster_audit(lyn_obj_get_str(user, "name", "Staff"), "claim_shift",
        lyn_fmt("%s claimed open shift on %s (%s–%s)", lyn_obj_get_str(user, "name", ""),
                lyn_obj_get_str(s, "work_date", ""), lyn_obj_get_str(s, "start_time", ""), lyn_obj_get_str(s, "end_time", "")));
    live_emit("shifts", lyn_p(lyn_obj()));
    return true;
}

LynVal *roster_list_requests(void) {
    LynVal *user = roster_current_user();
    int64_t uid = user ? lyn_obj_get_int(user, "id", 0) : 0;
    /* Only approvers (manager/lead) see the whole queue. A plain staff member sees
       only requests they are a party to, so colleagues' time-off reasons — which can
       be medical — are never disclosed to peers. */
    bool canApprove = is_allowed("roster.approve");

    LynVal *swaps, *offs;
    if (canApprove) {
        swaps = db_query(
            "SELECT r.id,r.shift_id,r.reason,r.status,COALESCE(r.reviewed_by,'') AS reviewed_by,"
            " s.work_date AS shift_date, s.start_time || '–' || s.end_time AS shift_time,"
            " d.code AS dept_code, d.color AS dept_color,"
            " req.name AS requester_name, COALESCE(tgt.name,'Open Pool') AS target_name "
            "FROM swap_requests r JOIN shifts s ON s.id=r.shift_id JOIN departments d ON d.id=s.department_id "
            "JOIN employees req ON req.id=r.requester_id LEFT JOIN employees tgt ON tgt.id=r.target_employee_id "
            "ORDER BY r.created_at DESC", NULL);
        offs = db_query(
            "SELECT t.id,t.start_date,t.end_date,t.type,t.reason,t.status,COALESCE(t.reviewed_by,'') AS reviewed_by,"
            " e.name AS employee_name "
            "FROM time_off t JOIN employees e ON e.id=t.employee_id ORDER BY t.created_at DESC", NULL);
    } else {
        swaps = db_query(
            "SELECT r.id,r.shift_id,r.reason,r.status,COALESCE(r.reviewed_by,'') AS reviewed_by,"
            " s.work_date AS shift_date, s.start_time || '–' || s.end_time AS shift_time,"
            " d.code AS dept_code, d.color AS dept_color,"
            " req.name AS requester_name, COALESCE(tgt.name,'Open Pool') AS target_name "
            "FROM swap_requests r JOIN shifts s ON s.id=r.shift_id JOIN departments d ON d.id=s.department_id "
            "JOIN employees req ON req.id=r.requester_id LEFT JOIN employees tgt ON tgt.id=r.target_employee_id "
            "WHERE r.requester_id=? OR r.target_employee_id=? "
            "ORDER BY r.created_at DESC", lyn_arr2(lyn_int(uid), lyn_int(uid)));
        offs = db_query(
            "SELECT t.id,t.start_date,t.end_date,t.type,t.reason,t.status,COALESCE(t.reviewed_by,'') AS reviewed_by,"
            " e.name AS employee_name "
            "FROM time_off t JOIN employees e ON e.id=t.employee_id WHERE t.employee_id=? ORDER BY t.created_at DESC",
            lyn_arr1(lyn_int(uid)));
    }
    LynVal *my_shifts = db_query(
        "SELECT s.id, s.work_date || ' · ' || d.code || ' (' || s.start_time || '–' || s.end_time || ')' AS label "
        "FROM shifts s JOIN departments d ON d.id=s.department_id WHERE s.employee_id=? ORDER BY s.work_date ASC LIMIT 20",
        lyn_arr1(lyn_int(uid)));
    LynVal *emps = db_query("SELECT id,name,title FROM employees WHERE active=1 ORDER BY name ASC", NULL);

    /* pendingCount is the approval-queue size for approvers; for staff it is how many
       of their own requests are still pending. */
    int64_t pending = 0;
    if (canApprove) {
        pending = roster_pending_count();
    } else {
        for (size_t i = 0; i < lyn_arr_len(swaps); i++)
            if (strcmp(lyn_obj_get_str(lyn_arr_get(swaps, i), "status", ""), "pending") == 0) pending++;
        for (size_t i = 0; i < lyn_arr_len(offs); i++)
            if (strcmp(lyn_obj_get_str(lyn_arr_get(offs, i), "status", ""), "pending") == 0) pending++;
    }

    LynVal *out = lyn_obj();
    lyn_obj_set(out, "swaps", lyn_clone(swaps));
    lyn_obj_set(out, "timeOff", lyn_clone(offs));
    lyn_obj_set(out, "myShifts", lyn_clone(my_shifts));
    lyn_obj_set(out, "employees", lyn_clone(emps));
    lyn_obj_set_int(out, "pendingCount", pending);
    return lyn_p(out);
}

bool roster_create_swap(int64_t shift_id, int64_t target_id, const char *reason) {
    LynVal *user = roster_require_user();
    if (!user) return false;
    if (!db_query_one("SELECT id FROM shifts WHERE id=? AND employee_id=?", lyn_arr2(lyn_int(shift_id), lyn_int(lyn_obj_get_int(user, "id", 0))))) {
        lyn_throw(422, "Select one of your own shifts to swap."); return false;
    }
    db_exec("INSERT INTO swap_requests (shift_id,requester_id,target_employee_id,reason,status,reviewed_by,created_at) VALUES (?,?,?,?,'pending',NULL,?)",
            lyn_arr5(lyn_int(shift_id), lyn_int(lyn_obj_get_int(user, "id", 0)),
                     target_id > 0 ? lyn_int(target_id) : lyn_null(), lyn_str(reason ? reason : ""), lyn_int((int64_t)time(NULL))));
    roster_audit(lyn_obj_get_str(user, "name", "Staff"), "request_swap", lyn_fmt("Requested swap for shift #%lld", (long long)shift_id));
    live_emit("swap_requests", lyn_p(lyn_obj()));
    return true;
}

bool roster_review_swap(int64_t swap_id, const char *decision) {
    LynVal *user = roster_require_user();
    if (!user || !is_manager_user(user)) { lyn_throw(403, "Manager or Lead role required."); return false; }
    LynVal *sw = db_query_one("SELECT shift_id,target_employee_id FROM swap_requests WHERE id=? AND status='pending'", lyn_arr1(lyn_int(swap_id)));
    if (!sw) { lyn_throw(404, "No pending swap request with this number."); return false; }
    bool approve = strcmp(decision, "approved") == 0;
    db_exec("UPDATE swap_requests SET status=?, reviewed_by=? WHERE id=?",
            lyn_arr3(lyn_str(approve ? "approved" : "rejected"), lyn_str(lyn_obj_get_str(user, "name", "Manager")), lyn_int(swap_id)));
    if (approve) {
        int64_t tid = lyn_obj_get_int(sw, "target_employee_id", 0);
        int64_t sid = lyn_obj_get_int(sw, "shift_id", 0);
        if (tid > 0) db_exec("UPDATE shifts SET employee_id=? WHERE id=?", lyn_arr2(lyn_int(tid), lyn_int(sid)));
        else db_exec("UPDATE shifts SET employee_id=NULL, status='open' WHERE id=?", lyn_arr1(lyn_int(sid)));
        live_emit("shifts", lyn_p(lyn_obj()));
    }
    roster_audit(lyn_obj_get_str(user, "name", "Manager"), "review_swap", lyn_fmt("%s swap request #%lld", approve ? "Approved" : "Rejected", (long long)swap_id));
    live_emit("swap_requests", lyn_p(lyn_obj()));
    return true;
}

bool roster_create_time_off(const char *start_date, const char *end_date, const char *type, const char *reason) {
    LynVal *user = roster_require_user();
    if (!user) return false;
    if (!start_date || !*start_date || !end_date || !*end_date) { lyn_throw(422, "Dates required."); return false; }
    db_exec("INSERT INTO time_off (employee_id,start_date,end_date,type,reason,status,reviewed_by,created_at) VALUES (?,?,?,?,?,'pending',NULL,?)",
            lyn_arr6(lyn_int(lyn_obj_get_int(user, "id", 0)), lyn_str(start_date), lyn_str(end_date),
                     lyn_str(type && *type ? type : "pto"), lyn_str(reason ? reason : ""), lyn_int((int64_t)time(NULL))));
    roster_audit(lyn_obj_get_str(user, "name", "Staff"), "request_time_off", lyn_fmt("Requested %s (%s to %s)", type, start_date, end_date));
    live_emit("time_off", lyn_p(lyn_obj()));
    return true;
}

bool roster_review_time_off(int64_t off_id, const char *decision) {
    LynVal *user = roster_require_user();
    if (!user || !is_manager_user(user)) { lyn_throw(403, "Manager or Lead role required."); return false; }
    bool approve = strcmp(decision, "approved") == 0;
    if (db_exec("UPDATE time_off SET status=?, reviewed_by=? WHERE id=? AND status='pending'",
            lyn_arr3(lyn_str(approve ? "approved" : "rejected"), lyn_str(lyn_obj_get_str(user, "name", "Manager")), lyn_int(off_id))) < 1) {
        lyn_throw(404, "No pending time off with this number."); return false;
    }
    roster_audit(lyn_obj_get_str(user, "name", "Manager"), "review_time_off", lyn_fmt("%s time-off #%lld", approve ? "Approved" : "Rejected", (long long)off_id));
    live_emit("time_off", lyn_p(lyn_obj()));
    return true;
}

LynVal *roster_staff_directory(void) {
    char mon[16], sun[16], label[64];
    monday_of(NULL, mon); add_days(mon, 6, sun); week_range_label(mon, label);
    LynVal *depts = db_query("SELECT id,code,name,color,min_daily_staff,weekly_budget FROM departments ORDER BY id ASC", NULL);
    LynVal *emps = db_query(
        "SELECT e.id,e.department_id,e.name,e.email,e.role,e.title,e.hourly_rate,e.max_hours_week,e.skills,e.active,"
        " d.code AS dept_code,d.color AS dept_color "
        "FROM employees e JOIN departments d ON d.id=e.department_id ORDER BY e.department_id ASC, e.id ASC", NULL);
    LynVal *shifts = db_query("SELECT employee_id,start_time,end_time,break_mins FROM shifts WHERE work_date>=? AND work_date<=? AND employee_id IS NOT NULL",
                              lyn_arr2(lyn_str(mon), lyn_str(sun)));

    LynVal *emp_out = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(emps); i++) {
        LynVal *e = lyn_arr_get(emps, i);
        int64_t eid = lyn_obj_get_int(e, "id", 0);
        int64_t cap = lyn_obj_get_int(e, "max_hours_week", 40); if (cap < 1) cap = 40;
        double h = 0.0;
        for (size_t k = 0; k < lyn_arr_len(shifts); k++) {
            LynVal *sh = lyn_arr_get(shifts, k);
            if (lyn_obj_get_int(sh, "employee_id", 0) == eid)
                h += paid_hours(lyn_obj_get_str(sh, "start_time", ""), lyn_obj_get_str(sh, "end_time", ""), (int)lyn_obj_get_int(sh, "break_mins", 30));
        }
        int64_t util = (int64_t)llround((h / (double)cap) * 100.0);
        char ini[4]; initials_of(lyn_obj_get_str(e, "name", "?"), ini);
        LynVal *slist = lyn_arr();
        char *sc = lyn_strdup(lyn_obj_get_str(e, "skills", ""));
        for (char *tok = strtok(sc, ","); tok; tok = strtok(NULL, ",")) {
            char *tr = lyn_trim_alloc(tok); if (*tr) lyn_arr_push(slist, lyn_str(tr)); free(tr);
        }
        free(sc);
        LynVal *eo = lyn_clone(e);
        lyn_obj_set_bool(eo, "active", lyn_obj_get_int(e, "active", 1) != 0);
        lyn_obj_set_str(eo, "initials", ini);
        lyn_obj_set_str(eo, "rateFormatted", lyn_fmt_money_sym(lyn_obj_get_double(e, "hourly_rate", 28.0), "$"));
        lyn_obj_set_double(eo, "week_hours", floor(h * 10.0 + 0.5) / 10.0);
        lyn_obj_set_int(eo, "util_pct", util);
        lyn_obj_set_int(eo, "bar_pct", util > 100 ? 100 : util);
        lyn_obj_set(eo, "skill_list", slist);
        lyn_arr_push(emp_out, eo);
    }

    LynVal *out = lyn_obj();
    lyn_obj_set_str(out, "weekLabel", label);
    lyn_obj_set(out, "departments", lyn_clone(depts));
    lyn_obj_set(out, "employees", emp_out);
    return lyn_p(out);
}

/* An employee has one role; somebody who was switched off has none */
static void set_role(int64_t id, const char *role) {
    LynReqCtx *rc = lyn_cur_rc();
    if (!rc || !rc->app->perms) return;
    const char *uid = lyn_fmt("%lld", (long long)id);
    const char *all[] = { "manager", "lead", "staff" };
    for (int i = 0; i < 3; i++) if (!role || strcmp(all[i], role) != 0) lyn_perms_unassign_user_role(rc->app->perms, uid, all[i]);
    if (role) lyn_perms_assign_user_role(rc->app->perms, uid, role);
}

LynVal *roster_save_employee(int64_t id, const char *name, const char *email, int64_t dept_id,
                             const char *role, const char *title, double rate, int64_t max_hours, const char *skills) {
    LynVal *user = roster_require_user();
    if (!user || !is_manager_user(user)) { lyn_throw(403, "Manager role required."); return NULL; }
    if (!name || strlen(name) < 2 || !email || !strchr(email, '@')) { lyn_throw(422, "Valid name and email required."); return NULL; }
    if (role && *role && strcmp(role, "manager") != 0 && strcmp(role, "lead") != 0 && strcmp(role, "staff") != 0) { lyn_throw(422, "Unknown role."); return NULL; }
    if (db_query_one("SELECT id FROM employees WHERE LOWER(email)=LOWER(?) AND id!=?", lyn_arr2(lyn_str(email), lyn_int(id)))) { lyn_throw(409, "Another employee has this email."); return NULL; }
    if (id > 0) {
        LynVal *a = lyn_arr();
        lyn_arr_push(a, lyn_int(dept_id)); lyn_arr_push(a, lyn_str(name)); lyn_arr_push(a, lyn_str(email));
        lyn_arr_push(a, lyn_str(role && *role ? role : "staff")); lyn_arr_push(a, lyn_str(title ? title : ""));
        lyn_arr_push(a, lyn_double(rate)); lyn_arr_push(a, lyn_int(max_hours)); lyn_arr_push(a, lyn_str(skills ? skills : ""));
        lyn_arr_push(a, lyn_int(id));
        db_exec("UPDATE employees SET department_id=?,name=?,email=?,role=?,title=?,hourly_rate=?,max_hours_week=?,skills=? WHERE id=?", lyn_p(a));
    } else {
        char *pw = lyn_password_hash("demo1234");
        LynVal *a = lyn_arr();
        lyn_arr_push(a, lyn_int(dept_id)); lyn_arr_push(a, lyn_str(name)); lyn_arr_push(a, lyn_str(email));
        lyn_arr_push(a, lyn_str(pw)); lyn_arr_push(a, lyn_str(role && *role ? role : "staff"));
        lyn_arr_push(a, lyn_str(title ? title : "")); lyn_arr_push(a, lyn_double(rate));
        lyn_arr_push(a, lyn_int(max_hours)); lyn_arr_push(a, lyn_str(skills ? skills : ""));
        free(pw);
        db_exec("INSERT INTO employees (department_id,name,email,password_hash,role,title,hourly_rate,max_hours_week,skills,active) VALUES (?,?,?,?,?,?,?,?,?,1)", lyn_p(a));
        id = db_last_id();
    }
    set_role(id, role && *role ? role : "staff");
    roster_audit(lyn_obj_get_str(user, "name", "Manager"), "save_employee", lyn_fmt("Saved employee %s", name));
    live_emit("employees", lyn_p(lyn_obj()));
    LynVal *r = lyn_obj(); lyn_obj_set_int(r, "id", id);
    return lyn_p(r);
}

bool roster_toggle_employee(int64_t id) {
    LynVal *user = roster_require_user();
    if (!user || !is_manager_user(user)) { lyn_throw(403, "Manager role required."); return false; }
    if (id == lyn_obj_get_int(user, "id", 0)) { lyn_throw(422, "You can't switch yourself off."); return false; }
    LynVal *e = db_query_one("SELECT active,name,role FROM employees WHERE id=?", lyn_arr1(lyn_int(id)));
    if (!e) { lyn_throw(404, "Employee not found."); return false; }
    int na = lyn_obj_get_int(e, "active", 1) ? 0 : 1;
    db_exec("UPDATE employees SET active=? WHERE id=?", lyn_arr2(lyn_int(na), lyn_int(id)));
    set_role(id, na ? lyn_obj_get_str(e, "role", "staff") : NULL);
    roster_audit(lyn_obj_get_str(user, "name", "Manager"), "toggle_employee", lyn_fmt("%s %s", na ? "Reactivated" : "Deactivated", lyn_obj_get_str(e, "name", "")));
    live_emit("employees", lyn_p(lyn_obj()));
    return na != 0;
}

LynVal *roster_get_analytics(const char *week_date) {
    LynVal *wk = roster_list_week(week_date);
    LynVal *depts = lyn_obj_get(wk, "departments");
    LynVal *emps = lyn_obj_get(wk, "employees");

    LynVal *dept_out = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(depts); i++) {
        LynVal *d = lyn_arr_get(depts, i);
        int64_t did = lyn_obj_get_int(d, "id", 0);
        double budget = lyn_obj_get_double(d, "weekly_budget", 4000.0);
        double dh = 0.0, dc = 0.0;
        for (size_t k = 0; k < lyn_arr_len(emps); k++) {
            LynVal *e = lyn_arr_get(emps, k);
            if (lyn_obj_get_int(e, "department_id", 0) == did) {
                dh += lyn_obj_get_double(e, "week_hours", 0.0);
                dc += lyn_obj_get_double(e, "week_cost", 0.0);
            }
        }
        int64_t pct = budget > 0 ? (int64_t)llround(dc * 100.0 / budget) : 0;
        LynVal *do_ = lyn_clone(d);
        lyn_obj_set_double(do_, "hours", floor(dh * 10.0 + 0.5) / 10.0);
        lyn_obj_set_double(do_, "cost", floor(dc + 0.5));
        lyn_obj_set_str(do_, "costFormatted", lyn_fmt_money_sym(dc, "$"));
        lyn_obj_set_str(do_, "budgetFormatted", lyn_fmt_money_sym(budget, "$"));
        lyn_obj_set_int(do_, "pct", pct);
        lyn_obj_set_int(do_, "bar_pct", pct > 100 ? 100 : pct);
        lyn_arr_push(dept_out, do_);
    }

    LynVal *ot_list = lyn_arr();
    for (size_t k = 0; k < lyn_arr_len(emps); k++) {
        LynVal *e = lyn_arr_get(emps, k);
        double ot = lyn_obj_get_double(e, "overtime_hours", 0.0);
        if (ot > 0.0) {
            LynVal *o = lyn_obj();
            lyn_obj_set_str(o, "name", lyn_obj_get_str(e, "name", ""));
            lyn_obj_set_str(o, "dept_code", lyn_obj_get_str(e, "dept_code", ""));
            lyn_obj_set_double(o, "hours", lyn_obj_get_double(e, "week_hours", 0.0));
            lyn_obj_set_int(o, "cap", lyn_obj_get_int(e, "max_hours_week", 40));
            lyn_obj_set_double(o, "overtime", ot);
            lyn_obj_set_str(o, "costFormatted", lyn_fmt_money_sym(lyn_obj_get_double(e, "week_cost", 0.0), "$"));
            lyn_arr_push(ot_list, o);
        }
    }

    LynVal *raw_aud = db_query("SELECT id,actor_name,summary,created_at FROM audit_logs ORDER BY id DESC LIMIT 12", NULL);
    LynVal *aud = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(raw_aud); i++) {
        LynVal *a = lyn_arr_get(raw_aud, i);
        char ts[32]; fmt_ts(lyn_obj_get_int(a, "created_at", 0), ts);
        LynVal *ao = lyn_obj();
        lyn_obj_set_int(ao, "id", lyn_obj_get_int(a, "id", 0));
        lyn_obj_set_str(ao, "actor", lyn_obj_get_str(a, "actor_name", ""));
        lyn_obj_set_str(ao, "summary", lyn_obj_get_str(a, "summary", ""));
        lyn_obj_set_str(ao, "time", ts);
        lyn_arr_push(aud, ao);
    }

    LynVal *jobs = lyn_arr();
    LynReqCtx *rc = lyn_cur_rc();
    if (rc && rc->app) {
        LynVal *ql = lyn_queue_list(&rc->app->queue, 8);
        for (size_t i = 0; i < lyn_arr_len(ql); i++) {
            LynVal *j = lyn_arr_get(ql, i);
            LynVal *jo = lyn_obj();
            lyn_obj_set_int(jo, "jobId", lyn_obj_get_int(j, "id", 0));
            lyn_obj_set_str(jo, "name", lyn_obj_get_str(j, "type", ""));
            lyn_obj_set_str(jo, "status", lyn_obj_get_str(j, "status", "queued"));
            lyn_obj_set_int(jo, "progress", lyn_obj_get_int(j, "progress", 0));
            lyn_obj_set_str(jo, "message", lyn_obj_get_str(j, "message", lyn_obj_get_str(j, "status", "")));
            lyn_arr_push(jobs, jo);
        }
        lyn_free(ql);
    }

    LynVal *out = lyn_obj();
    lyn_obj_set_str(out, "week", lyn_obj_get_str(wk, "week", ""));
    lyn_obj_set_str(out, "weekLabel", lyn_obj_get_str(wk, "weekLabel", ""));
    lyn_obj_set_str(out, "prevWeek", lyn_obj_get_str(wk, "prevWeek", ""));
    lyn_obj_set_str(out, "nextWeek", lyn_obj_get_str(wk, "nextWeek", ""));
    lyn_obj_set(out, "summary", lyn_clone(lyn_obj_get(wk, "summary")));
    lyn_obj_set(out, "departments", dept_out);
    lyn_obj_set(out, "overtimeList", ot_list);
    lyn_obj_set(out, "audit", aud);
    lyn_obj_set(out, "jobs", jobs);
    return lyn_p(out);
}

LynVal *roster_dispatch_auto_schedule(const char *week_date) {
    LynVal *user = roster_require_user();
    if (!user || !is_manager_user(user)) { lyn_throw(403, "Manager or Lead role required."); return NULL; }
    char mon[16]; monday_of(week_date, mon);
    LynVal *p = lyn_obj();
    lyn_obj_set_str(p, "week", mon);
    lyn_obj_set_str(p, "actor", lyn_obj_get_str(user, "name", "Auto-Scheduler"));
    char uid[32]; snprintf(uid, sizeof(uid), "%lld", (long long)lyn_obj_get_int(user, "id", 1));
    int64_t jid = queue_push("auto_schedule_week", lyn_p(p), 10, uid);
    roster_process_jobs(3);
    LynVal *res = lyn_obj(); lyn_obj_set_int(res, "jobId", jid);
    return lyn_p(res);
}

LynVal *roster_dispatch_payroll_export(const char *week_date) {
    LynVal *user = roster_require_user();
    if (!user || !is_manager_user(user)) { lyn_throw(403, "Manager or Lead role required."); return NULL; }
    char mon[16]; monday_of(week_date, mon);
    LynVal *p = lyn_obj();
    lyn_obj_set_str(p, "week", mon);
    lyn_obj_set_str(p, "actor", lyn_obj_get_str(user, "name", "Manager"));
    char uid[32]; snprintf(uid, sizeof(uid), "%lld", (long long)lyn_obj_get_int(user, "id", 1));
    int64_t jid = queue_push("export_payroll_csv", lyn_p(p), 10, uid);
    roster_process_jobs(3);
    LynVal *res = lyn_obj(); lyn_obj_set_int(res, "jobId", jid);
    return lyn_p(res);
}

LynVal *roster_process_jobs(int64_t max_jobs) {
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
            if (res) { lyn_queue_complete(&rc->app->queue, jid, lease, res); lyn_free(res); }
            else lyn_queue_fail(&rc->app->queue, jid, lease, err[0] ? err : "Job failed");
            lyn_free(job); ran++;
        }
    }
    LynVal *r = lyn_obj(); lyn_obj_set_int(r, "processed", ran);
    return lyn_p(r);
}

LynVal *roster_get_job(int64_t job_id) { return queue_get(job_id); }

LynVal *roster_run_auto_schedule_job(const LynVal *payload, int64_t job_id, const char *lease) {
    char mon[16], sun[16];
    monday_of(lyn_obj_get_str(payload, "week", ""), mon);
    add_days(mon, 6, sun);
    const char *actor = lyn_obj_get_str(payload, "actor", "Auto-Scheduler");
    queue_progress(job_id, lease, 15, lyn_fmt("Scanning open shifts for week of %s...", mon));

    LynVal *opens = db_query("SELECT * FROM shifts WHERE work_date>=? AND work_date<=? AND employee_id IS NULL ORDER BY work_date ASC, start_time ASC",
                             lyn_arr2(lyn_str(mon), lyn_str(sun)));
    LynVal *emps = db_query("SELECT * FROM employees WHERE active=1 ORDER BY id ASC", NULL);
    int64_t assigned = 0, unfilled = 0;
    LynVal *details = lyn_arr();

    for (size_t i = 0; i < lyn_arr_len(opens); i++) {
        LynVal *sh = lyn_arr_get(opens, i);
        int64_t best_eid = 0; const char *best_name = "";
        double best_score = 1e9;
        for (size_t u = 0; u < lyn_arr_len(emps); u++) {
            LynVal *e = lyn_arr_get(emps, u);
            int64_t eid = lyn_obj_get_int(e, "id", 0);
            LynVal *chk = roster_preview_conflicts(eid, lyn_obj_get_str(sh, "work_date", ""), lyn_obj_get_str(sh, "start_time", ""),
                                                   lyn_obj_get_str(sh, "end_time", ""), lyn_obj_get_int(sh, "break_mins", 30), 0);
            if (lyn_arr_len(lyn_obj_get(chk, "hard")) > 0) continue;
            double sc = (lyn_obj_get_int(e, "department_id", 0) == lyn_obj_get_int(sh, "department_id", 0) ? 0.0 : 40.0)
                        + (double)lyn_arr_len(lyn_obj_get(chk, "warnings")) * 25.0 + (double)u;
            if (sc < best_score) { best_score = sc; best_eid = eid; best_name = lyn_obj_get_str(e, "name", ""); }
        }
        if (best_eid > 0) {
            db_exec("UPDATE shifts SET employee_id=?, status='draft' WHERE id=?",
                    lyn_arr2(lyn_int(best_eid), lyn_int(lyn_obj_get_int(sh, "id", 0))));
            assigned++;
            lyn_arr_push(details, lyn_str(lyn_fmt("%s %s–%s -> %s", lyn_obj_get_str(sh, "work_date", ""),
                                                  lyn_obj_get_str(sh, "start_time", ""), lyn_obj_get_str(sh, "end_time", ""), best_name)));
        } else {
            unfilled++;
        }
        queue_progress(job_id, lease, 20 + (int)((i + 1) * 75 / lyn_arr_len(opens)), lyn_fmt("Evaluated %zu/%zu open shifts", i + 1, lyn_arr_len(opens)));
    }
    roster_audit(actor, "auto_schedule", lyn_fmt("Auto-filled %lld/%zu open shifts for week of %s", (long long)assigned, lyn_arr_len(opens), mon));
    const char *msg = lyn_fmt("Done: %lld shift(s) assigned, %lld left open.", (long long)assigned, (long long)unfilled);
    queue_progress(job_id, lease, 100, msg);
    live_emit("shifts", lyn_p(lyn_obj()));

    LynVal *res = lyn_obj();
    lyn_obj_set_str(res, "week", mon);
    lyn_obj_set_int(res, "assigned", assigned);
    lyn_obj_set_int(res, "unfilled", unfilled);
    lyn_obj_set_str(res, "summary", msg);
    lyn_obj_set(res, "details", details);
    return res;
}

LynVal *roster_run_payroll_export_job(const LynVal *payload, int64_t job_id, const char *lease) {
    char mon[16]; monday_of(lyn_obj_get_str(payload, "week", ""), mon);
    const char *actor = lyn_obj_get_str(payload, "actor", "Manager");
    queue_progress(job_id, lease, 25, lyn_fmt("Aggregating payroll for week of %s...", mon));
    LynVal *wk = roster_list_week(mon);
    LynVal *emps = lyn_obj_get(wk, "employees");
    LynVal *rows = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(emps); i++) {
        LynVal *e = lyn_arr_get(emps, i);
        LynVal *r = lyn_obj();
        lyn_obj_set_str(r, "employee", lyn_obj_get_str(e, "name", ""));
        lyn_obj_set_str(r, "department", lyn_obj_get_str(e, "dept_code", ""));
        lyn_obj_set_double(r, "hourly_rate", lyn_obj_get_double(e, "hourly_rate", 0.0));
        lyn_obj_set_double(r, "hours", lyn_obj_get_double(e, "week_hours", 0.0));
        lyn_obj_set_double(r, "overtime_hours", lyn_obj_get_double(e, "overtime_hours", 0.0));
        lyn_obj_set_double(r, "gross_pay", lyn_obj_get_double(e, "week_cost", 0.0));
        lyn_arr_push(rows, r);
    }
    char *csv = lyn_csv_from_rows(rows);
    lyn_free(rows);
    const char *rel = lyn_fmt("exports/payroll_%s_job_%lld.csv", mon, (long long)job_id);
    LynReqCtx *rc = lyn_cur_rc();
    if (rc && rc->app && csv) lyn_disk_put(&rc->app->disk, rel, csv, strlen(csv));
    free(csv);
    roster_audit(actor, "export_payroll", lyn_fmt("Exported payroll CSV for week of %s", mon));
    queue_progress(job_id, lease, 100, "Payroll CSV ready for download.");

    LynVal *res = lyn_obj();
    lyn_obj_set_str(res, "week", mon);
    lyn_obj_set_str(res, "storagePath", rel);
    lyn_obj_set_str(res, "downloadUrl", lyn_fmt("/api/payroll/%lld/download", (long long)job_id));
    lyn_obj_set_str(res, "summary", lyn_fmt("Payroll CSV exported for week of %s.", mon));
    return res;
}
