#ifndef APP_HTTP_CONTROLLERS_CONTROLLER_H
#define APP_HTTP_CONTROLLERS_CONTROLLER_H

#include "lc/http.h"

/* System controller */
void handle_home(lc_request *req, lc_response *res);
void handle_ping(lc_request *req, lc_response *res);
void handle_health(lc_request *req, lc_response *res);
void handle_compute(lc_request *req, lc_response *res);
void handle_item_show(lc_request *req, lc_response *res);
void handle_welcome(lc_request *req, lc_response *res);

/* User controller (SQLite-backed) */
void handle_users_index(lc_request *req, lc_response *res);
void handle_users_show(lc_request *req, lc_response *res);
void handle_users_store(lc_request *req, lc_response *res);
void handle_users_update(lc_request *req, lc_response *res);
void handle_users_destroy(lc_request *req, lc_response *res);

#endif
