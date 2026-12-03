/* Laravel C HTTP entry point — the equivalent of Laravel's public/index.php.
   Boots the application kernel, then hands the socket to the HTTP server. */
#include "bootstrap/app.h"
#include "lc/cli.h"

int main(void)
{
    lc_app *app = boot_app();
    int rc = lc_serve_app(app);
    lc_app_destroy(app);
    return rc;
}
