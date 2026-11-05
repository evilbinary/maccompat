/*
 * libsystem.c - 补齐 macOS 11+ 的 libSystem 符号
 *
 *   preadv / pwritev            (含 $NOCANCEL 变体, macOS 11 引入)
 *   __ulock_wait2               (macOS 11 引入, 支持 64 位比较等待)
 *
 * 目标程序对这些符号的引用是二级命名空间绑定到 libSystem 的, 注入本库后仍需
 * DYLD_FORCE_FLAT_NAMESPACE=1 才能命中。
 */
#include <sys/uio.h>
#include <sys/types.h>
#include <unistd.h>
#include <errno.h>
#include <stdint.h>
#include <time.h>

static ssize_t compat_preadv_impl(int fd, const struct iovec *iov, int iovcnt, off_t off)
{
    ssize_t total = 0;
    for (int i = 0; i < iovcnt; i++) {
        if (iov[i].iov_len == 0) continue;
        ssize_t n = pread(fd, iov[i].iov_base, iov[i].iov_len, off + total);
        if (n < 0) return total > 0 ? total : -1;
        total += n;
        if ((size_t)n < iov[i].iov_len) break;
    }
    return total;
}

static ssize_t compat_pwritev_impl(int fd, const struct iovec *iov, int iovcnt, off_t off)
{
    ssize_t total = 0;
    for (int i = 0; i < iovcnt; i++) {
        if (iov[i].iov_len == 0) continue;
        ssize_t n = pwrite(fd, iov[i].iov_base, iov[i].iov_len, off + total);
        if (n < 0) return total > 0 ? total : -1;
        total += n;
        if ((size_t)n < iov[i].iov_len) break;
    }
    return total;
}

ssize_t compat_preadv(int, const struct iovec *, int, off_t) __asm__("_preadv");
ssize_t compat_preadv_nc(int, const struct iovec *, int, off_t) __asm__("_preadv$NOCANCEL");
ssize_t compat_pwritev(int, const struct iovec *, int, off_t) __asm__("_pwritev");
ssize_t compat_pwritev_nc(int, const struct iovec *, int, off_t) __asm__("_pwritev$NOCANCEL");
int compat_ulock_wait2(uint32_t, void *, uint64_t, uint64_t, uint64_t) __asm__("___ulock_wait2");

ssize_t compat_preadv(int fd, const struct iovec *iov, int cnt, off_t off)
{ return compat_preadv_impl(fd, iov, cnt, off); }

ssize_t compat_preadv_nc(int fd, const struct iovec *iov, int cnt, off_t off)
{ return compat_preadv_impl(fd, iov, cnt, off); }

ssize_t compat_pwritev(int fd, const struct iovec *iov, int cnt, off_t off)
{ return compat_pwritev_impl(fd, iov, cnt, off); }

ssize_t compat_pwritev_nc(int fd, const struct iovec *iov, int cnt, off_t off)
{ return compat_pwritev_impl(fd, iov, cnt, off); }

/* 老系统只有 __ulock_wait(op, addr, value32, timeout_us) */
extern int __ulock_wait(uint32_t op, void *addr, uint64_t value, uint32_t timeout_us);

int compat_ulock_wait2(uint32_t op, void *addr, uint64_t value, uint64_t timeout_ns, uint64_t value2)
{
    /* 32 位比较等待(1..4): 语义与老 API 一致 */
    if (op <= 4) {
        uint64_t us = timeout_ns / 1000ull;
        if (timeout_ns && us == 0) us = 1;
        if (us > 0xfffffffeull) us = 0xfffffffeull;
        return __ulock_wait(op, addr, (uint32_t)value, (uint32_t)us);
    }

    /* 64 位比较等待(5/6): 内核没有对应操作, 用短间隔轮询模拟 */
    volatile uint64_t *p = (volatile uint64_t *)addr;
    uint64_t expect = value | (value2 << 32);
    uint64_t waited = 0;
    const uint64_t step = 200000ull; /* 200us */

    for (;;) {
        if (*p != expect) return 0;
        if (timeout_ns != 0 && waited >= timeout_ns) return 60; /* ETIMEDOUT */
        struct timespec ts = {0, (long)step};
        nanosleep(&ts, NULL);
        waited += step;
    }
}
