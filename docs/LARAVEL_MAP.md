# Laravel → Laravel C component map

Status legend: **Ported** (working equivalent), **Partial** (subset of the
Laravel behaviour), **–** (not ported).

## Foundation

| Laravel | Laravel C | Status | Notes |
|---|---|---|---|
| `bootstrap/app.php` | `bootstrap/app.c` (`boot_app`) | Ported | Config, container, router created at boot |
| `Illuminate\Foundation\Http\Kernel` | `lc_app_handle` | Ported | Middleware → router → controller |
| `Illuminate\Foundation\Console\Kernel` | `src/cli.c` + `artisan` | Partial | `new`, `serve`, `route:list`, `db:migrate`, `migrate:status`, `db:seed`, `about` |
| Exception handler | `lc_response_error`, `lc_abort` | Partial | JSON errors; no custom render/report hooks |
| Service container | `lc_container` | Partial | Bindings, singletons; no autowiring |
| Service providers | `lc_provider` | Ported | `register_fn` / `boot_fn` lifecycle |
| Facades | `lc_app_make` | Partial | Explicit container access instead of static proxies |
| Config repository | `lc_config` | Ported | `config/app.conf` + env overrides |
| `.env` loading | `lc_config_load_env` | Ported | Real environment wins |
| Package discovery | — | – | Single binary; `laravelc new` vendors headers + static library instead of Composer |

## HTTP

| Laravel | Laravel C | Status | Notes |
|---|---|---|---|
| `Request` | `lc_request` | Partial | Headers, path, query, JSON body, route params; no multipart/files |
| `Response` | `lc_response` | Ported | Status, headers, body, JSON helpers |
| Router | `lc_router` | Partial | GET/POST/PUT/PATCH/DELETE/ANY, `{param}` placeholders; no domains, naming, or route cache |
| Route groups / prefixes | `lc_router_set_prefix` | Partial | Prefix exists; middleware groups are explicit |
| Middleware | `lc_middleware_fn` | Partial | Before-chain; supports short-circuit and response decoration, no post-processing onion |
| CORS | demo middleware | Partial | Permissive `*` middleware in `app_provider.c` |
| Validation | `lc_validate` | Partial | required, nullable, string, integer, numeric, boolean, email, alpha, url, min, max, size, in |
| Form requests | — | – | Call `lc_validate` inside the controller |
| Sessions / cookies / CSRF | — | – | Stateless API kernel |
| Rate limiting | — | – | Not implemented |
| HTTP client | — | – | Not implemented |
| File uploads | — | – | Not implemented |
| Keep-alive / pipelining | `src/server.c` | Ported | HTTP/1.1, `writev`, 431/413 protections |

## Database

| Laravel | Laravel C | Status | Notes |
|---|---|---|---|
| Query builder | `lc_query` | Partial | select, where (string/int), order, limit/offset, insert, update, delete |
| Eloquent ORM | — | – | No models, relationships, casts, or hydration |
| Migrations | `database/migrations/*.sql` | Partial | Timestamp-ordered SQL files, `migrations` table, batches, transactions |
| Seeders | `database/seeders/DatabaseSeeder.sql` | Partial | Plain SQL seeder run by `db:seed` |
| Transactions | — | – | Not exposed yet |
| Pagination | `limit` + `offset` | Partial | Manual; no LengthAwarePaginator JSON |

## Presentation

| Laravel | Laravel C | Status | Notes |
|---|---|---|---|
| Blade | `lc_view_render` | Partial | `{{ key }}` substitution and `{{! raw }}`, HTML escaping; no directives, inheritance, or components |
| View composers / shares | key/value array | Partial | Passed per render call |

## Supporting services

| Laravel | Laravel C | Status |
|---|---|---|
| Logging | `lc_log` | Ported |
| Collections | — | – |
| Carbon | `lc_now_ms`, `lc_rfc1123` | Partial |
| Cache | — | – |
| Queues | — | – |
| Events / listeners | — | – |
| Broadcasting | — | – |
| Mail / notifications | — | – |
| Auth / guards | — | – |
| Encryption / hashing | — | – |
| Filesystem abstraction | — | – |
| Localization | — | – |
| Artisan generators | `make:*` commands | Partial | controller, model, migration, seeder, middleware templates |
| Testing helpers | — | – |

## What a full 1:1 port would take

Laravel 12 is roughly one million lines of PHP across the framework and its
Symfony dependencies. A literal rewrite is a multi-year project. This repo
ports the **application kernel and the path an API request takes**, which is
where the performance difference comes from. The remaining components are
mostly independent services (queues, mail, auth, cache) that can be added
behind the existing container and provider contracts.
