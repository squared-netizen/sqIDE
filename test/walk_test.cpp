// sqIDE's screens walked on this machine (sq.walk): every screen and pane
// sqIDE's Stage can show, made, laid out and drawn in a first launch, an
// activity Android makes again, and a second launch, as squared's
// walk_test does for a small app (squared's docs/plans/api-audit.md). And
// the GUI editor, open on an app with layout files (a workspace made here
// the way squared's template makes one), shows them.
//
// squared_main is the app's own (sq_app/src/main.cpp).

#include <stdio.h>
#include <stdlib.h>

import sq.settings;
import sq.walk;
import sqide;

import std;

namespace {

int failures = 0;

#define CHECK(...)                                                                  \
    do {                                                                            \
        if (!(__VA_ARGS__)) {                                                       \
            std::fprintf(stderr, "walk_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
            ++failures;                                                             \
        }                                                                           \
    } while (false)

namespace fs = std::filesystem;

/// A folder of its own under the system's temporary one, empty.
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
    // A workspace as squared's template makes an app: its build, and one
    // layout file with a custom node (which the editor shows as a stand-in).
    const fs::path app_dir = fresh("app");
    write(app_dir / "sq" / "build" / "template.lua", "-- the template\n");
    write(app_dir / "sq" / "layouts" / "landing.json",
          R"({"rows": [[{"type": "label", "text": "Hello"}],)"
          R"([{"type": "custom", "name": "play", "grow": true}],)"
          R"([{"type": "button", "text": "Quit", "tap": "quit"}]]})");
    CHECK(sqide::is_squared_app(app_dir.string()));
    CHECK(sqide::has_layouts(app_dir.string()));
    // An app from the template with no layouts yet: the GUI editor still
    // shows on its Home (New makes the first).
    const fs::path bare = fresh("bare");
    write(bare / "sq" / "build" / "template.lua", "-- the template\n");
    CHECK(sqide::is_squared_app(bare.string()));
    CHECK(!sqide::has_layouts(bare.string()));
    CHECK(!sqide::is_squared_app(fresh("plain").string()));

    // A workspace held by another (the player inside sqgame) gets the
    // holder's plugins too, after its own; an id it has itself stays its own.
    const fs::path game = fresh("game");
    const std::string plugin_manifest =
        R"({"consumers": {"squared": {"plugin": {"program": "PROGRAM"},)"
        R"( "declares": {"commands": []}}}})";
    const auto plugin = [&](const fs::path& at, std::string_view program) {
        std::string m = plugin_manifest;
        m.replace(m.find("PROGRAM"), 7, program);
        write(at / "SQ-INF" / "manifest.json", m);
    };
    write(game / "SQ-INF" / "manifest.json", R"({"id": "game"})");
    plugin(game / "plugins" / "plugin.game", "game-tool");
    plugin(game / "plugins" / "plugin.shared", "outer-tool");
    const fs::path held = game / "player";
    write(held / "SQ-INF" / "manifest.json", R"({"id": "player"})");
    plugin(held / "plugins" / "plugin.shared", "inner-tool");
    std::vector<std::string> unread;
    const auto found = sqide::PluginCatalog::workspace_plugins_for(held.string(), unread);
    CHECK(found.size() == 2);
    CHECK(found.size() == 2 && found[0].id == "plugin.shared" && found[0].program == "inner-tool");
    CHECK(found.size() == 2 && found[1].id == "plugin.game" && found[1].program == "game-tool");
    CHECK(unread.empty());
    CHECK(sqide::PluginCatalog::workspace_plugins_for(game.string(), unread).size() == 2);

    // A plugin's command for a Home card: its card and its button's words.
    write(game / "plugins" / "plugin.game" / "SQ-INF" / "manifest.json",
          R"({"consumers": {"squared": {"plugin": {"program": "game-tool"},)"
          R"( "declares": {"command": [)"
          R"({"id": "run", "summary": "Play it", "home": "run", "label": "Play window"},)"
          R"({"id": "log", "summary": "The log"}]}}}})");
    const auto game_plugins = sqide::PluginCatalog::workspace_plugins_for(game.string(), unread);
    const auto commands = sqide::PluginCatalog::commands_of(game_plugins, unread);
    const auto run =
        std::ranges::find(commands, std::string("run"), &sqide::PluginCommand::command);
    const auto log =
        std::ranges::find(commands, std::string("log"), &sqide::PluginCommand::command);
    CHECK(run != commands.end() && run->home == "run" && run->label == "Play window");
    CHECK(log != commands.end() && log->home.empty());

    sqide::set_editor_workspace(app_dir.string());

    sq::walk::Headless::Options options;
    // The APK's own assets (fonts, skins), as the phone has them; run from
    // the repository's root.
    options.assets = fs::absolute("sq_android/assets").string();
    options.local = fresh("local").string();
    sq::App app;
    const sq::walk::Report report = sq::walk::walk(app, options);
    for (const std::string& p : report.problems) {
        std::fprintf(stderr, "walk: %s\n", p.c_str());
    }
    std::printf("walk: %zu visited, %zu missing\n", report.visited, report.missing);
    CHECK(report.visited > 0);
    CHECK(report.ok());
    // Each settings card is one a person can read (settings-cards.md).
    CHECK(sq::Settings::current() != nullptr);
    if (const sq::Settings* settings = sq::Settings::current(); settings != nullptr) {
        for (const std::string& p : settings->audit()) {
            std::fprintf(stderr, "settings: %s\n", p.c_str());
            ++failures;
        }
    }

    if (failures != 0) {
        std::fprintf(stderr, "walk_test: %d failed\n", failures);
        return 1;
    }
    std::printf("walk_test: all passed\n");
    return 0;
}
