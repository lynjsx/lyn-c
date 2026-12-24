#ifndef ROSTER_H
#define ROSTER_H

#include "lyn.h"

void    lyn_app_bootstrap(LynApp *app);
void    roster_audit(const char *actor, const char *action, const char *summary);
LynVal *roster_current_user(void);
LynVal *roster_require_user(void);
LynVal *roster_demo_accounts(void);
int64_t roster_pending_count(void);
LynVal *roster_switch_user(int64_t emp_id);
LynVal *roster_sign_in(const char *email, const char *password);
bool    roster_sign_out(void);

LynVal *roster_list_week(const char *week_date);
LynVal *roster_preview_conflicts(int64_t emp_id, const char *work_date, const char *start_time,
                                 const char *end_time, int64_t break_mins, int64_t ignore_id);
LynVal *roster_save_shift(int64_t shift_id, int64_t emp_id, int64_t dept_id, const char *work_date,
                          const char *start_time, const char *end_time, int64_t break_mins,
                          const char *shift_type, const char *status, const char *notes);
bool    roster_delete_shift(int64_t shift_id);
int64_t roster_publish_week(const char *week_date);
LynVal *roster_copy_prev_week(const char *week_date);
bool    roster_claim_open_shift(int64_t shift_id);

LynVal *roster_list_requests(void);
bool    roster_create_swap(int64_t shift_id, int64_t target_id, const char *reason);
bool    roster_review_swap(int64_t swap_id, const char *decision);
bool    roster_create_time_off(const char *start_date, const char *end_date, const char *type, const char *reason);
bool    roster_review_time_off(int64_t off_id, const char *decision);

LynVal *roster_staff_directory(void);
LynVal *roster_save_employee(int64_t id, const char *name, const char *email, int64_t dept_id,
                             const char *role, const char *title, double rate, int64_t max_hours, const char *skills);
bool    roster_toggle_employee(int64_t id);

LynVal *roster_get_analytics(const char *week_date);
LynVal *roster_holidays(int year, const char *country);

LynVal *roster_dispatch_auto_schedule(const char *week_date);
LynVal *roster_dispatch_payroll_export(const char *week_date);
LynVal *roster_process_jobs(int64_t max_jobs);
LynVal *roster_get_job(int64_t job_id);
LynVal *roster_run_auto_schedule_job(const LynVal *payload, int64_t job_id, const char *lease);
LynVal *roster_run_payroll_export_job(const LynVal *payload, int64_t job_id, const char *lease);

#endif
