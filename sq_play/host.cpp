// sqIDE's play window host, libsqplay.so (sqgame docs/specs/test-play.md,
// section 1): the native code of dev.squared.PlayActivity, which runs in a
// process of its own (android:process=":play") so a crash in a game never
// takes sqIDE down.
//
// It knows no game. Android's NativeActivity calls sqplay_on_create (the
// manifest's android.app.func_name) on its UI thread; the host reads the
// start file sqIDE wrote, files/play/start.json, loads the game library it
// names through squared's sq.plugin, asks it for squared.play version 1 and
// hands it the activity. From there the game's own squared runs it. A
// library is never unloaded: each Run gets a fresh process.
//
// When it cannot start the game it writes why into files/play/host.txt,
// which sqIDE shows, and finishes the activity.

#include <android/log.h>
#include <android/native_activity.h>
#include <jni.h>
#include <sys/stat.h>

import sq.data;
import sq.plugin;
import std;

namespace {

constexpr const char* kTag = "sqplay";

/// Why the game did not start: logged, and kept for sqIDE.
void refuse(ANativeActivity* activity, const std::string& play, const std::string& why) {
    __android_log_print(ANDROID_LOG_ERROR, kTag, "%s", why.c_str());
    if (std::FILE* out = std::fopen((play + "/host.txt").c_str(), "w"); out != nullptr) {
        std::fputs(why.c_str(), out);
        std::fputc('\n', out);
        std::fclose(out);
    }
    ANativeActivity_finish(activity);
}

/// The library the start file names; empty with `why` when it names none.
/// `orientation`: its "orientation", if any (test-play.md section 3).
std::string library_of(const std::string& start, std::string& why, std::string& orientation) {
    std::ifstream in(start, std::ios::binary);
    if (!in) {
        why = "no start file at " + start + " (Run writes it)";
        return {};
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto parsed = sq::data::parse_json(text);
    if (!parsed.has_value()) {
        why = std::format("the start file is not JSON: {}", parsed.error().what());
        return {};
    }
    const sq::data::JsonValue* version = parsed->find("version");
    const auto* v = version != nullptr ? version->unsigned_integer_if() : nullptr;
    const auto* s = version != nullptr ? version->signed_integer_if() : nullptr;
    const bool one = (v != nullptr && *v == 1) || (s != nullptr && *s == 1);
    if (!one) {
        why = "the start file's version is not 1, which this sqIDE reads";
        return {};
    }
    if (const sq::data::JsonValue* way = parsed->find("orientation"); way != nullptr) {
        if (const std::string* text = way->string_if(); text != nullptr) {
            orientation = *text;
        }
    }
    const sq::data::JsonValue* library = parsed->find("library");
    const std::string* path = library != nullptr ? library->string_if() : nullptr;
    if (path == nullptr || path->empty() || path->front() != '/') {
        why = "library: the start file names no game library (an absolute path)";
        return {};
    }
    return *path;
}

/// The window held as the game's own is (its manifest's, through the start
/// file): landscape or portrait, either way up; anything else, as Android
/// likes. Asked before the game's first frame, on the UI thread, so the game
/// starts the right way up (Jesse, Dec 30: the play window came up upright,
/// the player is landscape).
void hold_orientation(ANativeActivity* activity, const std::string& orientation) {
    // ActivityInfo's SCREEN_ORIENTATION_SENSOR_LANDSCAPE and _SENSOR_PORTRAIT.
    const int way = orientation == "landscape" ? 6 : orientation == "portrait" ? 7 : -2;
    if (way == -2 || activity->env == nullptr) {
        return;
    }
    JNIEnv* env = activity->env;
    jclass type = env->GetObjectClass(activity->clazz);
    jmethodID set =
        type != nullptr ? env->GetMethodID(type, "setRequestedOrientation", "(I)V") : nullptr;
    if (set != nullptr) {
        env->CallVoidMethod(activity->clazz, set, static_cast<jint>(way));
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();  // the game starts all the same, as Android likes
        __android_log_print(ANDROID_LOG_WARN, kTag, "could not hold the window %s",
                            orientation.c_str());
    }
    if (type != nullptr) {
        env->DeleteLocalRef(type);
    }
}

}  // namespace

/// The activity's entry (android.app.func_name), on Android's UI thread.
extern "C" JNIEXPORT void sqplay_on_create(ANativeActivity* activity, void* saved_state,
                                           size_t saved_state_size) {
    const std::string files = activity->internalDataPath != nullptr ? activity->internalDataPath : "";
    const std::string play = files + "/play";
    mkdir(play.c_str(), 0700);
    std::remove((play + "/host.txt").c_str());
    std::string why;
    std::string orientation;
    const std::string path = library_of(play + "/start.json", why, orientation);
    if (path.empty()) {
        refuse(activity, play, why);
        return;
    }
    std::string detail;
    std::string warning;
    const auto loaded = sq::plugin::load(path, &detail, &warning);
    if (!loaded.has_value()) {
        refuse(activity, play,
               std::format("{} did not load: {}{}", path, loaded.error().what(),
                           detail.empty() ? std::string() : ": " + detail));
        return;
    }
    if (!warning.empty()) {
        // Loaded, but built from another squared than this host (squared's
        // docs/plans/versions.md: "Load with a warning").
        __android_log_print(ANDROID_LOG_WARN, kTag, "%s", warning.c_str());
    }
    const auto* game = static_cast<const sq::plugin::Play*>(
        (*loaded)->query(sq::plugin::play_interface, sq::plugin::play_version));
    if (game == nullptr || game->on_create == nullptr) {
        refuse(activity, play,
               std::format("{} is not a game's library: it gives no {} version {}", path,
                           sq::plugin::play_interface, sq::plugin::play_version));
        return;
    }
    hold_orientation(activity, orientation);
    __android_log_print(ANDROID_LOG_INFO, kTag, "running %s", path.c_str());
    game->on_create(activity, saved_state, saved_state_size);
}
