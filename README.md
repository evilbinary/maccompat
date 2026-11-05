# maccompat

在低版本 macOS（10.15.7 已验证）上运行面向 macOS 11/13+ 编译的程序。

不改目标程序、不写包装脚本，只用环境变量注入几个 dylib 来补齐缺失符号和过老的系统库。

已适配的程序：

- [opencode](https://opencode.ai) 2.2.5（Bun 1.4 打包）：`--version`、`--help`、`models`、TUI 全部可用
- [cursor-agent](https://cursor.com) 2026.02.13（Node.js + libc++）：`--version`、`--help` 可用
  （脚本类程序需要用 `macrun` 启动，原因见下文）

## 能解决的四类报错

| 报错 | 原因 |
| --- | --- |
| `dyld: Symbol not found: _preadv$NOCANCEL`（或 `__ulock_wait2`） | 二进制按 macOS 13 SDK 编译，引用了 macOS 11+ 才有的 libSystem 符号 |
| `TypeError: failed to initialize Segments` | 程序用了 ICU 74+ 的新 API，系统 ICU 太老 |
| `SQLiteError: near "returning": syntax error` | 程序在运行期 dlopen 系统 sqlite（3.28），不支持 `RETURNING` 等新语法 |
| `dyld: Symbol not found: __ZNSt3__113basic_filebuf...` | 程序用新版 libc++ 编译，引用了 10.15 的 libc++ 不导出的 iostream 家族符号 |

## 快速开始

```sh
make                # 编译兼容库
make install        # 安装到 /usr/local/lib/maccompat
source /usr/local/lib/maccompat/env.sh

opencode            # 普通二进制程序, 直接运行
macrun cursor-agent # 脚本类程序(#!/usr/bin/env bash), 用 macrun 启动
mcauto cursor-agent # 也可以注册一次, 之后直接敲 cursor-agent
```

`make install` 需要本机有 3.35+ 的 sqlite（默认取 Homebrew 的
`/usr/local/opt/sqlite/lib/libsqlite3.dylib`，可用 `SQLITE_SRC=...` 指定）。
只想补符号、不需要 sqlite 时可以只 `make lib`。

安装后可以自检：

```sh
make verify                                          # 文件/符号/install name/注入链路
make verify VERIFY_PROG=/path/to/prog                # 再实际跑一次该程序
```

## 单次使用（不进 shell 环境）

```sh
DYLD_FORCE_FLAT_NAMESPACE=1 \
DYLD_INSERT_LIBRARIES=/usr/local/lib/maccompat/libmaccompat.dylib:/usr/local/lib/maccompat/libcxxcompat.dylib:/usr/local/lib/maccompat/libsqlite3.dylib \
/path/to/program --version
```

恢复原状：

```sh
unset DYLD_INSERT_LIBRARIES DYLD_FORCE_FLAT_NAMESPACE
unset -f macrun
```

## 组成

| 文件 | 作用 |
| --- | --- |
| `libmaccompat.dylib` | 符号垫片，导出 24 个缺失符号（libSystem 5 + ICU 13 + sqlite 6） |
| `libcxxcompat.dylib` | libc++ 补充，显式实例化 iostream 家族，导出 117 个符号 |
| `libsqlite3.dylib` | 新版 sqlite 副本，install name 伪装成 `/usr/lib/libsqlite3.dylib` |
| `bash` | `/bin/bash` 的非受限副本，供 `macrun` 启动脚本类程序 |
| `env.sh` | 导出 `DYLD_INSERT_LIBRARIES` / `DYLD_FORCE_FLAT_NAMESPACE`，定义 `macrun` |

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

**libc++（新版才导出，源码 `src/libcxx.cpp`）**

| 符号 | 实现 |
| --- | --- |
| `basic_filebuf` / `basic_ifstream` / `basic_ofstream` / `basic_fstream` / `basic_stringbuf` / `basic_stringstream` / `basic_istringstream` / `basic_ostringstream` / `basic_iostream` / `basic_streambuf`（`char`）的成员、vtable、VTT | 用 10.15 自带头文件显式实例化，生成同名 weak 符号 |
| `std::__1::__libcpp_verbose_abort` | 打印消息后 `abort()`，与 libc++ 18+ 的 hardening 入口一致 |

## 原理简述

1. **符号垫片**：把目标程序引用但系统没有的符号实现在一个 dylib 里。
2. **扁平命名空间**：目标程序的这些引用是二级命名空间绑定到 `libSystem` 的，
   仅注入不会命中，必须 `DYLD_FORCE_FLAT_NAMESPACE=1` 走全局查找。
3. **sqlite 替换**：程序是 `dlopen("/usr/lib/libsqlite3.dylib")` 的，把新库的
   install name 改成同一路径并预先加载，dyld 会在已加载镜像里命中它。
4. **libc++ 补充**：10.15 的 libc++ 把 iostream 家族全部内联在头文件里，新版改为
   dylib 导出。用系统自带头文件显式实例化这些类，就能生成新版程序需要的符号。
5. **脚本类程序**：`#!/usr/bin/env bash` 会经过 `/usr/bin/env`（SIP 平台二进制），
   它在启动时清掉 `DYLD_*`，注入变量传不到子进程。`env.sh` 里的 `macrun` 用一份
   非受限的 bash 副本执行脚本，绕开这一步。

细节、踩坑和调试方法见 [docs/design.md](docs/design.md)。

## 注意事项

- `DYLD_FORCE_FLAT_NAMESPACE` 是进程级全局生效：所有符号查找都会走扁平命名空间。
  本仓库已对此补偿（例如 CoreData 需要的私有 sqlite 符号）。如果某个程序行为异常，
  先 `unset` 两个变量做对比。
- 受 SIP 保护的系统程序（`/bin/bash`、`/usr/bin/env`、`/usr/bin/git` 等）会自动忽略
  `DYLD_*`：它们自己不会加载垫片，而且会把变量从环境里清掉。普通程序（Homebrew 装的）
  会加载垫片，只多出这些符号，通常无副作用。
- 因此 `#!/usr/bin/env bash` 类型的命令必须用 `macrun` 启动，否则注入变量在
  `env`/`bash` 那一层就丢了。想直接敲命令名的话，先 `mcauto <命令>` 注册一个
  shell 函数（内部转 `macrun`），之后用法和普通命令一致；写进 `~/.zshrc` 只是
  一行的事。
- `mcauto`/`macrun` 都在 `env.sh` 里定义，只影响当前 shell，不改任何程序文件。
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

macOS 10.15.7 / x86_64：

- opencode 2.2.5：`--version` → `opencode v2.2.5`；`--help`、`models` 正常输出；
  TUI 在伪终端下连续渲染 30 秒，无 panic、无 500、无 SQLite 报错
- cursor-agent 2026.11.05：`macrun cursor-agent --version` → `2026.11.05-86047df`；
  `--help` 正常输出；`mcauto cursor-agent` 后可直接运行 `cursor-agent`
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
│   ├── sqlite.c       Apple 私有 sqlite 符号
│   └── libcxx.cpp     libc++ iostream 家族显式实例化
├── scripts/
│   └── verify.sh      安装自检（make verify）
└── docs/
    └── design.md      原理、调试方法、踩坑记录
```

## License

MIT
