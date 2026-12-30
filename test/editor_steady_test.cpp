// The GUI editor stays still (Jesse, 2026-12-28: "the widgets move
// afterwards, instead of staying where my eyes and fingers are"): a message
// that wraps to more lines neither shortens the preview nor moves what it
// shows, and the same file shown again after an edit keeps the camera.
//
// The app is sqIDE's own (squared_main), opened headless (sq.walk), with the
// editor pushed over its first screen.

#include <stdio.h>

import sq.dev;
import sq.walk;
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
            std::fprintf(stderr, "editor_steady_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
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

template <typename W>
void each(sq::gui::Actor& actor, const auto& visit) {
    if (auto* found = dynamic_cast<W*>(&actor)) {
        visit(*found);
    }
    if (auto* group = dynamic_cast<sq::gui::Group*>(&actor)) {
        for (std::size_t i = 0; i < group->child_count(); ++i) {
            each<W>(*group->child_at(i), visit);
        }
    }
}

}  // namespace

int main() {
    const fs::path app_dir = fresh("steady-app");
    write(app_dir / "sq" / "build" / "template.lua", "-- the template\n");
    write(app_dir / "sq" / "layouts" / "landing.json",
          R"({"rows": [[{"type": "label", "text": "Hello"}],)"
          R"([{"type": "button", "text": "Quit", "tap": "quit"}]]})");
    sqide::set_editor_workspace(app_dir.string());

    sq::walk::Headless::Options options;
    options.assets = fs::absolute("sq_android/assets").string();
    options.local = fresh("steady-local").string();
    sq::walk::Headless window(options);
    sq::App app;
    CHECK(window.open(app));
    window.frame(app);
    sqide::set_workspace_path(app_dir.string());
    sqide::go_editor(app.stage);
    for (int i = 0; i < 4; ++i) {
        window.frame(app);
    }
    sq::gui::Ui* ui = sq::detail::StageProbe::ui(app.stage);
    CHECK(ui != nullptr && ui->content() != nullptr);
    if (ui == nullptr || ui->content() == nullptr) {
        return 1;
    }
    sq::gui::LayoutView* view = nullptr;
    each<sq::gui::LayoutView>(*ui->content(), [&](sq::gui::LayoutView& v) {
        if (view == nullptr) {
            view = &v;  // the preview (the Sizes views come later, hidden)
        }
    });
    CHECK(view != nullptr);
    if (view == nullptr) {
        return 1;
    }
    const float tall = view->height();
    CHECK(tall > 0.0F);
    // Looked at somewhere of your own: panned and zoomed in.
    view->set_camera({12.0F, 34.0F, 2.0F});
    window.frame(app);
    const sq::gui::LayoutView::Camera before = view->camera();

    // A message many lines long: the preview keeps its height and its camera.
    std::string longer;
    for (int i = 0; i < 40; ++i) {
        longer += "a message that goes on and on ";
    }
    each<sq::gui::SelectableText>(*ui->content(),
                                  [&](sq::gui::SelectableText& t) { t.set_text(longer); });
    for (int i = 0; i < 3; ++i) {
        window.frame(app);
    }
    CHECK(view->height() == tall);
    CHECK(view->camera().x == before.x && view->camera().y == before.y &&
          view->camera().zoom == before.zoom);

    // Nothing changing: a frame makes nothing (Jesse's log, 2026-12-29: the
    // editor rebuilt its texts and ran the audit twice in every frame), with
    // nothing selected and with a widget selected.
    const auto idle = [&] {
        for (int i = 0; i < 4; ++i) {
            window.frame(app);
        }
        std::uint64_t made = 0;
        for (int i = 0; i < 10; ++i) {
            sq::dev::frame_begin();
            window.frame(app);
            made += sq::dev::frame_end().count;
        }
        return made;
    };
    CHECK(idle() == 0);
    view->select(1);
    CHECK(idle() == 0);
    bool described = false;  // the selected widget's lines, made once
    each<sq::gui::Label>(*ui->content(), [&](sq::gui::Label& l) {
        described = described || l.text().starts_with("button");
    });
    CHECK(described);

    // The first edit after a start shows in the next frame, with no program
    // to wait for (it never showed: the answer was taken for an old one), and
    // is written a moment later.
    sq::gui::Button* add = nullptr;
    each<sq::gui::Button>(*ui->content(), [&](sq::gui::Button& b) {
        if (b.text() == "Slider") {
            add = &b;
        }
    });
    CHECK(add != nullptr);
    if (add != nullptr) {
        view->select(1);
        for (const auto action : {sq::gui::PointerAction::down, sq::gui::PointerAction::up}) {
            sq::gui::PointerEvent touch;
            touch.action = action;
            touch.x = add->width() * 0.5F;
            touch.y = add->height() * 0.5F;
            static_cast<void>(add->pointer_event(touch));
        }
        window.frame(app);
        CHECK(view->widget_of(2) != nullptr);
        const auto file = [&] {
            std::ifstream in(app_dir / "sq" / "layouts" / "landing.json");
            return std::string{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        };
        for (int i = 0; i < 100 && !file().contains("slider"); ++i) {
            window.frame(app);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK(file().contains("slider"));
    }

    if (failures != 0) {
        std::fprintf(stderr, "editor_steady_test: %d failed\n", failures);
        return 1;
    }
    std::printf("editor_steady_test: all passed\n");
    return 0;
}
