#ifndef APP_MODELS_USER_H
#define APP_MODELS_USER_H

#include "lc/app.h"
#include "lc/db.h"

lc_result *User_all(lc_app *app, lc_arena *arena, long limit, long offset);
lc_row    *User_find(lc_app *app, lc_arena *arena, long long id);
long long  User_create(lc_db *db, const char *name, const char *email);

#endif
