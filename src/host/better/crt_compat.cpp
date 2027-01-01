// 部分 C 运行时（UCRT）没有 snprintf_s：它只提供 vsnprintf_s 与 _snprintf_s。
// 上游 securec 里的同名实现与 UCRT 的 *_s 声明重复定义，构建时已裁剪，这里补上这一个实现。
#include <cstdarg>
#include <cstddef>
#include <cstdio>

#if defined(_UCRT)

extern "C" int snprintf_s(char *strDest, size_t destMax, size_t count, const char *format, ...)
{
    if (strDest == nullptr || destMax == 0 || format == nullptr) {
        if (strDest != nullptr && destMax > 0) {
            strDest[0] = '\0';
        }
        return -1;
    }
    // 写入至多 count 个字符再加结束符，与上游 securec 的截断行为一致。
    size_t limit = count + 1 < destMax ? count + 1 : destMax;
    va_list arguments;
    va_start(arguments, format);
    int written = vsnprintf(strDest, limit, format, arguments);
    va_end(arguments);
    if (written < 0) {
        return -1;
    }
    return written;
}

#endif
