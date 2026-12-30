// Code goes at once while sqedit is still asked for its recipes, as when
// Android makes the window again a moment after it opened. sqIDE once waited
// out sqedit's whole limit, ten seconds, and Android said "sqIDE isn't
// responding" (CI's emulator, 2026-12-30).
//
// The app is sqIDE's own (squared_main), opened headless (sq.walk).

#include <stdio.h>
#include <sys/stat.h>

import sq.app;
import sq.walk;
import sqide;

import std;

int main() {
    namespace fs = std::filesystem;
    using Clock = std::chrono::steady_clock;
    int failures = 0;
    const auto check = [&failures](bool ok, const char* what) {
        if (!ok) {
            std::fprintf(stderr, "leave_code_test: %s\n", what);
            ++failures;
        }
    };
    const fs::path at = fs::temp_directory_path() / "sqide-test" / "leave-code";
    std::error_code error;
    fs::remove_all(at, error);
    const fs::path bin = at / "local" / "usr" / "bin";
    fs::create_directories(bin);
    // sqedit, asked, and slow to answer.
    const fs::path asked = at / "asked";
    std::ofstream(bin / "sqedit") << "#!/bin/sh\n: > '" << asked.string() << "'\nexec /bin/sleep 8\n";
    fs::permissions(bin / "sqedit", fs::perms::owner_all);
    const fs::path workspace = at / "ws";
    fs::create_directories(workspace);
    std::ofstream(workspace / "a.cpp") << "int first;\n";

    sq::walk::Headless::Options options;
    options.assets = fs::absolute("sq_android/assets").string();
    options.local = (at / "local").string();
    sq::walk::Headless window(options);
    sq::App app;
    check(window.open(app), "sqIDE does not open");
    window.frame(app);
    sqide::set_workspace_path(workspace.string());
    sqide::set_workspace_open(true);
    check(sqide::open_native_file(app.stage, workspace.string(), "a.cpp", 0), "a.cpp does not open");
    if (!app.stage.showing<sqide::CodeScreen>()) {
        static_cast<void>(app.stage.push<sqide::CodeScreen>());
    }
    for (int i = 0; i < 300 && !fs::exists(asked); ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    check(fs::exists(asked), "Code does not ask sqedit for its recipes");

    const Clock::time_point from = Clock::now();
    app.dispose();
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - from);
    std::printf("leave_code_test: gone in %lld ms\n", static_cast<long long>(took.count()));
    check(took < std::chrono::milliseconds(2000), "sqIDE waits for sqedit as it goes");

    std::printf("leave_code_test: %s\n", failures == 0 ? "all passed" : "failed");
    return failures == 0 ? 0 : 1;
}
