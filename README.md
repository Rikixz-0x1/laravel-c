# Laravel C

The Laravel application design — `artisan`, `bootstrap/`, `routes/`,
`app/Http/Controllers`, service providers, migrations, seeders, views — rewritten
as a **C11 framework**. Same layout, same concepts, compiled binary. No PHP, no
interpreter, no framework boot per request.

```bash
laravelc new blog        # creates a Laravel-structured C project
cd blog
make
./artisan db:migrate --seed
./artisan serve
```

This is a working framework core, not a line-for-line copy of the ~1M-line
Laravel codebase. See [`docs/LARAVEL_MAP.md`](docs/LARAVEL_MAP.md) for exactly
what is ported, partial, or not ported yet.

---

## Benchmark: Laravel C vs Laravel 12 (PHP)

Measured on the same machine, same routes, same JSON payloads, using the
bundled `lcbench` keep-alive load generator. Median of 3 rounds, 8 connections.
Full report: [`benchmarks/results.md`](benchmarks/results.md).

| Route | Laravel C (close) | Laravel C (keep-alive) | Laravel PHP | Speedup close | Speedup keep-alive |
|---|---:|---:|---:|---:|---:|
| `GET /api/ping` | 25,995 req/s | 369,740 req/s | 1,609 req/s | **16.2×** | **229.8×** |
| `GET /api/items/42` | 27,883 req/s | 335,560 req/s | 1,619 req/s | **17.2×** | **207.3×** |
| `GET /api/compute?n=18` | 26,320 req/s | 265,838 req/s | 1,314 req/s | **20.0×** | **202.3×** |

| Route | C close p99 | C keep-alive p99 | PHP p99 |
|---|---:|---:|---:|
| `GET /api/ping` | 0.31 ms | 0.05 ms | 9.62 ms |
| `GET /api/items/42` | 0.33 ms | 0.05 ms | 9.51 ms |
| `GET /api/compute?n=18` | 0.38 ms | 0.07 ms | 13.17 ms |

Host: i5-13420H (12 threads), Linux 7.3, GCC 16.2, PHP 8.5.13.

**Fairness notes**

- PHP has no FPM in this environment, so the reference runs on `php -S` with
  8 workers. PHP's built-in server **does not support keep-alive**, so the
  `close` column also forces `Connection: close` on the C server for an
  apples-to-apples connection model. In production, php-fpm + nginx would be
  faster than the PHP numbers shown, but still boots the framework per request.
- The PHP benchmark routes are registered **without** the web middleware group
  (no sessions, cookies, or CSRF) so both sides measure kernel + router +
  JSON serialization.
- Database endpoints are excluded from the comparison because this PHP build
  lacks `pdo_sqlite`. The C app's query builder is still exercised by the
  `/api/users` endpoints.

Run it yourself:

```bash
make bench-compare
```

The script builds both servers, starts them on ports 18080/18081, runs the
load test, and rewrites `benchmarks/results.md`.

---

## The Laravel layout, in C

```
artisan.c                 console entry point     (artisan)
public/index.c            HTTP entry point        (public/index.php)
bootstrap/app.c           boot the kernel         (bootstrap/app.php)
routes/web.c              route table             (routes/web.php)
app/Http/Controllers/     controllers
app/Providers/            service providers
config/app.conf           configuration           (config/*.php)
database/migrations/      timestamped SQL migrations
database/seeders/         seeders
resources/views/          view templates
vendor/laravel-c/         framework headers + liblaravelc.a
```

The framework itself lives in `include/lc/` and `src/`, and builds a static
library plus a demo application:

```
include/lc/          public headers
  app.h              kernel, config, container, providers
  http.h             request / response / middleware
  router.h           routes, parameters, method matching
  cli.h              artisan-style command runner
  migrator.h         migration runner + seeder
  db.h               SQLite query builder
  support.h          validator, logger, view engine
  server.h           HTTP/1.1 server
  mem.h, str.h       arena allocator, string builder
  json.h             JSON writer + parser

src/                 framework implementation
build/liblaravelc.a  static library linked into applications
skeleton/            project template used by `laravelc new`
bench/loadtest.c     lcbench load generator
benchmarks/          Laravel 12 reference app + comparison script + results
docs/                Laravel → C mapping
```

### Artisan commands

```bash
./artisan new blog                # create a project (scaffolds + vendors + builds)
./artisan serve [--port 8080]     # start the HTTP server
./artisan route:list              # list registered routes
./artisan db:migrate [--seed]     # run database/migrations
./artisan migrate:status          # show ran/pending migrations
./artisan db:seed                 # run database/seeders/DatabaseSeeder.sql
./artisan make:controller PostController
./artisan make:model Post
./artisan make:migration create_posts_table
./artisan make:seeder PostSeeder
./artisan make:middleware EnsureToken
./artisan about
```

`laravelc new` copies the skeleton, substitutes the app name, vendors the
framework (`vendor/laravel-c/include` + `liblaravelc.a`), writes `.env` with a
random `APP_KEY`, and compiles both entry points.

### Install the CLI

```bash
sudo make install                 # binary + headers + lib + skeleton
laravelc new blog
```

`make install PREFIX=$HOME/.local` installs without root; the wrapper sets
`LARAVELC_HOME` so `new` can find the framework inside the install prefix.
`LARAVELC_HOME` can also point at a checkout (`build/liblaravelc.a` required).

### Adding a route

```c
/* routes/web.c */
#include "routes/web.h"
#include "app/Http/Controllers/Controller.h"

void routes_register(lc_router *router)
{
    lc_router_get(router, "/", home_index);
    lc_router_get(router, "/api/ping", ping_index);
}
```

### Adding a provider

```c
/* app/Providers/AppServiceProvider.c */
static void boot_http(lc_app *app)
{
    lc_app_middleware(app, middleware_cors);
}

void app_register_providers(lc_app *app)
{
    lc_app_register(app, (lc_provider){
        .name = "DatabaseServiceProvider",
        .register_fn = register_database,
    });
    lc_app_register(app, (lc_provider){
        .name = "HttpServiceProvider",
        .boot_fn = boot_http,
    });
    lc_app_register(app, (lc_provider){
        .name = "RouteServiceProvider",
        .boot_fn = boot_routes,
    });
}
```

---

## Quick start (this repo)

Requirements: a C11 compiler, GNU make, SQLite 3 development headers.
PHP + Composer are only needed for the comparison app.

```bash
# Debian/Ubuntu
sudo apt install build-essential libsqlite3-dev

# Arch
sudo pacman -S base-devel sqlite

make
./artisan db:migrate --seed
./artisan serve --port 8080
```

```bash
curl http://127.0.0.1:8080/api/ping
curl "http://127.0.0.1:8080/api/compute?n=10"
curl http://127.0.0.1:8080/api/items/42
curl "http://127.0.0.1:8080/api/users?limit=3"

curl -X POST http://127.0.0.1:8080/api/users \
  -H 'Content-Type: application/json' \
  -d '{"name":"Ada Lovelace","email":"ada@example.com"}'
```

Open `http://127.0.0.1:8080/` for the rendered dashboard (the view engine,
not a static file).

---

## API

| Method | URI | Description |
|---|---|---|
| GET | `/` | Welcome page rendered by the C view engine |
| GET | `/api/ping` | Minimal JSON round-trip |
| GET | `/api/health` | Runtime info |
| GET | `/api/compute?n=25` | Recursive Fibonacci benchmark endpoint |
| GET | `/api/items/{id}` | Route parameter + nested JSON |
| GET | `/api/users?limit=25&offset=0` | SQLite list |
| GET | `/api/users/{id}` | Fetch one user |
| POST | `/api/users` | Validate + insert |
| PUT | `/api/users/{id}` | Validate + update |
| DELETE | `/api/users/{id}` | Delete |

Validation errors come back Laravel-style:

```json
{
  "message": "The given data was invalid.",
  "errors": {
    "email": ["The email field must be a valid email address."]
  }
}
```

---

## Request lifecycle

1. `public/index` boots the kernel (`bootstrap/app.c`): config, container,
   providers, routes.
2. The server accepts a connection; each request is parsed into a
   per-connection **arena** — one reset per request, no malloc churn.
3. `lc_app_handle()` runs global middleware (CORS, `X-Powered-By`, optional
   request logging).
4. The router matches exact routes first, then parameterized routes
   (`/api/users/{id}`). HEAD falls back to GET; 405 + `Allow` are generated for
   known paths with the wrong method.
5. Route middleware runs, then the controller fills an `lc_response`.
6. The server writes status line, headers, and body with a single `writev()`.

Why it is fast:

- no framework bootstrap, autoloader, or config parse per request — the kernel
  is built once when the process starts;
- compiled routes and controllers, no reflection;
- request memory from an arena allocator, reused across keep-alive requests;
- one process, thread-per-connection, `TCP_NODELAY`, zero-copy-ish `writev`;
- SQLite in WAL mode with prepared statements for DB routes.

---

## Laravel mapping (short version)

| Laravel | Laravel C |
|---|---|
| `Illuminate\Foundation\Http\Kernel` | `lc_app_handle` |
| Service container / providers | `lc_container`, `lc_provider` |
| `Illuminate\Routing\Router` | `lc_router` |
| `Request` / `Response` | `lc_request` / `lc_response` |
| Middleware | `lc_middleware_fn` |
| Blade | `lc_view_render` |
| Validator | `lc_validate` |
| Eloquent / query builder | `lc_query` on SQLite |
| `artisan` | the `artisan` binary + `src/cli.c` |
| `.env` + `config/*.php` | `.env` + `config/app.conf` |
| Migrations + seeders | `database/migrations`, `database/seeders` |
| `php artisan make:*` | `laravelc make:*` generators |
| Composer packages | `vendor/laravel-c` (headers + static library) |

Detailed table with status per component: [`docs/LARAVEL_MAP.md`](docs/LARAVEL_MAP.md).

---

## Configuration

`config/app.conf` holds defaults:

```ini
app.name = Laravel C
app.env = local
app.debug = true
server.host = 0.0.0.0
server.port = 8080
server.max_connections = 1024
logging.requests = false
```

Environment variables override config. Dots map to underscores and uppercase:
`app.env` → `APP_ENV`, `server.port` → `SERVER_PORT`. `.env` is loaded at boot
and real environment variables win. `PORT` overrides the listening port.

Server flags:

```bash
./artisan serve --port 9000 --host 127.0.0.1 \
  --max-conns 2048 --keepalive 30
```

---

## Scope and limitations

Implemented and tested: project scaffolding (`new`), code generators
(`make:controller`, `make:model`, `make:migration`, `make:seeder`,
`make:middleware`), routing with parameters, global and per-route middleware,
JSON request parsing, validation, SQLite migrations/seeding with a `migrations`
table and batch tracking, query builder (select/where/insert/update/delete/
order/limit), view rendering, CORS, keep-alive, pipelining, HEAD requests,
405 handling, request size limits.

Not ported yet: queues, events/broadcasting, mail/notifications, auth guards,
sessions, cache, filesystem abstraction, HTTP client, localization,
encryption/hashing, pagination resources, route caching, and TLS/HTTP2.
The built-in server deliberately supports plain HTTP/1.1 only.

Middleware in this version is a before-chain (it can short-circuit or decorate
the response) rather than Laravel's full onion model with post-processing.
