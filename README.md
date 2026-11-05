# maccompat

在低版本 macOS（10.15.7 已验证）上运行面向 macOS 11/13+ 编译的程序。

不改目标程序、不写包装脚本，只用环境变量注入两个 dylib 来补齐缺失符号和过老的系统库。

以 [opencode](https://opencode.ai) 2.2.5（Bun 1.4 打包）为验证对象：`--version`、`--help`、`models`、TUI 全部可用。

## 能解决的三类报错

| 报错 | 原因 |
| --- | --- |
| `dyld: Symbol not found: _preadv$NOCANCEL`（或 `__ulock_wait2`） | 二进制按 macOS 13 SDK 编译，引用了 macOS 11+ 才有的 libSystem 符号 |
| `TypeError: failed to initialize Segments` | 程序用了 ICU 74+ 的新 API，系统 ICU 太老 |
| `SQLiteError: near "returning": syntax error` | 程序在运行期 dlopen 系统 sqlite（3.28），不支持 `RETURNING` 等新语法 |

## 快速开始

```sh
make                # 编译符号垫片
make install        # 安装到 /usr/local/lib/maccompat
source /usr/local/lib/maccompat/env.sh

opencode            # 之后照常运行目标程序
```

`make install` 需要本机有 3.35+ 的 sqlite（默认取 Homebrew 的
`/usr/local/opt/sqlite/lib/libsqlite3.dylib`，可用 `SQLITE_SRC=...` 指定）。
只想补符号、不需要 sqlite 时可以只 `make lib`。

## 单次使用（不进 shell 环境）

```sh
DYLD_FORCE_FLAT_NAMESPACE=1 \
DYLD_INSERT_LIBRARIES=/usr/local/lib/maccompat/libmaccompat.dylib:/usr/local/lib/maccompat/libsqlite3.dylib \
/path/to/program --version
```

恢复原状：

```sh
unset DYLD_INSERT_LIBRARIES DYLD_FORCE_FLAT_NAMESPACE
```

## 组成

| 文件 | 作用 |
| --- | --- |
| `libmaccompat.dylib` | 符号垫片，导出 24 个缺失符号（libSystem 5 + ICU 13 + sqlite 6） |
| `libsqlite3.dylib` | 新版 sqlite 副本，install name 伪装成 `/usr/lib/libsqlite3.dylib` |
| `env.sh` | 导出 `DYLD_INSERT_LIBRARIES` / `DYLD_FORCE_FLAT_NAMESPACE` |
| `shim.c`（源码在 `src/`） | 垫片实现，按 libSystem / ICU / sqlite 三块拆开 |

## 符号清单

**libSystem（macOS 11+）**

| 符号 | 实现 |
| --- | --- |
| `preadv` / `pwritev` / 两者 `$NOCANCEL` 变体 | 用 `pread`/`pwrite` 按 iovec 循环 |
| `__ulock_wait2` | 32 位操作转发老 `__ulock_wait`；64 位操作短间隔轮询 |

**ICU（74+）**

| 符号 | 实现 |
| --- | --- |
| `ubrk_clone` | 用老系统 `ubrk_safeClone` 真实现 |
| `ucal_getHostTimeZone` | 委托 `ucal_getDefaultTimeZone` |
| `ucal_getTimeZoneOffsetFromLocal` | 返回 0 偏移 + `U_UNSUPPORTED_ERROR` |
| `udtitvfmt_*` / `ulistfmt_*` / `unumrf_*`(6) / `uplrules_selectForRange` | 桩，返回失败码（仅 Intl 高级格式使用） |

**SQLite（Apple 私有/需特殊编译开关）**

| 符号 | 实现 |
| --- | --- |
| `__sqlite3_db_clone` | 用 `sqlite3_backup_*` 备份 API 实现 |
| `sqlite3_snapshot_get/open/free`、`sqlite3_intarray_create/bind` | 桩，返回 `SQLITE_ERROR` |

## 原理简述

1. **符号垫片**：把目标程序引用但系统没有的符号实现在一个 dylib 里。
2. **扁平命名空间**：目标程序的这些引用是二级命名空间绑定到 `libSystem` 的，
   仅注入不会命中，必须 `DYLD_FORCE_FLAT_NAMESPACE=1` 走全局查找。
3. **sqlite 替换**：程序是 `dlopen("/usr/lib/libsqlite3.dylib")` 的，把新库的
   install name 改成同一路径并预先加载，dyld 会在已加载镜像里命中它。

细节、踩坑和调试方法见 [docs/design.md](docs/design.md)。

## 注意事项

- `DYLD_FORCE_FLAT_NAMESPACE` 是进程级全局生效：所有符号查找都会走扁平命名空间。
  本仓库已对此补偿（例如 CoreData 需要的私有 sqlite 符号）。如果某个程序行为异常，
  先 `unset` 两个变量做对比。
- 受 SIP 保护的系统程序（`/bin/bash`、`/usr/bin/git` 等）会自动忽略 `DYLD_*`，
  不会加载垫片；普通程序（Homebrew 装的）会加载，但只多出这些符号，通常无副作用。
- 环境变量会被子进程继承。这也是必要的：目标程序常常再 fork 出服务进程。
- 默认按 `x86_64` 构建。ARM 机器用 `make ARCH=arm64`（未实测）。
- 本方案解决"符号缺失 / 系统库太老"这一类问题；如果程序依赖的是新系统行为
  （而不是新符号），注入解决不了。

## 扩展新符号

1. 在 `src/` 对应文件里加一行带 asm 别名的声明 + 实现：

   ```c
   int compat_xxx(void *) __asm__("_xxx");   /* 注意 Mach-O 符号名的下划线 */
   int compat_xxx(void *p) { return 0; }
   ```

2. 重新编译安装：

   ```sh
   make && make install
   ```

3. 用 `make check` 确认符号数量变化。

**原型必须与真实头文件一致**，参数个数猜错会写坏调用方内存——这是本项目踩过的最大坑。

## 验证记录

macOS 10.15.7 / x86_64，opencode 2.2.5：

- `opencode --version` → `opencode v2.2.5`
- `opencode --help`、`opencode models` → 正常输出
- TUI 在伪终端下连续渲染 30 秒，无 panic、无 500、无 SQLite 报错
- 同环境下 `git` / `python3` / `node` / `curl` 正常

## 目录结构

```
maccompat/
├── Makefile
├── env.sh
├── src/
│   ├── compat.h       公共类型与常量
│   ├── libsystem.c    preadv / pwritev / __ulock_wait2
│   ├── icu.c          ICU 74+ 入口
│   └── sqlite.c       Apple 私有 sqlite 符号
└── docs/
    └── design.md      原理、调试方法、踩坑记录
```

## License

MIT
