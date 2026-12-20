// SPDX-License-Identifier: MIT
// Android platform prelude: NDK types used by the HLE platform fragments.
#pragma once
#include <aaudio/AAudio.h>
#include <android_native_app_glue.h>
#include <jni.h>
struct android_app;
android_app* getActiveAndroidApp();
