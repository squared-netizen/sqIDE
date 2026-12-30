// A Home button that runs a plugin's command, in a workspace held by
// another (sqgame's player, its plugins sqgame's): Code runs it as it is
// shown, where it once said ":SqgameRun is not one of sqIDE's commands or
// the plugins'" (Jesse, 2026-12-29, Play window on player's Home), its list
// not yet taken from the plugins. One Code cannot run says why on Home,
// shown again, rather than leaving Code shown. Then (Jesse, later that day:
// "play window still takes me to main"), end to end: the plugin really runs
// and answers as sqgame's Run does, and the play window is asked to start
// (its build on Home's Run card); one that fails says why on Home.
//
// The app is sqIDE's own (squared_main), opened headless (sq.walk).

#include <stdio.h>
#include <stdlib.h>

import sq.data;
import sq.walk;
import sqide;

import std;

/// The Stage's widgets: internal to squared, a test's to look at (its probe).
struct sq::detail::StageProbe final {
    [[nodiscard]] static sq::gui::Ui* ui(sq::Stage& stage) noexcept { return stage.ui(); }
};

namespace {

int failures = 0;

#define CHECK(...)                                                                      \
    do {                                                                                \
        if (!(__VA_ARGS__)) {                                                           \
            std::fprintf(stderr, "real_play_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
            ++failures;                                                                 \
        }                                                                               \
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

/// Whether a text on the screen holds `part`.
bool shows(sq::Stage& stage, std::string_view part) {
    sq::gui::Ui* ui = sq::detail::StageProbe::ui(stage);
    if (ui == nullptr || ui->content() == nullptr) {
        return false;
    }
    bool found = false;
    const auto visit = [&](const auto& self, sq::gui::Actor& actor) -> void {
        if (auto* text = dynamic_cast<sq::gui::SelectableText*>(&actor)) {
            found = found || std::string_view(text->text()).find(part) != std::string_view::npos;
        }
        if (auto* group = dynamic_cast<sq::gui::Group*>(&actor)) {
            for (std::size_t i = 0; i < group->child_count(); ++i) {
                self(self, *group->child_at(i));
            }
        }
    };
    visit(visit, *ui->content());
    return found;
}

}  // namespace

int main() {
    const fs::path player = "/tmp/sqgame-copy/player";
    const std::string path = std::string("/tmp/realbin:") + std::getenv("PATH");
    ::setenv("PATH", path.c_str(), 1);
    sq::walk::Headless::Options options;
    options.assets = fs::absolute("sq_android/assets").string();
    options.local = fresh("real-play-local").string();
    sq::walk::Headless window(options);
    sq::App app;
    CHECK(window.open(app));
    window.frame(app);
    sqide::set_workspace_path(player.string());
    sqide::set_workspace_open(true);
    static_cast<void>(app.stage.telegraph().do_(sqide::addresses::open, std::string_view(player.string())));
    sqide::go_home(app.stage);
    for (int i = 0; i < 50; ++i) { window.frame(app); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    sqide::run_from_home(app.stage, ":SqgameRun");
    const fs::path start = fs::path(options.local) / "play" / "start.json";
    for (int i = 0; i < 1500 && !shows(app.stage, "play window did not open"); ++i) {
        window.frame(app); std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(app.stage.showing<sqide::HomeScreen>());
    CHECK(fs::exists(start));
    CHECK(shows(app.stage, "play window did not open"));
    // Each step in the trace, for a phone's one try (Jesse, Dec 30).
    {
        std::ifstream in(fs::path(options.local) / "play" / "trace.txt");
        const std::string trace((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::fprintf(stderr, "%s", trace.c_str());
        CHECK(trace.find("Code: calling `sqgame call` command run for workspace") != std::string::npos);
        CHECK(trace.find("Code: :SqgameRun answered: ok") != std::string::npos);
        CHECK(trace.find("start.json written") != std::string::npos);
        CHECK(trace.find("asking Android for the play window") != std::string::npos);
    }
    std::fprintf(stderr, "home=%d code=%d start=%d\n", app.stage.showing<sqide::HomeScreen>()?1:0, app.stage.showing<sqide::CodeScreen>()?1:0, fs::exists(start)?1:0);
    if (failures != 0) { std::fprintf(stderr, "real_play_test: %d failed\n", failures); return 1; }
    std::printf("real_play_test: all passed\n");
    return 0;
}
