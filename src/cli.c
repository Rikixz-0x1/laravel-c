#include "lc/cli.h"

#include "lc/db.h"
#include "lc/migrator.h"
#include "lc/server.h"
#include "lc/support.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <sqlite3.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

/* ------------------------------------------------------------------ */
/* helpers                                                            */
/* ------------------------------------------------------------------ */

static const char *usage_text =
    "Laravel C " LC_VERSION " - the Laravel design, compiled to C\n"
    "\n"
    "Usage:\n"
    "  laravelc new <name>            Create a Laravel-structured C project\n"
    "  laravelc serve                 Start the HTTP server\n"
    "  laravelc route:list            List registered routes\n"
    "  laravelc db:migrate [--seed]   Run database migrations\n"
    "  laravelc migrate:status        Show migration status\n"
    "  laravelc db:seed               Run the database seeder\n"
    "  laravelc make:controller Name  Generate app/Http/Controllers/Name.c\n"
    "  laravelc make:model Name       Generate app/Models/Name.c\n"
    "  laravelc make:migration name   Generate database/migrations/<ts>_name.sql\n"
    "  laravelc make:seeder Name      Generate database/seeders/Name.sql\n"
    "  laravelc make:middleware Name  Generate app/Http/Middleware/Name.c\n"
    "  laravelc about                 Framework and runtime information\n"
    "\n"
    "Environment:\n"
    "  LC_BASE         project root (defaults to the current directory)\n"
    "  LC_LOG_LEVEL    debug | info | warn | error\n"
    "  PORT            overrides the HTTP port\n";

static char *read_file(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (size < 0) {
        fclose(fp);
        return NULL;
    }
    char *buf = lc_xmalloc((size_t)size + 1);
    size_t n = fread(buf, 1, (size_t)size, fp);
    buf[n] = '\0';
    fclose(fp);
    return buf;
}

static bool write_file(const char *path, const char *content)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) return false;
    size_t len = strlen(content);
    bool ok = fwrite(content, 1, len, fp) == len;
    fclose(fp);
    return ok;
}

static int mkdir_p(const char *path)
{
    char tmp[PATH_MAX];
    size_t len = strlen(path);
    if (len >= sizeof(tmp)) return -1;
    memcpy(tmp, path, len + 1);

    for (char *p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
        *p = '/';
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
    return 0;
}

static void file_dirname(const char *path, char *out, size_t cap)
{
    const char *slash = strrchr(path, '/');
    if (!slash) {
        snprintf(out, cap, ".");
        return;
    }
    size_t n = (size_t)(slash - path);
    if (n >= cap) n = cap - 1;
    memcpy(out, path, n);
    out[n] = '\0';
}

static bool copy_file(const char *src, const char *dst, bool substitute,
                      const char *app_name, const char *app_slug)
{
    char *data = read_file(src);
    if (!data) return false;

    if (substitute) {
        const struct {
            const char *token;
            const char *value;
        } vars[] = {
            { "{{APP_NAME}}", app_name ? app_name : "Laravel C App" },
            { "{{APP_SLUG}}", app_slug ? app_slug : "laravel-c-app" },
            { "{{YEAR}}", "2026" },
            { "{{VERSION}}", LC_VERSION },
        };
        for (size_t i = 0; i < sizeof(vars) / sizeof(vars[0]); i++) {
            const char *needle = vars[i].token;
            size_t needle_len = strlen(needle);
            size_t value_len = strlen(vars[i].value);
            size_t count = 0;
            for (const char *p = data; (p = strstr(p, needle)) != NULL; p += needle_len)
                count++;
            if (count == 0) continue;

            size_t old_len = strlen(data);
            size_t new_len = value_len >= needle_len
                ? old_len + count * (value_len - needle_len)
                : old_len - count * (needle_len - value_len);
            char *next = lc_xmalloc(new_len + 1);
            const char *cursor = data;
            char *out = next;
            const char *hit;
            while ((hit = strstr(cursor, needle)) != NULL) {
                size_t chunk = (size_t)(hit - cursor);
                memcpy(out, cursor, chunk);
                out += chunk;
                memcpy(out, vars[i].value, value_len);
                out += value_len;
                cursor = hit + needle_len;
            }
            strcpy(out, cursor);
            free(data);
            data = next;
        }
    }

    char dir[PATH_MAX];
    file_dirname(dst, dir, sizeof(dir));
    if (mkdir_p(dir) != 0) {
        free(data);
        return false;
    }

    struct stat st;
    mode_t mode = 0644;
    if (stat(src, &st) == 0) mode = st.st_mode & 0777;

    /* Binary copy for vendored assets (headers are text, the static library is
       not); templates go through the substitution path above. */
    if (!substitute) {
        FILE *in = fopen(src, "rb");
        FILE *out = fopen(dst, "wb");
        if (!in || !out) {
            if (in) fclose(in);
            if (out) fclose(out);
            free(data);
            return false;
        }
        char buf[65536];
        size_t n;
        bool ok = true;
        while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
            if (fwrite(buf, 1, n, out) != n) {
                ok = false;
                break;
            }
        }
        ok = ok && ferror(in) == 0;
        fclose(in);
        fclose(out);
        chmod(dst, mode);
        free(data);
        return ok;
    }

    FILE *fp = fopen(dst, "wb");
    if (!fp) {
        free(data);
        return false;
    }
    size_t len = strlen(data);
    bool ok = fwrite(data, 1, len, fp) == len;
    fclose(fp);
    chmod(dst, mode);
    free(data);
    return ok;
}

static bool copy_tree(const char *src, const char *dst, bool substitute,
                      const char *app_name, const char *app_slug)
{
    DIR *dir = opendir(src);
    if (!dir) return false;
    if (mkdir_p(dst) != 0) {
        closedir(dir);
        return false;
    }

    bool ok = true;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
            continue;
        if (strcmp(entry->d_name, ".git") == 0) continue;

        char from[PATH_MAX], to[PATH_MAX];
        snprintf(from, sizeof(from), "%s/%s", src, entry->d_name);
        snprintf(to, sizeof(to), "%s/%s", dst, entry->d_name);

        struct stat st;
        if (lstat(from, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (!copy_tree(from, to, substitute, app_name, app_slug)) ok = false;
        } else if (S_ISREG(st.st_mode)) {
            if (!copy_file(from, to, substitute, app_name, app_slug)) ok = false;
        }
    }
    closedir(dir);
    return ok;
}

static void slugify(const char *input, char *out, size_t cap)
{
    size_t n = 0;
    bool dash = false;
    for (const char *p = input; *p && n + 1 < cap; p++) {
        unsigned char c = (unsigned char)*p;
        if (isalnum(c)) {
            out[n++] = (char)tolower(c);
            dash = false;
        } else if (!dash && n > 0) {
            out[n++] = '-';
            dash = true;
        }
    }
    while (n > 0 && out[n - 1] == '-') n--;
    out[n] = '\0';
    if (n == 0) snprintf(out, cap, "laravel-c-app");
}

static void display_name(const char *input, char *out, size_t cap)
{
    size_t n = 0;
    bool upper = true;
    for (const char *p = input; *p && n + 1 < cap; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '-' || c == '_' || c == '.') {
            if (n > 0 && out[n - 1] != ' ') out[n++] = ' ';
            upper = true;
        } else {
            out[n++] = upper ? (char)toupper(c) : (char)c;
            upper = false;
        }
    }
    out[n] = '\0';
}

static bool find_framework_root(char *out, size_t cap)
{
    const char *env = getenv("LARAVELC_HOME");
    if ((!env || !*env) && LC_FRAMEWORK_HOME[0])
        env = LC_FRAMEWORK_HOME;
    if (env && *env) {
        char probe[PATH_MAX];
        snprintf(probe, sizeof(probe), "%s/include/lc/lc.h", env);
        if (access(probe, R_OK) == 0) {
            snprintf(out, cap, "%s", env);
            return true;
        }
    }

    char exe[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n <= 0) return false;
    exe[n] = '\0';

    char dir[PATH_MAX];
    file_dirname(exe, dir, sizeof(dir));

    const char *candidates[] = { dir, NULL, NULL, NULL };
    char buf1[PATH_MAX], buf2[PATH_MAX], buf3[PATH_MAX];
    snprintf(buf1, sizeof(buf1), "%s/..", dir);
    snprintf(buf2, sizeof(buf2), "%s/../..", dir);
    snprintf(buf3, sizeof(buf3), "%s/vendor/laravel-c", dir);
    candidates[1] = buf1;
    candidates[2] = buf2;
    candidates[3] = buf3;

    for (size_t i = 0; i < 4; i++) {
        char probe[PATH_MAX], lib_build[PATH_MAX], lib_vendor[PATH_MAX];
        char resolved[PATH_MAX];
        snprintf(probe, sizeof(probe), "%s/include/lc/lc.h", candidates[i]);
        snprintf(lib_build, sizeof(lib_build), "%s/build/liblaravelc.a",
                 candidates[i]);
        snprintf(lib_vendor, sizeof(lib_vendor), "%s/lib/liblaravelc.a",
                 candidates[i]);
        if (access(probe, R_OK) != 0) continue;
        if (access(lib_build, R_OK) != 0 && access(lib_vendor, R_OK) != 0)
            continue;
        if (realpath(candidates[i], resolved)) {
            snprintf(out, cap, "%s", resolved);
            return true;
        }
    }
    return false;
}

static void random_hex(char *out, size_t bytes)
{
    unsigned char buf[64];
    if (bytes > sizeof(buf)) bytes = sizeof(buf);
    FILE *fp = fopen("/dev/urandom", "rb");
    size_t got = fp ? fread(buf, 1, bytes, fp) : 0;
    if (fp) fclose(fp);
    if (got != bytes) {
        for (size_t i = 0; i < bytes; i++) buf[i] = (unsigned char)(rand() & 0xff);
    }
    for (size_t i = 0; i < bytes; i++) sprintf(out + i * 2, "%02x", buf[i]);
    out[bytes * 2] = '\0';
}

static void init_log_level(void)
{
    const char *level = getenv("LC_LOG_LEVEL");
    if (!level) return;
    if (lc_strcaseeq(level, "debug")) lc_log_set_level(LC_LOG_DEBUG);
    else if (lc_strcaseeq(level, "warn")) lc_log_set_level(LC_LOG_WARN);
    else if (lc_strcaseeq(level, "error")) lc_log_set_level(LC_LOG_ERROR);
    else lc_log_set_level(LC_LOG_INFO);
}

/* ------------------------------------------------------------------ */
/* server                                                             */
/* ------------------------------------------------------------------ */

static void server_config_from_app(lc_app *app, lc_server_config *config)
{
    memset(config, 0, sizeof(*config));
    config->host = (char *)lc_config_get_c(app->config, "server.host", "0.0.0.0");
    config->port = (int)lc_config_get_int(app->config, "server.port", 8000);
    config->max_connections =
        (int)lc_config_get_int(app->config, "server.max_connections", 1024);
    config->keepalive_timeout =
        (double)lc_config_get_int(app->config, "server.keepalive", 15);
    config->max_body = (size_t)lc_config_get_int(app->config,
                                                 "server.max_body", 2 * 1024 * 1024);

    const char *port = getenv("PORT");
    if (port && *port) config->port = atoi(port);
}

int lc_serve_app(lc_app *app)
{
    lc_server_config config;
    server_config_from_app(app, &config);
    return lc_server_run(app, config);
}

static int command_serve(lc_app *app, int argc, char **argv)
{
    lc_server_config config;
    server_config_from_app(app, &config);

    for (int i = 0; i < argc; i++) {
        const char *arg = argv[i];
        if ((strcmp(arg, "--port") == 0 || strcmp(arg, "-p") == 0) && i + 1 < argc) {
            config.port = atoi(argv[++i]);
        } else if (strcmp(arg, "--host") == 0 && i + 1 < argc) {
            config.host = argv[++i];
        } else if ((strcmp(arg, "--max-conns") == 0 ||
                    strcmp(arg, "--threads") == 0) && i + 1 < argc) {
            config.max_connections = atoi(argv[++i]);
        } else if (strcmp(arg, "--keepalive") == 0 && i + 1 < argc) {
            config.keepalive_timeout = atof(argv[++i]);
        } else if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) {
            fputs(usage_text, stdout);
            return 0;
        } else {
            fprintf(stderr, "unknown option: %s\n", arg);
            return 1;
        }
    }

    return lc_server_run(app, config);
}

/* ------------------------------------------------------------------ */
/* read-only commands                                                 */
/* ------------------------------------------------------------------ */

static int command_route_list(lc_app *app)
{
    lc_router *r = app->router;
    printf("\n  %-9s %-38s %s\n", "Method", "URI", "Action");
    printf("  %-9s %-38s %s\n", "--------", "--------------------------------------",
           "------");
    for (size_t i = 0; i < r->count; i++) {
        printf("  %-9s %-38s %s\n", r->routes[i].method_label,
               r->routes[i].path, "C function");
    }
    printf("\n  %zu routes registered\n\n", r->count);
    return 0;
}

static int command_about(lc_app *app)
{
    printf("\n  %s %s\n", LC_FRAMEWORK_NAME, LC_VERSION);
    printf("  --------------------------------------------\n");
    printf("  Language        C11\n");
    printf("  HTTP server     built-in, thread-per-connection\n");
    printf("  Database        SQLite %s\n", sqlite3_libversion());
    printf("  Environment     %s\n", app->env);
    printf("  Debug           %s\n", app->debug ? "true" : "false");
    printf("  Base path       %s\n", app->base_path);
    printf("  PHP             not required\n");
    printf("  --------------------------------------------\n\n");
    return 0;
}

/* ------------------------------------------------------------------ */
/* new project                                                        */
/* ------------------------------------------------------------------ */

static int run_make(const char *dir)
{
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        if (chdir(dir) != 0) _exit(127);
        execlp("make", "make", "-s", (char *)NULL);
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}

static int command_new(int argc, char **argv)
{
    const char *target = NULL;
    bool build = true;
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--no-build") == 0) build = false;
        else if (!target) target = argv[i];
        else {
            fprintf(stderr, "unexpected argument: %s\n", argv[i]);
            return 1;
        }
    }
    if (!target) {
        fprintf(stderr, "usage: laravelc new <project>\n");
        return 1;
    }

    char target_abs[PATH_MAX];
    struct stat target_st;
    if (stat(target, &target_st) == 0) {
        if (!S_ISDIR(target_st.st_mode)) {
            fprintf(stderr, "target exists and is not a directory: %s\n", target);
            return 1;
        }
        DIR *existing = opendir(target);
        if (existing) {
            struct dirent *entry;
            bool empty = true;
            while ((entry = readdir(existing)) != NULL) {
                if (strcmp(entry->d_name, ".") != 0 &&
                    strcmp(entry->d_name, "..") != 0) {
                    empty = false;
                    break;
                }
            }
            closedir(existing);
            if (!empty) {
                fprintf(stderr, "directory already exists: %s\n", target);
                return 1;
            }
        }
    }
    snprintf(target_abs, sizeof(target_abs), "%s", target);
    if (mkdir_p(target_abs) != 0) {
        fprintf(stderr, "cannot create %s\n", target);
        return 1;
    }

    char root[PATH_MAX];
    if (!find_framework_root(root, sizeof(root))) {
        fprintf(stderr, "cannot locate the framework installation\n");
        return 1;
    }

    char skeleton[PATH_MAX], lib[PATH_MAX], headers[PATH_MAX];
    snprintf(skeleton, sizeof(skeleton), "%s/skeleton", root);
    snprintf(lib, sizeof(lib), "%s/build/liblaravelc.a", root);
    if (access(lib, R_OK) != 0)
        snprintf(lib, sizeof(lib), "%s/lib/liblaravelc.a", root);
    snprintf(headers, sizeof(headers), "%s/include", root);

    if (access(skeleton, R_OK) != 0) {
        fprintf(stderr, "skeleton directory missing: %s\n", skeleton);
        return 1;
    }
    if (access(lib, R_OK) != 0) {
        fprintf(stderr, "framework library missing: %s (run `make` in %s)\n",
                lib, root);
        return 1;
    }

    const char *base = strrchr(target, '/');
    base = base ? base + 1 : target;
    if (!*base) base = "my-app";
    char app_name[128], app_slug[128];
    display_name(base, app_name, sizeof(app_name));
    slugify(base, app_slug, sizeof(app_slug));

    printf("\n  Creating Laravel C application %s\n", app_name);
    printf("  --------------------------------------------\n");

    if (!copy_tree(skeleton, target, true, app_name, app_slug)) {
        fprintf(stderr, "   Failed copying the application skeleton\n");
        return 1;
    }
    printf("   Created skeleton: app/, bootstrap/, routes/, database/\n");

    char vendor[PATH_MAX];
    snprintf(vendor, sizeof(vendor), "%s/vendor/laravel-c", target);
    char vend_inc[PATH_MAX], vend_lib[PATH_MAX], vend_skel[PATH_MAX];
    snprintf(vend_inc, sizeof(vend_inc), "%s/include", vendor);
    snprintf(vend_lib, sizeof(vend_lib), "%s/lib", vendor);
    snprintf(vend_skel, sizeof(vend_skel), "%s/skeleton", vendor);

    mkdir_p(vend_inc);
    mkdir_p(vend_lib);
    if (!copy_tree(headers, vend_inc, false, app_name, app_slug)) {
        fprintf(stderr, "   Failed vendoring framework headers\n");
        return 1;
    }
    char vend_lib_file[PATH_MAX];
    snprintf(vend_lib_file, sizeof(vend_lib_file), "%s/liblaravelc.a", vend_lib);
    if (!copy_file(lib, vend_lib_file, false, app_name, app_slug)) {
        fprintf(stderr, "   Failed vendoring the framework library\n");
        return 1;
    }
    copy_tree(skeleton, vend_skel, false, app_name, app_slug);
    printf("   Vendored framework: vendor/laravel-c\n");

    char env_path[PATH_MAX], key[160];
    snprintf(env_path, sizeof(env_path), "%s/.env", target);
    random_hex(key, 32);

    char env[1024];
    snprintf(env, sizeof(env),
             "APP_NAME=\"%s\"\n"
             "APP_ENV=local\n"
             "APP_DEBUG=true\n"
             "APP_KEY=%s\n"
             "APP_URL=http://127.0.0.1:8000\n"
             "\n"
             "DB_CONNECTION=sqlite\n"
             "DB_DATABASE=database/database.sqlite\n"
             "\n"
             "LOG_LEVEL=debug\n",
             app_name, key);
    write_file(env_path, env);
    printf("   Created environment file: .env\n");

    if (build) {
        printf("   Compiling application...\n");
        int rc = run_make(target);
        if (rc != 0) {
            fprintf(stderr, "\n   Build failed. Run `make` inside %s for details.\n",
                    target);
            return 1;
        }
        printf("   Compiled: artisan, public/index\n");
    }

    printf("\n  Application ready! Build something amazing.\n\n");
    printf("  cd %s\n", target);
    if (build)
        printf("  ./artisan db:migrate\n  ./artisan serve\n\n");
    else
        printf("  make && ./artisan db:migrate && ./artisan serve\n\n");
    printf("  Open http://localhost:8000\n\n");
    return 0;
}

/* ------------------------------------------------------------------ */
/* generators                                                         */
/* ------------------------------------------------------------------ */

static void upper_snake(const char *name, char *out, size_t cap)
{
    size_t n = 0;
    for (const char *p = name; *p && n + 1 < cap; p++) {
        unsigned char c = (unsigned char)*p;
        out[n++] = (char)(isalnum(c) ? toupper(c) : '_');
    }
    out[n] = '\0';
}

static void sanitize_ident(const char *name, char *out, size_t cap)
{
    size_t n = 0;
    for (const char *p = name; *p && n + 1 < cap; p++) {
        if (isalnum((unsigned char)*p) || *p == '_') out[n++] = *p;
    }
    out[n] = '\0';
}

static void pluralize(const char *name, char *out, size_t cap)
{
    snprintf(out, cap, "%s%s", name, name[strlen(name) - 1] == 's' ? "" : "s");
}

static void snake_case(const char *name, char *out, size_t cap)
{
    size_t n = 0;
    for (const char *p = name; *p && n + 1 < cap; p++) {
        unsigned char c = (unsigned char)*p;
        if (isupper(c) && n > 0) out[n++] = '_';
        out[n++] = (char)tolower(c);
    }
    out[n] = '\0';
}

static int write_generated(const char *path, const char *content)
{
    if (access(path, F_OK) == 0) {
        fprintf(stderr, "   File already exists: %s\n", path);
        return 1;
    }
    char dir[PATH_MAX];
    file_dirname(path, dir, sizeof(dir));
    if (mkdir_p(dir) != 0 || !write_file(path, content)) {
        fprintf(stderr, "   Could not write: %s\n", path);
        return 1;
    }
    printf("   Created: %s\n", path);
    return 0;
}

static int make_controller(const char *input)
{
    char base[128];
    snprintf(base, sizeof(base), "%s", input);
    if (!strstr(base, "Controller")) {
        char tmp[160];
        snprintf(tmp, sizeof(tmp), "%sController", base);
        snprintf(base, sizeof(base), "%s", tmp);
    }

    char ident[128];
    sanitize_ident(base, ident, sizeof(ident));
    char guard[160];
    upper_snake(base, guard, sizeof(guard));

    char header_path[PATH_MAX], source_path[PATH_MAX], rel[PATH_MAX];
    snprintf(header_path, sizeof(header_path), "app/Http/Controllers/%s.h", base);
    snprintf(source_path, sizeof(source_path), "app/Http/Controllers/%s.c", base);
    snprintf(rel, sizeof(rel), "app/Http/Controllers/%s.h", base);

    char header[4096], source[4096];
    snprintf(header, sizeof(header),
        "#ifndef APP_HTTP_CONTROLLERS_%s_H\n"
        "#define APP_HTTP_CONTROLLERS_%s_H\n"
        "\n"
        "#include \"lc/http.h\"\n"
        "\n"
        "void %s_index(lc_request *req, lc_response *res);\n"
        "\n"
        "#endif\n", guard, guard, ident);

    snprintf(source, sizeof(source),
        "#include \"%s\"\n"
        "#include \"lc/app.h\"\n"
        "\n"
        "void %s_index(lc_request *req, lc_response *res)\n"
        "{\n"
        "    (void)req;\n"
        "    lc_response_json(res, 200,\n"
        "        \"{\\\"controller\\\":\\\"%s\\\",\\\"action\\\":\\\"index\\\"}\");\n"
        "}\n", rel, ident, ident);

    if (write_generated(header_path, header)) return 1;
    if (write_generated(source_path, source)) return 1;
    printf("\n   Add it to routes/web.c:\n");
    printf("     lc_router_get(router, \"/%s\", %s_index);\n\n", ident, ident);
    return 0;
}

static int make_model(const char *input)
{
    char ident[128], table[128];
    sanitize_ident(input, ident, sizeof(ident));
    char snake[128];
    snake_case(ident, snake, sizeof(snake));
    pluralize(snake, table, sizeof(table));

    char guard[160];
    upper_snake(ident, guard, sizeof(guard));

    char header_path[PATH_MAX], source_path[PATH_MAX];
    snprintf(header_path, sizeof(header_path), "app/Models/%s.h", ident);
    snprintf(source_path, sizeof(source_path), "app/Models/%s.c", ident);

    char header[4096], source[4096];
    snprintf(header, sizeof(header),
        "#ifndef APP_MODELS_%s_H\n"
        "#define APP_MODELS_%s_H\n"
        "\n"
        "#include \"lc/app.h\"\n"
        "#include \"lc/db.h\"\n"
        "\n"
        "lc_result *%s_all(lc_app *app, lc_arena *arena, long limit, long offset);\n"
        "lc_row    *%s_find(lc_app *app, lc_arena *arena, long long id);\n"
        "long long  %s_create(lc_db *db, const char *name, const char *email);\n"
        "\n"
        "#endif\n", guard, guard, ident, ident, ident);

    snprintf(source, sizeof(source),
        "#include \"app/Models/%s.h\"\n"
        "\n", ident);

    /* The generated model is intentionally explicit rather than magic:
       fill in the columns for your table. */
    snprintf(source + strlen(source), sizeof(source) - strlen(source),
        "lc_result *%s_all(lc_app *app, lc_arena *arena, long limit, long offset)\n"
        "{\n"
        "    lc_query q;\n"
        "    lc_query_init(&q, lc_app_make(app, \"db\"), \"%s\");\n"
        "    lc_query_order_by(&q, \"id\", \"ASC\");\n"
        "    lc_query_limit(&q, limit, offset);\n"
        "    return lc_query_get(&q, arena);\n"
        "}\n"
        "\n"
        "lc_row *%s_find(lc_app *app, lc_arena *arena, long long id)\n"
        "{\n"
        "    lc_query q;\n"
        "    lc_query_init(&q, lc_app_make(app, \"db\"), \"%s\");\n"
        "    lc_query_where_int(&q, \"id\", \"=\", id);\n"
        "    return lc_query_first(&q, arena);\n"
        "}\n"
        "\n"
        "long long %s_create(lc_db *db, const char *name, const char *email)\n"
        "{\n"
        "    lc_query q;\n"
        "    lc_query_init(&q, db, \"%s\");\n"
        "    const char *cols[] = { \"name\", \"email\" };\n"
        "    const char *vals[] = { name, email };\n"
        "    return lc_query_insert(&q, cols, vals, 2);\n"
        "}\n", ident, table, ident, table, ident, table);

    if (write_generated(header_path, header)) return 1;
    if (write_generated(source_path, source)) return 1;
    printf("\n   Adjust the %s table columns in app/Models/%s.c if needed.\n\n",
           table, ident);
    return 0;
}

static void timestamp_name(char *out, size_t cap)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(out, cap, "%Y_%m_%d_%H%M%S", &tm);
}

static int make_migration(const char *name)
{
    char stamp[32], filename[PATH_MAX], path[PATH_MAX];
    timestamp_name(stamp, sizeof(stamp));
    snprintf(filename, sizeof(filename), "%s_%s.sql", stamp, name);
    snprintf(path, sizeof(path), "database/migrations/%s", filename);

    char table[128] = "new_table";
    if (strncmp(name, "create_", 7) == 0) {
        const char *start = name + 7;
        const char *end = strstr(start, "_table");
        if (end && end > start) {
            size_t n = (size_t)(end - start);
            if (n >= sizeof(table)) n = sizeof(table) - 1;
            memcpy(table, start, n);
            table[n] = '\0';
        }
    } else {
        snprintf(table, sizeof(table), "%s", name);
    }

    char sql[2048];
    snprintf(sql, sizeof(sql),
        "-- %s\n"
        "-- Created at %s\n"
        "\n"
        "CREATE TABLE IF NOT EXISTS %s (\n"
        "    id INTEGER PRIMARY KEY AUTOINCREMENT,\n"
        "    created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,\n"
        "    updated_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP\n"
        ");\n", name, stamp, table);
    return write_generated(path, sql);
}

static int make_seeder(const char *input)
{
    char base[128];
    snprintf(base, sizeof(base), "%s", input);
    if (!strstr(base, "Seeder")) {
        char tmp[160];
        snprintf(tmp, sizeof(tmp), "%sSeeder", base);
        snprintf(base, sizeof(base), "%s", tmp);
    }
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "database/seeders/%s.sql", base);

    char sql[1024];
    snprintf(sql, sizeof(sql),
        "-- %s\n"
        "-- Created at %s\n"
        "\n"
        "-- INSERT INTO table_name (column) VALUES ('value');\n", base, "now");
    return write_generated(path, sql);
}

static int make_middleware(const char *input)
{
    char base[128];
    snprintf(base, sizeof(base), "%s", input);
    if (!strstr(base, "Middleware")) {
        char tmp[160];
        snprintf(tmp, sizeof(tmp), "%sMiddleware", base);
        snprintf(base, sizeof(base), "%s", tmp);
    }
    char ident[128];
    sanitize_ident(base, ident, sizeof(ident));
    char guard[160];
    upper_snake(base, guard, sizeof(guard));

    char header_path[PATH_MAX], source_path[PATH_MAX], rel[PATH_MAX];
    snprintf(header_path, sizeof(header_path), "app/Http/Middleware/%s.h", base);
    snprintf(source_path, sizeof(source_path), "app/Http/Middleware/%s.c", base);
    snprintf(rel, sizeof(rel), "app/Http/Middleware/%s.h", base);

    char header[4096], source[4096];
    snprintf(header, sizeof(header),
        "#ifndef APP_HTTP_MIDDLEWARE_%s_H\n"
        "#define APP_HTTP_MIDDLEWARE_%s_H\n"
        "\n"
        "#include \"lc/http.h\"\n"
        "\n"
        "int %s_handle(lc_request *req, lc_response *res);\n"
        "\n"
        "#endif\n", guard, guard, ident);

    snprintf(source, sizeof(source),
        "#include \"%s\"\n"
        "\n"
        "int %s_handle(lc_request *req, lc_response *res)\n"
        "{\n"
        "    (void)req;\n"
        "    (void)res;\n"
        "    return 0; /* continue to the next layer */\n"
        "}\n", rel, ident);

    if (write_generated(header_path, header)) return 1;
    if (write_generated(source_path, source)) return 1;
    printf("\n   Register it in app/Providers/AppServiceProvider.c:\n");
    printf("     lc_app_middleware(app, %s_handle);\n\n", ident);
    return 0;
}

static int command_make(const char *kind, int argc, char **argv)
{
    if (argc < 1) {
        fprintf(stderr, "usage: laravelc make:%s <name>\n", kind);
        return 1;
    }
    const char *name = argv[0];
    if (strcmp(kind, "controller") == 0) return make_controller(name);
    if (strcmp(kind, "model") == 0) return make_model(name);
    if (strcmp(kind, "migration") == 0) return make_migration(name);
    if (strcmp(kind, "seeder") == 0) return make_seeder(name);
    if (strcmp(kind, "middleware") == 0) return make_middleware(name);
    fprintf(stderr, "unknown generator: make:%s\n", kind);
    return 1;
}

/* ------------------------------------------------------------------ */
/* entry point                                                        */
/* ------------------------------------------------------------------ */

int lc_cli_run(int argc, char **argv, lc_boot_fn boot)
{
    init_log_level();

    const char *command = "help";
    int arg_start = 1;
    if (argc > 1) {
        if (argv[1][0] == '-') {
            command = "serve";
            arg_start = 1;
        } else {
            command = argv[1];
            arg_start = 2;
        }
    }

    if (strcmp(command, "new") == 0 || strcmp(command, "create-project") == 0)
        return command_new(argc - arg_start, argv + arg_start);

    if (strncmp(command, "make:", 5) == 0)
        return command_make(command + 5, argc - arg_start, argv + arg_start);

    if (strcmp(command, "help") == 0 || strcmp(command, "list") == 0 ||
        strcmp(command, "--help") == 0 || strcmp(command, "-h") == 0) {
        fputs(usage_text, stdout);
        return 0;
    }

    if (!boot) {
        fprintf(stderr, "no application bootstrapper was provided\n");
        return 1;
    }
    lc_app *app = boot();
    if (!app) {
        fprintf(stderr, "the application failed to boot\n");
        return 1;
    }

    int rc;
    bool served = false;
    if (strcmp(command, "serve") == 0) {
        rc = command_serve(app, argc - arg_start, argv + arg_start);
        served = true;
    } else if (strcmp(command, "route:list") == 0) {
        rc = command_route_list(app);
    } else if (strcmp(command, "db:migrate") == 0) {
        rc = lc_migrate(app);
        for (int i = arg_start; i < argc; i++) {
            if (strcmp(argv[i], "--seed") == 0 && rc == 0) rc = lc_seed(app);
        }
    } else if (strcmp(command, "migrate:status") == 0 ||
               strcmp(command, "db:status") == 0) {
        rc = lc_migrate_status(app);
    } else if (strcmp(command, "db:seed") == 0) {
        rc = lc_seed(app);
    } else if (strcmp(command, "about") == 0) {
        rc = command_about(app);
    } else {
        fprintf(stderr, "unknown command: %s\n\n", command);
        fputs(usage_text, stderr);
        rc = 1;
    }

    /* Detached HTTP threads may still be draining when the process exits;
       the OS reclaims the application in that case. */
    if (!served) lc_app_destroy(app);
    return rc;
}
