/* SQL migration runner (Laravel-style database/migrations). */
#ifndef LC_MIGRATOR_H
#define LC_MIGRATOR_H

#include "lc/app.h"

int lc_migrate(lc_app *app);
int lc_migrate_status(lc_app *app);
int lc_seed(lc_app *app);

#endif
