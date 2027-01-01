// Home both ways up, at Jesse's phone's size (2340x1080): upright the cards
// stack over the output; turned, they sit side by side, the cards in a
// column as wide as the phone upright, the whole height theirs, so the
// output no longer takes the most of a short screen (Jesse, Dec 30: "The
// output area takes a disproportionate amount of space in landscape").
// Nothing moves when a run's output comes.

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
            std::fprintf(stderr, "home_layout_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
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


/// Home's view, wherever it is in the widgets.
sqide::HomeView* home_view(sq::Stage& stage) {
    sq::gui::Ui* ui = sq::detail::StageProbe::ui(stage);
    sqide::HomeView* found = nullptr;
    const auto visit = [&](const auto& self, sq::gui::Actor& actor) -> void {
        if (auto* home = dynamic_cast<sqide::HomeView*>(&actor)) {
            found = home;
        }
        if (auto* group = dynamic_cast<sq::gui::Group*>(&actor)) {
            for (std::size_t i = 0; i < group->child_count(); ++i) {
                self(self, *group->child_at(i));
            }
        }
    };
    if (ui != nullptr && ui->content() != nullptr) {
        visit(visit, *ui->content());
    }
    return found;
}

struct Areas {
    sq::gui::Rectangle cards;
    sq::gui::Rectangle output;
};

/// Home opened on `player` at w x h pixels; its areas before and after a
/// run's output.
std::pair<Areas, Areas> home_at(const fs::path& player, int w, int h, std::string_view name) {
    sq::walk::Headless::Options options;
    options.assets = fs::absolute("sq_android/assets").string();
    options.local = fresh(name).string();
    options.pixel_width = w;
    options.pixel_height = h;
    sq::walk::Headless window(options);
    static sq::App app;  // one for the process, as on a phone: launched again below
    CHECK(window.open(app));
    window.frame(app);
    sqide::set_workspace_path(player.string());
    sqide::set_workspace_open(true);
    static_cast<void>(app.stage.telegraph().do_(sqide::addresses::open, std::string_view(player.string())));
    sqide::go_home(app.stage);
    for (int i = 0; i < 8; ++i) {
        window.frame(app);
    }
    Areas before;
    Areas after;
    sqide::HomeView* home = home_view(app.stage);
    CHECK(home != nullptr);
    if (home != nullptr) {
        before = {home->cards_area(), home->output_area()};
    }
    // A run that fails: Home opens its output by itself, once it has ended
    // (its words come while it runs, before there is a failure to show).
    sqide::run_argv_on_home(app.stage, {"/bin/sh", "-c", "echo built; exit 1"}, "Build");
    const auto opened = [&] {
        const sqide::HomeView* shown = home_view(app.stage);
        return shown != nullptr && shown->output_area().height > 0.0F &&
               shows(app.stage, "built");
    };
    for (int i = 0; i < 500 && !opened(); ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    home = home_view(app.stage);
    if (home != nullptr) {
        after = {home->cards_area(), home->output_area()};
    }
    app.quit();
    app.dispose();
    return {before, after};
}

}  // namespace

int main() {
    const fs::path player = fresh("home-layout-player");
    write(player / "SQ-INF" / "manifest.json",
          R"({"format": "squared-cartridge", "format_version": 3, "kind": "workspace", "id": "test.player", "version": "0.1.0", "title": "player"})");

    // Upright: stacked, the cards over the output.
    const auto [up_before, up_after] = home_at(player, 1080, 2340, "home-layout-up");
    CHECK(up_after.output.height > 0.0F);
    CHECK(up_after.output.y >= up_after.cards.y + up_after.cards.height);
    CHECK(up_after.cards.width == up_after.output.width);

    // Turned: side by side, each column at least as wide as most of the
    // upright screen; the cards the whole height, before and after.
    const auto [side_before, side_after] = home_at(player, 2340, 1080, "home-layout-side");
    std::fprintf(stderr, "side: cards %.0fx%.0f at %.0f,%.0f output %.0fx%.0f at %.0f,%.0f (upright width %.0f)\n",
                 side_after.cards.width, side_after.cards.height, side_after.cards.x, side_after.cards.y,
                 side_after.output.width, side_after.output.height, side_after.output.x, side_after.output.y,
                 up_after.cards.width);
    CHECK(side_after.output.height > 0.0F);
    CHECK(side_after.output.x >= side_after.cards.x + side_after.cards.width);
    CHECK(side_after.cards.width >= up_after.cards.width * 0.9F);
    CHECK(side_after.cards.height >= side_after.output.height);
    // The cards' column stayed where it was when the output came.
    CHECK(side_before.cards.x == side_after.cards.x &&
          side_before.cards.width == side_after.cards.width);

    if (failures != 0) {
        std::fprintf(stderr, "home_layout_test: %d failed\n", failures);
        return 1;
    }
    std::printf("home_layout_test: all passed\n");
    return 0;
}
