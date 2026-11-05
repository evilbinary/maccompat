# maccompat: 低版本 macOS 运行时兼容环境
#
# 用法: source /usr/local/lib/maccompat/env.sh
# 之后当前 shell 里直接运行目标程序即可, 不需要改程序, 也不需要包装脚本。
#
# 恢复原状: unset DYLD_INSERT_LIBRARIES DYLD_FORCE_FLAT_NAMESPACE
# 只临时用一次: 不 source, 直接在命令前加这两个变量。

_MACCOMPAT_DIR=${MACCOMPAT_DIR:-/usr/local/lib/maccompat}
_MACCOMPAT_LIB=$_MACCOMPAT_DIR/libmaccompat.dylib
_MACCOMPAT_SQLITE=$_MACCOMPAT_DIR/libsqlite3.dylib

if [ -f "$_MACCOMPAT_LIB" ]; then
    # 顺序: 符号垫片在前, 预置的新版 sqlite 在后
    for _maccompat_item in "$_MACCOMPAT_LIB" "$_MACCOMPAT_SQLITE"; do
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

unset _MACCOMPAT_DIR _MACCOMPAT_LIB _MACCOMPAT_SQLITE _maccompat_item
