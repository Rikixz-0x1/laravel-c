#include "bootstrap/app.h"

#include "app/Providers/AppServiceProvider.h"

#include <limits.h>
#include <unistd.h>

/* The project root, like Laravel's base_path(). LC_BASE wins; otherwise walk
   from the current directory looking for the Laravel layout (artisan +
   bootstrap/app.c), so commands work from public/ or any subdirectory. */
char *lc_resolve_base_path(void);

char *lc_resolve_base_path(void)
{
    const char *from_env = getenv("LC_BASE");
    if (from_env && *from_env) return lc_xstrdup(from_env);

    char cwd[PATH_MAX];
    if (!getcwd(cwd, sizeof(cwd))) return lc_xstrdup(".");

    char probe[PATH_MAX];
    char current[PATH_MAX];
    snprintf(current, sizeof(current), "%s", cwd);

    for (int depth = 0; depth < 6; depth++) {
        snprintf(probe, sizeof(probe), "%s/bootstrap/app.c", current);
        if (access(probe, R_OK) == 0) return lc_xstrdup(current);
        snprintf(probe, sizeof(probe), "%s/config/app.conf", current);
        if (access(probe, R_OK) == 0) return lc_xstrdup(current);

        char parent[PATH_MAX];
        snprintf(parent, sizeof(parent), "%s/..", current);
        char resolved[PATH_MAX];
        if (!realpath(parent, resolved)) break;
        snprintf(current, sizeof(current), "%s", resolved);
    }
    return lc_xstrdup(cwd);
}

lc_app *boot_app(void)
{
    char *base = lc_resolve_base_path();
    lc_app *app = lc_app_create(base);
    free(base);

    app_register_providers(app);
    lc_app_boot(app);
    return app;
}
