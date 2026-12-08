// sqterm: the app's Settings, squared's Settings screen (sq.settings) over the
// app's preferences (sq.preferences; docs/design/preferences.md in squared).
//
// This file is sqterm's own (sqIDE, built on sqterm, uses it too).
//
// What squared gives every app: the UI's zoom, pinch to zoom and the zoom's
// range, and Reset all. sqterm's own: Terminal, its font's size (what a
// pinch on it keeps too). An app built on sqterm adds its own sections
// after it (add_settings: sqIDE's Code).

module sqterm;

namespace sqterm {

namespace {

/// The app's preferences and Settings: one each, for the process (UI thread).
std::optional<sq::preferences::Preferences> the_preferences;
std::optional<sq::Settings> the_settings;

/// Terminal: the font's size, from half to three times, in steps of 5%.
constexpr std::array terminal_entries{
    sq::SettingEntry::number(terminal_font_key, "Font size (%)", 50.0, 300.0, 5.0, 100.0),
};

}  // namespace

sq::preferences::Preferences* preferences() noexcept {
    return the_preferences.has_value() ? &*the_preferences : nullptr;
}

bool add_settings(sq::SettingSection section) noexcept {
    return the_settings.has_value() && the_settings->add(section);
}

void start_settings(sq::Stage& stage, std::string_view app_id) {
    if (the_settings.has_value()) {
        return;
    }
    sq::files::FileSystem* files = stage.files();
    if (files == nullptr) {
        return;
    }
    auto opened = sq::preferences::Preferences::open(*files, app_id);
    if (!opened) {
        return;  // no Settings: the app runs with squared's defaults
    }
    the_preferences.emplace(std::move(*opened));
    // The Input section's keyboard on start: not the terminal's to read yet.
    the_settings.emplace(stage, *the_preferences,
                         sq::StandardSettings::zoom | sq::StandardSettings::preferences);
    static_cast<void>(the_settings->add({.title = "Terminal", .entries = terminal_entries}));
    the_settings->apply();
    stage.add<sq::SettingsScreen>();  // by its name: so Android can keep it
}

void show_settings(sq::Stage& stage) {
    if (the_settings.has_value()) {
        static_cast<void>(stage.push<sq::SettingsScreen>());
    }
}

}  // namespace sqterm
