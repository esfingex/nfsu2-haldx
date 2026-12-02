// SPDX-License-Identifier: MIT
#pragma once
// Non-Android shim for the headless runtime test. The Android build uses the
// real <android/log.h>; this keeps the portable runtime compilable on Linux.
#include <cstdarg>
#include <cstdio>

#include "runtime_log.h"

inline int __android_log_print(int /*prio*/, const char* tag, const char* format, ...) {
    std::fprintf(stderr, "[%s] ", tag != nullptr ? tag : "?");
    va_list args;
    va_start(args, format);
    const int result = std::vfprintf(stderr, format, args);
    va_end(args);
    std::fputc('\n', stderr);
    return result;
}

inline int __android_log_vprint(int /*prio*/, const char* tag, const char* format, va_list args) {
    std::fprintf(stderr, "[%s] ", tag != nullptr ? tag : "?");
    const int result = std::vfprintf(stderr, format, args);
    std::fputc('\n', stderr);
    return result;
}

inline int __android_log_write(int /*prio*/, const char* tag, const char* text) {
    std::fprintf(stderr, "[%s] %s\n", tag != nullptr ? tag : "?", text != nullptr ? text : "");
    return 0;
}
