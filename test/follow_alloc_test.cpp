// Following the play window's build from Home allocates nothing each frame
// (Jesse's log, Dec 30: 20 allocations a frame, growing to 4 MB each 120
// frames: Home copied the Runner's whole snapshot, its output with it, and
// parsed it, every frame). Counted with this program's own operator new.
#include <stdio.h>
#include <stdlib.h>

import sq.data;
import sq.walk;
import sq.dev;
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
            std::fprintf(stderr, "follow_alloc_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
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
    const fs::path player = fresh("follow-alloc-player");
    write(player / "SQ-INF" / "manifest.json",
          R"({"format": "squared-cartridge", "format_version": 3, "kind": "workspace", "id": "test.player", "version": "0.1.0", "title": "player"})");
    sq::walk::Headless::Options options;
    options.assets = fs::absolute("sq_android/assets").string();
    options.local = fresh("follow-alloc-local").string();
    sq::walk::Headless window(options);
    sq::App app;
    CHECK(window.open(app));
    window.frame(app);
    sqide::set_workspace_path(player.string());
    sqide::set_workspace_open(true);
    static_cast<void>(app.stage.telegraph().do_(sqide::addresses::open, std::string_view(player.string())));
    sqide::go_home(app.stage);
    for (int i = 0; i < 8; ++i) {
        window.frame(app);
    }
    // A build with 16 KB of output (all the Runner keeps), then a wait: the
    // play window follows it from Home.
    sqide::PlayWindow& play = sqide::PlayWindow::the();
    sq::data::JsonValue::Object build{
        {"argv", sq::data::JsonValue(sq::data::JsonValue::Array{
                     sq::data::JsonValue("/bin/sh"), sq::data::JsonValue("-c"),
                     sq::data::JsonValue("i=0; while [ $i -lt 300 ]; do echo 'cxx some/long/path/of/a/source/file.cpp into its object'; i=$((i+1)); done; /bin/sleep 3")})}};
    sq::data::JsonValue start(sq::data::JsonValue::Object{{"version", sq::data::JsonValue(std::uint64_t{1})},
                                                         {"build", sq::data::JsonValue(std::move(build))}});
    sq::Stage* stage = &app.stage;
    const std::string why = play.start(
        start, 0,
        [stage](std::vector<std::string> argv, std::string title) {
            sqide::run_argv_on_home(*stage, std::move(argv), std::move(title));
        },
        0);
    CHECK(why.empty());
    CHECK(play.state() == sqide::PlayState::building);
    // The output written; then frames while nothing changes.
    for (int i = 0; i < 100; ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(play.state() == sqide::PlayState::building);
    constexpr int frames = 40;
    std::uint64_t made = 0;
    for (int i = 0; i < frames; ++i) {
        sq::dev::frame_begin();
        window.frame(app);
        made += sq::dev::frame_end().count;
    }
    std::fprintf(stderr, "following a build: %llu allocations in %d frames\n",
                 static_cast<unsigned long long>(made), frames);
    CHECK(made < static_cast<std::uint64_t>(frames));  // not one (or more) a frame
    static_cast<void>(play.stop());

    if (failures != 0) {
        std::fprintf(stderr, "follow_alloc_test: %d failed\n", failures);
        return 1;
    }
    std::printf("follow_alloc_test: all passed\n");
    return 0;
}
