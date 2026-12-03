# Laravel C vs Laravel 12 (PHP) — benchmark

- Generated: 2026-12-03 22:39:46
- Host: archlinux — 13th Gen Intel(R) Core(TM) i5-13420H (12 threads)
- Kernel: Linux 7.3.6-arch1-1
- Compiler: cc (GCC) 16.2.1 20260810
- Laravel C: 0.1.0 (built-in HTTP server, SQLite 3.50.6)
- PHP: PHP 8.5.13 (cli) (built: Nov 19 2026 14:21:43) (NTS), Laravel 12.x, `php -S` with 8 workers
- Load: lcbench, 8 connections, median of 3 rounds

| Route | Laravel C close | Laravel C keep-alive | Laravel PHP | Speedup close | Speedup keep-alive |
|---|---:|---:|---:|---:|---:|
| `GET /api/ping` | 25,995 req/s | 369,740 req/s | 1,609 req/s | 16.2× | 229.8× |
| `GET /api/items/42` | 27,883 req/s | 335,560 req/s | 1,619 req/s | 17.2× | 207.3× |
| `GET /api/compute?n=18` | 26,320 req/s | 265,838 req/s | 1,314 req/s | 20.0× | 202.3× |

| Route | C close p99 | C keep-alive p99 | PHP p99 |
|---|---:|---:|---:|
| `GET /api/ping` | 0.31 ms | 0.05 ms | 9.62 ms |
| `GET /api/items/42` | 0.33 ms | 0.05 ms | 9.51 ms |
| `GET /api/compute?n=18` | 0.38 ms | 0.07 ms | 13.17 ms |

## Notes

- Both apps expose byte-identical JSON for `/api/ping` and `/api/items/{id}`; `/api/compute?n=18` runs the same naive recursive Fibonacci in both languages.
- PHP has no FPM in this environment, so the reference runs on PHP's built-in server. It does **not** support keep-alive and closes every connection, so PHP numbers are pessimistic compared with a production php-fpm + nginx deployment.
- The `close` column sends `Connection: close` to both servers, making connection handling comparable to the PHP dev server. The keep-alive column shows Laravel C under its normal mode.
- Laravel's web middleware (sessions, CSRF, cookies) is bypassed in both apps: the PHP benchmark routes are registered without the web group, so this measures kernel + router + JSON.
- Database endpoints were excluded because this PHP build ships without pdo_sqlite; the C app's SQLite query builder is exercised by `/api/users` but not benchmarked against PHP.

