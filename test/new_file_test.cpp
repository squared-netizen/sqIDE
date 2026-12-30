// The + after Code's last tab: squared's file dialog in create mode, with
// sqIDE's kinds, in the workspace; the file made opens in a tab of its own,
// its first lines in it (Jesse, 2026-12-23: "modified sqfiledialog ...
// launch a file/folder creation wizard").
//
// The app is sqIDE's own (squared_main), opened headless (sq.walk), tapped
// where its words are.

#include <signal.h>
#include <stdio.h>

import sq.app;
import sq.walk;
import sqide;

import std;

/// The Stage's widgets: internal to squared, a test's to look at (its probe).
struct sq::detail::StageProbe final {
    [[nodiscard]] static sq::gui::Ui* ui(sq::Stage& stage) noexcept { return stage.ui(); }
};

namespace {

int failures = 0;

#define CHECK(...)                                                                     \
    do {                                                                               \
        if (!(__VA_ARGS__)) {                                                          \
            std::fprintf(stderr, "new_file_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
            ++failures;                                                                \
        }                                                                              \
    } while (false)

namespace fs = std::filesystem;

sq::App app;

/// Where `word` is on the screen, or nothing.
std::optional<std::pair<float, float>> place_of(std::string_view word) {
    for (const auto& text : app.stage.texts()) {
        if (text.text == word) {
            return std::pair{text.area.x + (text.area.width / 2.0F), text.area.y + (text.area.height / 2.0F)};
        }
    }
    return std::nullopt;
}

template <typename F>
bool until(sq::walk::Headless& window, F there) {
    for (int i = 0; i < 500; ++i) {
        window.frame(app);
        if (there()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

bool tap(sq::walk::Headless& window, std::string_view word) {
    std::optional<std::pair<float, float>> at;
    if (!until(window, [&] { return (at = place_of(word)).has_value(); })) {
        std::fprintf(stderr, "not on the screen: %s\n", std::string(word).c_str());
        return false;
    }
    window.frame(app);  // laid out and still
    at = place_of(word);
    for (const auto type : {sq::app::Event::Type::PointerDown, sq::app::Event::Type::PointerUp}) {
        sq::app::Event event;
        event.type = type;
        event.x = at->first;
        event.y = at->second;
        app.handle_event(event);
    }
    window.frame(app);
    return true;
}

/// The last text field anywhere (the dialog's Name).
sq::gui::TextField* last_field(sq::gui::Actor& actor) {
    sq::gui::TextField* found = dynamic_cast<sq::gui::TextField*>(&actor);
    if (auto* group = dynamic_cast<sq::gui::Group*>(&actor)) {
        for (std::size_t i = 0; i < group->child_count(); ++i) {
            if (auto* inside = last_field(*group->child_at(i))) {
                found = inside;
            }
        }
    }
    return found;
}

}  // namespace

int main() {
    // As Android's runtime has it: a pipe closed at the other end is an
    // error to handle, not the end of the app.
    ::signal(SIGPIPE, SIG_IGN);
    const fs::path base = fs::temp_directory_path() / "sqide-test" / "new-file";
    std::error_code error;
    fs::remove_all(base, error);
    const fs::path work = base / "home" / "my-game";
    fs::create_directories(work / "src");

    sq::walk::Headless::Options options;
    options.assets = fs::absolute("sq_android/assets").string();
    options.local = base.string();
    sq::walk::Headless window(options);
    CHECK(window.open(app));
    window.frame(app);
    sqide::set_workspace_path(work.string());
    sqide::set_workspace_open(true);
    sqide::open_code_editor(app.stage, work.string());

    CHECK(tap(window, "+"));
    CHECK(until(window, [] { return place_of("Create").has_value(); }));
    CHECK(place_of("Module interface (.cppm)").has_value());
    sq::gui::TextField* name =
        last_field(*sq::detail::StageProbe::ui(app.stage)->content()->parent());
    CHECK(name != nullptr);
    if (name != nullptr) {
        name->set_text("star-map");
    }
    CHECK(tap(window, "Create"));
    // Made at the workspace's top, and open in its own tab.
    CHECK(until(window, [] { return place_of("star-map.cppm").has_value(); }));
    CHECK(!place_of("Create").has_value());
    std::ifstream in(work / "star-map.cppm");
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    CHECK(text == "export module star_map;\n\nimport std;\n");

    app.dispose();
    if (failures != 0) {
        std::fprintf(stderr, "new_file_test: %d failed\n", failures);
        return 1;
    }
    std::printf("new_file_test: all passed\n");
    return 0;
}
