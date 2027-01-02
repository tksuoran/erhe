#include "android_activity.hpp"

#if defined(__ANDROID__)
#   include "power_deluxe_log.hpp"

#   include <SDL3/SDL_system.h>
#   include <jni.h>

#   include <array>
#   include <functional>
#endif

namespace power_deluxe {

#if defined(__ANDROID__)
namespace {

// Calls a method of PowerDeluxeActivity.java; false, with an error in the log, when it fails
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

[[nodiscard]] auto call_with_text(const char* const name, const std::string& text) -> bool
{
    return call_activity(
        name, "(Ljava/lang/String;)V",
        [&text](JNIEnv& env, const jobject activity, const jmethodID method) -> void {
            const jstring java_text = env.NewStringUTF(text.c_str());
            env.CallVoidMethod(activity, method, java_text);
            env.DeleteLocalRef(java_text);
        }
    );
}

}

auto share_text(const std::string& text) -> bool
{
    return call_with_text("shareText", text);
}

auto email_file(const std::string& path) -> bool
{
    return call_with_text("emailFile", path);
}

void remove_shared_file(const std::string& path)
{
    static_cast<void>(call_with_text("removeSharedFile", path));
}

auto show_manual(const std::string& path) -> bool
{
    return call_with_text("showManual", path);
}

void vibrate_for_press(const int strength_percent)
{
    static_cast<void>(
        call_activity(
            "vibrateForPress", "(I)V",
            [strength_percent](JNIEnv& env, const jobject activity, const jmethodID method) -> void { env.CallVoidMethod(activity, method, static_cast<jint>(strength_percent)); }
        )
    );
}

auto has_vibration_motor() -> bool
{
    jboolean   has_motor{JNI_FALSE};
    const bool is_ok = call_activity(
        "hasVibrator", "()Z",
        [&has_motor](JNIEnv& env, const jobject activity, const jmethodID method) -> void { has_motor = env.CallBooleanMethod(activity, method); }
    );
    return is_ok && (has_motor == JNI_TRUE);
}

auto get_top_edge() -> std::optional<Top_edge>
{
    std::optional<Top_edge> edge;
    static_cast<void>(
        call_activity(
            "getTopEdge", "()[I",
            [&edge](JNIEnv& env, const jobject activity, const jmethodID method) -> void {
                const jintArray array = static_cast<jintArray>(env.CallObjectMethod(activity, method));
                if ((env.ExceptionCheck() == JNI_TRUE) || (array == nullptr)) {
                    return;
                }
                std::array<jint, 3> values{};
                env.GetIntArrayRegion(array, 0, static_cast<jsize>(values.size()), values.data());
                env.DeleteLocalRef(array);
                edge = Top_edge{.cutout_left = static_cast<float>(values[0]), .cutout_right = static_cast<float>(values[1]), .corner_radius = static_cast<float>(values[2])};
            }
        )
    );
    return edge;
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

auto email_file(const std::string&) -> bool
{
    return false;
}

void remove_shared_file(const std::string&)
{
}

auto show_manual(const std::string&) -> bool
{
    return false;
}

void vibrate_for_press(const int)
{
}

auto has_vibration_motor() -> bool
{
    return true;
}

auto get_top_edge() -> std::optional<Top_edge>
{
    return std::nullopt;
}

void set_background_hosting(const Background_hosting)
{
}
#endif

} // namespace power_deluxe
