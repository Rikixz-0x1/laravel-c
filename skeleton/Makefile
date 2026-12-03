CC       ?= cc
CFLAGS   ?= -O2 -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation -D_GNU_SOURCE
LDFLAGS  ?= -pthread -lsqlite3

LARAVELC ?= vendor/laravel-c
LIB      := $(LARAVELC)/lib/liblaravelc.a
CFLAGS   += -I$(LARAVELC)/include -I.

APP_SRC  := bootstrap/app.c routes/web.c app/Providers/AppServiceProvider.c \
            app/Http/Controllers/HomeController.c app/Models/User.c
HEADERS  := $(wildcard app/Http/Controllers/*.h) $(wildcard app/Providers/*.h) \
            $(wildcard routes/*.h) bootstrap/app.h

.PHONY: all clean serve migrate seed

all: artisan public/index

artisan: artisan.c $(APP_SRC) $(HEADERS) $(LIB)
	$(CC) $(CFLAGS) -o $@ artisan.c $(APP_SRC) $(LIB) $(LDFLAGS)

public/index: public/index.c $(APP_SRC) $(HEADERS) $(LIB)
	@mkdir -p public
	$(CC) $(CFLAGS) -o $@ public/index.c $(APP_SRC) $(LIB) $(LDFLAGS)

serve: artisan
	./artisan serve

migrate: artisan
	./artisan db:migrate --seed

seed: artisan
	./artisan db:seed

clean:
	rm -f artisan public/index database/database.sqlite \
	      database/database.sqlite-shm database/database.sqlite-wal
