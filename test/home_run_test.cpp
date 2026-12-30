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
          R"("plugin": {"program": "sqide-test-game"},)"
          R"("declares": {"command": [{"id": "run", "home": "run", "label": "Play window",)"
          R"("summary": "Run it"}, {"id": "broken", "home": "run", "summary": "Fail"},)"
          R"({"id": "now", "home": "run", "summary": "Run now"}]}}}})");
    const fs::path player = game / "player";
    write(player / "SQ-INF" / "manifest.json", R"({"kind": "workspace", "title": "player"})");
    write(player / "main.cpp", "int main() {}\n");

    // The game's program: what it was asked kept, and an answer.
    // The program where a phone has it: the app's own prefix (files/usr/bin,
    // where `sqmake install-tool` puts sqgame's), not on the app's PATH,
    // which Android starts without it (Jesse, Dec 30: "sqgame's program is
    // not installed" from Play window, the program there all the same).
    const fs::path local = fresh("home-run-local");
    const fs::path bin = local / "usr" / "bin";
    fs::create_directories(bin);
    const fs::path asked = bin / "asked.json";
    // Run answers as sqgame's does: the play window to start, after a build.
    // Now answers as it does when the library is up to date (after Build
    // debug): the window to start, no build. Broken answers as a game that
    // cannot start: its reason. Asked by command, as the request names it.
    const std::string script = R"(#!/bin/sh
cat > 'ASKED'
if grep -q '"command": *"now"' 'ASKED'; then
  echo '{"sq": 1, "ok": true, "result": {"kind": "play", "action": "start", "start": {"version": 1}}}'
  exit 0
fi
if grep -q '"command": *"broken"' 'ASKED'; then
  echo '{"sq": 1, "ok": false, "error": {"code": "no_campaign", "message": "no campaign in this workspace"}}'
  exit 0
fi
echo '{"sq": 1, "ok": true, "result": {"kind": "play", "action": "start", "start": {"build": {"argv": ["/bin/true"], "title": "Building the game"}}}}'
)";
    std::string text = script;
    for (std::size_t at = text.find("ASKED"); at != std::string::npos; at = text.find("ASKED")) {
        text.replace(at, 5, asked.string());
    }
    write(bin / "sqide-test-game", text);
    fs::permissions(bin / "sqide-test-game", fs::perms::owner_all);

    sq::walk::Headless::Options options;
    options.assets = fs::absolute("sq_android/assets").string();
    options.local = local.string();
    sq::walk::Headless window(options);
    sq::App app;
    CHECK(window.open(app));
    window.frame(app);
    sqide::set_workspace_path(player.string());
    sqide::set_workspace_open(true);
    // Opened as Workspaces opens it: Home's answer from the model (square
    // need not be here; what it said is answer enough to run a build).
    static_cast<void>(
        app.stage.telegraph().do_(sqide::addresses::open, std::string_view(player.string())));
    sqide::go_home(app.stage);
    for (int i = 0; i < 4; ++i) {
        window.frame(app);
    }
    CHECK(app.stage.showing<sqide::HomeScreen>());

    // The game's Run, as Home's Play window runs it (named for its program):
    // Code shown, and the command found there and called, for the player
    // (sqgame's program looks up from it for the game).
    sqide::run_from_home(app.stage, ":SqideTestGameRun");
    for (int i = 0; i < 20 && !app.stage.showing<sqide::CodeScreen>(); ++i) {
        window.frame(app);
    }
    CHECK(app.stage.showing<sqide::CodeScreen>());
    std::string request;
    for (int i = 0; i < 200 && request.empty(); ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        std::ifstream in(asked);
        request.assign(std::istreambuf_iterator<char>(in), {});
    }
    const sq::data::JsonParseResult sent = sq::data::parse_json(request);
    CHECK(sent.has_value());
    const sq::data::JsonValue* context = sent.has_value() ? sent->find("context") : nullptr;
    const sq::data::JsonValue* workspace =
        context != nullptr ? context->find("workspace") : nullptr;
    CHECK(workspace != nullptr && workspace->string_if() != nullptr &&
          fs::path(*workspace->string_if()) == player);
    // Its answer taken: the play window asked to start (its build first,
    // on Home's Run card), and nothing said to have failed.
    sqide::PlayWindow& play = sqide::PlayWindow::the();
    for (int i = 0; i < 200 && !play.busy(); ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(play.state() == sqide::PlayState::building);
    for (int i = 0; i < 20 && !app.stage.showing<sqide::HomeScreen>(); ++i) {
        window.frame(app);
    }
    CHECK(app.stage.showing<sqide::HomeScreen>());
    CHECK(!shows(app.stage, "SqideTestGameRun:"));
    // The build done on Home's Run card, Home goes on to the window: here,
    // with no Android to open it, it says why it did not open. It once
    // stayed at the build for good, Code that asked for it being gone
    // (Jesse, Dec 29: Play window "flashed and brought me back to home").
    for (int i = 0; i < 600 && play.state() == sqide::PlayState::building; ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(play.state() != sqide::PlayState::building);
    for (int i = 0; i < 300 && !shows(app.stage, "play window did not open"); ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(shows(app.stage, "play window did not open"));
    static_cast<void>(play.stop());
    for (int i = 0; i < 100 && play.busy(); ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    // A game that cannot start: Home again, with the game's reason.
    std::filesystem::remove(asked);
    sqide::run_from_home(app.stage, ":SqideTestGameBroken");
    for (int i = 0; i < 300 && !shows(app.stage, "no campaign in this workspace"); ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(app.stage.showing<sqide::HomeScreen>());
    CHECK(shows(app.stage, "no campaign in this workspace"));

    // The library up to date, so no build (after Build debug, as on
    // Jesse's phone, Dec 30): Home again, following the window, and saying
    // what came of it; it once stayed in Code, or said nothing.
    sqide::run_from_home(app.stage, ":SqideTestGameNow");
    for (int i = 0; i < 400 && !shows(app.stage, "play window did not open"); ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(app.stage.showing<sqide::HomeScreen>());
    CHECK(shows(app.stage, "play window did not open"));
    static_cast<void>(play.stop());
    for (int i = 0; i < 100 && play.busy(); ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    // A Run that ended while no Home followed it (on the phone: the window
    // closed at once and Android made sqIDE's window again): the next Home
    // says how, once.
    sqide::run_in_code(app.stage, ":SqideTestGameNow");
    for (int i = 0; i < 50 && !play.busy(); ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    for (int i = 0; i < 400 && play.busy(); ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(app.stage.showing<sqide::CodeScreen>());
    CHECK(play.state() == sqide::PlayState::stopped);
    sqide::go_home(app.stage);
    for (int i = 0; i < 10; ++i) {
        window.frame(app);
    }
    CHECK(shows(app.stage, "sqgame: stopped"));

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
