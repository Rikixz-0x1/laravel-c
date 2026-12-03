#include "app/Http/Controllers/Controller.h"

#include "lc/app.h"
#include "lc/support.h"

void home_index(lc_request *req, lc_response *res)
{
    lc_view_var vars[] = {
        { "app_name", "{{APP_NAME}}", false },
        { "version", LC_VERSION, false },
        { "environment", req->app->env, false },
    };

    char *html = lc_view_render(req->arena, req->app->base_path, "welcome",
                                vars, sizeof(vars) / sizeof(vars[0]));
    if (!html) {
        lc_response_text(res, 200, "{{APP_NAME}} is running.");
        return;
    }
    lc_response_html(res, 200, html);
}

void ping_index(lc_request *req, lc_response *res)
{
    (void)req;
    lc_response_json(res, 200, "{\"pong\":true}");
}
