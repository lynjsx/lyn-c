#define _POSIX_C_SOURCE 200809L
#include "coop.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static double round2(double x) {
    return floor(x * 100.0 + 0.5) / 100.0;
}

static void today_iso(char out[16]) {
    time_t now = time(NULL);
    struct tm tm; localtime_r(&now, &tm);
    strftime(out, 16, "%Y-%m-%d", &tm);
}

static void coop_audit(const char *actor, const char *action, const char *detail) {
    char dt[16]; today_iso(dt);
    db_exec("INSERT INTO audit_logs (actor_name,action,detail,created_at) VALUES (?,?,?,?)",
            lyn_arr4(lyn_str(actor ? actor : "System"), lyn_str(action ? action : "info"),
                     lyn_str(detail ? detail : ""), lyn_str(dt)));
}

static void coop_add_txn(int64_t member_id, const char *acct_type, const char *kind, double amount, const char *note) {
    char dt[16]; today_iso(dt);
    const char *ref = lyn_fmt("TXN-%lld", (long long)(time(NULL) % 1000000));
    db_exec("INSERT INTO transactions (member_id,reference,account_type,kind,amount,note,created_at) VALUES (?,?,?,?,?,?,?)",
            lyn_arr7(lyn_int(member_id), lyn_str(ref), lyn_str(acct_type), lyn_str(kind),
                     lyn_double(round2(amount)), lyn_str(note ? note : ""), lyn_str(dt)));
}

static void calc_loan_terms(double principal, double annual_rate, int64_t months, const char *method,
                            double fee_pct, double *monthly_out, double *interest_out,
                            double *payable_out, double *fee_out, double *net_out) {
    if (months < 1) months = 1;
    double fee = round2(principal * (fee_pct / 100.0));
    double net = round2(principal - fee);
    double monthly = 0.0, tot_int = 0.0, tot_pay = 0.0;
    if (method && strcmp(method, "flat") == 0) {
        tot_int = round2(principal * (annual_rate / 100.0) * ((double)months / 12.0));
        tot_pay = round2(principal + tot_int);
        monthly = round2(tot_pay / (double)months);
    } else {
        double r = (annual_rate / 100.0) / 12.0;
        if (r <= 0.0) {
            monthly = round2(principal / (double)months);
        } else {
            double f = pow(1.0 + r, (double)months);
            monthly = round2(principal * (r * f) / (f - 1.0));
        }
        tot_pay = round2(monthly * (double)months);
        tot_int = round2(tot_pay - principal);
    }
    if (monthly_out) *monthly_out = monthly;
    if (interest_out) *interest_out = tot_int;
    if (payable_out) *payable_out = tot_pay;
    if (fee_out) *fee_out = fee;
    if (net_out) *net_out = net;
}

/* =========================================================================
 * Bootstrap: Schema, Seed Data, RBAC, Live Channels
 * ========================================================================= */

static void seed_coop_if_empty(LynApp *app) {
    LynDb *db = app->db;
    LynVal *c = lyn_db_query_one(db, "SELECT COUNT(*) AS n FROM members", NULL);
    int64_t n = c ? lyn_obj_get_int(c, "n", 0) : 0;
    lyn_free(c);
    if (n > 0) return;

    char *pw = lyn_password_hash("coop1234");
    struct {
        const char *code, *name, *email, *phone, *dept, *addr, *status, *srole, *brole;
        int is_emp, is_dir;
        double salary, cbu, sav, td, pledge;
        int pts;
    } ms[7] = {
        { "COOP-2026-001","Elena Santos",  "elena@coop.local","0917-555-0101","Executive Governance","14 Mabini St, Quezon City",    "active","none",        "chair",    0,1, 0,     85000,42000,50000,0,    420 },
        { "COOP-2026-002","Marco Reyes",   "marco@coop.local","0917-555-0102","Credit & Loans Desk", "88 Rizal Ave, Pasig City",     "active","loan_officer","none",     1,0, 38000, 45000,26500,15000,0,    210 },
        { "COOP-2026-003","Carla Mendoza", "carla@coop.local","0917-555-0103","Operations",          "22 Katipunan Rd, Quezon City", "active","none",        "none",     0,0, 0,     32000,19800,10000,0,    185 },
        { "COOP-2026-004","David Lim",     "david@coop.local","0917-555-0104","Treasury & Audit",    "5 Ayala Ext, Makati City",     "active","accountant",  "treasurer",1,1, 44000, 72000,54000,40000,0,    340 },
        { "COOP-2026-005","Sofia Cruz",    "sofia@coop.local","0917-555-0105","Coop Mart & Petty",   "41 Shaw Blvd, Mandaluyong",    "active","store_clerk", "none",     1,0, 29500, 28000,14200,0,    0,    160 },
        { "COOP-2026-006","Ramon Torres",  "ramon@coop.local","0917-555-0106","Engineering",         "9 Ortigas Ave, San Juan",      "active","none",        "director", 0,1, 0,     60000,31000,25000,0,    260 },
        { "COOP-2026-007","Lia Navarro",   "lia@coop.local",  "0917-555-0107","Customer Care",       "77 Taft Ave, Manila",          "pending","none",       "none",     0,0, 0,     0,    0,    0,    5000, 0   },
    };
    for (int i = 0; i < 7; i++) {
        LynVal *a = lyn_arr();
        lyn_arr_push(a, lyn_str(ms[i].code)); lyn_arr_push(a, lyn_str(ms[i].name));
        lyn_arr_push(a, lyn_str(ms[i].email)); lyn_arr_push(a, lyn_str(pw));
        lyn_arr_push(a, lyn_str(ms[i].phone)); lyn_arr_push(a, lyn_str(ms[i].dept));
        lyn_arr_push(a, lyn_str(ms[i].addr)); lyn_arr_push(a, lyn_str(ms[i].status));
        lyn_arr_push(a, lyn_int(ms[i].is_emp)); lyn_arr_push(a, lyn_str(ms[i].srole));
        lyn_arr_push(a, lyn_double(ms[i].salary)); lyn_arr_push(a, lyn_int(ms[i].is_dir));
        lyn_arr_push(a, lyn_str(ms[i].brole)); lyn_arr_push(a, lyn_double(ms[i].cbu));
        lyn_arr_push(a, lyn_double(ms[i].sav)); lyn_arr_push(a, lyn_double(ms[i].td));
        lyn_arr_push(a, lyn_int(ms[i].pts)); lyn_arr_push(a, lyn_double(ms[i].pledge));
        lyn_db_exec(db,
            "INSERT INTO members (member_code,name,email,password_hash,phone,department,address,status,"
            "is_employee,staff_role,monthly_salary,is_director,board_role,share_capital,regular_savings,"
            "time_deposit,reward_points,pledged_share_capital) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)", a);
        lyn_free(a);
    }
    free(pw);

    /* Loan Product Configs */
    struct {
        const char *code, *name, *desc, *method;
        double rate, min_a, max_a, fee, ratio, board_abv;
        int min_t, max_t, req_cm, is_app;
    } lcs[4] = {
        { "REG","Regular Multi-Purpose Loan","Flexible member loan for education, home repair, or personal needs.","diminishing",12.0,5000,150000,2.0,0.25,50000,3,24,2,0 },
        { "EMG","Emergency Assistance Loan", "Fast-track assistance for medical or urgent family needs.",          "flat",        6.0,2000, 30000,1.0,0.10,25000,3,12,1,0 },
        { "APP","Appliance & Gadget Loan",   "Zero-hassle financing for Coop Mart appliances and laptops.",        "flat",       10.0,5000,100000,1.5,0.15,40000,6,24,1,1 },
        { "CAL","Calamity & Livelihood Loan","Low-rate recovery and small-enterprise support for active members.", "diminishing", 4.0,5000, 80000,0.5,0.10,50000,6,36,1,0 },
    };
    for (int i = 0; i < 4; i++) {
        LynVal *a = lyn_arr();
        lyn_arr_push(a, lyn_str(lcs[i].code)); lyn_arr_push(a, lyn_str(lcs[i].name));
        lyn_arr_push(a, lyn_str(lcs[i].desc)); lyn_arr_push(a, lyn_double(lcs[i].rate));
        lyn_arr_push(a, lyn_str(lcs[i].method)); lyn_arr_push(a, lyn_double(lcs[i].min_a));
        lyn_arr_push(a, lyn_double(lcs[i].max_a)); lyn_arr_push(a, lyn_int(lcs[i].min_t));
        lyn_arr_push(a, lyn_int(lcs[i].max_t)); lyn_arr_push(a, lyn_double(lcs[i].fee));
        lyn_arr_push(a, lyn_int(lcs[i].req_cm)); lyn_arr_push(a, lyn_double(lcs[i].ratio));
        lyn_arr_push(a, lyn_double(lcs[i].board_abv)); lyn_arr_push(a, lyn_int(lcs[i].is_app));
        lyn_db_exec(db,
            "INSERT INTO loan_configs (code,name,description,interest_rate_annual,interest_method,min_amount,max_amount,"
            "min_term_months,max_term_months,processing_fee_pct,required_comakers,min_share_capital_ratio,board_approval_above,is_appliance) "
            "VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?)", a);
        lyn_free(a);
    }

    /* 8 Coop Mart Products */
    struct { const char *sku, *name, *cat, *desc; double rprice, mprice; int stock, app, war; } prods[8] = {
        { "APP-REF-230","FrostFree Inverter Refrigerator 8.2 cu.ft","Appliances","Energy-saving dual-cooling inverter refrigerator with tempered glass shelves.",24990,22490,8,1,24 },
        { "APP-AC-150", "EcoCool Split-Type Inverter Aircon 1.5HP", "Appliances","Whisper-quiet 1.5HP inverter air conditioner with fast cool mode.",         32500,29500,6,1,36 },
        { "APP-WM-080", "TurboWash Automatic Washing Machine 8.5kg","Appliances","Top-load fully automatic washer with tub clean and air-dry spin.",           18500,16800,10,1,24 },
        { "APP-TV-055", "VisionPlus 55\" 4K UHD Google Smart TV",   "Appliances","4K HDR display with Dolby Audio and built-in streaming apps.",               27900,24900,5,1,24 },
        { "TECH-LT-014","WorkPro 14\" Ryzen 5 Laptop (16GB / 512GB)","Tech & Work","Lightweight productivity laptop suitable for work-from-home & students.",   36900,33500,7,1,12 },
        { "GRO-RICE-25","Dinorado Premium Rice (25kg Sack)",        "Groceries", "Fresh harvest aromatic white rice sourced directly from partner farmers.",   1650, 1480, 65,0,0 },
        { "GRO-OIL-05", "Coop Harvest Cooking Oil (5L)",            "Groceries", "Pure fortified vegetable cooking oil for household kitchens.",               540,  485,  42,0,0 },
        { "HOM-FAN-016","BreezeMax DC Inverter Stand Fan 16\"",     "Home & Living","12-speed brushless DC stand fan with remote control and timer.",           2890, 2490, 18,0,12 },
    };
    for (int i = 0; i < 8; i++) {
        LynVal *a = lyn_arr();
        lyn_arr_push(a, lyn_str(prods[i].sku)); lyn_arr_push(a, lyn_str(prods[i].name));
        lyn_arr_push(a, lyn_str(prods[i].cat)); lyn_arr_push(a, lyn_double(prods[i].rprice));
        lyn_arr_push(a, lyn_double(prods[i].mprice)); lyn_arr_push(a, lyn_int(prods[i].stock));
        lyn_arr_push(a, lyn_int(prods[i].app)); lyn_arr_push(a, lyn_int(prods[i].war));
        lyn_arr_push(a, lyn_str(prods[i].desc));
        lyn_db_exec(db, "INSERT INTO store_products (sku,name,category,retail_price,member_price,stock,appliance_eligible,warranty_months,description) VALUES (?,?,?,?,?,?,?,?,?)", a);
        lyn_free(a);
    }

    /* Seed 3 Loans */
    double m1, i1, p1, f1, n1;
    calc_loan_terms(30000, 12.0, 6, "diminishing", 2.0, &m1, &i1, &p1, &f1, &n1);
    double rem1 = round2(p1 - 2.0 * m1);
    lyn_db_exec(db,
        "INSERT INTO loans (loan_number,member_id,config_id,config_code,config_name,is_appliance,appliance_name,principal,term_months,"
        "interest_rate_annual,interest_method,processing_fee,net_proceeds,monthly_payment,total_interest,total_payable,remaining_balance,"
        "paid_months,purpose,status,staff_reviewed_by,created_at) VALUES "
        "('LN-2026-0001',3,1,'REG','Regular Multi-Purpose Loan',0,'',30000,6,12,'diminishing',600,29400,5176.45,1058.70,31058.70,20705.80,2,'Tuition & semester books','active','Marco Reyes','2026-08-25'),"
        "('LN-2026-0002',5,3,'APP','Appliance & Gadget Loan',1,'FrostFree Inverter Refrigerator 8.2 cu.ft',20000,12,10,'flat',300,19700,1833.33,2000,22000,22000,0,'Appliance Loan: FrostFree Inverter Refrigerator','awaiting_comakers','','2026-11-28'),"
        "('LN-2026-0003',3,1,'REG','Regular Multi-Purpose Loan',0,'',65000,12,12,'diminishing',1300,63700,5775.17,4302.04,69302.04,69302.04,0,'Home solar backup installation','pending_board','Marco Reyes','2026-11-27');",
        NULL);
    (void)rem1;

    /* Co-Maker Requests */
    lyn_db_exec(db,
        "INSERT INTO comaker_requests (loan_id,loan_number,borrower_id,borrower_name,comaker_id,comaker_name,guaranteed_amount,status,note) VALUES "
        "(1,'LN-2026-0001',3,'Carla Mendoza',2,'Marco Reyes',15000,'accepted','Approved co-maker commitment.'),"
        "(1,'LN-2026-0001',3,'Carla Mendoza',6,'Ramon Torres',15000,'accepted','Happy to co-make.'),"
        "(2,'LN-2026-0002',5,'Sofia Cruz',3,'Carla Mendoza',20000,'pending',''),"
        "(3,'LN-2026-0003',3,'Carla Mendoza',2,'Marco Reyes',32500,'accepted','Confirmed.'),"
        "(3,'LN-2026-0003',3,'Carla Mendoza',1,'Elena Santos',32500,'pending','');",
        NULL);

    /* Store Orders */
    lyn_db_exec(db,
        "INSERT INTO store_orders (order_number,member_id,member_name,product_id,product_name,qty,total_amount,pay_method,status,created_at) VALUES "
        "('ORD-2026-001',3,'Carla Mendoza',6,'Dinorado Premium Rice (25kg Sack)',2,2960,'savings','completed','2026-11-20'),"
        "('ORD-2026-002',5,'Sofia Cruz',1,'FrostFree Inverter Refrigerator 8.2 cu.ft',1,22490,'appliance_loan','pending','2026-11-28');",
        NULL);

    /* Raffles & Tickets */
    lyn_db_exec(db,
        "INSERT INTO raffles (code,title,prize,ticket_price,max_tickets,draw_date,status,winner_name,winning_ticket) VALUES "
        "('RAF-2026-DEC','Year-End BayaniCoop Grand Raffle','VisionPlus 55\" 4K Smart TV + ₱15,000 Cash',100,200,'2026-12-28','open','',''),"
        "('RAF-2026-Q4','Mid-Quarter Member Appreciation Draw','Dinorado Rice 1-Year Supply (6 Sacks)',50,150,'2026-12-22','open','','');",
        NULL);
    lyn_db_exec(db,
        "INSERT INTO raffle_tickets (raffle_id,member_id,member_name,ticket_code) VALUES "
        "(1,1,'Elena Santos','RAF-2026-DEC-001'),(1,1,'Elena Santos','RAF-2026-DEC-002'),"
        "(1,3,'Carla Mendoza','RAF-2026-DEC-003'),(1,2,'Marco Reyes','RAF-2026-DEC-004'),"
        "(2,3,'Carla Mendoza','RAF-2026-Q4-001'),(2,5,'Sofia Cruz','RAF-2026-Q4-002');",
        NULL);

    /* Board Resolutions & Votes */
    lyn_db_exec(db,
        "INSERT INTO board_resolutions (code,title,summary,proposed_by,status,created_at) VALUES "
        "('RES-2026-011','Annual 6.5% Patronage Refund & Share Dividend','Declare 6.5% dividend on Share Capital (CBU) and 3% patronage refund on Coop Mart purchases for FY 2026.','Elena Santos','open','2026-11-26'),"
        "('RES-2026-012','Expand Solar & Green Appliance Loan Ceiling to ₱120,000','Raise Appliance & Gadget Loan cap for inverter appliances and residential solar kits.','David Lim','open','2026-11-29');",
        NULL);
    lyn_db_exec(db,
        "INSERT INTO board_votes (resolution_id,member_id,member_name,vote) VALUES "
        "(1,1,'Elena Santos','approve'),(1,4,'David Lim','approve'),(2,4,'David Lim','approve');",
        NULL);
    lyn_db_exec(db,
        "INSERT INTO loan_votes (loan_id,member_id,member_name,vote,note) VALUES "
        "(3,1,'Elena Santos','approve','Good standing & ample CBU.');",
        NULL);

    /* Petty Cash Vouchers */
    lyn_db_exec(db,
        "INSERT INTO petty_cash (voucher_no,kind,category,amount,payee,purpose,recorded_by,created_at) VALUES "
        "('PC-2026-001','replenish','Fund Replenishment',25000,'Treasury Vault','Opening Monthly Petty Cash Imprest Fund','David Lim','2026-11-01'),"
        "('PC-2026-002','disburse','Office Supplies',1850,'National Book Store','Passbooks, thermal receipt rolls & ledger folders','Sofia Cruz','2026-11-12'),"
        "('PC-2026-003','disburse','Utilities & Logistics',2400,'Metro Courier Express','Appliance delivery fuel & branch dispatch','Sofia Cruz','2026-11-21'),"
        "('PC-2026-004','disburse','Member Assembly',3200,'Kainan ng Bayan','Refreshments for General Assembly orientation','Sofia Cruz','2026-11-27');",
        NULL);

    /* Seed Transactions & Audit Logs */
    lyn_db_exec(db,
        "INSERT INTO transactions (member_id,reference,account_type,kind,amount,note,created_at) VALUES "
        "(1,'TXN-1001','shareCapital','deposit',15000,'Q4 Share Capital (CBU) top-up','2026-11-05'),"
        "(1,'TXN-1002','regularSavings','deposit',8000,'Monthly payroll savings deposit','2026-11-15'),"
        "(3,'TXN-1003','regularSavings','deposit',5000,'Monthly cooperative savings','2026-11-01'),"
        "(3,'TXN-1004','loan','payment',-5176.45,'Installment #2 for LN-2026-0001','2026-11-01'),"
        "(3,'TXN-1005','regularSavings','purchase',-2960,'Coop Mart Order ORD-2026-001','2026-11-20'),"
        "(4,'TXN-1006','timeDeposit','deposit',20000,'6-Month Coop Time Deposit placement','2026-11-10');",
        NULL);

    lyn_db_exec(db,
        "INSERT INTO audit_logs (actor_name,action,detail,created_at) VALUES "
        "('Elena Santos','BOARD_VOTE','Voted APPROVE on LN-2026-0003 (₱65,000.00)','2026-11-30'),"
        "('Marco Reyes','LOAN_ENDORSED','Endorsed Carla Mendoza loan LN-2026-0003 to Board of Directors','2026-11-28'),"
        "('Sofia Cruz','PETTY_CASH','Recorded voucher PC-2026-004 (₱3,200.00) for Member Assembly','2026-11-27'),"
        "('Carla Mendoza','STORE_ORDER','Placed Coop Mart order ORD-2026-001 (₱2,960.00)','2026-11-20');",
        NULL);
}

void lyn_app_bootstrap(LynApp *app) {
    if (!app || !app->db) return;
    lyn_db_exec(app->db,
        "CREATE TABLE IF NOT EXISTS members ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, member_code TEXT UNIQUE NOT NULL, name TEXT NOT NULL,"
        "  email TEXT UNIQUE NOT NULL, password_hash TEXT NOT NULL, phone TEXT NOT NULL DEFAULT '',"
        "  department TEXT NOT NULL DEFAULT '', address TEXT NOT NULL DEFAULT '', status TEXT NOT NULL DEFAULT 'pending',"
        "  is_employee INTEGER NOT NULL DEFAULT 0, staff_role TEXT NOT NULL DEFAULT 'none', monthly_salary REAL NOT NULL DEFAULT 0,"
        "  is_director INTEGER NOT NULL DEFAULT 0, board_role TEXT NOT NULL DEFAULT 'none',"
        "  share_capital REAL NOT NULL DEFAULT 0, regular_savings REAL NOT NULL DEFAULT 0, time_deposit REAL NOT NULL DEFAULT 0,"
        "  reward_points INTEGER NOT NULL DEFAULT 0, pledged_share_capital REAL NOT NULL DEFAULT 0);"
        "CREATE TABLE IF NOT EXISTS loan_configs ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, code TEXT UNIQUE NOT NULL, name TEXT NOT NULL, description TEXT NOT NULL DEFAULT '',"
        "  interest_rate_annual REAL NOT NULL, interest_method TEXT NOT NULL DEFAULT 'diminishing',"
        "  min_amount REAL NOT NULL, max_amount REAL NOT NULL, min_term_months INTEGER NOT NULL, max_term_months INTEGER NOT NULL,"
        "  processing_fee_pct REAL NOT NULL, required_comakers INTEGER NOT NULL DEFAULT 1,"
        "  min_share_capital_ratio REAL NOT NULL DEFAULT 0.1, board_approval_above REAL NOT NULL DEFAULT 50000,"
        "  is_appliance INTEGER NOT NULL DEFAULT 0);"
        "CREATE TABLE IF NOT EXISTS loans ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, loan_number TEXT UNIQUE NOT NULL, member_id INTEGER NOT NULL,"
        "  config_id INTEGER NOT NULL, config_code TEXT NOT NULL, config_name TEXT NOT NULL,"
        "  is_appliance INTEGER NOT NULL DEFAULT 0, appliance_name TEXT NOT NULL DEFAULT '',"
        "  principal REAL NOT NULL, term_months INTEGER NOT NULL, interest_rate_annual REAL NOT NULL,"
        "  interest_method TEXT NOT NULL, processing_fee REAL NOT NULL, net_proceeds REAL NOT NULL,"
        "  monthly_payment REAL NOT NULL, total_interest REAL NOT NULL, total_payable REAL NOT NULL,"
        "  remaining_balance REAL NOT NULL, paid_months INTEGER NOT NULL DEFAULT 0,"
        "  purpose TEXT NOT NULL DEFAULT '', status TEXT NOT NULL DEFAULT 'pending_staff',"
        "  staff_reviewed_by TEXT NOT NULL DEFAULT '', created_at TEXT NOT NULL);"
        "CREATE TABLE IF NOT EXISTS comaker_requests ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, loan_id INTEGER NOT NULL, loan_number TEXT NOT NULL,"
        "  borrower_id INTEGER NOT NULL, borrower_name TEXT NOT NULL, comaker_id INTEGER NOT NULL, comaker_name TEXT NOT NULL,"
        "  guaranteed_amount REAL NOT NULL, status TEXT NOT NULL DEFAULT 'pending', note TEXT NOT NULL DEFAULT '');"
        "CREATE TABLE IF NOT EXISTS store_products ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, sku TEXT UNIQUE NOT NULL, name TEXT NOT NULL, category TEXT NOT NULL,"
        "  retail_price REAL NOT NULL, member_price REAL NOT NULL, stock INTEGER NOT NULL DEFAULT 0,"
        "  appliance_eligible INTEGER NOT NULL DEFAULT 0, warranty_months INTEGER NOT NULL DEFAULT 0, description TEXT NOT NULL DEFAULT '');"
        "CREATE TABLE IF NOT EXISTS store_orders ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, order_number TEXT UNIQUE NOT NULL, member_id INTEGER NOT NULL, member_name TEXT NOT NULL,"
        "  product_id INTEGER NOT NULL, product_name TEXT NOT NULL, qty INTEGER NOT NULL, total_amount REAL NOT NULL,"
        "  pay_method TEXT NOT NULL DEFAULT 'savings', status TEXT NOT NULL DEFAULT 'pending', created_at TEXT NOT NULL);"
        "CREATE TABLE IF NOT EXISTS raffles ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, code TEXT UNIQUE NOT NULL, title TEXT NOT NULL, prize TEXT NOT NULL,"
        "  ticket_price REAL NOT NULL, max_tickets INTEGER NOT NULL, draw_date TEXT NOT NULL,"
        "  status TEXT NOT NULL DEFAULT 'open', winner_name TEXT NOT NULL DEFAULT '', winning_ticket TEXT NOT NULL DEFAULT '');"
        "CREATE TABLE IF NOT EXISTS raffle_tickets ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, raffle_id INTEGER NOT NULL, member_id INTEGER NOT NULL,"
        "  member_name TEXT NOT NULL, ticket_code TEXT NOT NULL);"
        "CREATE TABLE IF NOT EXISTS board_resolutions ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, code TEXT UNIQUE NOT NULL, title TEXT NOT NULL, summary TEXT NOT NULL,"
        "  proposed_by TEXT NOT NULL, status TEXT NOT NULL DEFAULT 'open', created_at TEXT NOT NULL);"
        "CREATE TABLE IF NOT EXISTS board_votes ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, resolution_id INTEGER NOT NULL, member_id INTEGER NOT NULL,"
        "  member_name TEXT NOT NULL, vote TEXT NOT NULL);"
        "CREATE TABLE IF NOT EXISTS loan_votes ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, loan_id INTEGER NOT NULL, member_id INTEGER NOT NULL,"
        "  member_name TEXT NOT NULL, vote TEXT NOT NULL, note TEXT NOT NULL DEFAULT '');"
        "CREATE TABLE IF NOT EXISTS petty_cash ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, voucher_no TEXT UNIQUE NOT NULL, kind TEXT NOT NULL, category TEXT NOT NULL,"
        "  amount REAL NOT NULL, payee TEXT NOT NULL, purpose TEXT NOT NULL, recorded_by TEXT NOT NULL, created_at TEXT NOT NULL);"
        "CREATE TABLE IF NOT EXISTS transactions ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, member_id INTEGER NOT NULL, reference TEXT NOT NULL,"
        "  account_type TEXT NOT NULL, kind TEXT NOT NULL, amount REAL NOT NULL, note TEXT NOT NULL, created_at TEXT NOT NULL);"
        "CREATE TABLE IF NOT EXISTS audit_logs ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, actor_name TEXT NOT NULL, action TEXT NOT NULL, detail TEXT NOT NULL, created_at TEXT NOT NULL);",
        NULL);

    seed_coop_if_empty(app);

    if (app->perms) {
        lyn_perms_define_perm(app->perms, "coop.member", "Members", "Own savings, loans, orders and raffle tickets");
        lyn_perms_define_perm(app->perms, "coop.manage", "Staff",   "Approvals, employees, petty cash, orders and raffle draws");
        lyn_perms_define_perm(app->perms, "coop.board",  "Board",   "Vote on loans and resolutions");
        lyn_perms_define_role(app->perms, "chair", "Board Chairperson");
        lyn_perms_define_role(app->perms, "director", "Board Director");
        lyn_perms_define_role(app->perms, "staff", "Cooperative Staff");
        lyn_perms_define_role(app->perms, "member", "Regular Member");
        lyn_perms_grant_role(app->perms, "chair", "*");
        lyn_perms_grant_role(app->perms, "director", "coop.*");
        lyn_perms_grant_role(app->perms, "staff", "coop.manage");
        lyn_perms_grant_role(app->perms, "staff", "coop.member");
        lyn_perms_grant_role(app->perms, "member", "coop.member");
        LynVal *ms = lyn_db_query(app->db, "SELECT id,is_director,board_role,is_employee FROM members WHERE status='active'", NULL);
        for (size_t i = 0; i < lyn_arr_len(ms); i++) {
            LynVal *m = lyn_arr_get(ms, i);
            char idb[32]; snprintf(idb, sizeof(idb), "%lld", (long long)lyn_obj_get_int(m, "id", 0));
            const char *r = strcmp(lyn_obj_get_str(m, "board_role", ""), "chair") == 0 ? "chair" :
                            (lyn_obj_get_int(m, "is_director", 0) ? "director" :
                            (lyn_obj_get_int(m, "is_employee", 0) ? "staff" : "member"));
            lyn_perms_assign_user_role(app->perms, idb, r);
        }
        lyn_free(ms);
    }

    const char *chs[] = { "coop","loans","savings","store","raffles","board","petty_cash",NULL };
    for (int i = 0; chs[i]; i++) lyn_live_allow_channel(&app->live, chs[i], "auth");
}

/* =========================================================================
 * Member Auth & Formatting Helpers
 * ========================================================================= */

static LynVal *enrich_member(LynVal *row) {
    if (!row) return NULL;
    LynVal *m = lyn_clone(row);
    lyn_obj_del(m, "password_hash");
    bool is_emp = lyn_obj_get_int(row, "is_employee", 0) != 0;
    bool is_dir = lyn_obj_get_int(row, "is_director", 0) != 0;
    double cbu = lyn_obj_get_double(row, "share_capital", 0.0);
    double sav = lyn_obj_get_double(row, "regular_savings", 0.0);
    double td  = lyn_obj_get_double(row, "time_deposit", 0.0);
    lyn_obj_set_bool(m, "isEmployee", is_emp);
    lyn_obj_set_bool(m, "isDirector", is_dir);
    lyn_obj_set_str(m, "memberCode", lyn_obj_get_str(row, "member_code", ""));
    lyn_obj_set_str(m, "staffRole", lyn_obj_get_str(row, "staff_role", "none"));
    lyn_obj_set_str(m, "boardRole", lyn_obj_get_str(row, "board_role", "none"));
    lyn_obj_set_double(m, "shareCapital", cbu);
    lyn_obj_set_double(m, "regularSavings", sav);
    lyn_obj_set_double(m, "timeDeposit", td);
    lyn_obj_set_double(m, "totalSavings", round2(cbu + sav + td));
    lyn_obj_set_int(m, "rewardPoints", lyn_obj_get_int(row, "reward_points", 0));
    lyn_obj_set_str(m, "shareCapitalFmt", lyn_fmt_php(cbu));
    lyn_obj_set_str(m, "regularSavingsFmt", lyn_fmt_php(sav));
    lyn_obj_set_str(m, "timeDepositFmt", lyn_fmt_php(td));
    lyn_obj_set_str(m, "totalSavingsFmt", lyn_fmt_php(cbu + sav + td));
    lyn_obj_set_str(m, "roleLabel", coop_role_label(m));
    return lyn_p(m);
}

const char *coop_role_label(const LynVal *m) {
    if (!m) return "Guest";
    bool dir = lyn_obj_get_bool(m, "isDirector", false) || lyn_obj_get_int(m, "is_director", 0) != 0;
    bool emp = lyn_obj_get_bool(m, "isEmployee", false) || lyn_obj_get_int(m, "is_employee", 0) != 0;
    const char *br = lyn_obj_get_str(m, "boardRole", lyn_obj_get_str(m, "board_role", "none"));
    const char *sr = lyn_obj_get_str(m, "staffRole", lyn_obj_get_str(m, "staff_role", "none"));
    if (dir && emp) return "Board Treasurer & Staff";
    if (dir) {
        if (strcmp(br, "chair") == 0) return "Board Chairperson";
        if (strcmp(br, "treasurer") == 0) return "Board Treasurer";
        return "Board Director";
    }
    if (emp) {
        if (strcmp(sr, "loan_officer") == 0) return "Employee · Loan Officer";
        if (strcmp(sr, "store_clerk") == 0) return "Store Clerk & Petty Cash";
        if (strcmp(sr, "accountant") == 0) return "Employee · Accountant";
        return "Cooperative Employee";
    }
    return strcmp(lyn_obj_get_str(m, "status", ""), "active") == 0 ? "Active Member" : "Pending Approval";
}

bool coop_is_staff(const LynVal *m) {
    return m && (lyn_obj_get_bool(m, "isEmployee", false) || lyn_obj_get_bool(m, "isDirector", false));
}
bool coop_is_director(const LynVal *m) {
    return m && lyn_obj_get_bool(m, "isDirector", false);
}

LynVal *coop_current_member(void) {
    LynVal *u = auth_user();
    if (u) {
        int64_t id = lyn_obj_get_int(u, "id", 0);
        LynVal *fresh = db_query_one("SELECT * FROM members WHERE id=?", lyn_arr1(lyn_int(id)));
        if (fresh) return enrich_member(fresh);
    }
    LynReqCtx *rc = lyn_cur_rc();
    if (!rc || !is_dev()) return NULL;
    LynVal *so = lyn_session_get(&rc->session, "coop_signed_out");
    if (so && lyn_is_truthy(so)) return NULL;
    /* While developing, the demo starts signed in as Elena Santos (Board Chairperson) until Sign Out */
    LynVal *elena = db_query_one("SELECT * FROM members WHERE email='elena@coop.local' LIMIT 1", NULL);
    if (elena) {
        LynVal *m = enrich_member(elena);
        auth_login(m);
        return m;
    }
    return NULL;
}

LynVal *coop_require_active(void) {
    LynVal *m = coop_current_member();
    if (!m) { lyn_throw(401, "Sign in required."); return NULL; }
    if (strcmp(lyn_obj_get_str(m, "status", ""), "active") != 0) { lyn_throw(403, "Membership pending approval."); return NULL; }
    return m;
}

LynVal *coop_sign_in(const char *email, const char *password) {
    if (!email || !*email || !password || strlen(password) < 4) { lyn_throw(422, "Email and password required."); return NULL; }
    LynVal *row = db_query_one("SELECT * FROM members WHERE LOWER(email)=LOWER(?)", lyn_arr1(lyn_str(email)));
    bool ok = lyn_password_verify(password, row ? lyn_obj_get_str(row, "password_hash", "") : "");
    if (!row || !ok) { lyn_throw(401, "Invalid email or password (demo password: coop1234)."); return NULL; }
    LynReqCtx *rc = lyn_cur_rc();
    if (rc) lyn_session_del(&rc->session, "coop_signed_out");
    LynVal *m = enrich_member(row);
    auth_login(m);
    LynVal *res = lyn_obj();
    lyn_obj_set_str(res, "redirect", strcmp(lyn_obj_get_str(m, "status", ""), "active") == 0 ? "/" : "/pending");
    lyn_obj_set(res, "member", lyn_clone(m));
    return res;
}

LynVal *coop_switch_demo(const char *email) {
    LynVal *row = db_query_one("SELECT * FROM members WHERE LOWER(email)=LOWER(?)", lyn_arr1(lyn_str(email ? email : "")));
    if (!row) { lyn_throw(404, "Demo account not found."); return NULL; }
    LynReqCtx *rc = lyn_cur_rc();
    if (rc) lyn_session_del(&rc->session, "coop_signed_out");
    LynVal *m = enrich_member(row);
    auth_login(m);
    LynVal *res = lyn_obj();
    lyn_obj_set_str(res, "redirect", strcmp(lyn_obj_get_str(m, "status", ""), "active") == 0 ? "/" : "/pending");
    return res;
}

bool coop_sign_out(void) {
    auth_logout();
    LynReqCtx *rc = lyn_cur_rc();
    if (rc) lyn_session_set(&rc->session, "coop_signed_out", lyn_bool(true));
    return true;
}

LynVal *coop_sign_up(const char *name, const char *email, const char *phone,
                     const char *dept, const char *address, double pledge, const char *password) {
    if (!name || strlen(name) < 2 || !email || !strchr(email, '@') || !password || strlen(password) < 4) {
        lyn_throw(422, "Name, valid email, and password (min 4 chars) are required.");
        return NULL;
    }
    if (db_query_one("SELECT id FROM members WHERE LOWER(email)=LOWER(?)", lyn_arr1(lyn_str(email)))) {
        lyn_throw(409, "An account with that email already exists.");
        return NULL;
    }
    LynVal *cnt = db_query_one("SELECT COUNT(*) AS n FROM members", NULL);
    int64_t seq = (cnt ? lyn_obj_get_int(cnt, "n", 7) : 7) + 1;
    const char *code = lyn_fmt("COOP-2026-%03lld", (long long)seq);
    char *pw = lyn_password_hash(password);
    LynVal *a = lyn_arr();
    lyn_arr_push(a, lyn_str(code)); lyn_arr_push(a, lyn_str(name)); lyn_arr_push(a, lyn_str(email));
    lyn_arr_push(a, lyn_str(pw)); lyn_arr_push(a, lyn_str(phone ? phone : ""));
    lyn_arr_push(a, lyn_str(dept ? dept : "")); lyn_arr_push(a, lyn_str(address ? address : ""));
    lyn_arr_push(a, lyn_double(pledge >= 500 ? pledge : 5000));
    free(pw);
    db_exec("INSERT INTO members (member_code,name,email,password_hash,phone,department,address,status,pledged_share_capital) VALUES (?,?,?,?,?,?,?,'pending',?)", lyn_p(a));
    int64_t id = db_last_id();
    coop_audit(name, "MEMBER_SIGNUP", lyn_fmt("Submitted membership application (%s, pledged %s)", code, lyn_fmt_php(pledge)));
    LynVal *row = db_query_one("SELECT * FROM members WHERE id=?", lyn_arr1(lyn_int(id)));
    LynVal *m = enrich_member(row);
    LynReqCtx *rc = lyn_cur_rc();
    if (rc) lyn_session_del(&rc->session, "coop_signed_out");
    auth_login(m);
    LynVal *res = lyn_obj();
    lyn_obj_set_str(res, "redirect", "/pending");
    return res;
}

/* =========================================================================
 * Badges, Dashboard, Balances & Savings
 * ========================================================================= */

LynVal *coop_badges(int64_t member_id) {
    LynVal *cm = db_query_one("SELECT COUNT(*) AS n FROM comaker_requests WHERE comaker_id=? AND status='pending'", lyn_arr1(lyn_int(member_id)));
    LynVal *ord = db_query_one("SELECT COUNT(*) AS n FROM store_orders WHERE status='pending'", NULL);
    LynVal *ap1 = db_query_one("SELECT COUNT(*) AS n FROM members WHERE status='pending'", NULL);
    LynVal *ap2 = db_query_one("SELECT COUNT(*) AS n FROM loans WHERE status IN ('pending_staff','awaiting_comakers')", NULL);
    LynVal *bd1 = db_query_one("SELECT COUNT(*) AS n FROM loans WHERE status='pending_board'", NULL);
    LynVal *bd2 = db_query_one("SELECT COUNT(*) AS n FROM board_resolutions WHERE status='open'", NULL);

    LynVal *b = lyn_obj();
    lyn_obj_set_int(b, "pendingCoMaker", cm ? lyn_obj_get_int(cm, "n", 0) : 0);
    lyn_obj_set_int(b, "pendingOrders", ord ? lyn_obj_get_int(ord, "n", 0) : 0);
    lyn_obj_set_int(b, "pendingApprovals", (ap1 ? lyn_obj_get_int(ap1, "n", 0) : 0) + (ap2 ? lyn_obj_get_int(ap2, "n", 0) : 0));
    lyn_obj_set_int(b, "pendingBoard", (bd1 ? lyn_obj_get_int(bd1, "n", 0) : 0) + (bd2 ? lyn_obj_get_int(bd2, "n", 0) : 0));
    return lyn_p(b);
}

LynVal *coop_dashboard_data(int64_t member_id) {
    LynVal *mrow = db_query_one("SELECT * FROM members WHERE id=?", lyn_arr1(lyn_int(member_id)));
    LynVal *member = enrich_member(mrow);
    double tot_sav = lyn_obj_get_double(member, "totalSavings", 0.0);

    LynVal *lb = db_query_one("SELECT COALESCE(SUM(remaining_balance),0) AS s FROM loans WHERE member_id=? AND status='active'", lyn_arr1(lyn_int(member_id)));
    double loan_bal = lb ? lyn_obj_get_double(lb, "s", 0.0) : 0.0;
    LynVal *ce = db_query_one("SELECT COALESCE(SUM(guaranteed_amount),0) AS s FROM comaker_requests WHERE comaker_id=? AND status='accepted'", lyn_arr1(lyn_int(member_id)));
    double cm_exp = ce ? lyn_obj_get_double(ce, "s", 0.0) : 0.0;
    LynVal *tk = db_query_one("SELECT COUNT(*) AS n FROM raffle_tickets WHERE member_id=?", lyn_arr1(lyn_int(member_id)));

    LynVal *cm_list = db_query("SELECT id,loan_id,loan_number,borrower_name,guaranteed_amount FROM comaker_requests WHERE comaker_id=? AND status='pending' ORDER BY id DESC", lyn_arr1(lyn_int(member_id)));
    LynVal *cm_out = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(cm_list); i++) {
        LynVal *r = lyn_arr_get(cm_list, i);
        LynVal *o = lyn_clone(r);
        lyn_obj_set_str(o, "guaranteedFmt", lyn_fmt_php(lyn_obj_get_double(r, "guaranteed_amount", 0.0)));
        lyn_arr_push(cm_out, o);
    }

    LynVal *res_rows = db_query(
        "SELECT r.id,r.code,r.title, (SELECT COUNT(*) FROM board_votes v WHERE v.resolution_id=r.id) AS vote_count "
        "FROM board_resolutions r WHERE r.status='open' ORDER BY r.id DESC", NULL);
    LynVal *tx_rows = db_query("SELECT reference,account_type,kind,amount,note,created_at FROM transactions WHERE member_id=? ORDER BY id DESC LIMIT 8", lyn_arr1(lyn_int(member_id)));
    LynVal *tx_out = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(tx_rows); i++) {
        LynVal *t = lyn_arr_get(tx_rows, i);
        LynVal *o = lyn_clone(t);
        lyn_obj_set_str(o, "amountFmt", lyn_fmt_php(lyn_obj_get_double(t, "amount", 0.0)));
        lyn_arr_push(tx_out, o);
    }
    LynVal *aud = db_query("SELECT actor_name,action,detail,created_at FROM audit_logs ORDER BY id DESC LIMIT 8", NULL);

    LynVal *out = lyn_obj();
    lyn_obj_set(out, "member", lyn_clone(member));
    lyn_obj_set(out, "badges", lyn_clone(coop_badges(member_id)));
    lyn_obj_set_double(out, "loanBalance", loan_bal);
    lyn_obj_set_str(out, "loanBalanceFmt", lyn_fmt_php(loan_bal));
    lyn_obj_set_str(out, "netEquityFmt", lyn_fmt_php(tot_sav - loan_bal));
    lyn_obj_set_str(out, "coMakerExposureFmt", lyn_fmt_php(cm_exp));
    lyn_obj_set_int(out, "pendingCoMakerCount", (int64_t)lyn_arr_len(cm_out));
    lyn_obj_set_int(out, "myTicketCount", tk ? lyn_obj_get_int(tk, "n", 0) : 0);
    lyn_obj_set(out, "pendingCoMakerList", cm_out);
    lyn_obj_set(out, "openResolutions", lyn_clone(res_rows));
    lyn_obj_set(out, "recentTxns", tx_out);
    lyn_obj_set(out, "recentAudit", lyn_clone(aud));
    return lyn_p(out);
}

LynVal *coop_balances_data(int64_t member_id) {
    LynVal *d = coop_dashboard_data(member_id);
    LynVal *txs = db_query("SELECT id,reference,account_type,kind,amount,note,created_at FROM transactions WHERE member_id=? ORDER BY id DESC LIMIT 50", lyn_arr1(lyn_int(member_id)));
    LynVal *tx_out = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(txs); i++) {
        LynVal *t = lyn_arr_get(txs, i);
        LynVal *o = lyn_clone(t);
        lyn_obj_set_str(o, "amountFmt", lyn_fmt_php(lyn_obj_get_double(t, "amount", 0.0)));
        lyn_arr_push(tx_out, o);
    }
    lyn_obj_set(d, "allTxns", tx_out);
    return d;
}

LynVal *coop_savings_tx(const char *kind, const char *account_type, double amount, const char *note) {
    LynVal *m = coop_require_active();
    if (!m) return NULL;
    if (amount <= 0.0 || amount > 5000000.0) { lyn_throw(422, "Enter a valid positive amount."); return NULL; }
    if (strcmp(account_type, "regularSavings") != 0 && strcmp(account_type, "shareCapital") != 0 &&
        strcmp(account_type, "timeDeposit") != 0) {
        lyn_throw(422, "Unknown account type."); return NULL;
    }
    amount = round2(amount);
    int64_t mid = lyn_obj_get_int(m, "id", 0);
    double cbu = lyn_obj_get_double(m, "shareCapital", 0.0);
    double sav = lyn_obj_get_double(m, "regularSavings", 0.0);
    double td  = lyn_obj_get_double(m, "timeDeposit", 0.0);

    if (strcmp(kind, "deposit") == 0) {
        if (strcmp(account_type, "shareCapital") == 0) cbu = round2(cbu + amount);
        else if (strcmp(account_type, "timeDeposit") == 0) td = round2(td + amount);
        else sav = round2(sav + amount);
        coop_add_txn(mid, account_type, "deposit", amount, *note ? note : "Member deposit");
    } else if (strcmp(kind, "withdraw") == 0) {
        if (strcmp(account_type, "shareCapital") == 0) { lyn_throw(422, "Share Capital (CBU) cannot be withdrawn while active."); return NULL; }
        if (strcmp(account_type, "timeDeposit") == 0) {
            if (td < amount) { lyn_throw(422, "Insufficient Time Deposit balance."); return NULL; }
            td = round2(td - amount);
        } else {
            if (sav < amount) { lyn_throw(422, "Insufficient Regular Savings balance."); return NULL; }
            sav = round2(sav - amount);
        }
        coop_add_txn(mid, account_type, "withdraw", -amount, *note ? note : "Member withdrawal");
    } else if (strcmp(kind, "transfer_to_cbu") == 0) {
        if (sav < amount) { lyn_throw(422, "Insufficient Regular Savings balance for CBU transfer."); return NULL; }
        sav = round2(sav - amount);
        cbu = round2(cbu + amount);
        coop_add_txn(mid, "shareCapital", "transfer", amount, *note ? note : "Transferred from Regular Savings to CBU");
    } else {
        lyn_throw(422, "Unknown savings operation."); return NULL;
    }

    db_exec("UPDATE members SET share_capital=?, regular_savings=?, time_deposit=? WHERE id=?",
            lyn_arr4(lyn_double(cbu), lyn_double(sav), lyn_double(td), lyn_int(mid)));
    coop_audit(lyn_obj_get_str(m, "name", "Member"), "SAVINGS_TX",
        lyn_fmt("%s %s on %s", kind, lyn_fmt_php(amount), account_type));
    live_emit("savings", lyn_p(lyn_obj()));
    return coop_balances_data(mid);
}

/* =========================================================================
 * Loans, Co-Makers & Appliances
 * ========================================================================= */

LynVal *coop_loans_data(int64_t member_id) {
    LynVal *configs = db_query("SELECT * FROM loan_configs ORDER BY id ASC", NULL);
    LynVal *my_loans = db_query("SELECT * FROM loans WHERE member_id=? ORDER BY id DESC", lyn_arr1(lyn_int(member_id)));
    LynVal *ml_out = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(my_loans); i++) {
        LynVal *l = lyn_arr_get(my_loans, i);
        LynVal *o = lyn_clone(l);
        lyn_obj_set_str(o, "principalFmt", lyn_fmt_php(lyn_obj_get_double(l, "principal", 0.0)));
        lyn_obj_set_str(o, "monthlyFmt", lyn_fmt_php(lyn_obj_get_double(l, "monthly_payment", 0.0)));
        lyn_obj_set_str(o, "remainingFmt", lyn_fmt_php(lyn_obj_get_double(l, "remaining_balance", 0.0)));
        lyn_arr_push(ml_out, o);
    }
    LynVal *cm_reqs = db_query("SELECT * FROM comaker_requests WHERE comaker_id=? ORDER BY id DESC", lyn_arr1(lyn_int(member_id)));
    LynVal *cm_out = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(cm_reqs); i++) {
        LynVal *r = lyn_arr_get(cm_reqs, i);
        LynVal *o = lyn_clone(r);
        lyn_obj_set_str(o, "guaranteedFmt", lyn_fmt_php(lyn_obj_get_double(r, "guaranteed_amount", 0.0)));
        lyn_arr_push(cm_out, o);
    }
    LynVal *others = db_query("SELECT id,name,member_code,share_capital FROM members WHERE status='active' AND id!=? ORDER BY name ASC", lyn_arr1(lyn_int(member_id)));
    LynVal *appliances = db_query("SELECT * FROM store_products WHERE appliance_eligible=1 ORDER BY id ASC", NULL);
    LynVal *app_out = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(appliances); i++) {
        LynVal *p = lyn_arr_get(appliances, i);
        LynVal *o = lyn_clone(p);
        lyn_obj_set_str(o, "retailFmt", lyn_fmt_php(lyn_obj_get_double(p, "retail_price", 0.0)));
        lyn_obj_set_str(o, "memberFmt", lyn_fmt_php(lyn_obj_get_double(p, "member_price", 0.0)));
        lyn_arr_push(app_out, o);
    }

    LynVal *out = lyn_obj();
    lyn_obj_set(out, "configs", lyn_clone(configs));
    lyn_obj_set(out, "myLoans", ml_out);
    lyn_obj_set(out, "coMakerRequests", cm_out);
    lyn_obj_set(out, "eligibleCoMakers", lyn_clone(others));
    lyn_obj_set(out, "appliances", app_out);
    return lyn_p(out);
}

LynVal *coop_apply_loan(int64_t config_id, double principal, int64_t term_months,
                        const char *purpose, int64_t comaker1, int64_t comaker2,
                        int64_t appliance_id, double down_payment) {
    LynVal *m = coop_require_active();
    if (!m) return NULL;
    LynVal *cfg = db_query_one("SELECT * FROM loan_configs WHERE id=?", lyn_arr1(lyn_int(config_id)));
    if (!cfg) { lyn_throw(404, "Loan product not found."); return NULL; }

    const char *app_name = "";
    int is_app = lyn_obj_get_int(cfg, "is_appliance", 0) != 0 ? 1 : 0;
    if (appliance_id > 0) {
        LynVal *ap = db_query_one("SELECT name,member_price FROM store_products WHERE id=?", lyn_arr1(lyn_int(appliance_id)));
        if (!ap) { lyn_throw(404, "Appliance not found."); return NULL; }
        app_name = lyn_obj_get_str(ap, "name", "");
        double mprice = lyn_obj_get_double(ap, "member_price", 0.0);
        if (down_payment < 0) down_payment = 0;
        principal = round2(mprice - down_payment);
        is_app = 1;
    }

    double min_a = lyn_obj_get_double(cfg, "min_amount", 2000.0);
    double max_a = lyn_obj_get_double(cfg, "max_amount", 150000.0);
    if (principal < min_a || principal > max_a) {
        lyn_throw(422, lyn_fmt("Loan amount must be between %s and %s.", lyn_fmt_php(min_a), lyn_fmt_php(max_a)));
        return NULL;
    }
    int64_t min_t = lyn_obj_get_int(cfg, "min_term_months", 3);
    int64_t max_t = lyn_obj_get_int(cfg, "max_term_months", 24);
    if (term_months < min_t || term_months > max_t) {
        lyn_throw(422, lyn_fmt("Term must be between %lld and %lld months.", (long long)min_t, (long long)max_t));
        return NULL;
    }

    double monthly = 0, tot_int = 0, tot_pay = 0, fee = 0, net = 0;
    calc_loan_terms(principal, lyn_obj_get_double(cfg, "interest_rate_annual", 10.0), term_months,
                    lyn_obj_get_str(cfg, "interest_method", "diminishing"),
                    lyn_obj_get_double(cfg, "processing_fee_pct", 1.5),
                    &monthly, &tot_int, &tot_pay, &fee, &net);

    LynVal *cnt = db_query_one("SELECT COUNT(*) AS n FROM loans", NULL);
    const char *lnum = lyn_fmt("LN-2026-%04lld", (long long)((cnt ? lyn_obj_get_int(cnt, "n", 0) : 0) + 1));
    char dt[16]; today_iso(dt);
    int64_t mid = lyn_obj_get_int(m, "id", 0);
    const char *mname = lyn_obj_get_str(m, "name", "Member");
    bool has_cm = (comaker1 > 0 || comaker2 > 0);
    const char *status = has_cm ? "awaiting_comakers" : "pending_staff";

    LynVal *a = lyn_arr();
    lyn_arr_push(a, lyn_str(lnum)); lyn_arr_push(a, lyn_int(mid)); lyn_arr_push(a, lyn_int(config_id));
    lyn_arr_push(a, lyn_str(lyn_obj_get_str(cfg, "code", "REG")));
    lyn_arr_push(a, lyn_str(lyn_obj_get_str(cfg, "name", "Loan")));
    lyn_arr_push(a, lyn_int(is_app)); lyn_arr_push(a, lyn_str(app_name));
    lyn_arr_push(a, lyn_double(principal)); lyn_arr_push(a, lyn_int(term_months));
    lyn_arr_push(a, lyn_double(lyn_obj_get_double(cfg, "interest_rate_annual", 10.0)));
    lyn_arr_push(a, lyn_str(lyn_obj_get_str(cfg, "interest_method", "diminishing")));
    lyn_arr_push(a, lyn_double(fee)); lyn_arr_push(a, lyn_double(net));
    lyn_arr_push(a, lyn_double(monthly)); lyn_arr_push(a, lyn_double(tot_int));
    lyn_arr_push(a, lyn_double(tot_pay)); lyn_arr_push(a, lyn_double(tot_pay));
    lyn_arr_push(a, lyn_str(purpose && *purpose ? purpose : (*app_name ? app_name : "Member loan")));
    lyn_arr_push(a, lyn_str(status)); lyn_arr_push(a, lyn_str(dt));
    db_exec("INSERT INTO loans (loan_number,member_id,config_id,config_code,config_name,is_appliance,appliance_name,"
            "principal,term_months,interest_rate_annual,interest_method,processing_fee,net_proceeds,monthly_payment,"
            "total_interest,total_payable,remaining_balance,paid_months,purpose,status,staff_reviewed_by,created_at) "
            "VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,0,?,?,'',?)", lyn_p(a));
    int64_t lid = db_last_id();

    int64_t cms[2] = { comaker1, comaker2 };
    int ncm = (comaker1 > 0 ? 1 : 0) + (comaker2 > 0 && comaker2 != comaker1 ? 1 : 0);
    double share = ncm > 0 ? round2(principal / (double)ncm) : 0.0;
    for (int i = 0; i < 2; i++) {
        if (cms[i] <= 0 || (i == 1 && cms[1] == cms[0])) continue;
        LynVal *cm = db_query_one("SELECT name FROM members WHERE id=?", lyn_arr1(lyn_int(cms[i])));
        if (!cm) continue;
        db_exec("INSERT INTO comaker_requests (loan_id,loan_number,borrower_id,borrower_name,comaker_id,comaker_name,guaranteed_amount,status,note) VALUES (?,?,?,?,?,?,?,'pending','')",
                lyn_arr7(lyn_int(lid), lyn_str(lnum), lyn_int(mid), lyn_str(mname), lyn_int(cms[i]),
                         lyn_str(lyn_obj_get_str(cm, "name", "Member")), lyn_double(share)));
    }

    coop_audit(mname, "LOAN_APPLIED", lyn_fmt("Applied for %s (%s, %lld mos)", lnum, lyn_fmt_php(principal), (long long)term_months));
    live_emit("loans", lyn_p(lyn_obj()));
    LynVal *res = lyn_obj();
    lyn_obj_set_bool(res, "ok", true);
    lyn_obj_set_str(res, "loanNumber", lnum);
    return lyn_p(res);
}

LynVal *coop_respond_comaker(int64_t req_id, const char *decision, const char *note) {
    LynVal *m = coop_require_active();
    if (!m) return NULL;
    int64_t mid = lyn_obj_get_int(m, "id", 0);
    LynVal *req = db_query_one("SELECT * FROM comaker_requests WHERE id=? AND comaker_id=?", lyn_arr2(lyn_int(req_id), lyn_int(mid)));
    if (!req) { lyn_throw(404, "Co-maker request not found."); return NULL; }
    bool acc = strcmp(decision, "accept") == 0;
    db_exec("UPDATE comaker_requests SET status=?, note=? WHERE id=?",
            lyn_arr3(lyn_str(acc ? "accepted" : "declined"), lyn_str(note ? note : ""), lyn_int(req_id)));
    int64_t lid = lyn_obj_get_int(req, "loan_id", 0);
    if (!acc) {
        db_exec("UPDATE loans SET status='rejected' WHERE id=? AND status='awaiting_comakers'", lyn_arr1(lyn_int(lid)));
    } else {
        LynVal *rem = db_query_one("SELECT COUNT(*) AS n FROM comaker_requests WHERE loan_id=? AND status!='accepted'", lyn_arr1(lyn_int(lid)));
        if (rem && lyn_obj_get_int(rem, "n", 0) == 0) {
            db_exec("UPDATE loans SET status='pending_staff' WHERE id=? AND status='awaiting_comakers'", lyn_arr1(lyn_int(lid)));
        }
    }
    coop_audit(lyn_obj_get_str(m, "name", "Member"), "COMAKER_RESPONSE",
        lyn_fmt("%s co-maker guarantee for %s", acc ? "Accepted" : "Declined", lyn_obj_get_str(req, "loan_number", "")));
    live_emit("loans", lyn_p(lyn_obj()));
    LynVal *res = lyn_obj(); lyn_obj_set_bool(res, "ok", true);
    return lyn_p(res);
}

LynVal *coop_pay_installment(int64_t loan_id) {
    LynVal *m = coop_require_active();
    if (!m) return NULL;
    int64_t mid = lyn_obj_get_int(m, "id", 0);
    LynVal *l = db_query_one("SELECT * FROM loans WHERE id=? AND member_id=? AND status='active'", lyn_arr2(lyn_int(loan_id), lyn_int(mid)));
    if (!l) { lyn_throw(404, "Active loan not found."); return NULL; }
    double pay = lyn_obj_get_double(l, "monthly_payment", 0.0);
    double rem = lyn_obj_get_double(l, "remaining_balance", 0.0);
    if (pay > rem) pay = rem;
    double sav = lyn_obj_get_double(m, "regularSavings", 0.0);
    if (sav < pay) { lyn_throw(422, "Insufficient Regular Savings to pay installment."); return NULL; }

    double new_rem = round2(rem - pay); if (new_rem < 0.01) new_rem = 0.0;
    int64_t paid_m = lyn_obj_get_int(l, "paid_months", 0) + 1;
    const char *nst = new_rem <= 0.0 ? "paid" : "active";
    db_exec("UPDATE loans SET remaining_balance=?, paid_months=?, status=? WHERE id=?",
            lyn_arr4(lyn_double(new_rem), lyn_int(paid_m), lyn_str(nst), lyn_int(loan_id)));
    db_exec("UPDATE members SET regular_savings=? WHERE id=?", lyn_arr2(lyn_double(round2(sav - pay)), lyn_int(mid)));
    coop_add_txn(mid, "loan", "payment", -pay, lyn_fmt("Installment #%lld for %s", (long long)paid_m, lyn_obj_get_str(l, "loan_number", "")));
    coop_audit(lyn_obj_get_str(m, "name", "Member"), "LOAN_PAYMENT",
        lyn_fmt("Paid %s installment #%lld on %s", lyn_fmt_php(pay), (long long)paid_m, lyn_obj_get_str(l, "loan_number", "")));
    live_emit("loans", lyn_p(lyn_obj()));
    LynVal *res = lyn_obj(); lyn_obj_set_bool(res, "ok", true); lyn_obj_set_double(res, "remaining", new_rem);
    return lyn_p(res);
}

/* =========================================================================
 * Store, Raffles, Approvals, Employees, Board & Petty Cash
 * ========================================================================= */

LynVal *coop_store_data(int64_t member_id) {
    LynVal *prods = db_query("SELECT * FROM store_products ORDER BY id ASC", NULL);
    LynVal *pout = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(prods); i++) {
        LynVal *p = lyn_arr_get(prods, i);
        LynVal *o = lyn_clone(p);
        lyn_obj_set_str(o, "retailFmt", lyn_fmt_php(lyn_obj_get_double(p, "retail_price", 0.0)));
        lyn_obj_set_str(o, "memberFmt", lyn_fmt_php(lyn_obj_get_double(p, "member_price", 0.0)));
        lyn_arr_push(pout, o);
    }
    LynVal *m = coop_current_member();
    bool staff = coop_is_staff(m);
    LynVal *ords = staff
        ? db_query("SELECT * FROM store_orders ORDER BY id DESC LIMIT 30", NULL)
        : db_query("SELECT * FROM store_orders WHERE member_id=? ORDER BY id DESC LIMIT 30", lyn_arr1(lyn_int(member_id)));
    LynVal *oout = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(ords); i++) {
        LynVal *r = lyn_arr_get(ords, i);
        LynVal *o = lyn_clone(r);
        lyn_obj_set_str(o, "totalFmt", lyn_fmt_php(lyn_obj_get_double(r, "total_amount", 0.0)));
        lyn_arr_push(oout, o);
    }
    LynVal *out = lyn_obj();
    lyn_obj_set(out, "products", pout);
    lyn_obj_set(out, "orders", oout);
    return lyn_p(out);
}

LynVal *coop_place_order(int64_t product_id, int64_t qty, const char *pay_method, const char *notes) {
    (void)notes;
    LynVal *m = coop_require_active();
    if (!m) return NULL;
    if (qty < 1 || qty > 20) { lyn_throw(422, "Quantity must be between 1 and 20."); return NULL; }
    LynVal *p = db_query_one("SELECT * FROM store_products WHERE id=?", lyn_arr1(lyn_int(product_id)));
    if (!p) { lyn_throw(404, "Product not found."); return NULL; }
    int64_t stock = lyn_obj_get_int(p, "stock", 0);
    if (stock < qty) { lyn_throw(422, "Not enough stock available."); return NULL; }
    double total = round2(lyn_obj_get_double(p, "member_price", 0.0) * (double)qty);
    int64_t mid = lyn_obj_get_int(m, "id", 0);
    const char *pm = (pay_method && *pay_method) ? pay_method : "savings";
    if (strcmp(pm, "savings") == 0) {
        double sav = lyn_obj_get_double(m, "regularSavings", 0.0);
        if (sav < total) { lyn_throw(422, "Insufficient Regular Savings balance."); return NULL; }
        int64_t pts = lyn_obj_get_int(m, "rewardPoints", 0) + (int64_t)(total / 100.0);
        db_exec("UPDATE members SET regular_savings=?, reward_points=? WHERE id=?",
                lyn_arr3(lyn_double(round2(sav - total)), lyn_int(pts), lyn_int(mid)));
    }
    db_exec("UPDATE store_products SET stock=stock-? WHERE id=?", lyn_arr2(lyn_int(qty), lyn_int(product_id)));
    LynVal *cnt = db_query_one("SELECT COUNT(*) AS n FROM store_orders", NULL);
    const char *onum = lyn_fmt("ORD-2026-%03lld", (long long)((cnt ? lyn_obj_get_int(cnt, "n", 0) : 0) + 1));
    char dt[16]; today_iso(dt);
    LynVal *a = lyn_arr();
    lyn_arr_push(a, lyn_str(onum)); lyn_arr_push(a, lyn_int(mid));
    lyn_arr_push(a, lyn_str(lyn_obj_get_str(m, "name", "Member")));
    lyn_arr_push(a, lyn_int(product_id)); lyn_arr_push(a, lyn_str(lyn_obj_get_str(p, "name", "")));
    lyn_arr_push(a, lyn_int(qty)); lyn_arr_push(a, lyn_double(total));
    lyn_arr_push(a, lyn_str(pm)); lyn_arr_push(a, lyn_str(dt));
    db_exec("INSERT INTO store_orders (order_number,member_id,member_name,product_id,product_name,qty,total_amount,pay_method,status,created_at) VALUES (?,?,?,?,?,?,?,?,'pending',?)", lyn_p(a));
    if (strcmp(pm, "savings") == 0) coop_add_txn(mid, "regularSavings", "purchase", -total, lyn_fmt("Coop Mart Order %s", onum));
    coop_audit(lyn_obj_get_str(m, "name", "Member"), "STORE_ORDER", lyn_fmt("Ordered %lldx %s (%s)", (long long)qty, lyn_obj_get_str(p, "name", ""), lyn_fmt_php(total)));
    live_emit("store", lyn_p(lyn_obj()));
    LynVal *res = lyn_obj(); lyn_obj_set_bool(res, "ok", true); lyn_obj_set_str(res, "orderNumber", onum);
    return lyn_p(res);
}

LynVal *coop_update_order_status(int64_t order_id, const char *status) {
    LynVal *m = coop_require_active();
    if (!m || !coop_is_staff(m)) { lyn_throw(403, "Staff access required."); return NULL; }
    db_exec("UPDATE store_orders SET status=? WHERE id=?", lyn_arr2(lyn_str(status ? status : "completed"), lyn_int(order_id)));
    coop_audit(lyn_obj_get_str(m, "name", "Staff"), "ORDER_STATUS", lyn_fmt("Updated order #%lld to %s", (long long)order_id, status));
    live_emit("store", lyn_p(lyn_obj()));
    LynVal *res = lyn_obj(); lyn_obj_set_bool(res, "ok", true);
    return lyn_p(res);
}

LynVal *coop_raffles_data(int64_t member_id) {
    LynVal *rafs = db_query("SELECT * FROM raffles ORDER BY id ASC", NULL);
    LynVal *rout = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(rafs); i++) {
        LynVal *r = lyn_arr_get(rafs, i);
        int64_t rid = lyn_obj_get_int(r, "id", 0);
        LynVal *tc = db_query_one("SELECT COUNT(*) AS n FROM raffle_tickets WHERE raffle_id=?", lyn_arr1(lyn_int(rid)));
        LynVal *mc = db_query_one("SELECT COUNT(*) AS n FROM raffle_tickets WHERE raffle_id=? AND member_id=?", lyn_arr2(lyn_int(rid), lyn_int(member_id)));
        LynVal *o = lyn_clone(r);
        lyn_obj_set_str(o, "priceFmt", lyn_fmt_php(lyn_obj_get_double(r, "ticket_price", 0.0)));
        lyn_obj_set_int(o, "soldCount", tc ? lyn_obj_get_int(tc, "n", 0) : 0);
        lyn_obj_set_int(o, "myTickets", mc ? lyn_obj_get_int(mc, "n", 0) : 0);
        lyn_arr_push(rout, o);
    }
    LynVal *tks = db_query("SELECT t.ticket_code, r.title AS raffle_title, r.draw_date FROM raffle_tickets t JOIN raffles r ON r.id=t.raffle_id WHERE t.member_id=? ORDER BY t.id DESC", lyn_arr1(lyn_int(member_id)));
    LynVal *out = lyn_obj();
    lyn_obj_set(out, "raffles", rout);
    lyn_obj_set(out, "myTickets", lyn_clone(tks));
    return lyn_p(out);
}

LynVal *coop_buy_tickets(int64_t raffle_id, int64_t qty) {
    LynVal *m = coop_require_active();
    if (!m) return NULL;
    if (qty < 1 || qty > 10) { lyn_throw(422, "Buy between 1 and 10 tickets."); return NULL; }
    LynVal *r = db_query_one("SELECT * FROM raffles WHERE id=? AND status='open'", lyn_arr1(lyn_int(raffle_id)));
    if (!r) { lyn_throw(404, "Open raffle not found."); return NULL; }
    double cost = round2(lyn_obj_get_double(r, "ticket_price", 100.0) * (double)qty);
    double sav = lyn_obj_get_double(m, "regularSavings", 0.0);
    if (sav < cost) { lyn_throw(422, "Insufficient Regular Savings."); return NULL; }
    int64_t mid = lyn_obj_get_int(m, "id", 0);
    db_exec("UPDATE members SET regular_savings=? WHERE id=?", lyn_arr2(lyn_double(round2(sav - cost)), lyn_int(mid)));
    LynVal *sc = db_query_one("SELECT COUNT(*) AS n FROM raffle_tickets WHERE raffle_id=?", lyn_arr1(lyn_int(raffle_id)));
    int64_t base = sc ? lyn_obj_get_int(sc, "n", 0) : 0;
    const char *rcode = lyn_obj_get_str(r, "code", "RAF");
    for (int64_t i = 1; i <= qty; i++) {
        db_exec("INSERT INTO raffle_tickets (raffle_id,member_id,member_name,ticket_code) VALUES (?,?,?,?)",
                lyn_arr4(lyn_int(raffle_id), lyn_int(mid), lyn_str(lyn_obj_get_str(m, "name", "Member")),
                         lyn_str(lyn_fmt("%s-%03lld", rcode, (long long)(base + i)))));
    }
    coop_add_txn(mid, "regularSavings", "raffle", -cost, lyn_fmt("Bought %lld ticket(s) for %s", (long long)qty, rcode));
    coop_audit(lyn_obj_get_str(m, "name", "Member"), "RAFFLE_TICKETS", lyn_fmt("Purchased %lld ticket(s) for %s", (long long)qty, rcode));
    live_emit("raffles", lyn_p(lyn_obj()));
    LynVal *res = lyn_obj(); lyn_obj_set_bool(res, "ok", true);
    return lyn_p(res);
}

LynVal *coop_draw_raffle(int64_t raffle_id) {
    LynVal *m = coop_require_active();
    if (!m || !coop_is_staff(m)) { lyn_throw(403, "Staff or Board access required to draw winner."); return NULL; }
    LynVal *tks = db_query("SELECT t.member_name,t.ticket_code FROM raffle_tickets t JOIN raffles r ON r.id=t.raffle_id WHERE t.raffle_id=? AND r.status='open'", lyn_arr1(lyn_int(raffle_id)));
    if (lyn_arr_len(tks) == 0) { lyn_throw(422, "No open raffle with sold tickets."); return NULL; }
    uint32_t rnd = 0; lyn_random_bytes((uint8_t *)&rnd, sizeof(rnd));
    LynVal *win = lyn_arr_get(tks, rnd % lyn_arr_len(tks));
    const char *wname = lyn_obj_get_str(win, "member_name", "Member");
    const char *wcode = lyn_obj_get_str(win, "ticket_code", "");
    db_exec("UPDATE raffles SET status='drawn', winner_name=?, winning_ticket=? WHERE id=?",
            lyn_arr3(lyn_str(wname), lyn_str(wcode), lyn_int(raffle_id)));
    coop_audit(lyn_obj_get_str(m, "name", "Staff"), "RAFFLE_DRAW", lyn_fmt("Drew winner %s (%s)", wname, wcode));
    live_emit("raffles", lyn_p(lyn_obj()));
    LynVal *res = lyn_obj(); lyn_obj_set_str(res, "winner", wname); lyn_obj_set_str(res, "ticket", wcode);
    return lyn_p(res);
}

LynVal *coop_approvals_data(void) {
    LynVal *pm = db_query("SELECT id,member_code,name,email,department,pledged_share_capital FROM members WHERE status='pending' ORDER BY id ASC", NULL);
    LynVal *pm_out = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(pm); i++) {
        LynVal *r = lyn_arr_get(pm, i);
        LynVal *o = lyn_clone(r);
        lyn_obj_set_str(o, "pledgeFmt", lyn_fmt_php(lyn_obj_get_double(r, "pledged_share_capital", 0.0)));
        lyn_arr_push(pm_out, o);
    }
    LynVal *pl = db_query("SELECT l.*, m.name AS member_name FROM loans l JOIN members m ON m.id=l.member_id WHERE l.status IN ('pending_staff','awaiting_comakers','pending_board') ORDER BY l.id DESC", NULL);
    LynVal *pl_out = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(pl); i++) {
        LynVal *r = lyn_arr_get(pl, i);
        LynVal *o = lyn_clone(r);
        lyn_obj_set_str(o, "principalFmt", lyn_fmt_php(lyn_obj_get_double(r, "principal", 0.0)));
        lyn_arr_push(pl_out, o);
    }
    LynVal *out = lyn_obj();
    lyn_obj_set(out, "pendingMembers", pm_out);
    lyn_obj_set(out, "pendingLoans", pl_out);
    return lyn_p(out);
}

LynVal *coop_review_member(int64_t member_id, const char *decision) {
    LynVal *m = coop_require_active();
    if (!m || !coop_is_staff(m)) { lyn_throw(403, "Staff or Board access required."); return NULL; }
    LynVal *tgt = db_query_one("SELECT name,pledged_share_capital FROM members WHERE id=? AND status='pending'", lyn_arr1(lyn_int(member_id)));
    if (!tgt) { lyn_throw(404, "No pending applicant with this number."); return NULL; }
    bool app = strcmp(decision, "approve") == 0;
    if (app) {
        double p = lyn_obj_get_double(tgt, "pledged_share_capital", 5000.0);
        db_exec("UPDATE members SET status='active', share_capital=share_capital+? WHERE id=?", lyn_arr2(lyn_double(p), lyn_int(member_id)));
        lyn_perms_assign_user_role(lyn_cur_rc()->app->perms, lyn_fmt("%lld", (long long)member_id), "member");
        coop_add_txn(member_id, "shareCapital", "deposit", p, "Initial Share Capital (CBU) upon approval");
    } else {
        db_exec("UPDATE members SET status='rejected' WHERE id=?", lyn_arr1(lyn_int(member_id)));
    }
    coop_audit(lyn_obj_get_str(m, "name", "Staff"), "MEMBER_REVIEW",
        lyn_fmt("%s membership for %s", app ? "Approved" : "Rejected", lyn_obj_get_str(tgt, "name", "")));
    live_emit("coop", lyn_p(lyn_obj()));
    LynVal *res = lyn_obj(); lyn_obj_set_bool(res, "ok", true);
    return lyn_p(res);
}

LynVal *coop_review_loan(int64_t loan_id, const char *decision, const char *reason) {
    (void)reason;
    LynVal *m = coop_require_active();
    if (!m || !coop_is_staff(m)) { lyn_throw(403, "Staff or Board access required."); return NULL; }
    LynVal *l = db_query_one("SELECT * FROM loans WHERE id=?", lyn_arr1(lyn_int(loan_id)));
    if (!l) { lyn_throw(404, "Loan not found."); return NULL; }
    const char *was = lyn_obj_get_str(l, "status", "");
    bool at_board = strcmp(was, "pending_board") == 0;
    if (!at_board && strcmp(was, "pending_staff") != 0 && strcmp(was, "awaiting_comakers") != 0) { lyn_throw(409, "This loan has been decided."); return NULL; }
    if (at_board && !coop_is_director(m)) { lyn_throw(403, "The Board decides about this loan."); return NULL; }
    const char *actor = lyn_obj_get_str(m, "name", "Staff");
    if (strcmp(decision, "reject") == 0) {
        db_exec("UPDATE loans SET status='rejected', staff_reviewed_by=? WHERE id=?", lyn_arr2(lyn_str(actor), lyn_int(loan_id)));
    } else if (strcmp(decision, "endorse") == 0) {
        db_exec("UPDATE loans SET status='pending_board', staff_reviewed_by=? WHERE id=?", lyn_arr2(lyn_str(actor), lyn_int(loan_id)));
    } else if (strcmp(decision, "approve") != 0) {
        lyn_throw(422, "Choose approve, endorse or reject."); return NULL;
    } else {
        /* Approve & Disburse net proceeds to borrower Regular Savings */
        db_exec("UPDATE loans SET status='active', staff_reviewed_by=? WHERE id=?", lyn_arr2(lyn_str(actor), lyn_int(loan_id)));
        int64_t bid = lyn_obj_get_int(l, "member_id", 0);
        double net = lyn_obj_get_double(l, "net_proceeds", 0.0);
        if (lyn_obj_get_int(l, "is_appliance", 0) == 0) {
            db_exec("UPDATE members SET regular_savings=regular_savings+? WHERE id=?", lyn_arr2(lyn_double(net), lyn_int(bid)));
            coop_add_txn(bid, "regularSavings", "disbursement", net, lyn_fmt("Loan proceeds for %s", lyn_obj_get_str(l, "loan_number", "")));
        }
    }
    coop_audit(actor, "LOAN_REVIEW", lyn_fmt("%s loan %s", decision, lyn_obj_get_str(l, "loan_number", "")));
    live_emit("loans", lyn_p(lyn_obj()));
    LynVal *res = lyn_obj(); lyn_obj_set_bool(res, "ok", true);
    return lyn_p(res);
}

LynVal *coop_employees_data(void) {
    LynVal *emps = db_query("SELECT id,member_code,name,email,department,staff_role,monthly_salary,is_director,board_role FROM members WHERE is_employee=1 ORDER BY id ASC", NULL);
    LynVal *eout = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(emps); i++) {
        LynVal *e = lyn_arr_get(emps, i);
        LynVal *o = lyn_clone(e);
        lyn_obj_set_str(o, "salaryFmt", lyn_fmt_php(lyn_obj_get_double(e, "monthly_salary", 0.0)));
        lyn_arr_push(eout, o);
    }
    LynVal *cfgs = db_query("SELECT * FROM loan_configs ORDER BY id ASC", NULL);
    LynVal *cout = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(cfgs); i++) {
        LynVal *c = lyn_arr_get(cfgs, i);
        LynVal *o = lyn_clone(c);
        lyn_obj_set_str(o, "maxFmt", lyn_fmt_php(lyn_obj_get_double(c, "max_amount", 0.0)));
        lyn_arr_push(cout, o);
    }
    LynVal *out = lyn_obj();
    lyn_obj_set(out, "employees", eout);
    lyn_obj_set(out, "loanConfigs", cout);
    return lyn_p(out);
}

LynVal *coop_update_loan_config(int64_t cfg_id, double rate, double max_amt, int64_t max_term) {
    LynVal *m = coop_require_active();
    if (!m || !coop_is_staff(m)) { lyn_throw(403, "Staff or Board access required."); return NULL; }
    if (rate < 0 || rate > 36 || max_amt < 1000 || max_term < 1) { lyn_throw(422, "Invalid loan config values."); return NULL; }
    db_exec("UPDATE loan_configs SET interest_rate_annual=?, max_amount=?, max_term_months=? WHERE id=?",
            lyn_arr4(lyn_double(rate), lyn_double(max_amt), lyn_int(max_term), lyn_int(cfg_id)));
    coop_audit(lyn_obj_get_str(m, "name", "Staff"), "CONFIG_UPDATE", lyn_fmt("Updated loan product #%lld (%.1f%% p.a.)", (long long)cfg_id, rate));
    LynVal *res = lyn_obj(); lyn_obj_set_bool(res, "ok", true);
    return lyn_p(res);
}

LynVal *coop_board_data(void) {
    LynVal *loans = db_query("SELECT l.*, m.name AS member_name FROM loans l JOIN members m ON m.id=l.member_id WHERE l.status='pending_board' ORDER BY l.id DESC", NULL);
    LynVal *lout = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(loans); i++) {
        LynVal *l = lyn_arr_get(loans, i);
        int64_t lid = lyn_obj_get_int(l, "id", 0);
        LynVal *vs = db_query("SELECT member_name,vote,note FROM loan_votes WHERE loan_id=?", lyn_arr1(lyn_int(lid)));
        LynVal *o = lyn_clone(l);
        lyn_obj_set_str(o, "principalFmt", lyn_fmt_php(lyn_obj_get_double(l, "principal", 0.0)));
        lyn_obj_set(o, "votes", lyn_clone(vs));
        lyn_arr_push(lout, o);
    }
    LynVal *res = db_query("SELECT * FROM board_resolutions ORDER BY id DESC", NULL);
    LynVal *rout = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(res); i++) {
        LynVal *r = lyn_arr_get(res, i);
        int64_t rid = lyn_obj_get_int(r, "id", 0);
        LynVal *vs = db_query("SELECT member_name,vote FROM board_votes WHERE resolution_id=?", lyn_arr1(lyn_int(rid)));
        int64_t yes = 0, no = 0;
        for (size_t k = 0; k < lyn_arr_len(vs); k++) {
            const char *v = lyn_obj_get_str(lyn_arr_get(vs, k), "vote", "");
            if (strcmp(v, "approve") == 0) yes++; else if (strcmp(v, "reject") == 0) no++;
        }
        LynVal *o = lyn_clone(r);
        lyn_obj_set(o, "votes", lyn_clone(vs));
        lyn_obj_set_int(o, "yesCount", yes);
        lyn_obj_set_int(o, "noCount", no);
        lyn_arr_push(rout, o);
    }
    LynVal *dirs = db_query("SELECT id,name,board_role,department FROM members WHERE is_director=1 ORDER BY id ASC", NULL);
    LynVal *out = lyn_obj();
    lyn_obj_set(out, "boardLoans", lout);
    lyn_obj_set(out, "resolutions", rout);
    lyn_obj_set(out, "directors", lyn_clone(dirs));
    return lyn_p(out);
}

LynVal *coop_vote_loan(int64_t loan_id, const char *vote, const char *note) {
    LynVal *m = coop_require_active();
    if (!m || !coop_is_director(m)) { lyn_throw(403, "Board of Directors role required to vote."); return NULL; }
    int64_t mid = lyn_obj_get_int(m, "id", 0);
    const char *mname = lyn_obj_get_str(m, "name", "Director");
    db_exec("DELETE FROM loan_votes WHERE loan_id=? AND member_id=?", lyn_arr2(lyn_int(loan_id), lyn_int(mid)));
    db_exec("INSERT INTO loan_votes (loan_id,member_id,member_name,vote,note) VALUES (?,?,?,?,?)",
            lyn_arr5(lyn_int(loan_id), lyn_int(mid), lyn_str(mname), lyn_str(vote ? vote : "approve"), lyn_str(note ? note : "")));
    LynVal *yes = db_query_one("SELECT COUNT(*) AS n FROM loan_votes WHERE loan_id=? AND vote='approve'", lyn_arr1(lyn_int(loan_id)));
    if (yes && lyn_obj_get_int(yes, "n", 0) >= 2) {
        coop_review_loan(loan_id, "approve", "Board quorum reached");
    }
    coop_audit(mname, "BOARD_LOAN_VOTE", lyn_fmt("Voted %s on loan #%lld", vote, (long long)loan_id));
    live_emit("board", lyn_p(lyn_obj()));
    LynVal *res = lyn_obj(); lyn_obj_set_bool(res, "ok", true);
    return lyn_p(res);
}

LynVal *coop_create_resolution(const char *title, const char *summary) {
    LynVal *m = coop_require_active();
    if (!m || !coop_is_director(m)) { lyn_throw(403, "Board of Directors role required."); return NULL; }
    if (!title || strlen(title) < 4) { lyn_throw(422, "Resolution title required."); return NULL; }
    LynVal *cnt = db_query_one("SELECT COUNT(*) AS n FROM board_resolutions", NULL);
    const char *code = lyn_fmt("RES-2026-%03lld", (long long)((cnt ? lyn_obj_get_int(cnt, "n", 12) : 12) + 11));
    char dt[16]; today_iso(dt);
    db_exec("INSERT INTO board_resolutions (code,title,summary,proposed_by,status,created_at) VALUES (?,?,?,?,'open',?)",
            lyn_arr5(lyn_str(code), lyn_str(title), lyn_str(summary ? summary : ""), lyn_str(lyn_obj_get_str(m, "name", "Director")), lyn_str(dt)));
    coop_audit(lyn_obj_get_str(m, "name", "Director"), "BOARD_RESOLUTION", lyn_fmt("Proposed %s: %s", code, title));
    live_emit("board", lyn_p(lyn_obj()));
    LynVal *res = lyn_obj(); lyn_obj_set_bool(res, "ok", true); lyn_obj_set_str(res, "code", code);
    return lyn_p(res);
}

LynVal *coop_vote_resolution(int64_t res_id, const char *vote) {
    LynVal *m = coop_require_active();
    if (!m || !coop_is_director(m)) { lyn_throw(403, "Board of Directors role required."); return NULL; }
    int64_t mid = lyn_obj_get_int(m, "id", 0);
    const char *mname = lyn_obj_get_str(m, "name", "Director");
    db_exec("DELETE FROM board_votes WHERE resolution_id=? AND member_id=?", lyn_arr2(lyn_int(res_id), lyn_int(mid)));
    db_exec("INSERT INTO board_votes (resolution_id,member_id,member_name,vote) VALUES (?,?,?,?)",
            lyn_arr4(lyn_int(res_id), lyn_int(mid), lyn_str(mname), lyn_str(vote ? vote : "approve")));
    LynVal *yes = db_query_one("SELECT COUNT(*) AS n FROM board_votes WHERE resolution_id=? AND vote='approve'", lyn_arr1(lyn_int(res_id)));
    if (yes && lyn_obj_get_int(yes, "n", 0) >= 2) {
        db_exec("UPDATE board_resolutions SET status='passed' WHERE id=?", lyn_arr1(lyn_int(res_id)));
    }
    coop_audit(mname, "RESOLUTION_VOTE", lyn_fmt("Voted %s on resolution #%lld", vote, (long long)res_id));
    live_emit("board", lyn_p(lyn_obj()));
    LynVal *res = lyn_obj(); lyn_obj_set_bool(res, "ok", true);
    return lyn_p(res);
}

LynVal *coop_petty_cash_data(void) {
    LynVal *rows = db_query("SELECT * FROM petty_cash ORDER BY id DESC", NULL);
    double bal = 0.0, tot_in = 0.0, tot_out = 0.0;
    LynVal *vout = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(rows); i++) {
        LynVal *r = lyn_arr_get(rows, i);
        double amt = lyn_obj_get_double(r, "amount", 0.0);
        if (strcmp(lyn_obj_get_str(r, "kind", ""), "replenish") == 0) { bal += amt; tot_in += amt; }
        else { bal -= amt; tot_out += amt; }
        LynVal *o = lyn_clone(r);
        lyn_obj_set_str(o, "amountFmt", lyn_fmt_php(amt));
        lyn_arr_push(vout, o);
    }
    LynVal *out = lyn_obj();
    lyn_obj_set_double(out, "balance", round2(bal));
    lyn_obj_set_str(out, "balanceFmt", lyn_fmt_php(bal));
    lyn_obj_set_str(out, "totalInFmt", lyn_fmt_php(tot_in));
    lyn_obj_set_str(out, "totalOutFmt", lyn_fmt_php(tot_out));
    lyn_obj_set(out, "vouchers", vout);
    return lyn_p(out);
}

LynVal *coop_record_petty_cash(const char *kind, const char *category, double amount, const char *payee, const char *purpose) {
    LynVal *m = coop_require_active();
    if (!m || !coop_is_staff(m)) { lyn_throw(403, "Staff or Treasurer access required."); return NULL; }
    if (amount <= 0.0) { lyn_throw(422, "Amount must be positive."); return NULL; }
    LynVal *pc = coop_petty_cash_data();
    if (strcmp(kind, "disburse") == 0 && amount > lyn_obj_get_double(pc, "balance", 0.0)) {
        lyn_throw(422, "Insufficient petty cash fund balance.");
        return NULL;
    }
    LynVal *cnt = db_query_one("SELECT COUNT(*) AS n FROM petty_cash", NULL);
    const char *vno = lyn_fmt("PC-2026-%03lld", (long long)((cnt ? lyn_obj_get_int(cnt, "n", 0) : 0) + 1));
    char dt[16]; today_iso(dt);
    db_exec("INSERT INTO petty_cash (voucher_no,kind,category,amount,payee,purpose,recorded_by,created_at) VALUES (?,?,?,?,?,?,?,?)",
            lyn_arr8(lyn_str(vno), lyn_str(kind ? kind : "disburse"), lyn_str(category && *category ? category : "General"),
                     lyn_double(round2(amount)), lyn_str(payee && *payee ? payee : "Payee"),
                     lyn_str(purpose ? purpose : ""), lyn_str(lyn_obj_get_str(m, "name", "Staff")), lyn_str(dt)));
    coop_audit(lyn_obj_get_str(m, "name", "Staff"), "PETTY_CASH", lyn_fmt("%s %s (%s)", vno, lyn_fmt_php(amount), purpose));
    live_emit("petty_cash", lyn_p(lyn_obj()));
    return coop_petty_cash_data();
}
