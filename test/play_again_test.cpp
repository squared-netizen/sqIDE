// sqIDE started again while a game runs in its play window (Android ended
// sqIDE's process for its memory, not the game's): Home says that the game
// runs, and then that it stopped. It said the first for good (the device
// test, 2027-01-01). The game's process here is a sleep by the play window's
// name, its link a port that no one answers, as one Android froze.
#include <signal.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

import sq.walk;
import sqide;

import std;

namespace {

namespace fs = std::filesystem;

void write(const fs::path& file, std::string_view text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file) << text;
}

bool says(sq::walk::Headless& window, sq::App& app, std::string_view part) {
    for (int i = 0; i < 800; ++i) {
        window.frame(app);
        for (const auto& text : app.stage.texts()) {
            if (std::string_view(text.text).contains(part)) {
                return true;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    std::fprintf(stderr, "play_again_test: Home never says \"%.*s\"\n",
                 static_cast<int>(part.size()), part.data());
    return false;
}

}  // namespace

int main() {
    const fs::path local = fs::temp_directory_path() / "sqide-test" / "play-again";
    std::error_code error;
    fs::remove_all(local, error);
    const fs::path game = local / "home" / "game";
    write(game / "SQ-INF" / "manifest.json",
          R"({"kind": "workspace", "id": "local.game", "title": "The Game", "version": "0.1.0"})");
    write(local / "usr" / "bin" / "square",
          "#!/bin/sh\necho '{\"id\": \"game\", \"title\": \"game\"}'\n");
    fs::permissions(local / "usr" / "bin" / "square", fs::perms::owner_all);
    write(local / "play" / "start.json",
          std::format(R"({{"version": 1, "bridge": {{"port": {}, "secret": "{}"}}}})",
                      sqide::free_port(), std::string(32, 'a')));
    const std::string name = sqide::play_process_name();
    const pid_t process = ::fork();
    if (process == 0) {
        ::execl("/bin/sleep", name.c_str(), "60", nullptr);
        ::_exit(127);
    }
    while (sqide::processes_named(name).empty()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    sq::walk::Headless::Options options;
    options.assets = fs::absolute("sq_android/assets").string();
    options.local = local.string();
    sq::walk::Headless window(options);
    sq::App app;
    bool well = window.open(app);
    window.frame(app);
    sqide::set_workspace_path(game.string());
    sqide::set_workspace_open(true);
    static_cast<void>(
        app.stage.telegraph().do_(sqide::addresses::open, std::string_view(game.native())));
    sqide::go_home(app.stage);
    well = says(window, app, "sqgame: running") && well;
    ::kill(process, SIGKILL);
    ::waitpid(process, nullptr, 0);
    well = says(window, app, "sqgame: stopped") && well;
    std::printf("play_again_test: %s\n", well ? "all passed" : "failed");
    return well ? 0 : 1;
}
