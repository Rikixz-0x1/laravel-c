#ifndef BOOTSTRAP_APP_H
#define BOOTSTRAP_APP_H

#include "lc/app.h"

/* Builds the application kernel, registers the global service providers and
   boots them. Every entry point (`artisan`, `public/index`) calls this. */
lc_app *boot_app(void);

#endif
