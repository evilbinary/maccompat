/*
 * sqlite.c - 让依赖 Apple 私有 SQLite 符号的框架在新版 sqlite 下仍能绑定
 *
 * 背景: 部分程序(如 Bun 构建的 CLI)在运行期 dlopen 系统 /usr/lib/libsqlite3.dylib。
 * 10.15 自带 3.28, 不支持 RETURNING 等新语法, 所以我们要预加载一份新版 sqlite
 * 并把它伪装成系统路径(docs/design.md 有机制说明)。
 *
 * 副作用: 扁平命名空间下, CoreData 等框架会优先命中我们的新库, 而新库没有
 * Apple 的私有扩展。这里补上: db_clone 用备份 API 真实现, 其余做桩。
 */
#include <dlfcn.h>
#include "compat.h"

int compat_db_clone(sqlite3 *, sqlite3 **) __asm__("__sqlite3_db_clone");
int compat_snapshot_get(sqlite3 *, const char *, sqlite3_snapshot **) __asm__("_sqlite3_snapshot_get");
int compat_snapshot_open(sqlite3 *, const char *, sqlite3_snapshot *) __asm__("_sqlite3_snapshot_open");
void compat_snapshot_free(sqlite3_snapshot *) __asm__("_sqlite3_snapshot_free");
int compat_intarray_create(sqlite3 *, const char *, sqlite3_intarray **) __asm__("_sqlite3_intarray_create");
int compat_intarray_bind(sqlite3_intarray *, int, sqlite3_int64 *) __asm__("_sqlite3_intarray_bind");

/* __sqlite3_db_clone(db, &newdb): 复制一个数据库连接, 用备份 API 等价实现。
 * 符号解析用 dlsym(RTLD_DEFAULT), 避免本库对 sqlite 产生静态依赖。 */
int compat_db_clone(sqlite3 *db, sqlite3 **ppNew)
{
    static int (*p_open)(const char *, sqlite3 **);
    static sqlite3_backup *(*p_init)(sqlite3 *, const char *, sqlite3 *, const char *);
    static int (*p_step)(sqlite3_backup *, int);
    static int (*p_finish)(sqlite3_backup *);
    static int (*p_close)(sqlite3 *);

    if (!p_open) {
        p_open = (int (*)(const char *, sqlite3 **))dlsym(RTLD_DEFAULT, "sqlite3_open");
        p_init = (sqlite3_backup *(*)(sqlite3 *, const char *, sqlite3 *, const char *))
            dlsym(RTLD_DEFAULT, "sqlite3_backup_init");
        p_step = (int (*)(sqlite3_backup *, int))dlsym(RTLD_DEFAULT, "sqlite3_backup_step");
        p_finish = (int (*)(sqlite3_backup *))dlsym(RTLD_DEFAULT, "sqlite3_backup_finish");
        p_close = (int (*)(sqlite3 *))dlsym(RTLD_DEFAULT, "sqlite3_close");
    }
    if (!ppNew) return SQLITE_COMPAT_MISUSE;
    *ppNew = 0;
    if (!p_open || !p_init || !p_step || !p_finish) return SQLITE_COMPAT_MISUSE;

    sqlite3 *dest = 0;
    if (p_open(":memory:", &dest) != SQLITE_COMPAT_OK) {
        if (dest && p_close) p_close(dest);
        return SQLITE_COMPAT_ERROR;
    }

    sqlite3_backup *bk = p_init(dest, "main", db, "main");
    if (!bk) {
        if (p_close) p_close(dest);
        return SQLITE_COMPAT_ERROR;
    }

    p_step(bk, -1);
    int rc = p_finish(bk);
    if (rc != SQLITE_COMPAT_OK) {
        if (p_close) p_close(dest);
        return rc;
    }

    *ppNew = dest;
    return SQLITE_COMPAT_OK;
}

int compat_snapshot_get(sqlite3 *db, const char *z, sqlite3_snapshot **ps)
{ (void)db; (void)z; if (ps) *ps = 0; return SQLITE_COMPAT_ERROR; }

int compat_snapshot_open(sqlite3 *db, const char *z, sqlite3_snapshot *s)
{ (void)db; (void)z; (void)s; return SQLITE_COMPAT_ERROR; }

void compat_snapshot_free(sqlite3_snapshot *s) { (void)s; }

int compat_intarray_create(sqlite3 *db, const char *zName, sqlite3_intarray **pp)
{ (void)db; (void)zName; if (pp) *pp = 0; return SQLITE_COMPAT_ERROR; }

int compat_intarray_bind(sqlite3_intarray *p, int n, sqlite3_int64 *a)
{ (void)p; (void)n; (void)a; return SQLITE_COMPAT_ERROR; }
