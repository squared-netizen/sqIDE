// sqIDE: the app. The squared SDK's IDE for the phone, with sqterm's terminal
// as its backbone (docs/design.md).
//
// This file is sqIDE's own: sqterm's main.cpp is replaced here, not merged
// (an upstream change to it is carried over by hand). Everything else
// sqterm's is used as it is.
//
// squared_main runs once, when the first window is up:
//
//   - two models, each on a thread of its own (sq::messaging::Harness):
//     sqterm's Shell (the shells, each in a pty), so that typing goes on
//     whatever the rest does; and what works for the screens, made of parts
//     (sq::messaging::Composite): Workspaces (square's and sqpg's answers:
//     the cards, opening one, making one, a clone), the Runner (a build, its
//     output watched as a pty is), the GUI editor's Editor, Git, Refactors
//     (sqedit), PluginCalls, Play (the play window) and Servers (clangd).
//     What takes time in them is a job (Telegraph::work), on squared's
//     workbench: no part waits for a program, and sqIDE starts no thread;
//   - the screens: Workspaces, the root (the cards; a tap has the model open
//     one), New (the wizard) or the open workspace's Home over it, and
//     sqterm's terminal over that, when asked for (the terminal is optional:
//     nothing needs it);
//   - the drawers: on sqIDE's own screens, the left one moves between screens
//     and the right one has the screen's own (ide/ui.cppm); the terminal's
//     drawer has the same screens;
//   - the background notice, as sqterm's: the shell keeps running.
//
// The prefix is sqterm's way, in sqIDE's own folder: the APK's packages are
// unpacked into it at the first start, relocated from sqterm's folder as they
// land (sq_app/src/unpack.cpp).

#include <stdlib.h>  // setenv, getenv

import sq.function;
import sqterm;

import sqide;

namespace sqterm {

namespace {

/// The app's name: what the terminal, the notification and the drawer say.
constexpr std::string_view app_name = "sqIDE";

/// The one App of the process, named by squared_main (UI thread only).
sq::App* the_app = nullptr;

}  // namespace

void quit_app() noexcept {
    if (the_app != nullptr) {
        the_app->quit();
    }
}

void Screen::build(sq::gui::LayoutWriter& root) {
    root.add_custom("terminal_view").grow();
}

std::unique_ptr<sq::gui::Widget> make_terminal(sq::Stage& stage) {
    return std::make_unique<TerminalView>(stage, glyphs());
}

}  // namespace sqterm

namespace {

/// What works for sqIDE's screens: what knows the workspaces, what runs a
/// build, what edits a layout (sqgui), what asks git, sqedit and the plugins
/// for Code, what has the play window, and what starts clangd.
using Tools = sq::messaging::Composite<sqide::Workspaces, sqide::Runner, sqide::Editor, sqide::Git,
                                       sqide::Refactors, sqide::PluginCalls, sqide::Play,
                                       sqide::Servers>;

/// The app's own programs, for what it starts itself: plugins' programs
/// (sqgame's, which `sqmake install-tool` puts in files/usr/bin), their
/// describe and health asks. Android starts an app with a PATH of its own,
/// without the prefix, so sqIDE said "sqgame's program is not installed"
/// with the program there (Jesse, Dec 30); the Terminal and the Runner give
/// their children the prefix themselves. HOME too, as the Terminal's: a
/// program that keeps or reads anything there had none. Set once, before any child is
/// started: kept while the process lives, a new window included.
void use_prefix(const sqterm::Places& places) {
    if (places.prefix.empty()) {
        return;
    }
    const std::string bin = places.prefix + "/bin";
    const char* now = std::getenv("PATH");
    const std::string path =
        now == nullptr || *now == '\0' ? bin + ":/system/bin" : std::string(now);
    bool has = false;
    for (std::size_t from = 0; from <= path.size();) {
        const std::size_t end = std::min(path.find(':', from), path.size());
        has = has || path.compare(from, end - from, bin) == 0;
        from = end + 1;
    }
    if (!has) {
        const std::string first = bin + ":" + path;
        ::setenv("PATH", first.c_str(), 1);
    }
    ::setenv("PREFIX", places.prefix.c_str(), 0);
    if (!places.home.empty()) {
        // The Terminal's, always: Android gives an app none, or "/".
        ::setenv("HOME", places.home.c_str(), 1);
    }
    if (!places.tmp.empty()) {
        ::setenv("TMPDIR", places.tmp.c_str(), 0);
    }
}

}  // namespace

void squared_main(sq::App& app) {
    sqterm::the_app = &app;
    sqterm::Places places;
    // Where plugins' libraries are, and the app's own folder (Plugin Sprint 3).
    std::string library_prefix;
    std::filesystem::path app_folder;
    places.name = std::string(sqterm::app_name);
    if (sq::files::FileSystem* files = app.stage.files()) {
        using sq::files::FileType;
        static_cast<void>(files->make_directories(FileType::Local, "home"));
        static_cast<void>(files->make_directories(FileType::Local, "usr/tmp"));
        places.home = files->resolve_platform_path(FileType::Local, "home");
        sqide::set_home_path(places.home);  // cards and drawers say ~/...
        places.tmp = files->resolve_platform_path(FileType::Local, "usr/tmp");
        places.prefix = files->resolve_platform_path(FileType::Local, "usr");
        library_prefix = places.prefix;
        use_prefix(places);
        app_folder = std::filesystem::path(places.home).parent_path();
        sqterm::stage_packages(*files, places);
    }
    sqterm::Places tools = places;
    tools.staged.clear();  // the Shell unpacks them; the rest need only where
    sqide::Play::Folders play;
    if (!app_folder.empty()) {
        // sqgame's test play: the play window's files, and the prefix
        // where its tool API's socket is (sqide:play).
        play = {.play = app_folder / "play", .prefix = library_prefix};
        sqide::set_play_trace(play.play);
    }
    // Before the Shell, which says when the prefix's programs are all there.
    app.launch<Tools>(tools, tools, tools, tools, sq::messaging::no_args, sq::messaging::no_args,
                      std::move(play), tools);
    app.launch<sqterm::Shell>(std::move(places));
    sqide::start_play(app.stage);
    sqide::start_code(app.stage);
    static_cast<void>(app.keep_running({.title = sqterm::app_name, .text = "1 session"}));

    // Settings (squared's screen, sqterm's settings.cpp): in every drawer's
    // screens. squared's Look section (ui.look) too, Motif light until the
    // person chooses; a look kept before as "Motif" or "Dark" still counts.
    // And the Plugins section: each plugin's commands in Code (sqide:plugins).
    sqterm::start_settings(app.stage, "dev.squared.sqide", sqide::default_look,
                           sq::StandardSettings::plugins);
    if (sq::Settings* settings = sq::Settings::current()) {
        // The imported plugins' libraries, loaded as the catalog reads them:
        // from the prefix, the safe-start marker in the app's own folder.
        if (!library_prefix.empty()) {
            sqide::PluginLibraries::the().start(app.stage, library_prefix, app_folder);
        }
        sqide::PluginCatalog::the().watch(*settings, app.stage);
    }
    if (!app_folder.empty()) {
        // Android making sqIDE's window again drops the screens shown,
        // a plugin call Code had out among them: the trace says when.
        static_cast<void>(app.stage.on_files_moved(
            [](void*, sq::files::FileSystem&) noexcept {
                sqide::play_trace(
                    "sqIDE: Android made sqIDE's window again (screens shown before are gone)");
            },
            nullptr));
    }
    if (sqterm::preferences() == nullptr) {
        // No preferences, so no Settings to apply one: the default look all the same.
        if (const sq::gui::BuiltInLook* look = sq::gui::find_built_in_look(sqide::default_look)) {
            app.stage.set_look(look->tokens());
        }
    }
    // sqIDE's own cards, after sqterm's Terminal.
    static_cast<void>(sqterm::add_settings(sqide::code_settings()));
    static_cast<void>(sqterm::add_settings(sqide::native_editor_settings()));
    static_cast<void>(sqterm::add_settings(sqide::editor_settings()));
    // The Commands panel in every left drawer (docs/plans/left-pane.md).
    sqide::start_drawers();
    // The right drawer of a Code session (Home's Code: "code:PATH"): nvim-sqide's actions;
    // of every session, the Commands panel after them (docs/plans/left-pane.md).
    sqterm::set_drawer({.title = std::string(sqterm::app_name),
                        .buttons = sqide::screens(),
                        .actions_for = "code:",
                        .actions = sqide::code_actions(),
                        .panel = &sqide::commands_panel,
                        // neovim's :SqShow: the GUI editor, at that address.
                        .message = &sqide::app_message});
    // By their names: so Android can keep them.
    app.stage.add<sqide::WorkspacesScreen>();
    app.stage.add<sqide::HomeScreen>();
    app.stage.add<sqide::NewScreen>();
    app.stage.add<sqide::EditorScreen>();
    app.stage.add<sqide::CodeScreen>();
    app.stage.add<sqide::SettingsEditScreen>();
    app.stage.add<sqterm::Screen>();
    app.stage.custom("terminal_view", &sqterm::make_terminal);
    app.stage.custom("workspaces_view", &sqide::make_workspaces);
    app.stage.custom("home_view", &sqide::make_home);
    app.stage.custom("new_view", &sqide::make_new);
    app.stage.custom("editor_view", &sqide::make_editor);
    app.stage.custom("code_view", &sqide::make_code);
    app.stage.custom("settings_edit_view", &sqide::make_settings_edit);
    // A surface made again: the terminal's glyphs and the icons come back.
    app.stage.on_surface(sq::bind_front<&sqide::surface>(&app.stage));
    // Two fingers tapped where no widget takes the pinch (a pinch zooms the
    // UI): the soft keyboard up or away, as on the terminal.
    app.stage.set_on_two_finger_tap(
        [&stage = app.stage](float /*x*/, float /*y*/) { stage.toggle_keyboard(); });
    // A layout's icons ("icon": "md-pencil"), from the APK's Nerd Font symbols.
    app.stage.set_icons(sq::bind_front<&sqide::icon_for>(&app.stage));
    app.stage.push<sqide::WorkspacesScreen>();
}
