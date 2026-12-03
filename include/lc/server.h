/* Multi-threaded HTTP/1.1 server. */
#ifndef LC_SERVER_H
#define LC_SERVER_H

#include "lc/app.h"

typedef struct {
    int    port;
    int    max_connections;
    char  *host;
    double keepalive_timeout;
    size_t max_body;
} lc_server_config;

int lc_server_run(lc_app *app, lc_server_config config);

#endif
