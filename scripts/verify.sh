#!/bin/sh
# 安装自检: 文件、符号数量、sqlite install name、注入链路是否真的生效
#
# 用法:
#   sh scripts/verify.sh                # 只检查安装
#   sh scripts/verify.sh /path/to/prog  # 额外用该程序验证注入
set -u

COMPAT_DIR=${COMPAT_DIR:-/usr/local/lib/maccompat}
fail=0

ok()  { printf '  [OK]   %s\n' "$1"; }
bad() { printf '  [FAIL] %s\n' "$1"; fail=1; }

check_file() {
    if [ -f "$1" ]; then ok "存在 $1"; else bad "缺少 $1"; fi
}

check_exec() {
    if [ -x "$1" ]; then ok "可执行 $1"; else bad "不可执行 $1"; fi
}

echo "== 安装文件 =="
check_file "$COMPAT_DIR/libmaccompat.dylib"
check_file "$COMPAT_DIR/libcxxcompat.dylib"
check_file "$COMPAT_DIR/libsqlite3.dylib"
check_file "$COMPAT_DIR/env.sh"
check_file "$COMPAT_DIR/bash"
check_exec "$COMPAT_DIR/mcapp"

echo "== 导出符号 =="
syms=$(nm -gU "$COMPAT_DIR/libmaccompat.dylib" 2>/dev/null | grep -c ' T ')
[ "${syms:-0}" -ge 24 ] && ok "libmaccompat: $syms 个" || bad "libmaccompat 符号数异常: ${syms:-0}"

csyms=$(nm -gU "$COMPAT_DIR/libcxxcompat.dylib" 2>/dev/null | grep -c ' [TS] ')
[ "${csyms:-0}" -ge 118 ] && ok "libcxxcompat: $csyms 个" || bad "libcxxcompat 符号数异常: ${csyms:-0}"

if nm -gU "$COMPAT_DIR/libcxxcompat.dylib" 2>/dev/null | grep -q \
    '__ZNSt3__18to_charsEPcS0_dNS_12chars_formatEi'; then
    ok "libcxxcompat: 导出 to_chars(double, chars_format, precision)"
else
    bad "libcxxcompat 缺少 to_chars(double) 符号"
fi

echo "== sqlite install name =="
sqlite_id=$(otool -D "$COMPAT_DIR/libsqlite3.dylib" 2>/dev/null | tail -n 1)
if [ "$sqlite_id" = "/usr/lib/libsqlite3.dylib" ]; then
    ok "install name = $sqlite_id"
else
    bad "install name 不是系统路径: ${sqlite_id:-空}"
fi

echo "== 注入链路 =="
if [ -x "$COMPAT_DIR/bash" ]; then
    # 非受限 bash 副本必须能把 DYLD_* 传给子进程
    kept=$(DYLD_FORCE_FLAT_NAMESPACE=1 DYLD_INSERT_LIBRARIES="$COMPAT_DIR/libmaccompat.dylib" \
           "$COMPAT_DIR/bash" -c 'printf %s "${DYLD_INSERT_LIBRARIES:-}"' 2>/dev/null)
    if [ "$kept" = "$COMPAT_DIR/libmaccompat.dylib" ]; then
        ok "bash 副本保留 DYLD_INSERT_LIBRARIES"
    else
        bad "bash 副本没有保留 DYLD_INSERT_LIBRARIES"
    fi

    # 对照: /bin/bash 必须是清理过的(说明为什么需要副本)
    dropped=$(DYLD_INSERT_LIBRARIES="$COMPAT_DIR/libmaccompat.dylib" \
              /bin/bash -c 'printf %s "${DYLD_INSERT_LIBRARIES:-}"' 2>/dev/null)
    if [ -z "$dropped" ]; then
        ok "/bin/bash 会清除 DYLD_*（符合预期，脚本类程序需 macrun）"
    else
        bad "/bin/bash 没有清除 DYLD_*，与预期不符"
    fi
fi

echo "== env.sh =="
env_out=$(COMPAT_DIR="$COMPAT_DIR" /bin/bash -c \
    '. "$COMPAT_DIR/env.sh"; printf "%s|%s" "${DYLD_FORCE_FLAT_NAMESPACE:-}" "${DYLD_INSERT_LIBRARIES:-}"' 2>/dev/null)
flat=${env_out%%|*}
libs=${env_out#*|}
[ "$flat" = "1" ] && ok "DYLD_FORCE_FLAT_NAMESPACE=1" || bad "env.sh 未设置 DYLD_FORCE_FLAT_NAMESPACE"
case "$libs" in
    *libmaccompat.dylib*) ok "DYLD_INSERT_LIBRARIES 包含 libmaccompat" ;;
    *) bad "DYLD_INSERT_LIBRARIES 未包含 libmaccompat: ${libs:-空}" ;;
esac
case "$libs" in
    *libcxxcompat.dylib*) ok "DYLD_INSERT_LIBRARIES 包含 libcxxcompat" ;;
    *) bad "DYLD_INSERT_LIBRARIES 未包含 libcxxcompat" ;;
esac

if [ $# -gt 0 ]; then
    echo "== 目标程序 =="
    out=$(COMPAT_DIR="$COMPAT_DIR" /bin/bash -c \
        '. "$COMPAT_DIR/env.sh"; "$1" --version' sh "$1" 2>&1)
    rc=$?
    if [ $rc -eq 0 ]; then
        ok "$1 运行成功: $(printf '%s' "$out" | head -n 1)"
    else
        bad "$1 运行失败(rc=$rc): $(printf '%s' "$out" | head -n 2 | tr '\n' ' ')"
    fi
fi

echo
if [ $fail -eq 0 ]; then
    echo "全部检查通过"
else
    echo "存在失败项"
fi
exit $fail