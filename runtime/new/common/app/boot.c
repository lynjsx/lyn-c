#include "lyn.h"

// Runs once when the app starts, after the database is open ("bootstrap" in lyn.json names this file). For example:
//     lyn_db_exec(app->db, "INSERT INTO ...", NULL);
// More .c and .h files can stand in this folder: every .lync file may include them.
void lyn_app_bootstrap(LynApp *app) {
    (void)app;
}
