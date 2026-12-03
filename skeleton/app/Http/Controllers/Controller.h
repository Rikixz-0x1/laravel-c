#ifndef APP_HTTP_CONTROLLERS_CONTROLLER_H
#define APP_HTTP_CONTROLLERS_CONTROLLER_H

#include "lc/http.h"

void home_index(lc_request *req, lc_response *res);
void ping_index(lc_request *req, lc_response *res);

#endif
