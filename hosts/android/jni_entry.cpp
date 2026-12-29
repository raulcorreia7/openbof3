#include "bridge.hpp"

#include <jni.h>

extern "C" JNIEXPORT jstring JNICALL Java_org_engine_client_NativeHost_nativeNormalizeSafUri(JNIEnv* env, jclass,
                                                                                             jstring uri) {
    if (env == nullptr || uri == nullptr) return nullptr;
    const char* utf = env->GetStringUTFChars(uri, nullptr);
    const core::Str normalized = android_host::NormalizeSafUri(utf != nullptr ? utf : "");
    env->ReleaseStringUTFChars(uri, utf);
    return env->NewStringUTF(normalized.c_str());
}
