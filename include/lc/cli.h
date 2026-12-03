/* Laravel-style command line runner shared by every Laravel C application. */
#ifndef LC_CLI_H
#define LC_CLI_H

#include "lc/app.h"

typedef lc_app *(*lc_boot_fn)(void);

/* Runs `artisan`-style commands. `boot` builds the application kernel. */
int lc_cli_run(int argc, char **argv, lc_boot_fn boot);

/* Starts the HTTP server with defaults from config/app.conf and the
   environment. Used by public/index.c. */
int lc_serve_app(lc_app *app);

#endif
