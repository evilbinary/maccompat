/*
 * libcxx.cpp - 补齐新版 libc++ 才导出的符号
 *
 * macOS 10.15 的 libc++ 把这些类完全内联在头文件里, 系统 libc++.1.dylib
 * 不导出任何 basic_filebuf / basic_ifstream / basic_stringstream 符号;
 * 新版 libc++ 改为 dylib 导出, 于是用新 SDK 编译的程序会报:
 *
 *   dyld: Symbol not found: __ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE4openEPKcj
 *     Expected in: /usr/lib/libc++.1.dylib
 *
 * 解法: 用同一份系统头文件显式实例化这些类, 让编译器生成同名(weak)符号。
 * 由于系统 libc++ 本来就没有这些符号, 不会产生冲突。
 *
 * 注意: 这里的类名/成员必须覆盖程序实际引用的符号, 编译器版本变化后可能需要补充。
 */
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <streambuf>
#include <string>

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

/*
 * 新版 libc++(18+) 在 hardening 断言失败时调用该入口, 10.15 的 libc++ 没有。
 * 行为与 libc++ 保持一致: 打印消息后 abort。
 */
extern "C" void compat_libcpp_verbose_abort(const char *, ...)
    __asm__("__ZNSt3__122__libcpp_verbose_abortEPKcz");

extern "C" void compat_libcpp_verbose_abort(const char *format, ...)
{
    va_list ap;
    va_start(ap, format);
    vfprintf(stderr, format, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
    abort();
}

/*
 * std::__1::to_chars(char*, char*, double, chars_format, int)
 *
 * C++17 <charconv> 的浮点格式化入口, 新版 libc++ 才在 dylib 里导出(static_cast
 * 之后 node 26 引用它), macOS 11 之前没有。用 C locale 的 snprintf_l 等价实现:
 *
 *   chars_format::scientific(1) -> %.*e
 *   chars_format::fixed(2)     -> %.*f
 *   chars_format::general(3)   -> %.*g
 *   chars_format::hex(4)       -> %.*a, 再去掉 printf 自带的 0x 前缀
 *
 * 先按所需长度比对缓冲区, 不够则按规范返回 {last, value_too_large}。
 * 返回结构与 libc++ 的 std::to_chars_result { char*; std::errc; } 布局一致:
 * 8 字节指针 + 4 字节错误码, 由 RAX/RDX 返回。
 */
#include <cerrno>
#include <cstring>
#include <xlocale.h>

namespace {

struct compat_to_chars_result {
    char *ptr;
    int ec;
};

}  // namespace

extern "C" compat_to_chars_result compat_to_chars_d(char *first, char *last,
                                                    double value, int fmt,
                                                    int precision)
    __asm__("__ZNSt3__18to_charsEPcS0_dNS_12chars_formatEi");

extern "C" compat_to_chars_result compat_to_chars_d(char *first, char *last,
                                                    double value, int fmt,
                                                    int precision)
{
    if (fmt == 4) { /* chars_format::hex: %.*a 自带 0x 前缀, 结果里没有 */
        int w = snprintf_l(NULL, 0, _c_locale, "%.*a", precision, value);
        if (w < 1)
            return {first, EOVERFLOW};
        size_t need = (size_t)w;
        if (need >= (size_t)(last - first))
            return {last, EOVERFLOW};
        snprintf_l(first, need + 1, _c_locale, "%.*a", precision, value);
        char *p = first;
        if (*p == '-')
            ++p;
        if (p[0] == '0' && p[1] == 'x')
            p += 2;
        size_t digits = (size_t)(first + need - p);
        memmove(first, p, digits);
        return {first + digits, 0};
    }

    const char *spec = "%.*g"; /* chars_format::general(3), 默认 */
    if (fmt == 1)
        spec = "%.*e";         /* chars_format::scientific */
    else if (fmt == 2)
        spec = "%.*f";         /* chars_format::fixed */
    int n = snprintf_l(NULL, 0, _c_locale, spec, precision, value);
    if (n < 0)
        return {first, EOVERFLOW};
    size_t len = (size_t)n;
    if (len > (size_t)(last - first))
        return {last, EOVERFLOW};
    snprintf_l(first, len + 1, _c_locale, spec, precision, value);
    return {first + len, 0};
}