// sqterm: the app's Settings, squared's Settings screen (sq.settings) over the
// app's preferences (sq.preferences; docs/design/preferences.md in squared).
//
// This file is sqterm's own (sqIDE, built on sqterm, uses it too).
//
// Started the way every squared app starts its Settings (sq::start_settings):
// squared's own cards, the same in every app, after the app's. sqterm's is
// Terminal (its font's size, what a pinch on it keeps too). An app built on
// sqterm adds its own after it (add_settings: sqIDE's Code).

module sqterm;

namespace sqterm {

namespace {

/// Terminal: the font's size, from half to three times, in steps of 5%.
/// Its card's id opens Settings on it (sq::Settings::open("terminal")).
constexpr std::array<std::string_view, 3> terminal_words{"text", "zoom", "size"};
constexpr std::array terminal_entries{
    terminal_font.described("The terminal's text size; a pinch on the terminal keeps it too")
        .found_by(terminal_words)};
constexpr std::array terminal_sections{sq::SettingSection{.title = "Terminal",
                                                          .entries = terminal_entries,
                                                          .plugin = {},
                                                          .id = "terminal",
                                                          .icon = "md-console"}};

}  // namespace

sq::preferences::Preferences* preferences() noexcept {
    sq::Settings* settings = sq::Settings::current();
    return settings != nullptr ? &settings->preferences() : nullptr;
}

bool add_settings(sq::SettingSection section) noexcept {
    sq::Settings* settings = sq::Settings::current();
    return settings != nullptr && settings->add(section);
}

void start_settings(sq::Stage& stage, std::string_view app_id) {
    // Null when the preferences did not open: the app runs with squared's defaults.
    static_cast<void>(sq::start_settings(stage, app_id, {.sections = terminal_sections}));
}

void show_settings(sq::Stage& stage) {
    if (sq::Settings::current() != nullptr) {
        static_cast<void>(stage.push<sq::SettingsScreen>());
    }
}

}  // namespace sqterm
