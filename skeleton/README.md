# {{APP_NAME}}

A Laravel-structured C application built on the Laravel C framework.

```bash
./artisan db:migrate --seed
./artisan serve
```

Open http://localhost:8000.

## Layout

```
app/Http/Controllers/   controllers
app/Providers/          service providers
bootstrap/app.c         application bootstrap
config/app.conf         configuration
database/migrations/    SQL migrations
database/seeders/       seeders
public/index.c          HTTP entry point
resources/views/        view templates
routes/web.c            route definitions
artisan.c               console entry point
vendor/laravel-c/       vendored framework (headers + static library)
```

## Artisan

```bash
./artisan route:list
./artisan db:migrate
./artisan migrate:status
./artisan db:seed
./artisan make:controller PostController
./artisan make:model Post
./artisan make:migration create_posts_table
```
