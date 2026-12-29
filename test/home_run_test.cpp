// A Home button that runs a plugin's command, in a workspace held by
// another (sqgame's player, its plugins sqgame's): Code runs it as it is
// shown, where it once said ":SqgameRun is not one of sqIDE's commands or
// the plugins'" (Jesse, 2026-12-29, Play window on player's Home), its list
// not yet taken from the plugins. One Code cannot run says why on Home,
// shown again, rather than leaving Code shown.
//
// The app is sqIDE's own (squared_main), opened headless (sq.walk).

#include <stdio.h>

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
            std::fprintf(stderr, "home_run_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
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
    // A game workspace holding a player, the game's plugin in the game's
    // plugins/ alone.
    const fs::path game = fresh("home-run-game");
    write(game / "SQ-INF" / "manifest.json", R"({"kind": "workspace", "title": "game"})");
    write(game / "plugins" / "plugin.game" / "SQ-INF" / "manifest.json",
          R"({"title": "game", "consumers": {"squared": {)"
          R"("plugin": {"program": "sqide-test-no-such-game"},)"
          R"("declares": {"command": [{"id": "run", "home": "run", "label": "Play window",)"
          R"("summary": "Run it"}]}}}})");
    const fs::path player = game / "player";
    write(player / "SQ-INF" / "manifest.json", R"({"kind": "workspace", "title": "player"})");
    write(player / "main.cpp", "int main() {}\n");

    sq::walk::Headless::Options options;
    options.assets = fs::absolute("sq_android/assets").string();
    options.local = fresh("home-run-local").string();
    sq::walk::Headless window(options);
    sq::App app;
    CHECK(window.open(app));
    window.frame(app);
    sqide::set_workspace_path(player.string());
    sqide::set_workspace_open(true);
    sqide::go_home(app.stage);
    for (int i = 0; i < 4; ++i) {
        window.frame(app);
    }
    CHECK(app.stage.showing<sqide::HomeScreen>());

    // The game's Run, as Home's Play window runs it (named for its program):
    // Code shown, and the command found there (its program is missing here,
    // which Code says, but no word comes back to Home).
    sqide::run_from_home(app.stage, ":SqideTestNoSuchGameRun");
    for (int i = 0; i < 20 && !app.stage.showing<sqide::CodeScreen>(); ++i) {
        window.frame(app);
    }
    CHECK(app.stage.showing<sqide::CodeScreen>());
    for (int i = 0; i < 40; ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(app.stage.showing<sqide::CodeScreen>());
    CHECK(sqide::take_home_said().empty());

    // A line no one has: back to Home, which says why.
    sqide::go_home(app.stage);
    window.frame(app);
    sqide::run_from_home(app.stage, ":GameNoSuchThing");
    for (int i = 0; i < 60 && !shows(app.stage, ":GameNoSuchThing"); ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(app.stage.showing<sqide::HomeScreen>());
    CHECK(shows(app.stage, ":GameNoSuchThing is not one of"));

    if (failures != 0) {
        std::fprintf(stderr, "home_run_test: %d failed\n", failures);
        return 1;
    }
    std::printf("home_run_test: all passed\n");
    return 0;
}
