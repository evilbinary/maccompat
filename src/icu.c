/*
 * icu.c - 补齐 ICU 74+ 才有的入口
 *
 * 老系统(10.15)自带 ICU 64, 缺:
 *   ubrk_clone / ucal_getHostTimeZone / ucal_getTimeZoneOffsetFromLocal /
 *   udtitvfmt_formatCalendarToResult / ulistfmt_openForType /
 *   unumrf_* (6 个) / uplrules_selectForRange
 *
 * 能用老 API 等价实现的就真实现, 纯新特性的(Intl 高级格式)返回失败码。
 * 注意原型必须与 ICU 头文件完全一致: 参数个数猜错会直接写坏调用方内存。
 */
#include <stdint.h>
#include "compat.h"

/* ---- break iterator: ICU 74 的 ubrk_clone 用老 ubrk_safeClone 顶替 ---- */
typedef struct UBreakIterator UBreakIterator;
extern UBreakIterator *ubrk_safeClone(const UBreakIterator *bi, void *stackBuffer,
                                      int32_t *pBufferSize, UErrorCode *status);

void *compat_ubrk_clone(const void *bi, UErrorCode *ec) __asm__("_ubrk_clone");

void *compat_ubrk_clone(const void *bi, UErrorCode *ec)
{
    UErrorCode local = 0;
    int32_t size = 1;
    UBreakIterator *r = ubrk_safeClone((const UBreakIterator *)bi, NULL, &size, &local);
    if (r == 0) {
        local = 0;
        r = ubrk_safeClone((const UBreakIterator *)bi, NULL, NULL, &local);
    }
    if (ec) *ec = r ? 0 : local;
    return r;
}

/* ---- calendar ---- */
/* int32_t ucal_getHostTimeZone(UChar *result, int32_t cap, UErrorCode *ec) */
extern int32_t ucal_getDefaultTimeZone(UChar *result, int32_t resultLength, UErrorCode *ec);

int32_t compat_ucal_getHostTimeZone(UChar *, int32_t, UErrorCode *) __asm__("_ucal_getHostTimeZone");
void compat_ucal_getTimeZoneOffsetFromLocal(const void *, int, int, int32_t *, int32_t *, UErrorCode *)
    __asm__("_ucal_getTimeZoneOffsetFromLocal");

int32_t compat_ucal_getHostTimeZone(UChar *result, int32_t cap, UErrorCode *ec)
{
    /* 主机时区与 ICU 默认时区在 10.15 上是同一个东西 */
    return ucal_getDefaultTimeZone(result, cap, ec);
}

void compat_ucal_getTimeZoneOffsetFromLocal(const void *cal, int a, int b,
                                            int32_t *raw, int32_t *dst, UErrorCode *ec)
{
    (void)cal; (void)a; (void)b;
    if (raw) *raw = 0;
    if (dst) *dst = 0;
    if (ec) *ec = U_COMPAT_UNSUPPORTED;
}

/* ---- 日期区间 / 列表 / 复数范围 / 数字范围(仅 Intl 高级格式使用) ---- */
int32_t compat_udtitvfmt_formatCalendarToResult(const void *, void *, void *, void *, UChar *, int32_t, UErrorCode *)
    __asm__("_udtitvfmt_formatCalendarToResult");
void *compat_ulistfmt_openForType(const char *, int, int, UErrorCode *) __asm__("_ulistfmt_openForType");
void compat_unumrf_close(void *) __asm__("_unumrf_close");
void compat_unumrf_closeResult(void *) __asm__("_unumrf_closeResult");
void compat_unumrf_formatDecimalRange(const void *, const char *, int32_t, const char *, int32_t, void *, UErrorCode *)
    __asm__("_unumrf_formatDecimalRange");
void compat_unumrf_formatDoubleRange(const void *, double, double, void *, UErrorCode *)
    __asm__("_unumrf_formatDoubleRange");
void *compat_unumrf_openForSkeletonWithCollapseAndIdentityFallback(const UChar *, int32_t, const void *,
    const void *, const char *, int, int, UErrorCode *)
    __asm__("_unumrf_openForSkeletonWithCollapseAndIdentityFallback");
void *compat_unumrf_openResult(const void *, UErrorCode *) __asm__("_unumrf_openResult");
void *compat_unumrf_resultAsValue(const void *, UErrorCode *) __asm__("_unumrf_resultAsValue");
int32_t compat_uplrules_selectForRange(const void *, const void *, UChar *, int32_t, UErrorCode *)
    __asm__("_uplrules_selectForRange");

int32_t compat_udtitvfmt_formatCalendarToResult(const void *f, void *a, void *b, void *p, UChar *out,
                                                int32_t cap, UErrorCode *ec)
{ (void)f; (void)a; (void)b; (void)p; if (out && cap > 0) out[0] = 0; if (ec) *ec = U_COMPAT_UNSUPPORTED; return 0; }

void *compat_ulistfmt_openForType(const char *l, int t, int w, UErrorCode *ec)
{ (void)l; (void)t; (void)w; if (ec) *ec = U_COMPAT_UNSUPPORTED; return 0; }

void compat_unumrf_close(void *f) { (void)f; }
void compat_unumrf_closeResult(void *r) { (void)r; }

void compat_unumrf_formatDecimalRange(const void *f, const char *lo, int32_t loLen, const char *hi,
                                      int32_t hiLen, void *res, UErrorCode *ec)
{ (void)f; (void)lo; (void)loLen; (void)hi; (void)hiLen; (void)res; if (ec) *ec = U_COMPAT_UNSUPPORTED; }

void compat_unumrf_formatDoubleRange(const void *f, double lo, double hi, void *res, UErrorCode *ec)
{ (void)f; (void)lo; (void)hi; (void)res; if (ec) *ec = U_COMPAT_UNSUPPORTED; }

void *compat_unumrf_openForSkeletonWithCollapseAndIdentityFallback(const UChar *s, int32_t l, const void *nf,
    const void *pr, const char *loc, int ca, int id, UErrorCode *ec)
{ (void)s; (void)l; (void)nf; (void)pr; (void)loc; (void)ca; (void)id; if (ec) *ec = U_COMPAT_UNSUPPORTED; return 0; }

void *compat_unumrf_openResult(const void *src, UErrorCode *ec)
{ (void)src; if (ec) *ec = U_COMPAT_UNSUPPORTED; return 0; }

void *compat_unumrf_resultAsValue(const void *r, UErrorCode *ec)
{ (void)r; if (ec) *ec = U_COMPAT_UNSUPPORTED; return 0; }

int32_t compat_uplrules_selectForRange(const void *pr, const void *range, UChar *out, int32_t cap, UErrorCode *ec)
{ (void)pr; (void)range; if (out && cap > 0) out[0] = 0; if (ec) *ec = U_COMPAT_UNSUPPORTED; return 0; }
