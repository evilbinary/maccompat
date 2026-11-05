PREFIX      ?= /usr/local
COMPAT_DIR  ?= $(PREFIX)/lib/maccompat
BUILD_DIR   ?= build
ARCH        ?= x86_64

CC          ?= clang
CFLAGS      ?= -O2 -arch $(ARCH)
# 允许 ICU / sqlite 符号在运行期解析, 避免与共享缓存里的系统库死链
LDFLAGS     ?= -Wl,-undefined,dynamic_lookup

# 新版 sqlite 来源: 需要 3.35+ (支持 RETURNING)。Homebrew: brew install sqlite
SQLITE_SRC  ?= /usr/local/opt/sqlite/lib/libsqlite3.dylib
SQLITE_DST  := $(COMPAT_DIR)/libsqlite3.dylib

SRCS := src/libsystem.c src/icu.c src/sqlite.c
HDRS := src/compat.h
LIB  := $(BUILD_DIR)/libmaccompat.dylib
SQLITE_BUILD := $(BUILD_DIR)/libsqlite3.dylib

.PHONY: all lib sqlite install check clean

all: lib

lib: $(LIB)

$(LIB): $(SRCS) $(HDRS)
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) -dynamiclib $(LDFLAGS) -o $@ $(SRCS)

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

install: $(LIB) $(SQLITE_BUILD)
	@mkdir -p $(COMPAT_DIR)
	cp -f $(LIB) $(COMPAT_DIR)/libmaccompat.dylib
	rm -f $(SQLITE_DST)
	cp $(SQLITE_BUILD) $(SQLITE_DST)
	install -m 644 env.sh $(COMPAT_DIR)/env.sh
	@echo "installed to $(COMPAT_DIR)"

# 打印导出符号数量, 用于确认构建结果
check: $(LIB)
	@echo "symbols: $$(nm -gU $(LIB) | grep -c ' T ')"
	@nm -gU $(LIB) | grep ' T ' | awk '{print "  " $$3}'

clean:
	rm -rf $(BUILD_DIR)
