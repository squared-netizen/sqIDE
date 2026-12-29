// A screen that shows nothing new makes nothing (Jesse's sqIDE log,
// 2026-12-29: the GUI editor, Home and the terminal allocated in frames
// where nothing changed). Each screen is opened, given frames to settle,
// then held to zero heap allocations a frame while it sits still.
//
// The app is sqIDE's own (squared_main), opened headless (sq.walk).

#include <stdio.h>

import sq.dev;
import sq.walk;
import sqide;

import std;

namespace {

int failures = 0;

#define CHECK(...)                                                                  \
    do {                                                                            \
        if (!(__VA_ARGS__)) {                                                       \
            std::fprintf(stderr, "idle_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
            ++failures;                                                             \
        }                                                                           \
    } while (false)

namespace fs = std::filesystem;

fs::path fresh(std::string_view name) {
    const fs::path dir = fs::temp_directory_path() / "sqide-test" / name;
    std::error_code error;
    fs::remove_all(dir, error);
    fs::create_directories(dir);
    return dir;
}

void write(const fs::path& file, std::string_view text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file) << text;
}

}  // namespace

int main() {
    const fs::path app_dir = fresh("idle-app");
    write(app_dir / "sq" / "build" / "template.lua", "-- the template\n");
    write(app_dir / "sq" / "layouts" / "landing.json",
          R"({"rows": [[{"type": "label", "text": "Hello"}],)"
          R"([{"type": "button", "text": "Quit", "tap": "quit"}]]})");
    sqide::set_editor_workspace(app_dir.string());

    sq::walk::Headless::Options options;
    options.assets = fs::absolute("sq_android/assets").string();
    options.local = fresh("idle-local").string();
    sq::walk::Headless window(options);
    sq::App app;
    CHECK(window.open(app));
    window.frame(app);
    sqide::set_workspace_path(app_dir.string());

    // Frames to settle, then ten held to none. A model's answer may still
    // come in the first windows (read once: an event, not a frame's cost),
    // so a screen has five windows to show ten frames with none; one that
    // allocates every frame never does.
    const auto idle = [&](const char* screen) {
        for (int i = 0; i < 8; ++i) {
            window.frame(app);
        }
        std::uint64_t made = 0;
        for (int tries = 0; tries < 5; ++tries) {
            made = 0;
            for (int i = 0; i < 10; ++i) {
                sq::dev::frame_begin();
                window.frame(app);
                made += sq::dev::frame_end().count;
            }
            if (made == 0) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        std::printf("idle_test: %s: %llu allocations in 10 still frames\n", screen,
                    static_cast<unsigned long long>(made));
        return made;
    };
    sqide::go_workspaces(app.stage);
    CHECK(idle("workspaces") == 0);
    sqide::go_home(app.stage);
    CHECK(idle("home") == 0);
    sqide::go_terminal(app.stage);
    CHECK(idle("terminal") == 0);
    sqide::go_editor(app.stage);
    CHECK(idle("GUI editor") == 0);

    if (failures != 0) {
        std::fprintf(stderr, "idle_test: %d failed\n", failures);
        return 1;
    }
    std::printf("idle_test: all passed\n");
    return 0;
}
