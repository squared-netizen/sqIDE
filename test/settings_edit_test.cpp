// The GUI editor's Settings on this machine (squared's settings cards plan,
// Sprint 4): an app's settings.json shown as the app's cards, + Card asking a
// title and an icon and making the id, + Widget's palette suggesting the key
// from the card and the label, and a key twice refused, the file as it was.
//
// The app is sqIDE's own (squared_main), opened headless (sq.walk), with the
// editor pushed over its first screen as a tap in the GUI editor pushes it.

#include <stdio.h>

import sq.walk;
import sq.settings;
import sq.preferences;
import sqide;

import std;

/// The Stage's widgets: internal to squared, a test's to look at (its probe).
struct sq::detail::StageProbe final {
    [[nodiscard]] static sq::gui::Ui* ui(sq::Stage& stage) noexcept { return stage.ui(); }
};

namespace {

int failures = 0;

#define CHECK(...)                                                                           \
    do {                                                                                     \
        if (!(__VA_ARGS__)) {                                                                \
            std::fprintf(stderr, "settings_edit_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
            ++failures;                                                                      \
        }                                                                                    \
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

std::string text_of(const fs::path& file) {
    std::ifstream in(file);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

template <typename W>
W* find(sq::gui::Actor& actor, const auto& is) {
    if (auto* found = dynamic_cast<W*>(&actor); found != nullptr && is(*found)) {
        return found;
    }
    if (auto* group = dynamic_cast<sq::gui::Group*>(&actor)) {
        for (std::size_t i = 0; i < group->child_count(); ++i) {
            if (W* found = find<W>(*group->child_at(i), is)) {
                return found;
            }
        }
    }
    return nullptr;
}

sq::gui::Card* card_of(sq::gui::Actor& actor, std::string_view title) {
    return find<sq::gui::Card>(actor, [&](const sq::gui::Card& c) { return c.title() == title; });
}

sq::gui::Button* button_of(sq::gui::Actor& actor, std::string_view text) {
    return find<sq::gui::Button>(actor, [&](const sq::gui::Button& b) { return b.text() == text; });
}

std::vector<sq::gui::TextField*> fields_of(sq::gui::Actor& actor) {
    std::vector<sq::gui::TextField*> out;
    static_cast<void>(find<sq::gui::TextField>(actor, [&](sq::gui::TextField& f) {
        out.push_back(&f);
        return false;
    }));
    return out;
}

// The editor's sheet actions, in its order (settings_edit.cppm).
constexpr std::uint32_t done = 1;
constexpr std::uint32_t toggle_widget = 5;
constexpr std::uint32_t number_widget = 6;

}  // namespace

int main() {
    const fs::path app_dir = fresh("settings-app");
    write(app_dir / "sq" / "build" / "template.lua", "-- the template\n");
    // Written as sections, the cards' name before: read as cards.
    const fs::path file = app_dir / "sq_app" / "assets" / "settings.json";
    write(file, R"({"sections": [{"title": "Code", "entries": [
        {"type": "number", "key": "code.tab_width", "label": "Tab width",
         "least": 1, "most": 8, "step": 1, "default": 4,
         "describe": "Columns a tab takes", "keywords": ["indent"]}]}]})");
    sqide::set_editor_workspace(app_dir.string());

    sq::walk::Headless::Options options;
    options.assets = fs::absolute("sq_android/assets").string();
    options.local = fresh("settings-local").string();
    sq::walk::Headless window(options);
    sq::App app;
    CHECK(window.open(app));
    window.frame(app);
    // The workspace open, as Home opens it: the editor's file is its own.
    sqide::set_workspace_path(app_dir.string());
    CHECK(app.stage.push<sqide::SettingsEditScreen>());
    window.frame(app);
    sq::gui::Ui* ui = sq::detail::StageProbe::ui(app.stage);
    CHECK(ui != nullptr && ui->content() != nullptr);
    if (ui == nullptr || ui->content() == nullptr) {
        return 1;
    }
    const auto screen = [&]() -> sq::gui::Widget& { return *ui->content(); };
    const auto sheet = [&]() { return dynamic_cast<sq::gui::Sheet*>(ui->top()); };

    // The app's card, as the real screen shows it: closed, its settings named.
    sq::gui::Card* code = card_of(screen(), "Code");
    CHECK(code != nullptr && !code->lines().empty() && code->lines()[0] == "Tab width");
    CHECK(button_of(screen(), "+ Widget") == nullptr);  // inside a card, once open
    // A tap opens it in place: its setting, + Widget and Edit card under it.
    CHECK(code != nullptr && code->key_down(sq::app::Key::enter));
    window.frame(app);
    CHECK(card_of(screen(), "Tab width") != nullptr);
    CHECK(button_of(screen(), "+ Widget") != nullptr && button_of(screen(), "Edit card") != nullptr);

    // + Card: a sheet for its title and icon; the id made from the title.
    sq::gui::Button* add_card = button_of(screen(), "+ Card");
    CHECK(add_card != nullptr && add_card->key_down(sq::app::Key::enter));
    window.frame(app);
    sq::gui::Sheet* asked = sheet();
    CHECK(asked != nullptr);
    if (asked != nullptr) {
        const std::vector<sq::gui::TextField*> fields = fields_of(*asked);
        CHECK(fields.size() == 3);  // title, icon, id
        if (fields.size() == 3) {
            fields[0]->set_text("Sound & music");
            fields[1]->set_text("md-volume-high");
        }
        CHECK(asked->run(done));
    }
    window.frame(app);
    std::string saved = text_of(file);
    CHECK(saved.find("\"cards\"") != std::string::npos);
    CHECK(saved.find("\"sections\"") == std::string::npos);
    CHECK(saved.find("\"id\": \"sound_music\"") != std::string::npos);
    CHECK(saved.find("\"icon\": \"md-volume-high\"") != std::string::npos);
    // What the file had stays: the description and search words too.
    CHECK(saved.find("\"describe\": \"Columns a tab takes\"") != std::string::npos);
    CHECK(saved.find("\"indent\"") != std::string::npos);

    // + Widget under the new card, open now: the palette, then the setting's
    // sheet; a label typed and the key left suggests the key from it.
    sq::gui::Button* add_widget = button_of(screen(), "+ Widget");
    CHECK(card_of(screen(), "Sound & music  \u25be") != nullptr);
    CHECK(add_widget != nullptr && add_widget->key_down(sq::app::Key::enter));
    window.frame(app);
    asked = sheet();
    CHECK(asked != nullptr && asked->run(toggle_widget));
    window.frame(app);
    asked = sheet();
    CHECK(asked != nullptr);
    if (asked != nullptr) {
        const std::vector<sq::gui::TextField*> fields = fields_of(*asked);
        // Key, label, default, description, search words, shown while on.
        CHECK(fields.size() == 6);
        if (fields.size() == 6) {
            CHECK(fields[0]->text() == "sound_music.new_toggle");
            fields[1]->set_text("Play sounds");
            fields[3]->set_text("Every sound the app makes");
        }
        CHECK(asked->run(done));
    }
    window.frame(app);
    saved = text_of(file);
    CHECK(saved.find("\"key\": \"sound_music.play_sounds\"") != std::string::npos);
    CHECK(saved.find("\"describe\": \"Every sound the app makes\"") != std::string::npos);

    // A key the file has already: refused as the app would, the file as it was.
    add_widget = button_of(screen(), "+ Widget");
    CHECK(add_widget != nullptr && add_widget->key_down(sq::app::Key::enter));
    window.frame(app);
    asked = sheet();
    CHECK(asked != nullptr && asked->run(number_widget));
    window.frame(app);
    const std::string before = text_of(file);
    asked = sheet();
    if (asked != nullptr) {
        const std::vector<sq::gui::TextField*> fields = fields_of(*asked);
        CHECK(!fields.empty());
        if (!fields.empty()) {
            fields[0]->set_text("code.tab_width");
        }
        CHECK(asked->run(done));
    }
    window.frame(app);
    CHECK(text_of(file) == before);
    CHECK(find<sq::gui::Label>(screen(), [](const sq::gui::Label& l) {
              return l.text().ends_with(": not saved");
          }) != nullptr);

    // sqIDE's own Settings: its cards first (sqterm's Terminal, then Code,
    // the native editor's and the GUI editor's), squared's after them.
    sq::Settings* own = sq::Settings::current();
    CHECK(own != nullptr);
    if (own != nullptr) {
        const std::vector<std::string> ids = own->card_ids();
        const auto at = [&](std::string_view id) {
            return static_cast<std::size_t>(std::ranges::find(ids, id) - ids.begin());
        };
        CHECK(at("terminal") < at("code") && at("code") < at("native_editor") &&
              at("native_editor") < at("gui_editor"));
        CHECK(at("gui_editor") < ids.size());
        CHECK(at("look") < ids.size() && at("gui_editor") < at("look"));
        // Read by key alone, as any of sqIDE's code may (Sprint 1).
        const auto* kept = sq::preferences::current();
        CHECK(kept != nullptr && kept->get_number("code.tab_width") == 4.0);
        // Opened on a card from code, as :SqSettings could.
        CHECK(own->open("native_editor"));
    }

    if (failures != 0) {
        std::fprintf(stderr, "settings_edit_test: %d failed\n", failures);
        return 1;
    }
    std::printf("settings_edit_test: all passed\n");
    return 0;
}
