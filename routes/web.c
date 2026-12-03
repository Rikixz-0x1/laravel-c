#include "routes/web.h"
#include "app/Http/Controllers/Controller.h"

void routes_register(lc_router *router)
{
    /* Web */
    lc_router_get(router, "/", handle_home);
    lc_router_get(router, "/welcome", handle_welcome);

    /* API */
    lc_router_get(router, "/api/ping", handle_ping);
    lc_router_get(router, "/api/health", handle_health);
    lc_router_get(router, "/api/compute", handle_compute);
    lc_router_get(router, "/api/items/{id}", handle_item_show);

    lc_router_get(router, "/api/users", handle_users_index);
    lc_router_get(router, "/api/users/{id}", handle_users_show);
    lc_router_post(router, "/api/users", handle_users_store);
    lc_router_put(router, "/api/users/{id}", handle_users_update);
    lc_router_delete(router, "/api/users/{id}", handle_users_destroy);
}
