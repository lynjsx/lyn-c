#ifndef COOP_H
#define COOP_H

#include "lyn.h"

void    lyn_app_bootstrap(LynApp *app);
LynVal *coop_current_member(void);
LynVal *coop_require_active(void);
const char *coop_role_label(const LynVal *m);
bool    coop_is_staff(const LynVal *m);
bool    coop_is_director(const LynVal *m);

LynVal *coop_sign_in(const char *email, const char *password);
LynVal *coop_switch_demo(const char *email);
bool    coop_sign_out(void);
LynVal *coop_sign_up(const char *name, const char *email, const char *phone,
                     const char *dept, const char *address, double pledge, const char *password);

LynVal *coop_badges(int64_t member_id);
LynVal *coop_dashboard_data(int64_t member_id);
LynVal *coop_balances_data(int64_t member_id);
LynVal *coop_savings_tx(const char *kind, const char *account_type, double amount, const char *note);

LynVal *coop_loans_data(int64_t member_id);
LynVal *coop_apply_loan(int64_t config_id, double principal, int64_t term_months,
                        const char *purpose, int64_t comaker1, int64_t comaker2,
                        int64_t appliance_id, double down_payment);
LynVal *coop_respond_comaker(int64_t req_id, const char *decision, const char *note);
LynVal *coop_pay_installment(int64_t loan_id);

LynVal *coop_store_data(int64_t member_id);
LynVal *coop_place_order(int64_t product_id, int64_t qty, const char *pay_method, const char *notes);
LynVal *coop_update_order_status(int64_t order_id, const char *status);

LynVal *coop_raffles_data(int64_t member_id);
LynVal *coop_buy_tickets(int64_t raffle_id, int64_t qty);
LynVal *coop_draw_raffle(int64_t raffle_id);

LynVal *coop_approvals_data(void);
LynVal *coop_review_member(int64_t member_id, const char *decision);
LynVal *coop_review_loan(int64_t loan_id, const char *decision, const char *reason);

LynVal *coop_employees_data(void);
LynVal *coop_update_loan_config(int64_t cfg_id, double rate, double max_amt, int64_t max_term);

LynVal *coop_board_data(void);
LynVal *coop_vote_loan(int64_t loan_id, const char *vote, const char *note);
LynVal *coop_create_resolution(const char *title, const char *summary);
LynVal *coop_vote_resolution(int64_t res_id, const char *vote);

LynVal *coop_petty_cash_data(void);
LynVal *coop_record_petty_cash(const char *kind, const char *category, double amount, const char *payee, const char *purpose);

#endif
