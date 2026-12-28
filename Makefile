PREFIX      ?= /usr/local
COMPAT_DIR  ?= $(PREFIX)/lib/maccompat
BUILD_DIR   ?= build
ARCH        ?= x86_64

CC          ?= clang
CXX         ?= clang++
CFLAGS      ?= -O2 -arch $(ARCH)
CXXFLAGS    ?= -O2 -arch $(ARCH) -std=c++17
# 允许 ICU / sqlite 符号在运行期解析, 避免与共享缓存里的系统库死链
LDFLAGS     ?= -Wl,-undefined,dynamic_lookup -framework Security -framework CoreFoundation

# 新版 sqlite 来源: 需要 3.35+ (支持 RETURNING)。Homebrew: brew install sqlite
SQLITE_SRC  ?= /usr/local/opt/sqlite/lib/libsqlite3.dylib
SQLITE_DST  := $(COMPAT_DIR)/libsqlite3.dylib

SRCS := src/libsystem.c src/icu.c src/sqlite.c src/security.c
CXXSRCS := src/libcxx.cpp
HDRS := src/compat.h

LIB          := $(BUILD_DIR)/libmaccompat.dylib
CXXLIB       := $(BUILD_DIR)/libcxxcompat.dylib
SQLITE_BUILD := $(BUILD_DIR)/libsqlite3.dylib

.PHONY: all lib cxxlib sqlite install check verify clean

all: lib cxxlib

lib: $(LIB)

cxxlib: $(CXXLIB)

$(LIB): $(SRCS) $(HDRS)
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) -dynamiclib $(LDFLAGS) -o $@ $(SRCS)

$(CXXLIB): $(CXXSRCS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -dynamiclib -o $@ $(CXXSRCS)

sqlite: $(SQLITE_BUILD)

$(SQLITE_BUILD):
	@mkdir -p $(BUILD_DIR)
	@test -f "$(SQLITE_SRC)" || { \
		echo "missing $(SQLITE_SRC); install sqlite or pass SQLITE_SRC=/path/to/libsqlite3.dylib" >&2; \
		exit 1; }
	cp -L "$(SQLITE_SRC)" $@
	chmod 644 $@
	# 伪装成系统路径, 让运行期 dlopen("/usr/lib/libsqlite3.dylib") 命中本副本
	install_name_tool -id /usr/lib/libsqlite3.dylib $@

install: $(LIB) $(CXXLIB) $(SQLITE_BUILD)
	@mkdir -p $(COMPAT_DIR)
	cp -f $(LIB) $(COMPAT_DIR)/libmaccompat.dylib
	cp -f $(CXXLIB) $(COMPAT_DIR)/libcxxcompat.dylib
	rm -f $(SQLITE_DST)
	cp $(SQLITE_BUILD) $(SQLITE_DST)
	install -m 644 env.sh $(COMPAT_DIR)/env.sh
	install -m 755 scripts/mcapp.sh $(COMPAT_DIR)/mcapp
	# 非受限 bash 副本: #!/usr/bin/env bash 的脚本程序经 env 会丢掉 DYLD_*,
	# 用这份副本执行才能把注入变量传给子进程(见 docs/design.md)
	rm -f $(COMPAT_DIR)/bash
	cp /bin/bash $(COMPAT_DIR)/bash
	chmod 755 $(COMPAT_DIR)/bash
	@echo "installed to $(COMPAT_DIR)"

# 安装自检: 文件/符号/install name/注入链路; 可选传入程序验证
verify:
	@sh scripts/verify.sh $(VERIFY_PROG)

# 打印导出符号数量, 用于确认构建结果
check: $(LIB) $(CXXLIB)
	@echo "libmaccompat  symbols: $$(nm -gU $(LIB) | grep -c ' T ')"
	@echo "libcxxcompat  symbols: $$(nm -gU $(CXXLIB) | grep -c ' [TS] ')"
	@nm -gU $(LIB) | grep ' T ' | awk '{print "  " $$3}'

clean:
	rm -rf $(BUILD_DIR)
