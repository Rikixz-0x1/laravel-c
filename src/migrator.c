#include "lc/migrator.h"

#include "lc/db.h"
#include "lc/support.h"

#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>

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

static int cmp_names(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static bool ends_with(const char *s, const char *suffix)
{
    size_t n = strlen(s), m = strlen(suffix);
    return n >= m && strcmp(s + n - m, suffix) == 0;
}

static char **list_migrations(lc_app *app, size_t *count)
{
    char dir_path[1200];
    snprintf(dir_path, sizeof(dir_path), "%s/database/migrations", app->base_path);

    DIR *dir = opendir(dir_path);
    if (!dir) {
        lc_error("migrations: cannot open %s", dir_path);
        *count = 0;
        return NULL;
    }

    size_t cap = 16, n = 0;
    char **names = lc_xmalloc(cap * sizeof(char *));
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') continue;
        if (!ends_with(entry->d_name, ".sql")) continue;
        if (n == cap) {
            cap *= 2;
            names = lc_xrealloc(names, cap * sizeof(char *));
        }
        names[n++] = lc_xstrdup(entry->d_name);
    }
    closedir(dir);
    qsort(names, n, sizeof(char *), cmp_names);
    *count = n;
    return names;
}

static int ensure_migrations_table(lc_db *db)
{
    return lc_db_exec(db,
        "CREATE TABLE IF NOT EXISTS migrations ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " migration TEXT NOT NULL UNIQUE,"
        " batch INTEGER NOT NULL,"
        " ran_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP"
        ")");
}

static bool migration_ran(lc_db *db, const char *name)
{
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->handle,
                           "SELECT 1 FROM migrations WHERE migration = ?",
                           -1, &stmt, NULL) != SQLITE_OK)
        return false;
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_TRANSIENT);
    bool ran = sqlite3_step(stmt) == SQLITE_ROW;
    sqlite3_finalize(stmt);
    return ran;
}

static long long next_batch(lc_db *db)
{
    sqlite3_stmt *stmt = NULL;
    long long batch = 1;
    if (sqlite3_prepare_v2(db->handle,
                           "SELECT COALESCE(MAX(batch), 0) + 1 FROM migrations",
                           -1, &stmt, NULL) == SQLITE_OK) {
        if (sqlite3_step(stmt) == SQLITE_ROW)
            batch = sqlite3_column_int64(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return batch;
}

static int record_migration(lc_db *db, const char *name, long long batch)
{
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->handle,
            "INSERT INTO migrations (migration, batch) VALUES (?, ?)",
            -1, &stmt, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 2, batch);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int lc_migrate(lc_app *app)
{
    lc_db *db = lc_app_make(app, "db");
    if (!db || !db->handle) {
        lc_error("migrate: database is not available");
        return 1;
    }
    if (ensure_migrations_table(db) != SQLITE_OK) {
        lc_error("migrate: %s", lc_db_error(db));
        return 1;
    }

    size_t count = 0;
    char **names = list_migrations(app, &count);
    long long batch = next_batch(db);
    int ran = 0;

    for (size_t i = 0; i < count; i++) {
        if (migration_ran(db, names[i])) continue;

        char path[1400];
        snprintf(path, sizeof(path), "%s/database/migrations/%s",
                 app->base_path, names[i]);
        char *sql = read_file(path);
        if (!sql) {
            lc_error("migrate: cannot read %s", path);
            continue;
        }

        printf("   Migrating: %s\n", names[i]);
        lc_db_exec(db, "BEGIN IMMEDIATE");
        int rc = lc_db_exec(db, sql);
        free(sql);
        if (rc != SQLITE_OK) {
            lc_db_exec(db, "ROLLBACK");
            lc_error("migrate: %s failed: %s", names[i], lc_db_error(db));
            for (size_t j = 0; j < count; j++) free(names[j]);
            free(names);
            return 1;
        }
        if (record_migration(db, names[i], batch) != 0) {
            lc_db_exec(db, "ROLLBACK");
            lc_error("migrate: could not record %s: %s", names[i],
                     lc_db_error(db));
            for (size_t j = 0; j < count; j++) free(names[j]);
            free(names);
            return 1;
        }
        lc_db_exec(db, "COMMIT");
        printf("   Migrated:  %s\n", names[i]);
        ran++;
    }

    for (size_t i = 0; i < count; i++) free(names[i]);
    free(names);

    if (ran == 0) printf("   Nothing to migrate.\n");
    else printf("\n   %d migration%s applied.\n", ran, ran == 1 ? "" : "s");
    return 0;
}

int lc_migrate_status(lc_app *app)
{
    lc_db *db = lc_app_make(app, "db");
    if (!db || !db->handle) {
        lc_error("migrate:status: database is not available");
        return 1;
    }
    ensure_migrations_table(db);

    size_t count = 0;
    char **names = list_migrations(app, &count);

    printf("\n  %-8s %s\n", "Ran?", "Migration");
    printf("  %-8s %s\n", "-----", "---------");
    for (size_t i = 0; i < count; i++) {
        printf("  %-8s %s\n", migration_ran(db, names[i]) ? "Yes" : "No",
               names[i]);
    }
    if (count == 0) printf("  (no migration files)\n");
    printf("\n");

    for (size_t i = 0; i < count; i++) free(names[i]);
    free(names);
    return 0;
}

int lc_seed(lc_app *app)
{
    lc_db *db = lc_app_make(app, "db");
    if (!db || !db->handle) {
        lc_error("db:seed: database is not available");
        return 1;
    }

    char path[1200];
    snprintf(path, sizeof(path), "%s/database/seeders/DatabaseSeeder.sql",
             app->base_path);
    char *sql = read_file(path);
    if (!sql) {
        snprintf(path, sizeof(path), "%s/database/seed.sql", app->base_path);
        sql = read_file(path);
    }
    if (!sql) {
        lc_error("db:seed: no seeder found (expected database/seeders/DatabaseSeeder.sql)");
        return 1;
    }

    int rc = lc_db_exec(db, sql);
    free(sql);
    if (rc != SQLITE_OK) {
        lc_error("db:seed failed: %s", lc_db_error(db));
        return 1;
    }
    printf("   Database seeding completed successfully.\n");
    return 0;
}
