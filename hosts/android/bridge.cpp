#include "bridge.hpp"

#include <algorithm>
#include <string>

#if defined(__ANDROID__)
  #include <jni.h>
#endif

namespace android_host {

core::Str NormalizeSafUri(core::StrView uri) {
    constexpr core::StrView kFilePrefix = "file://";
    constexpr core::StrView kContentPrefix = "content://";
    if (uri.starts_with(kFilePrefix)) {
        return core::Str{uri.substr(kFilePrefix.size())};
    }
    if (uri.starts_with(kContentPrefix)) {
        core::Str out{"saf:/"};
        out.append(uri.substr(kContentPrefix.size()));
        return out;
    }
    return core::Str{uri};
}

SafeViewportRect ComputeTouchSafeViewport(core::UVec2 display_px, core::i32 inset_left, core::i32 inset_top,
                                          core::i32 inset_right, core::i32 inset_bottom) noexcept {
    const core::i32 w = std::max<core::i32>(1, static_cast<core::i32>(display_px.x));
    const core::i32 h = std::max<core::i32>(1, static_cast<core::i32>(display_px.y));
    const core::i32 left = std::clamp(inset_left, 0, w - 1);
    const core::i32 top = std::clamp(inset_top, 0, h - 1);
    const core::i32 right = std::clamp(inset_right, 0, w - left - 1);
    const core::i32 bottom = std::clamp(inset_bottom, 0, h - top - 1);
    return SafeViewportRect{
        .x = left,
        .y = top,
        .width = std::max(1, w - left - right),
        .height = std::max(1, h - top - bottom),
    };
}

std::vector<core::Str> BuildAndroidClientArgs(const AndroidLaunchParams& params) {
    std::vector<core::Str> args{};
    args.emplace_back("android_client");
    if (!params.disc_uri.empty()) {
        args.emplace_back("--disc");
        args.emplace_back(NormalizeSafUri(params.disc_uri));
    }
    if (!params.save_dir.empty()) {
        args.emplace_back("--save-dir");
        args.emplace_back(params.save_dir);
    }
    if (!params.difficulty.empty()) {
        args.emplace_back("--difficulty");
        args.emplace_back(params.difficulty);
    }
    if (params.dragon_tier >= 0) {
        args.emplace_back("--dragon-tier");
        args.emplace_back(std::to_string(params.dragon_tier));
    }
    if (params.widescreen) {
        args.emplace_back("--widescreen");
        args.emplace_back("on");
    }
    if (params.mute) args.emplace_back("--mute");
    if (params.vanilla) args.emplace_back("--vanilla");
    return args;
}

} // namespace android_host

#if defined(__ANDROID__)
extern "C" JNIEXPORT jstring JNICALL Java_org_engine_client_NativeHost_nativeNormalizeSafUri(JNIEnv* env, jclass,
                                                                                             jstring uri) {
    if (env == nullptr || uri == nullptr) return nullptr;
    const char* utf = env->GetStringUTFChars(uri, nullptr);
    const core::Str normalized = android_host::NormalizeSafUri(utf != nullptr ? utf : "");
    env->ReleaseStringUTFChars(uri, utf);
    return env->NewStringUTF(normalized.c_str());
}
#endif
