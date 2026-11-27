#!/bin/sh
# mcapp: 让开了 hardened runtime 的 .app 在低版本 macOS 上启动
#
# 背景:
#   - 部分 app 的子库按新 SDK 链接 /System/Library/Frameworks/AVFAudio.framework,
#     但 10.15 的 AVFAudio 嵌在 AVFoundation.framework 里, 顶层路径不存在。
#   - 这类 app 通常开了 hardened runtime, dyld 会忽略 DYLD_* 和 fallback 路径,
#     直接注入 dylib 也进不去; 对副本重签去掉 hardened runtime 即可。
#
# 用法:
#   mcapp /Applications/AweSun.app
#   mcapp -n /Applications/AweSun.app          # 只准备副本, 不启动
#   mcapp /Applications/AweSun.app /path/to/copy.app
#
# 默认副本: ~/Applications/<App>-maccompat.app
set -eu

open_after=1
if [ "${1:-}" = "-n" ]; then
    open_after=0
    shift
fi

if [ $# -lt 1 ] || [ $# -gt 2 ]; then
    echo "usage: $0 [-n] </path/to/App.app> [dest.app]" >&2
    exit 2
fi

src=$1
[ -d "$src" ] || { echo "mcapp: app not found: $src" >&2; exit 1; }
case $src in
    /*) ;;
    *) src=$(cd "$(dirname "$src")" && pwd)/$(basename "$src") ;;
esac

if [ $# -ge 2 ]; then
    dest=$2
else
    dest=$HOME/Applications/$(basename "$src" .app)-maccompat.app
fi
case $dest in
    /*) ;;
    *) dest=$(pwd)/$dest ;;
esac

if [ "$src" = "$dest" ]; then
    echo "mcapp: refusing to overwrite the source app: $src" >&2
    exit 1
fi

# 1) 补齐 macOS 11+ 才提升为顶层的系统框架。
#    AVFAudio.framework 在 10.15 里是 AVFoundation 的嵌套 framework。
#    ~/Library/Frameworks 是 dyld 默认的 framework fallback 路径之一。
fwdir=${MACCOMPAT_FRAMEWORKS:-$HOME/Library/Frameworks}
top=/System/Library/Frameworks/AVFAudio.framework
nested=/System/Library/Frameworks/AVFoundation.framework/Versions/A/Frameworks/AVFAudio.framework
if [ ! -e "$top" ] && [ -d "$nested" ]; then
    mkdir -p "$fwdir"
    if [ ! -e "$fwdir/AVFAudio.framework" ] && [ ! -L "$fwdir/AVFAudio.framework" ]; then
        ln -s "$nested" "$fwdir/AVFAudio.framework"
        echo "mcapp: linked $fwdir/AVFAudio.framework"
    fi
fi

# 2) 复制 app。APFS 上优先用 clone, 快且不额外占空间。
mkdir -p "$(dirname "$dest")"
rm -rf "$dest"
if ! cp -cR "$src" "$dest" 2>/dev/null; then
    rm -rf "$dest"
    cp -R "$src" "$dest"
fi

# 3) 去掉 hardened runtime。只重签主程序, 子框架保留原 Developer ID 签名;
#    主程序不再是 hardened, 进程就不再启用 library validation。
#    codesign 会同时更新 app bundle 的 CodeResources。
xattr -dr com.apple.quarantine "$dest" 2>/dev/null || true
codesign --force --sign - --preserve-metadata=entitlements "$dest" ||
    codesign --force --sign - "$dest"

echo "mcapp: $dest"
if [ "$open_after" -eq 1 ]; then
    open "$dest"
fi
