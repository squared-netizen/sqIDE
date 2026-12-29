// sqterm: the app's Settings, squared's Settings screen (sq.settings) over the
// app's preferences (sq.preferences; docs/design/preferences.md in squared).
//
// This file is sqterm's own (sqIDE, built on sqterm, uses it too).
//
// Started the way every squared app starts its Settings (sq::start_settings):
// squared's zoom and Reset all, sqterm's Terminal card (its font's size,
// what a pinch on it keeps too), shown first as an app's cards are. An app
// built on sqterm adds its own cards after it (add_settings: sqIDE's Code),
// and may keep squared's Look card too, with a default look of its own
// (start_settings' default_look: sqIDE's Motif light). sqterm gives none, so
// it has no Look card.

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

void start_settings(sq::Stage& stage, std::string_view app_id, std::string_view default_look,
                    sq::StandardSettings more) {
    // The Input section's keyboard on start: not the terminal's to read yet.
    // Look only for an app that gives a default look.
    sq::StandardSettings standard = sq::StandardSettings::zoom | sq::StandardSettings::preferences;
    if (!default_look.empty()) {
        standard = standard | sq::StandardSettings::look;
    }
    standard = standard | more;  // an app's own (sqIDE's Plugins)
    // Null when the preferences did not open: the app runs with squared's defaults.
    static_cast<void>(sq::start_settings(
        stage, app_id,
        {.standard = standard, .default_look = default_look, .sections = terminal_sections}));
}

void show_settings(sq::Stage& stage) {
    if (sq::Settings::current() != nullptr) {
        static_cast<void>(stage.push<sq::SettingsScreen>());
    }
}

}  // namespace sqterm
