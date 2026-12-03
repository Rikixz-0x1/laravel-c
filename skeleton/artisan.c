/* Laravel C console entry point — the equivalent of Laravel's `artisan`. */
#include "bootstrap/app.h"
#include "lc/cli.h"

int main(int argc, char **argv)
{
    return lc_cli_run(argc, argv, boot_app);
}
