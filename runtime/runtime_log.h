// SPDX-License-Identifier: MIT
#pragma once
#ifdef __ANDROID__
#include <android/log.h>
#define NFS_RUNTIME_LOG __android_log_print
#else
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <strings.h>
constexpr int ANDROID_LOG_INFO = 4, ANDROID_LOG_WARN = 5, ANDROID_LOG_ERROR = 6;
inline int runtimeLogThreshold() {
    static const int threshold = [] {
        const char* value = std::getenv("NFSU2_LOG_LEVEL");
        if (!value || !*value) return ANDROID_LOG_INFO;
        if (strcasecmp(value, "quiet") == 0 || strcasecmp(value, "error") == 0)
            return ANDROID_LOG_ERROR;
        if (strcasecmp(value, "warn") == 0 || strcasecmp(value, "warning") == 0)
            return ANDROID_LOG_WARN;
        if (strcasecmp(value, "debug") == 0 || strcasecmp(value, "verbose") == 0 ||
            strcasecmp(value, "trace") == 0)
            return 0;
        return ANDROID_LOG_INFO;
    }();
    return threshold;
}
inline int runtimeLog(int priority, const char* tag, const char* format, ...) {
    if (priority < runtimeLogThreshold()) return 0;
    std::fprintf(stderr,"[%s] ",tag);
    va_list args; va_start(args,format);
    int result=std::vfprintf(stderr,format,args); va_end(args);
    std::fputc('\n',stderr); return result;
}
#define NFS_RUNTIME_LOG runtimeLog
#endif
