#include "routes/web.h"
#include "app/Http/Controllers/Controller.h"

void routes_register(lc_router *router)
{
    lc_router_get(router, "/", home_index);
    lc_router_get(router, "/api/ping", ping_index);
}
