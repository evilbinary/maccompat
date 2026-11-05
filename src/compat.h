/*
 * maccompat.h - 各模块共用的基础类型与常量
 *
 * 这里刻意不复用系统头文件里的 ICU / SQLite 定义: 目标机器上的头文件版本
 * 比目标程序期望的老, 直接包含容易踩到原型不一致的坑(参见 docs/design.md)。
 */
#ifndef MACCOMPAT_H
#define MACCOMPAT_H

#include <stddef.h>
#include <stdint.h>

/* ---- ICU 基础类型 ---- */
typedef int32_t UErrorCode;
typedef uint16_t UChar;

#define U_COMPAT_UNSUPPORTED ((UErrorCode)16) /* U_UNSUPPORTED_ERROR */

/* ---- SQLite 基础类型 ---- */
typedef struct sqlite3 sqlite3;
typedef struct sqlite3_backup sqlite3_backup;
typedef struct sqlite3_snapshot sqlite3_snapshot;
typedef struct sqlite3_intarray sqlite3_intarray;
typedef long long sqlite3_int64;

#define SQLITE_COMPAT_OK 0
#define SQLITE_COMPAT_ERROR 1
#define SQLITE_COMPAT_MISUSE 21

#endif /* MACCOMPAT_H */
