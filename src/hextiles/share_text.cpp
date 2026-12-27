#include "share_text.hpp"

#if defined(__ANDROID__)
#   include "hextiles_log.hpp"

#   include <SDL3/SDL_system.h>
#   include <jni.h>
#endif

namespace hextiles {

#if defined(__ANDROID__)
auto share_text(const std::string& text) -> bool
{
    JNIEnv* const env      = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    const jobject activity = static_cast<jobject>(SDL_GetAndroidActivity()); // a local reference
    if ((env == nullptr) || (activity == nullptr)) {
        log_startup->error("There is no activity to share a text with");
        return false;
    }
    const jclass    activity_class = env->GetObjectClass(activity);
    const jmethodID method         = env->GetMethodID(activity_class, "shareText", "(Ljava/lang/String;)V"); // HextilesActivity.java
    if (method != nullptr) {
        const jstring java_text = env->NewStringUTF(text.c_str());
        env->CallVoidMethod(activity, method, java_text);
        env->DeleteLocalRef(java_text);
    }
    const bool has_failed = (env->ExceptionCheck() == JNI_TRUE) || (method == nullptr);
    if (has_failed) {
        env->ExceptionClear();
        log_startup->error("The activity does not share a text");
    }
    env->DeleteLocalRef(activity_class);
    env->DeleteLocalRef(activity);
    return !has_failed;
}
#else
auto share_text(const std::string&) -> bool
{
    return false;
}
#endif

} // namespace hextiles
