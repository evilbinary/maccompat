# 设计说明与调试记录

## 1. 问题模型

目标程序在 macOS 13 SDK 下编译、`LC_BUILD_VERSION minos 13.0`，在 macOS 10.15 上加载时
dyld 只按符号名查找，不按 `minos` 拒绝，所以第一道坎是**符号找不到**：

```
dyld: Symbol not found: _preadv$NOCANCEL
  Referenced from: <program> (which was built for Mac OS X 13.0)
  Expected in: /usr/lib/libSystem.B.dylib
```

把缺失符号补上之后还会遇到两类"版本差"问题：ICU 新 API、系统 sqlite 太老。

## 2. 为什么注入 dylib 之后仍然找不到符号

Mach-O 的符号绑定有两种：

- **二级命名空间（two-level namespace）**：记录 `(库序号, 符号名)`，dyld 只在指定库里查。
  目标程序写成 `LC_LOAD_DYLIB libSystem` + 该库序号，所以 `DYLD_INSERT_LIBRARIES`
  里放一个同名字符号是**查不到的**。
- **扁平命名空间（flat namespace）**：只记符号名，按镜像加载顺序全局查。

`DYLD_FORCE_FLAT_NAMESPACE=1` 会把所有镜像的查找改成扁平，插入的库排在主程序之后、
系统库之前，因此能命中垫片。这是本项目必须成对使用的两个变量。

代价：整个进程（含后续 dlopen 的框架）都变成扁平查找，见第 5 节。

## 3. libSystem 层

### 3.1 `$NOCANCEL` 后缀

`preadv$NOCANCEL` 不是新函数，而是 Apple 在 libsystem_kernel 里为"不可被 pthread 取消
打断"的系统调用版本准备的符号，`preadv` 本身在 macOS 11 才有。所以两个名字都要提供：

```c
ssize_t compat_preadv(int, const struct iovec *, int, off_t) __asm__("_preadv");
ssize_t compat_preadv_nc(int, const struct iovec *, int, off_t) __asm__("_preadv$NOCANCEL");
```

注意 asm 别名在 Mach-O 上要**连前导下划线一起写**（`_preadv`），否则链接出来的符号是
`preadv`，dyld 仍然找不到。

实现用 `pread`/`pwrite` 逐 iovec 循环：遇短读立即停止并返回已读长度，与真实 `preadv` 一致。

### 3.2 `__ulock_wait2`

```
int __ulock_wait2(uint32_t op, void *addr, uint64_t value, uint64_t timeout_ns, uint64_t value2);
```

老系统只有 `__ulock_wait(op, addr, value32, timeout_us)`：

- `op` 1..4 是比较等待的 32 位操作，直接转发（value 取低 32 位，超时 ns→us，0 表示无限）。
- `op` 5/6 是 64 位比较等待，老内核没有对应操作，用 200us 间隔轮询模拟：
  值变了返回 0，超时返回 `ETIMEDOUT(60)`。

轮询会浪费一点 CPU（Bun 的线程池会用到 64 位操作），但语义正确。

## 4. ICU 层：原型必须完全对齐

老系统 ICU 64 缺少 ICU 74 的入口。能等价实现的真实现，纯新特性的返回失败码。

**踩坑**：`ucal_getHostTimeZone` 最初按 `const char *(const UCalendar *, UErrorCode *)`
猜原型，结果进程在该函数里 `EXC_BAD_ACCESS at 0x20`。反汇编调用点才看清真实签名：

```
movq -0xb0(%rbp), %rdi     ; 结果缓冲
movl $0x7fffffff, %esi
andl -0xa8(%rbp), %esi     ; 容量
leaq -0x38(%rbp), %rdx     ; &UErrorCode
callq ucal_getHostTimeZone
```

即：

```c
int32_t ucal_getHostTimeZone(UChar *result, int32_t resultCapacity, UErrorCode *ec);
```

桩函数里 `*ec = ...` 写到了 `rsi`(0x20)，所以崩在 0x20。教训：**ICU 新 API 的原型必须查
头文件，不能按名字推断**；原型错的时候症状是"写坏内存"，不是"符号找不到"。

`ubrk_clone` 是老系统唯一可等价实现的：ICU 74 提供 clone，老系统有
`ubrk_safeClone`，直接转发即可；否则 `Intl.Segmenter` 初始化就抛
`failed to initialize Segments`。

## 5. 扁平命名空间的连带影响

`DYLD_FORCE_FLAT_NAMESPACE=1` 之后，系统框架的符号查找也变扁平了。实测踩到两次：

1. `Security.framework` dlopen 失败：`CFNetwork` 的 `_sqlite3_bind_text`
   "Expected in: flat namespace" —— 那时全局作用域里还没有 sqlite。
2. 预加载新版 sqlite 后，`CoreData` 缺 `__sqlite3_db_clone` —— 它要的是 Apple 私有符号，
   新库没有。

处理方式：垫片里补 `__sqlite3_db_clone`（用 `sqlite3_backup_*` 真实现）和 5 个桩
（snapshot / intarray），把"新库没有的私有符号"补齐，框架就能绑定成功。

## 6. sqlite 替换机制

部分程序（Bun 打包的 CLI 就是）在运行期 `dlopen` 系统 sqlite，而不是静态链接：
`otool -L` 里没有 libsqlite3，但运行后 `DYLD_PRINT_LIBRARIES=1` 能看到

```
dyld: loaded: ... /usr/lib/libsqlite3.dylib
```

10.15 自带 3.28，不支持 `RETURNING`（3.35+），于是服务端 SQL 全挂。

尝试过但**无效**的办法：

- `DYLD_FALLBACK_LIBRARY_PATH` 指向新版目录 —— 共享缓存里的系统库优先。
- `DYLD_VERSIONED_LIBRARY_PATH` —— 对 `/usr/lib` 下的缓存库不做替换。

**有效**的办法：

1. 拷贝一份 3.35+ 的 `libsqlite3.dylib` 到兼容目录；
2. `install_name_tool -id /usr/lib/libsqlite3.dylib <副本>` 把它的 install name 伪装成系统路径；
3. 通过 `DYLD_INSERT_LIBRARIES` 预先加载它。

dyld 处理 `dlopen("/usr/lib/libsqlite3.dylib")` 时会先检查已加载镜像，install name 匹配
就复用，不会再去共享缓存加载系统库。验证方式是 `DYLD_PRINT_LIBRARIES=1` 应只看到
`/usr/local/lib/maccompat/libsqlite3.dylib`。

副作用就是第 5 节：框架会命中新库，需要补私有符号。

## 7. 调试方法

### 7.1 看真实加载/崩溃点

```sh
DYLD_PRINT_LIBRARIES=1 <program> 2>&1 | grep -i sqlite
```

硬编码运行的程序（hardened runtime，`codesign -dv` 里 `flags=0x10000(runtime)`）不允许
调试器附加，需要复制一份并重签：

```sh
cp <program> /tmp/dbg && codesign -f -s - --entitlements ent.plist /tmp/dbg
# ent.plist 里给 com.apple.security.get-task-allow=true
```

### 7.2 lldb 批处理抓栈

lldb 会**剥掉继承来的 `DYLD_*`**，要在调试器内部设置：

```
settings set target.env-vars DYLD_FORCE_FLAT_NAMESPACE=1 DYLD_INSERT_LIBRARIES=<libs>
```

崩溃栈用 `--source-on-crash` 自动打印，避免交互：

```sh
lldb -b -o "settings set target.env-vars ..." --source-on-crash cmds.txt -o run -- /tmp/dbg serve
# cmds.txt: thread backtrace all / register read ...
```

### 7.3 SIP 程序会吞掉 DYLD_*

`/bin/sh`、`/usr/bin/script` 等受保护程序启动时会把 `DYLD_*` 从环境里清掉。用
`script`/`sudo` 之类做包装时会"变量没生效"，此时用 `env VAR=... prog` 显式再传一次即可
——这只影响测试手段，正常在交互 shell 里 `source env.sh` 不受影响（变量是运行中设置的）。

## 8. 排错清单

| 现象 | 检查 |
| --- | --- |
| `Symbol not found` 依旧 | 是否漏了 `DYLD_FORCE_FLAT_NAMESPACE=1`；asm 别名的下划线是否正确 |
| 启动即段错误（地址很小，如 0x20） | 桩函数原型不对，按头文件核对参数个数 |
| `Expected in: flat namespace` | 扁平化后某个系统框架的依赖没进全局作用域，考虑预加载对应库 |
| 程序行为异常但能启动 | 先 `unset` 两个变量做对比，确认是不是扁平化导致 |
| sqlite 仍报旧版本语法错误 | `DYLD_PRINT_LIBRARIES` 确认命中哪个库；install name 是否已改 |
| `__ZTT...` / `__ZTV...` 找不到 | 缺的是 vtable/VTT，除成员外还要显式实例化整个类 |
| 脚本类命令报同样的 dyld 错误 | 变量在 `env`/`bash` 层被清掉，用 `macrun` 启动 |
| `Library not loaded: .../AVFAudio.framework` | 10.15 的 AVFAudio 嵌在 AVFoundation 里；hardened app 用 `mcapp` 生成副本 |

## 9. libc++：被从内联改成 dylib 导出的 iostream 家族

cursor-agent 的 node 报：

```
dyld: Symbol not found: __ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE4openEPKcj
  Expected in: /usr/lib/libc++.1.dylib
```

demangle 后是 `std::__1::basic_filebuf<char>::open(char const*, unsigned int)`。

关键事实：**10.15 的 libc++.1.dylib 里一个 `filebuf`/`ifstream` 符号都没有**
（`nm -gU /usr/lib/libc++.1.dylib | grep -ci filebuf` → 0）。也就是说老版 libc++ 把这些
类完全内联在头文件里，dylib 不导出；新版 libc++ 改成了 dylib 导出，于是用新 SDK 编译的
程序会引用外部符号。

既然这些符号在系统库里本来就不存在，**不会冲突**，最干净的做法是用同一份系统头文件
把它们显式实例化：

```cpp
template class std::basic_filebuf<char>;
template class std::basic_ifstream<char>;
template class std::basic_ofstream<char>;
template class std::basic_fstream<char>;
template class std::basic_stringbuf<char>;
template class std::basic_stringstream<char>;
template class std::basic_istringstream<char>;
template class std::basic_ostringstream<char>;
template class std::basic_iostream<char>;
template class std::basic_streambuf<char>;
```

注意只能逐个类补：只实例化 `basic_ifstream` 不够，它内部会用到 `basic_stringbuf` 的
vtable；缺 vtable/VTT 时 dyld 报的是 `__ZTV...` / `__ZTT...`，不是成员函数名。
补的时候按报错顺序逐个加入即可（本次顺序：filebuf → ifstream → stringstream → stringbuf）。

编译成独立 dylib（`libcxxcompat.dylib`，118 个符号），与其它垫片一起预加载。

另外新版 libc++（18+）新增了 hardening 失败入口：

```
dyld: Symbol not found: __ZNSt3__122__libcpp_verbose_abortEPKcz
```

即 `std::__1::__libcpp_verbose_abort(char const*, ...)`，老 libc++ 没有。实现为
"vfprintf 到 stderr + abort"，与 libc++ 自身行为一致。

### 浮点 `to_chars`（node 26）

node 从 v26 起多引用了一个符号：

```
dyld: Symbol not found: __ZNSt3__18to_charsEPcS0_dNS_12chars_formatEi
```

demangle 后是 `std::__1::to_chars(char*, char*, double, std::__1::chars_format, int)`，
即 C++17 `<charconv>` 浮点格式化的带精度重载。

这比 iostream 家族麻烦：10.15 的自带头文件里**根本没有浮点重载的声明**（顶部注释里
列了 synopsis，实际没有代码），系统 dylib 也不导出，所以没有"实例化"这条路。直接用
asm 别名造出同名符号，内部用 C locale 的 `snprintf_l` 等价实现四种格式：

| `chars_format` | 值 | 底层格式 |
| --- | --- | --- |
| `scientific` | 1 | `%.*e` |
| `fixed` | 2 | `%.*f` |
| `general` | 3 | `%.*g` |
| `hex` | 4 | `%.*a`，再裁掉 printf 自带的 `0x` 前缀 |

要点：

- 两趟式：先 `snprintf_l(NULL, 0, ...)` 取所需长度，超缓冲区就按规范返回
  `{last, std::errc::value_too_large}`（底层是 `EOVERFLOW`），不会越界写；
- 返回结构 `{ char*; std::errc; }` 是 8+4 字节、8 字节对齐的普通 struct，x86_64 上
  由 RAX/RDX 返回，不用动 ABI，符号名用 `__asm__` 写死即可；
- 用 `_c_locale` 保证小数点永远是 `.`，不受用户 locale 影响。

版本升级会带来新的缺失符号（cursor-agent 从 2026.02.13 自动升级到 2026.11.05 后，
就多出了 `basic_stringbuf::str()`、`basic_filebuf` 移动构造和 `__libcpp_verbose_abort`）。
处理套路不变：跑一次 `nm -u` 与系统导出表做差集，按缺的符号补实例化或实现。

## 10. 脚本类程序：为什么必须换 bash 副本

`cursor-agent` 是 `#!/usr/bin/env bash` 的脚本。直接

```sh
source env.sh && cursor-agent
```

会在 dyld 层丢变量，因为：

1. 内核按 shebang 启动 `/usr/bin/env`；
2. `env`、`/bin/bash` 都是**平台二进制（platform binary）**，dyld 在它们启动时会从环境里
   删掉 `DYLD_*`；
3. 所以 `bash` 内再 `exec node` 时，环境里已经没有注入变量。

实测（同一 shell 里 `export` 后）：

```
/bin/bash        -c 'echo $DYLD_INSERT_LIBRARIES'   ->  (空)
拷贝出的 bash    -c 'echo $DYLD_INSERT_LIBRARIES'   ->  /usr/local/lib/maccompat/...
/usr/bin/env bash -c 'echo $DYLD_INSERT_LIBRARIES'  ->  (空)
```

非平台二进制（拷贝出来、签名失效的 bash）不会被清理，所以 `macrun` 用
`/usr/local/lib/maccompat/bash` 执行脚本，变量就能一路传到 node。

注意这只影响"新起的进程"：在已经跑起来的交互 shell 里 `source env.sh` 设置的变量不受影响，
因为清理只发生在进程加载阶段。这也是为什么 opencode（原生二进制）直接运行没问题，
而 cursor-agent（bash 脚本）需要 `macrun`。

**为什么不"自动"对所有命令生效**：清理发生在 `env`/`bash` 加载阶段，属于 dyld 的强制行为，
没有环境变量能绕过。唯一能做的是在"命令解析"这一层拦截——也就是 shell 函数/别名，
或者往 PATH 前面放一个可执行包装。前者不落盘、不改任何程序文件，因此选它：

```sh
mcauto cursor-agent      # 定义 cursor-agent() { macrun "$(type -P cursor-agent)" "$@"; }
cursor-agent --version   # 之后和普通命令一样用
```

`mcauto` 内部用 `type -P` 取真实路径（而不是 `command -v`，后者会返回刚定义的函数名），
保证脚本里的 `$0`/`dirname` 指向正确目录——cursor-agent 就是靠这个找同目录下的 node 的。
写进 `~/.zshrc` 或 `~/.bashrc` 可以持久化。

### 10.1 node 脚本（codebuddy）

`codebuddy` 是 `#!/usr/bin/env node` 的脚本（`/usr/local/bin/codebuddy` → `node_modules/
@tencent-ai/codebuddy-code/bin/codebuddy`）。它和 cursor-agent 是同一类问题，只差最后一环：
`/usr/bin/env` 已经清掉了 `DYLD_*`，而裸跑的 node v26 沿懒绑定路径随机报缺失符号——
本次报的是 `__ZNKSt3__115basic_stringbuf...3strEv`
（`basic_stringbuf::str() const`，node 格式化字符串流时才会触发；注入环境下全量符号
差集为空，该符号本就由 libcxxcompat 导出，见第 9 节"libc++"一章）。

注意这里**不能**沿用 `macrun` 的 bash 副本套路：JS 不是 shell 脚本，用 bash 解释会直接
语法错误。所以 `macrun` 会先读脚本第一行，命中 `*node*` 时改用 `type -P node` 找到的
node 解释器直接启动脚本（`node "$_mc_cmd" "$@"`），注入变量直达 node 进程：

```sh
macrun codebuddy --version    # -> 2.192.0
mcauto codebuddy              # 之后直接敲 codebuddy 即可
```

同一个 `macrun` 里 bash 分支（`cursor-agent`）和 node 分支（`codebuddy`）互不影响。

## 11. hardened .app：AVFAudio 与 library validation

AweSun 16.8.0 的崩溃信息：

```
Library not loaded: /System/Library/Frameworks/AVFAudio.framework/Versions/A/AVFAudio
Referenced from: .../sl_rdp.framework/.../libfreerdp-client2.2.dylib
Reason: image not found
```

这不是缺符号，而是**缺整个 framework 的顶层路径**：

- macOS 11 起 `AVFAudio.framework` 是独立框架；
- 10.15 没有这个顶层目录，只有
  `/System/Library/Frameworks/AVFoundation.framework/Versions/A/Frameworks/AVFAudio.framework`；
- AweSun 里这份 FreeRDP 是 `LC_BUILD_VERSION minos 26.0` 编译的，依赖的是顶层路径。

如果只是普通二进制，dyld 的 framework fallback 会在 `~/Library/Frameworks` 里找同名框架，
所以建一个符号链接就能解决：

```sh
ln -s /System/Library/Frameworks/AVFoundation.framework/Versions/A/Frameworks/AVFAudio.framework \
      ~/Library/Frameworks/AVFAudio.framework
```

但 AweSun 主程序带 hardened runtime（`codesign -dv` 里 `flags=0x10000(runtime)`），实测：

- `DYLD_PRINT_LIBRARIES` / `DYLD_INSERT_LIBRARIES` 全部被忽略；
- 把符号链接放到 `~/Library/Frameworks` 后仍报 image not found，说明 fallback 也不生效；
- 只改 app 内的 dylib、再用 ad-hoc 重签这个 dylib，会被 `library validation` 拒绝：
  `mapped file has no Team ID and is not a platform binary`。

#### mcapp 的做法

对 app 副本只重签**主程序**，去掉 hardened runtime：

```sh
codesign --force --sign - --preserve-metadata=entitlements \
    ~/Applications/AweSun-maccompat.app
```

这样：

1. 主程序不再是 hardened，进程级 `library validation` 不再启用；
2. dyld 的 framework fallback 恢复，`~/Library/Frameworks/AVFAudio.framework` 能命中；
3. app 内子框架保留原 Developer ID 签名，仍然可以加载；
4. 原 `/Applications/AweSun.app` 完全不动。

`mcapp` 还处理了复制（APFS clone）和去 quarantine。验证方式：

```sh
DYLD_PRINT_LIBRARIES=1 \
  ~/Applications/AweSun-maccompat.app/Contents/MacOS/AweSun 2>&1 |
  grep -E 'AVFAudio|AVFoundation'
```

应看到 AVFAudio 从 `AVFoundation.framework/.../AVFAudio.framework` 加载。

#### 另一个可行但更重的办法

`install_name_tool -change` 把依赖改成嵌套 AVFAudio 的路径，再对整个副本
`codesign --force --deep --sign -`。也实测可启动，但会改 Mach-O 并重签所有子组件；
`mcapp` 选择只重签主程序，副作用更小。

#### 局限

- 重签后不再是 Developer ID 签名，TCC 权限（麦克风/摄像头/屏幕录制）可能重新询问；
- app 自动更新会换回原版，需要重新跑 `mcapp`；
- 只对 app 副本生效；系统级安装的 helper/service 仍是原版。