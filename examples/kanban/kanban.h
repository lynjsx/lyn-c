#ifndef KANBAN_H
#define KANBAN_H

#include "lyn.h"

void    lyn_app_bootstrap(LynApp *app);
void    kanban_log_activity(int64_t project_id, int64_t task_id, const char *actor, const char *action, const char *summary);
LynVal *kanban_current_user(void);
LynVal *kanban_require_user(void);
LynVal *kanban_demo_users(void);
LynVal *kanban_list_projects(void);
LynVal *kanban_switch_user(int64_t user_id);
LynVal *kanban_sign_in(const char *email, const char *password);
bool    kanban_sign_out(void);

LynVal *kanban_load_board(const char *project_code);
LynVal *kanban_project_metrics(const char *project_code);
LynVal *kanban_move_task(int64_t task_id, int64_t target_col_id, int64_t before_task_id);
LynVal *kanban_quick_create(int64_t project_id, int64_t column_id, const char *title, int64_t sprint_id);
LynVal *kanban_get_task_detail(int64_t task_id);
bool    kanban_save_task_detail(int64_t task_id, const char *title, const char *desc, int64_t col_id,
                                int64_t sprint_id, const char *priority, const char *type,
                                int64_t pts, int64_t assignee_id, const char *due_date, const char *labels);
bool    kanban_delete_task(int64_t task_id);
LynVal *kanban_add_checklist(int64_t task_id, const char *text);
LynVal *kanban_toggle_checklist(int64_t task_id, int64_t idx);
LynVal *kanban_add_comment(int64_t task_id, const char *body);
LynVal *kanban_save_column(int64_t project_id, int64_t col_id, const char *name, const char *color, int64_t wip_limit);

LynVal *kanban_load_sprints(const char *project_code);
bool    kanban_assign_sprint(int64_t task_id, int64_t sprint_id);
LynVal *kanban_create_sprint(int64_t project_id, const char *name, const char *goal, const char *start_date, const char *end_date);
LynVal *kanban_transition_sprint(int64_t sprint_id, const char *status);

LynVal *kanban_load_team(void);
LynVal *kanban_send_digest(const char *recipient);
LynVal *kanban_load_insights(const char *project_code);
LynVal *kanban_run_cron(void);

LynVal *kanban_dispatch_auto_balance(int64_t project_id);
LynVal *kanban_dispatch_export_csv(int64_t project_id);
LynVal *kanban_process_jobs(int64_t max_jobs);
LynVal *kanban_get_job(int64_t job_id);

LynVal *kanban_run_auto_balance_job(const LynVal *payload, int64_t job_id, const char *lease);
LynVal *kanban_run_export_csv_job(const LynVal *payload, int64_t job_id, const char *lease);

#endif
