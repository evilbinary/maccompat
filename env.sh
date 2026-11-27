# maccompat: 低版本 macOS 运行时兼容环境
#
# 用法: source /usr/local/lib/maccompat/env.sh
# 之后当前 shell 里直接运行目标程序即可, 不需要改程序, 也不需要包装脚本。
#
# 脚本类程序(开头是 #!/usr/bin/env bash, 例如 cursor-agent)要用:
#   macrun cursor-agent
# 原因: /usr/bin/env 和 /bin/bash 都是受 SIP 保护的平台二进制, 启动时会清掉
# DYLD_*, 只有换成不受限的 bash 副本执行, 注入变量才能传到子进程。
#
# hardened GUI .app(例如 AweSun)要用:
#   mcapp /Applications/AweSun.app
# 它会生成去掉 hardened runtime 的副本, 不改原 app。
#
# 恢复原状: unset DYLD_INSERT_LIBRARIES DYLD_FORCE_FLAT_NAMESPACE; unset -f macrun mcapp
# 只临时用一次: 不 source, 直接在命令前加这两个变量。

_MACCOMPAT_DIR=${MACCOMPAT_DIR:-/usr/local/lib/maccompat}
_MACCOMPAT_LIB=$_MACCOMPAT_DIR/libmaccompat.dylib
_MACCOMPAT_CXX=$_MACCOMPAT_DIR/libcxxcompat.dylib
_MACCOMPAT_SQLITE=$_MACCOMPAT_DIR/libsqlite3.dylib

if [ -f "$_MACCOMPAT_LIB" ]; then
    # 顺序: 符号垫片 -> libc++ 补充 -> 预置的新版 sqlite
    for _maccompat_item in "$_MACCOMPAT_LIB" "$_MACCOMPAT_CXX" "$_MACCOMPAT_SQLITE"; do
        [ -f "$_maccompat_item" ] || continue
        case ":$DYLD_INSERT_LIBRARIES:" in
            *":$_maccompat_item:"*) ;;
            *) DYLD_INSERT_LIBRARIES="$_maccompat_item${DYLD_INSERT_LIBRARIES:+:$DYLD_INSERT_LIBRARIES}" ;;
        esac
    done
    export DYLD_INSERT_LIBRARIES

    # 目标程序对 libSystem 的引用是二级命名空间绑定, 必须扁平化才能命中垫片
    export DYLD_FORCE_FLAT_NAMESPACE=1
else
    echo "maccompat: $_MACCOMPAT_LIB not found, run 'make install' first" >&2
fi

# 用不受 SIP 限制的 bash 副本执行脚本类程序, 使注入变量能传给它的子进程。
# 可以直接给命令名(macrun cursor-agent), 也可以给路径(macrun ./script.sh)。
macrun() {
    local _mc_bash=${MACCOMPAT_BASH:-/usr/local/lib/maccompat/bash}
    if [ ! -x "$_mc_bash" ]; then
        echo "maccompat: bash copy not found: $_mc_bash" >&2
        return 127
    fi
    if [ $# -eq 0 ]; then
        echo "usage: macrun <script> [args...]" >&2
        return 2
    fi
    local _mc_cmd=$1
    shift
    case $_mc_cmd in
        */*) ;;  # 显式路径, 原样使用
        *)
            # 命令名要解析成绝对路径: 否则脚本里的 $0/dirname 会指向当前目录
            local _mc_real
            _mc_real=$(type -P "$_mc_cmd" 2>/dev/null)
            [ -n "$_mc_real" ] && _mc_cmd=$_mc_real
            ;;
    esac
    "$_mc_bash" "$_mc_cmd" "$@"
}

# 对 hardened runtime 的 .app 生成兼容副本并启动。
# 例如: mcapp /Applications/AweSun.app
mcapp() {
    local _mc_dir=${MACCOMPAT_DIR:-/usr/local/lib/maccompat}
    if [ ! -x "$_mc_dir/mcapp" ]; then
        echo "maccompat: mcapp not found: $_mc_dir/mcapp" >&2
        return 127
    fi
    "$_mc_dir/mcapp" "$@"
}

# 让脚本类命令可以直接使用: mcauto cursor-agent 之后, 直接敲 cursor-agent 即可。
mcauto() {
    local _mc_name
    for _mc_name in "$@"; do
        if [ -z "$(type -P "$_mc_name" 2>/dev/null)" ]; then
            echo "maccompat: $_mc_name not found in PATH" >&2
            continue
        fi
        eval "$_mc_name() { macrun \"\$(type -P $_mc_name)\" \"\$@\"; }"
    done
}

unset _MACCOMPAT_DIR _MACCOMPAT_LIB _MACCOMPAT_CXX _MACCOMPAT_SQLITE _maccompat_item
