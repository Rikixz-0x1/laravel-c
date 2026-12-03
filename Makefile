PREFIX   ?= /usr/local
DATADIR  ?= $(PREFIX)/share/laravel-c

CC       ?= cc
CFLAGS   ?= -O2 -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation -D_GNU_SOURCE -Iinclude -I.
LDFLAGS  ?= -pthread -lsqlite3

BUILD    := build
LIB      := $(BUILD)/liblaravelc.a
TARGET   := $(BUILD)/laravelc
BENCH    := $(BUILD)/lcbench

FW_SRC   := src/lc.c src/mem.c src/str.c src/json.c src/http.c src/router.c \
            src/app.c src/db.c src/support.c src/server.c src/cli.c src/migrator.c
FW_OBJ   := $(patsubst src/%.c,$(BUILD)/obj/%.o,$(FW_SRC))

APP_SRC  := bootstrap/app.c routes/web.c app/Providers/AppServiceProvider.c \
            app/Http/Controllers/SystemController.c app/Http/Controllers/UserController.c
APP_OBJ  := $(patsubst %.c,$(BUILD)/app/%.o,$(APP_SRC))
HEADERS  := $(wildcard include/lc/*.h) $(wildcard app/Http/Controllers/*.h) \
            $(wildcard app/Providers/*.h) $(wildcard routes/*.h) bootstrap/app.h

.PHONY: all clean run migrate seed bench bench-compare lib artisan public/index install

all: $(TARGET) $(LIB) $(BENCH) artisan public/index

lib: $(LIB)

$(LIB): $(FW_OBJ)
	@mkdir -p $(dir $@)
	ar rcs $@ $^

$(BUILD)/obj/%.o: src/%.c $(HEADERS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/app/%.o: %.c $(HEADERS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(TARGET): artisan.c $(APP_OBJ) $(LIB)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -o $@ artisan.c $(APP_OBJ) $(LIB) $(LDFLAGS)

public/index: public/index.c $(APP_OBJ) $(LIB)
	$(CC) $(CFLAGS) -o $@ public/index.c $(APP_OBJ) $(LIB) $(LDFLAGS)

$(BENCH): bench/loadtest.c
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -o $@ bench/loadtest.c -pthread

artisan: $(TARGET)
	cp $(TARGET) artisan

run: $(TARGET)
	./$(TARGET) serve --port 8080

migrate: $(TARGET)
	./$(TARGET) db:migrate
	./$(TARGET) db:seed

seed: $(TARGET)
	./$(TARGET) db:seed

bench: $(BENCH)

bench-compare: all
	python3 benchmarks/compare.py

install: $(LIB) $(TARGET)
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(DATADIR)/include/lc \
	           $(DESTDIR)$(DATADIR)/lib $(DESTDIR)$(DATADIR)/skeleton
	install -m 0755 $(TARGET) $(DESTDIR)$(PREFIX)/bin/laravelc-bin
	printf '#!/bin/sh\nexport LARAVELC_HOME="$${LARAVELC_HOME:-%s}"\nexec %s/bin/laravelc-bin "$$@"\n' \
	    "$(DATADIR)" "$(PREFIX)" > $(DESTDIR)$(PREFIX)/bin/laravelc
	chmod 0755 $(DESTDIR)$(PREFIX)/bin/laravelc
	install -m 0644 include/lc/*.h $(DESTDIR)$(DATADIR)/include/lc/
	install -m 0644 $(LIB) $(DESTDIR)$(DATADIR)/lib/liblaravelc.a
	cp -R skeleton/. $(DESTDIR)$(DATADIR)/skeleton/

clean:
	rm -rf $(BUILD) artisan public/index database/database.sqlite \
	       database/database.sqlite-shm database/database.sqlite-wal
