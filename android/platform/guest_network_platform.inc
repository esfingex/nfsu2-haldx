// SPDX-License-Identifier: MIT
// Android JNI news payload for the EA Nation HTTP intercept (included by
// guest_network.inc inside namespace net).
static std::string platformFetchNewsPayload() {
    android_app* app = ::getActiveAndroidApp();
    if (app && app->activity && app->activity->vm) {
        JNIEnv* env = nullptr;
        bool detached = false;
        if (app->activity->vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) {
            if (app->activity->vm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
                detached = true;
            }
        }
        if (env) {
            jclass cls = app->activity->clazz ? env->GetObjectClass(app->activity->clazz) : nullptr;
            if (!cls) {
                cls = env->FindClass("io/mininxd/nfsu2/GameActivity");
            }
            if (cls) {
                jmethodID mid = env->GetStaticMethodID(cls, "fetchNewsContent", "()Ljava/lang/String;");
                if (mid) {
                    jstring jstr = static_cast<jstring>(env->CallStaticObjectMethod(cls, mid));
                    if (jstr) {
                        const char* utf = env->GetStringUTFChars(jstr, nullptr);
                        std::string res(utf ? utf : "");
                        if (utf) env->ReleaseStringUTFChars(jstr, utf);
                        env->DeleteLocalRef(jstr);
                        env->DeleteLocalRef(cls);
                        if (env->ExceptionCheck()) { env->ExceptionClear(); }
                        if (detached) app->activity->vm->DetachCurrentThread();
                        if (!res.empty()) return res;
                    }
                }
                env->DeleteLocalRef(cls);
            }
            if (env->ExceptionCheck()) {
                env->ExceptionDescribe();
                env->ExceptionClear();
            }
            if (detached) app->activity->vm->DetachCurrentThread();
        }
    }
    return std::string();
}
