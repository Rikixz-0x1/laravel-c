<?php

use Illuminate\Support\Facades\Route;

/*
|--------------------------------------------------------------------------
| Benchmark routes (no session, no CSRF, no throttle)
|--------------------------------------------------------------------------
| Loaded from bootstrap/app.php via the `then` callback so the comparison
| measures the framework kernel + router + JSON serialization, not the
| cookie/session middleware that web routes carry by default.
*/

function lc_fib(int $n): int
{
    return $n < 2 ? $n : lc_fib($n - 1) + lc_fib($n - 2);
}

Route::get('/', function () {
    return response()->json([
        'message' => 'Laravel benchmark app',
        'runtime' => 'php',
    ]);
});

Route::get('/api/ping', function () {
    return response()->json([
        'pong' => true,
        'framework' => 'Laravel',
        'version' => '12.x',
    ]);
});

Route::get('/api/health', function () {
    return response()->json([
        'status' => 'ok',
        'framework' => 'Laravel',
        'version' => '12.x',
        'uptime_ok' => true,
    ]);
});

Route::get('/api/compute', function (\Illuminate\Http\Request $request) {
    $n = (int) $request->query('n', 25);
    if ($n < 0 || $n > 38) {
        $n = 25;
    }

    return response()->json([
        'n' => $n,
        'result' => lc_fib($n),
    ]);
});

Route::get('/api/items/{id}', function (int $id) {
    return response()->json([
        'id' => $id,
        'name' => 'Item '.$id,
        'price' => (float) $id + 0.5,
        'in_stock' => $id % 2 === 0,
        'tags' => ['alpha', 'beta'],
        'meta' => ['sku' => sprintf('SKU-%04d', $id)],
    ]);
});
