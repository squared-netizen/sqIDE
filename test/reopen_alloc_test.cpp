// The window opened again and again over the terminal, as Android does when
// the app is left and comes back: each opening allocates what the one before
// did, and keeps nothing (Jesse's sqterm log, 2026-12-31: the biggest frame of
// three openings was 22, 32, then 41 allocations).
#include <stdio.h>

import sq.dev;
import sq.walk;
import sqide;

import std;

int main() {
    namespace fs = std::filesystem;
    const fs::path local = fs::temp_directory_path() / "sqide-test" / "reopen-alloc";
    std::error_code error;
    fs::remove_all(local, error);
    fs::create_directories(local);
    sq::App app;
    std::vector<std::byte> kept;
    std::vector<std::uint64_t> made;
    for (int i = 0; i < 12; ++i) {
        sq::walk::Headless::Options options;
        options.assets = fs::absolute("sq_android/assets").string();
        options.local = local.string();
        sq::walk::Headless window(options);
        if (!window.open(app, kept)) {
            std::fprintf(stderr, "reopen_alloc_test: the window did not open\n");
            return 1;
        }
        if (i == 0) {
            sqide::go_terminal(app.stage);
        }
        std::uint64_t count = 0;
        for (int frame = 0; frame < 20; ++frame) {
            if (frame == 10) {
                app.resize(1080, 1300);  // the keyboard comes, and goes
            } else if (frame == 15) {
                app.resize(1080, 2340);
            }
            sq::dev::frame_begin();
            window.frame(app);
            count += sq::dev::frame_end().count;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        made.push_back(count);
        app.background();
        std::array<std::byte, 16384> room{};
        kept.assign(room.data(), room.data() + app.save_state(room));
        app.dispose();
    }
    // The shell's text comes when it comes: a few more in one than another is
    // not growth; more in each than in the last is.
    const auto early = *std::max_element(made.begin() + 1, made.begin() + 6);
    const auto late = *std::max_element(made.begin() + 6, made.end());
    std::printf("reopen_alloc_test: at most %llu allocations an opening, then %llu\n",
                static_cast<unsigned long long>(early), static_cast<unsigned long long>(late));
    return late > early + 8 ? 1 : 0;
}
