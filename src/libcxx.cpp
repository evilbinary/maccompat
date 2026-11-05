/*
 * libcxx.cpp - 补齐新版 libc++ 才导出的 iostream 家族符号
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
