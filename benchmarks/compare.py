#!/usr/bin/env python3
"""
Benchmark Laravel C against the Laravel PHP reference app.

Builds both, starts each server on its own port, then drives them with the
bundled lcbench load generator (keep-alive capable, unlike ab/wrk defaults).

Usage:
    python3 benchmarks/compare.py
    BENCH_ROUNDS=5 BENCH_CONNECTIONS=16 python3 benchmarks/compare.py

Results are printed and written to benchmarks/results.md.
"""

from __future__ import annotations

import json
import os
import platform
import shutil
import signal
import socket
import statistics
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BENCH = ROOT / "build" / "lcbench"
PHP_APP = ROOT / "benchmarks" / "php-app"
RESULTS = ROOT / "benchmarks" / "results.md"

C_PORT = int(os.environ.get("BENCH_C_PORT", "18080"))
PHP_PORT = int(os.environ.get("BENCH_PHP_PORT", "18081"))
ROUNDS = int(os.environ.get("BENCH_ROUNDS", "3"))
CONNECTIONS = int(os.environ.get("BENCH_CONNECTIONS", "8"))
C_REQUESTS = int(os.environ.get("BENCH_C_REQUESTS", "4000"))
C_KEEPALIVE_REQUESTS = int(os.environ.get("BENCH_C_KEEPALIVE_REQUESTS", "20000"))
PHP_REQUESTS = int(os.environ.get("BENCH_PHP_REQUESTS", "1000"))

ROUTES = [
    ("GET /api/ping", "/api/ping"),
    ("GET /api/items/42", "/api/items/42"),
    ("GET /api/compute?n=18", "/api/compute?n=18"),
]


def run(cmd, cwd=None, check=True, timeout=300, env=None):
    return subprocess.run(
        cmd, cwd=cwd, check=check, timeout=timeout, env=env,
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
    )


def port_free(port: int) -> bool:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            sock.bind(("127.0.0.1", port))
            return True
        except OSError:
            return False


def wait_for(url: str, timeout: float = 20.0) -> None:
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            with socket.create_connection(("127.0.0.1", int(url.split(":")[2].split("/")[0])), timeout=0.5):
                return
        except OSError:
            time.sleep(0.1)
    raise RuntimeError(f"server did not start: {url}")


def bench_once(url: str, requests: int, close_mode: bool) -> dict:
    cmd = [str(BENCH), "-u", url, "-c", str(CONNECTIONS), "-n", str(requests),
           "-w", str(max(20, requests // 20))]
    if close_mode:
        cmd.append("--close")
    out = run(cmd, cwd=ROOT, check=False)
    try:
        data = json.loads(out.stdout)
    except json.JSONDecodeError as exc:
        raise RuntimeError(f"lcbench failed:\n{out.stdout}\n{out.stderr}") from exc
    if data.get("errors"):
        print(f"warning: {data['errors']} errors for {url}", file=sys.stderr)
    return data


def median_metric(samples: list[dict], key: str) -> float:
    return statistics.median(sample[key] for sample in samples)


def median_latency(samples: list[dict], key: str) -> float:
    return statistics.median(sample["latency_ms"][key] for sample in samples)


def start_c_server() -> subprocess.Popen:
    log = open("/tmp/laravelc-bench.log", "w")
    proc = subprocess.Popen(
        [str(ROOT / "build" / "laravelc"), "serve", "--port", str(C_PORT),
         "--max-conns", "512"],
        cwd=ROOT, stdout=log, stderr=subprocess.STDOUT,
        start_new_session=True,
    )
    wait_for(f"http://127.0.0.1:{C_PORT}/api/ping")
    return proc


def start_php_server() -> subprocess.Popen:
    env = os.environ.copy()
    env["PHP_CLI_SERVER_WORKERS"] = "8"
    env["APP_ENV"] = "production"
    log = open("/tmp/laravel-php-bench.log", "w")
    proc = subprocess.Popen(
        ["php", "-d", "opcache.enable_cli=1", "-d", "opcache.jit=off",
         "-S", f"127.0.0.1:{PHP_PORT}", "-t", "public"],
        cwd=PHP_APP, stdout=log, stderr=subprocess.STDOUT,
        env=env, start_new_session=True,
    )
    wait_for(f"http://127.0.0.1:{PHP_PORT}/api/ping")
    return proc


def stop(proc: subprocess.Popen | None) -> None:
    if not proc:
        return
    try:
        os.killpg(os.getpgid(proc.pid), signal.SIGTERM)
    except ProcessLookupError:
        return
    try:
        proc.wait(timeout=5)
    except subprocess.TimeoutExpired:
        try:
            os.killpg(os.getpgid(proc.pid), signal.SIGKILL)
        except ProcessLookupError:
            pass


def main() -> int:
    if not port_free(C_PORT) or not port_free(PHP_PORT):
        print(f"ports {C_PORT}/{PHP_PORT} are busy; free them first", file=sys.stderr)
        return 1

    print("building Laravel C...")
    run(["make", "-s", "all"], cwd=ROOT)
    run([str(ROOT / "build" / "laravelc"), "db:migrate"], cwd=ROOT)
    run([str(ROOT / "build" / "laravelc"), "db:seed"], cwd=ROOT)

    php_ok = (PHP_APP / "artisan").exists() and shutil.which("php") is not None
    if not php_ok:
        print("php app not found; run `composer create-project laravel/laravel:^12.0 "
              "benchmarks/php-app` first", file=sys.stderr)

    c_proc = php_proc = None
    try:
        print(f"starting Laravel C on :{C_PORT}...")
        c_proc = start_c_server()

        if php_ok:
            print(f"starting Laravel PHP on :{PHP_PORT}...")
            php_proc = start_php_server()

        urls = {
            "C close": f"http://127.0.0.1:{C_PORT}",
            "C keep-alive": f"http://127.0.0.1:{C_PORT}",
            "PHP": f"http://127.0.0.1:{PHP_PORT}",
        }

        rows = []
        for label, path in ROUTES:
            print(f"\n{label}")
            samples = {"c_close": [], "c_keepalive": [], "php": []}

            for round_no in range(ROUNDS):
                samples["c_close"].append(
                    bench_once(urls["C close"] + path, C_REQUESTS, True))
                samples["c_keepalive"].append(
                    bench_once(urls["C keep-alive"] + path,
                               C_KEEPALIVE_REQUESTS, False))
                if php_proc:
                    samples["php"].append(
                        bench_once(urls["PHP"] + path, PHP_REQUESTS, True))

                print(f"  round {round_no + 1}/{ROUNDS}: "
                      f"C close {samples['c_close'][-1]['rps']:.0f} rps, "
                      f"C keep-alive {samples['c_keepalive'][-1]['rps']:.0f} rps"
                      + (f", PHP {samples['php'][-1]['rps']:.0f} rps"
                         if php_proc else ""))

            row = {
                "route": label,
                "c_close": median_metric(samples["c_close"], "rps"),
                "c_keepalive": median_metric(samples["c_keepalive"], "rps"),
                "php": median_metric(samples["php"], "rps") if php_proc else None,
                "c_close_p99": median_latency(samples["c_close"], "p99"),
                "c_keepalive_p99": median_latency(samples["c_keepalive"], "p99"),
                "php_p99": median_latency(samples["php"], "p99") if php_proc else None,
            }
            rows.append(row)

        render(rows, php_ok)
        return 0
    finally:
        stop(php_proc)
        stop(c_proc)


def render(rows: list[dict], php_ok: bool) -> None:
    cpus = os.cpu_count() or 0
    try:
        cpu_model = ""
        with open("/proc/cpuinfo") as fp:
            for line in fp:
                if line.startswith("model name"):
                    cpu_model = line.split(":", 1)[1].strip()
                    break
    except OSError:
        cpu_model = platform.processor()

    php_version = "missing"
    if php_ok:
        php_version = run(["php", "-v"], check=False).stdout.splitlines()[0]

    lines = []
    lines.append("# Laravel C vs Laravel 12 (PHP) — benchmark")
    lines.append("")
    lines.append(f"- Generated: {time.strftime('%Y-%m-%d %H:%M:%S')}")
    lines.append(f"- Host: {platform.node()} — {cpu_model} ({cpus} threads)")
    lines.append(f"- Kernel: {platform.system()} {platform.release()}")
    lines.append(f"- Compiler: {run(['cc', '--version'], check=False).stdout.splitlines()[0]}")
    lines.append(f"- Laravel C: 0.1.0 (built-in HTTP server, SQLite {sqlite_version()})")
    lines.append(f"- PHP: {php_version}, Laravel 12.x, `php -S` with 8 workers")
    lines.append(f"- Load: lcbench, {CONNECTIONS} connections, median of {ROUNDS} rounds")
    lines.append("")

    if php_ok:
        lines.append("| Route | Laravel C close | Laravel C keep-alive | Laravel PHP | Speedup close | Speedup keep-alive |")
        lines.append("|---|---:|---:|---:|---:|---:|")
        for row in rows:
            close_speed = row["c_close"] / row["php"] if row["php"] else 0
            keep_speed = row["c_keepalive"] / row["php"] if row["php"] else 0
            lines.append(
                f"| `{row['route']}` | {row['c_close']:,.0f} req/s | "
                f"{row['c_keepalive']:,.0f} req/s | {row['php']:,.0f} req/s | "
                f"{close_speed:.1f}× | {keep_speed:.1f}× |")
        lines.append("")
        lines.append("| Route | C close p99 | C keep-alive p99 | PHP p99 |")
        lines.append("|---|---:|---:|---:|")
        for row in rows:
            lines.append(
                f"| `{row['route']}` | {row['c_close_p99']:.2f} ms | "
                f"{row['c_keepalive_p99']:.2f} ms | {row['php_p99']:.2f} ms |")
    else:
        lines.append("| Route | Laravel C close | Laravel C keep-alive |")
        lines.append("|---|---:|---:|")
        for row in rows:
            lines.append(f"| `{row['route']}` | {row['c_close']:,.0f} req/s | "
                         f"{row['c_keepalive']:,.0f} req/s |")

    lines.append("")
    lines.append("## Notes")
    lines.append("")
    lines.append("- Both apps expose byte-identical JSON for `/api/ping` and "
                 "`/api/items/{id}`; `/api/compute?n=18` runs the same naive "
                 "recursive Fibonacci in both languages.")
    lines.append("- PHP has no FPM in this environment, so the reference runs on "
                 "PHP's built-in server. It does **not** support keep-alive and "
                 "closes every connection, so PHP numbers are pessimistic "
                 "compared with a production php-fpm + nginx deployment.")
    lines.append("- The `close` column sends `Connection: close` to both servers, "
                 "making connection handling comparable to the PHP dev server. "
                 "The keep-alive column shows Laravel C under its normal mode.")
    lines.append("- Laravel's web middleware (sessions, CSRF, cookies) is bypassed "
                 "in both apps: the PHP benchmark routes are registered without "
                 "the web group, so this measures kernel + router + JSON.")
    lines.append("- Database endpoints were excluded because this PHP build ships "
                 "without pdo_sqlite; the C app's SQLite query builder is "
                 "exercised by `/api/users` but not benchmarked against PHP.")
    lines.append("")

    text = "\n".join(lines)
    print("\n" + text)
    RESULTS.write_text(text + "\n")
    print(f"\nwritten to {RESULTS.relative_to(ROOT)}")


def sqlite_version() -> str:
    try:
        out = run(["sqlite3", "--version"], check=False).stdout
        return out.split()[0] if out else "3.x"
    except Exception:
        return "3.x"


if __name__ == "__main__":
    raise SystemExit(main())
