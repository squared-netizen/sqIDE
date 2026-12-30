// sqIDE brought back after Android ended its process in the background: the
// screens come back from what Android kept, and the workspace that was open
// is open again on them. Home came back empty, with nothing on it to tap
// (the device test's first find, 2026-12-29).
//
// Two processes, as on a phone: this program runs itself once to open a
// workspace, leave and be ended with no goodbye, then once more to come
// back with what the first kept. The app is sqIDE's own (squared_main),
// opened headless (sq.walk), its square a script with one workspace.

#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

import sq.walk;
import sqide;

import std;

namespace {

int failures = 0;

#define CHECK(...)                                                                   \
    do {                                                                             \
        if (!(__VA_ARGS__)) {                                                        \
            std::fprintf(stderr, "reopen_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
            ++failures;                                                              \
        }                                                                            \
    } while (false)

namespace fs = std::filesystem;

void write(const fs::path& file, std::string_view text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file) << text;
}

std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

/// Every word on the screen, a line each.
std::string words(sq::App& app) {
    std::string out;
    for (const auto& text : app.stage.texts()) {
        out += std::string(text.text) + "\n";
    }
    return out;
}

/// Frames until `there`, for ten seconds at most.
template <typename F>
bool until(sq::walk::Headless& window, sq::App& app, F there) {
    for (int i = 0; i < 1000; ++i) {
        window.frame(app);
        if (there()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

struct Place {
    fs::path local;
    fs::path workspace = local / "home" / "game";
    fs::path kept = local / "kept";      ///< what Android keeps for the activity
    fs::path before = local / "before";  ///< the words shown when it was left
};

void open_place(const Place& at) {
    std::error_code error;
    fs::remove_all(at.local, error);
    const std::string path = at.workspace.string();
    write(at.workspace / "SQ-INF" / "manifest.json",
          R"({"kind": "workspace", "id": "local.game", "title": "The Game", "version": "0.1.0"})");
    write(at.local / "usr" / "bin" / "square",
          "#!/bin/sh\ncase \"$*\" in *find*) echo '{\"workspaces\": [{\"form\": \"exploded\", "
          "\"id\": \"local.game\", \"path\": \"" +
              path +
              "\", \"title\": \"The Game\", \"version\": \"0.1.0\"}]}';; "
              "*) echo '{\"id\": \"local.game\", \"title\": \"The Game\", \"version\": "
              "\"0.1.0\"}';; esac\n");
    fs::permissions(at.local / "usr" / "bin" / "square", fs::perms::owner_all);
}

sq::walk::Headless::Options options(const Place& at) {
    sq::walk::Headless::Options out;
    out.assets = fs::absolute("sq_android/assets").string();
    out.local = at.local.string();
    return out;
}

/// The first process: the workspace opened, `code` (or Home) shown, then the
/// app left. It ends as Android ends it: at once, nothing told.
int leave(const Place& at, bool code) {
    sq::walk::Headless window(options(at));
    sq::App app;
    CHECK(window.open(app));
    window.frame(app);
    static_cast<void>(app.stage.telegraph().do_(sqide::addresses::open,
                                                std::string_view(at.workspace.native())));
    sqide::set_workspace_open(true);
    sqide::go_home(app.stage);
    CHECK(until(window, app, [&] { return words(app).contains("local.game"); }));
    if (code) {
        sqide::open_code_editor(app.stage, at.workspace.string(), {}, 0);
        CHECK(until(window, app, [&] { return app.stage.showing<sqide::CodeScreen>(); }));
    }
    for (int i = 0; i < 10; ++i) {
        window.frame(app);
    }
    write(at.before, words(app));
    app.background();
    std::array<std::byte, 16384> room{};
    const std::size_t size = app.save_state(room);
    write(at.kept, {reinterpret_cast<const char*>(room.data()), size});
    std::fflush(nullptr);
    ::_exit(failures);
}

/// The second: Android starts the app with what it kept.
int come_back(const Place& at, bool code) {
    const std::string kept = read(at.kept);
    const std::string before = read(at.before);
    sq::walk::Headless window(options(at));
    sq::App app;
    CHECK(window.open(app, std::as_bytes(std::span(kept))));
    window.frame(app);
    CHECK(code ? app.stage.showing<sqide::CodeScreen>() : app.stage.showing<sqide::HomeScreen>());
    CHECK(until(window, app, [&] { return words(app) == before; }));
    if (words(app) != before) {
        std::fprintf(stderr, "left:\n%s\ncame back:\n%s", before.c_str(), words(app).c_str());
    }
    CHECK(app.stage.depth() == (code ? 3 : 2));
    CHECK(sqide::workspace_open());
    CHECK(sqide::workspace_path() == at.workspace.string());
    if (code) {
        // Back: Home, the workspace on it.
        CHECK(app.stage.back());
        CHECK(until(window, app, [&] { return words(app).contains("local.game"); }));
    }
    // Closed, it stays closed: the next one brought back opens nothing.
    sqide::close_workspace(app.stage);
    window.frame(app);
    sqide::bring_back_workspace(app.stage);
    CHECK(!sqide::workspace_open());
    app.quit();
    app.dispose();
    return failures;
}

int run_self(const std::string& self, const char* what, const char* where, const fs::path& local) {
    const pid_t child = ::fork();
    if (child == 0) {
        ::execl(self.c_str(), self.c_str(), what, where, local.c_str(), nullptr);
        ::_exit(127);
    }
    int status = -1;
    ::waitpid(child, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

}  // namespace

int main(int argc, char** argv) {
    const std::span<char*> given(argv, static_cast<std::size_t>(argc));
    if (given.size() == 4) {
        const Place at{.local = given[3]};
        const bool code = std::string_view(given[2]) == "code";
        return std::string_view(given[1]) == "leave" ? leave(at, code) : come_back(at, code);
    }
    const std::string self = fs::read_symlink("/proc/self/exe").string();
    for (const char* where : {"home", "code"}) {
        const Place at{.local = fs::temp_directory_path() / "sqide-test" / "reopen" / where};
        open_place(at);
        CHECK(run_self(self, "leave", where, at.local) == 0);
        CHECK(run_self(self, "back", where, at.local) == 0);
    }
    if (failures == 0) {
        std::puts("reopen_test: all passed");
    }
    return failures == 0 ? 0 : 1;
}
