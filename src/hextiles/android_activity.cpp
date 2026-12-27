#include "android_activity.hpp"

#if defined(__ANDROID__)
#   include "hextiles_log.hpp"

#   include <SDL3/SDL_system.h>
#   include <jni.h>

#   include <functional>
#endif

namespace hextiles {

#if defined(__ANDROID__)
namespace {

// Calls a method of HextilesActivity.java; false, with an error in the log, when it fails
[[nodiscard]] auto call_activity(const char* const name, const char* const signature, const std::function<void(JNIEnv& env, jobject activity, jmethodID method)>& call) -> bool
{
    JNIEnv* const env      = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    const jobject activity = static_cast<jobject>(SDL_GetAndroidActivity()); // a local reference
    if ((env == nullptr) || (activity == nullptr)) {
        log_startup->error("There is no activity for {}()", name);
        return false;
    }
    const jclass    activity_class = env->GetObjectClass(activity);
    const jmethodID method         = env->GetMethodID(activity_class, name, signature);
    if (method != nullptr) {
        call(*env, activity, method);
    }
    const bool has_failed = (env->ExceptionCheck() == JNI_TRUE) || (method == nullptr);
    if (has_failed) {
        env->ExceptionClear();
        log_startup->error("{}() of the activity has failed", name);
    }
    env->DeleteLocalRef(activity_class);
    env->DeleteLocalRef(activity);
    return !has_failed;
}

}

auto share_text(const std::string& text) -> bool
{
    return call_activity(
        "shareText", "(Ljava/lang/String;)V",
        [&text](JNIEnv& env, const jobject activity, const jmethodID method) -> void {
            const jstring java_text = env.NewStringUTF(text.c_str());
            env.CallVoidMethod(activity, method, java_text);
            env.DeleteLocalRef(java_text);
        }
    );
}

void vibrate_for_press()
{
    static_cast<void>(
        call_activity(
            "vibrateForPress", "()V",
            [](JNIEnv& env, const jobject activity, const jmethodID method) -> void { env.CallVoidMethod(activity, method); }
        )
    );
}

void set_background_hosting(const Background_hosting hosting)
{
    const jboolean is_on = (hosting == Background_hosting::on) ? JNI_TRUE : JNI_FALSE;
    static_cast<void>(
        call_activity(
            "setHosting", "(Z)V",
            [is_on](JNIEnv& env, const jobject activity, const jmethodID method) -> void { env.CallVoidMethod(activity, method, is_on); }
        )
    );
}
#else
auto share_text(const std::string&) -> bool
{
    return false;
}

void vibrate_for_press()
{
}

void set_background_hosting(const Background_hosting)
{
}
#endif

} // namespace hextiles
