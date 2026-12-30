// A finger scrolling a screen allocates nothing, and a letter typed only what
// the letter itself needs: squared's rule ("nothing changed, nothing
// allocated") held on the frames a person looks at most (squared's
// docs/plans/scroll-and-typing.md). Every screen that scrolls is
// scrolled by a finger, and every field and page that takes text is typed in,
// counted with this program's own operator new, the event with its frame.
//
// The first pass over a screen may make what it keeps (a glyph's picture, a
// list's rows); the pass after it is the one counted.
//
// Where one comes from: a debugger at `counting` (it says what is counted, or
// that nothing is), and at operator new between.
//
// The app is sqIDE's own (squared_main), opened headless (sq.walk).

#include <stdio.h>

import sq.code;
import sq.dev;
import sq.preferences;
import sq.settings;
import sq.walk;
import sqide;
import sqterm;

import std;

/// The Stage's widgets: internal to squared, a test's to look at (its probe).
struct sq::detail::StageProbe final {
    [[nodiscard]] static sq::gui::Ui* ui(sq::Stage& stage) noexcept { return stage.ui(); }
};

namespace {

int failures = 0;

#define CHECK(...)                                                                               \
    do {                                                                                         \
        if (!(__VA_ARGS__)) {                                                                    \
            std::fprintf(stderr, "scroll_type_alloc_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
            ++failures;                                                                          \
        }                                                                                        \
    } while (false)

namespace fs = std::filesystem;
using Type = sq::app::Event::Type;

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

/// Where a debugger learns that what follows is counted (nullptr: no longer).
[[gnu::noinline]] void counting(const char* what) {
    asm volatile("" : : "r"(what));
}

/// What some frames allocated.
struct Made {
    std::uint64_t count = 0;
    std::uint64_t most = 0;  ///< in one frame
    std::uint64_t bytes = 0;
    int frames = 0;
};

struct Phone {
    static constexpr float short_side = 720.0F;  ///< squared's units (docs/programmer/stage.md)

    explicit Phone(const sq::walk::Headless::Options& options) : window(options) {}

    sq::walk::Headless window;
    sq::App app;
    Made made;

    [[nodiscard]] sq::gui::Ui& ui() { return *sq::detail::StageProbe::ui(app.stage); }

    /// One frame, with what came before it, counted.
    void frame(const sq::app::Event* event = nullptr) {
        sq::dev::frame_begin();
        if (event != nullptr) {
            app.handle_event(*event);
        }
        window.frame(app);
        const sq::dev::FrameAllocations cost = sq::dev::frame_end();
        made.count += cost.count;
        made.bytes += cost.bytes;
        made.most = std::max(made.most, cost.count);
        ++made.frames;
    }
    void frames(int count) {
        for (int i = 0; i < count; ++i) {
            frame();
        }
    }
    /// Frames with the time a screen's helpers (a thread, a program) need.
    void settle(int count = 20) {
        for (int i = 0; i < count; ++i) {
            frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
    void pointer(Type type, float x, float y) {
        constexpr float scale = 1080.0F / short_side;
        sq::app::Event e;
        e.type = type;
        e.x = x * scale;
        e.y = y * scale;
        frame(&e);
    }
    /// A finger down at `from`, moved to `to` in even steps, and up; then the
    /// fling runs out.
    void drag(float x, float from, float to) {
        pointer(Type::PointerDown, x, from);
        for (int i = 1; i <= 12; ++i) {
            pointer(Type::PointerMove, x, std::lerp(from, to, static_cast<float>(i) / 12.0F));
        }
        pointer(Type::PointerUp, x, to);
        frames(30);
    }
    void tap(float x, float y) {
        pointer(Type::PointerDown, x, y);
        pointer(Type::PointerUp, x, y);
        frames(2);
    }
    void tap(sq::gui::Widget& widget) {
        const sq::gui::Rectangle at = sq::gui::root_bounds(widget);
        tap(at.x + (at.width * 0.5F), at.y + (at.height * 0.5F));
    }
    /// The first field on the screen, tapped.
    void focus_field() {
        sq::gui::TextField* field = nullptr;
        each<sq::gui::TextField>(
            *ui().content(), [&](sq::gui::TextField& f) { field = field == nullptr ? &f : field; });
        CHECK(field != nullptr);
        if (field != nullptr) {
            tap(*field);
        }
    }
    void type(std::string_view text) {
        sq::app::Event e;
        e.type = Type::TextInput;
        e.text = text;
        frame(&e);
    }
    void key(sq::app::Key k) {
        sq::app::Event e;
        e.type = Type::KeyDown;
        e.key = k;
        frame(&e);
    }

    /// `act` done once to warm up, and once counted: `most` allocations at most.
    void counted(const char* what, std::uint64_t most, const auto& act) {
        act();
        settle();
        made = {};
        counting(what);
        act();
        counting(nullptr);
        std::printf("%-34s %5llu allocations, at most %3llu a frame, %7llu bytes, %d frames\n",
                    what, static_cast<unsigned long long>(made.count),
                    static_cast<unsigned long long>(made.most),
                    static_cast<unsigned long long>(made.bytes), made.frames);
        if (made.count > most) {
            std::fprintf(stderr, "%s: more than %llu\n", what,
                         static_cast<unsigned long long>(most));
            ++failures;
        }
    }
    /// The screen shown scrolled by a finger, down its rows and back: the
    /// widget that moves most of the screen. One where nothing moves fails.
    void scrolled(const char* what) {
        for (const sq::gui::Rectangle& at : scrolling()) {
            const float x = at.x + (at.width * 0.4F);
            const float top = at.y + (at.height * 0.2F);
            const float foot = at.y + (at.height * 0.8F);
            const double before = where();
            drag(x, foot, top);
            if (where() == before) {
                drag(x, top, foot);  // one shown from its end, as a terminal's
            }
            if (where() == before) {
                continue;
            }
            counted(what, 0, [&] {
                drag(x, foot, top);
                drag(x, foot, top);
                drag(x, top, foot);
                drag(x, top, foot);
                drag(x, top, foot);
                drag(x, foot, top);
            });
            return;
        }
        std::fprintf(stderr, "%s: nothing scrolled\n", what);
        ++failures;
    }

private:
    /// Every widget that scrolls, on the screen and what is open over it.
    void each_scrolling(const auto& told) {
        const auto in = [&](sq::gui::Actor& from) {
            const auto scrolls = [&](auto& widget, double at) { told(widget, at); };
            each<sqide::Scroller>(from, [&](auto& s) { scrolls(s, s.scroll()); });
            each<sq::gui::ScrollPane>(from, [&](auto& s) { scrolls(s, s.scroll_y()); });
            each<sq::gui::Tree>(from, [&](auto& t) { scrolls(t, t.scroll_y()); });
            each<sq::gui::List>(from, [&](auto& l) { scrolls(l, l.scroll_y()); });
            each<sq::code::CodeView>(from, [&](auto& v) { scrolls(v, v.scroll_y()); });
            each<sqterm::TerminalView>(
                from, [&](auto& t) { scrolls(t, static_cast<double>(t.scrolled_back())); });
        };
        in(*ui().content());
        if (ui().count() > 0) {
            in(*ui().top());
        }
    }
    /// Where they are scrolled to, summed: it changes when one moves.
    [[nodiscard]] double where() {
        double sum = 0.0;
        each_scrolling([&](sq::gui::Widget&, double at) { sum += at; });
        return sum;
    }
    /// The places of those shown, the largest first.
    [[nodiscard]] std::vector<sq::gui::Rectangle> scrolling() {
        std::vector<sq::gui::Rectangle> places;
        each_scrolling([&](sq::gui::Widget& widget, double) {
            for (const sq::gui::Actor* at = &widget; at != nullptr; at = at->parent()) {
                if (!at->visible()) {
                    return;
                }
            }
            const sq::gui::Rectangle at = sq::gui::root_bounds(widget);
            if (at.height > 100.0F && at.x >= 0.0F && at.y >= 0.0F && at.x < short_side) {
                places.push_back(at);
            }
        });
        std::ranges::sort(places, std::ranges::greater{},
                          [](const auto& r) { return r.width * r.height; });
        return places;
    }
};

}  // namespace

int main() {
    // An app from squared's template with a long file.
    const fs::path app_dir = fresh("alloc-app");
    write(app_dir / "SQ-INF" / "manifest.json",
          R"({"format": "squared-cartridge", "format_version": 3, "kind": "workspace", )"
          R"("id": "test.app", "version": "0.1.0", "title": "app"})");
    write(app_dir / "sq" / "build" / "template.lua", "-- the template\n");
    write(app_dir / "sq" / "layouts" / "landing.json", [] {
        std::string rows = R"({"rows": [)";
        for (int i = 0; i < 60; ++i) {
            rows +=
                std::format(R"({}[{{"type": "label", "text": "Row {}"}}])", i == 0 ? "" : ", ", i);
        }
        return rows + "]}";
    }());
    std::string code;
    for (int i = 0; i < 2000; ++i) {
        code +=
            std::format("    const int value_{} = compute( {}, \"text\" ); // a note\n", i, i * 7);
    }
    write(app_dir / "sq_app" / "src" / "main.cpp", code);
    for (int i = 0; i < 80; ++i) {
        write(app_dir / std::format("file_{:02}.txt", i), "a file\n");
    }

    sq::walk::Headless::Options options;
    options.assets = fs::absolute("sq_android/assets").string();
    options.local = fresh("alloc-local").string();
    // square's list of workspaces, by a stand-in: 40 of them.
    const fs::path square = fs::path(options.local) / "usr" / "bin" / "square";
    std::string found = R"({"workspaces": [)";
    for (int i = 0; i < 40; ++i) {
        found += std::format(
            R"({}{{"path": "/w/{}", "form": "folder", "id": "app.{}", "title": "App {}", "version": "0.1.0", "template": "template.app"}})",
            i == 0 ? "" : ", ", i, i, i);
    }
    write(square, "#!/bin/sh\n/bin/cat <<'EOF'\n" + found + "]}\nEOF\n");
    fs::permissions(square, fs::perms::owner_all);
    fs::create_symlink("/bin/sh", square.parent_path() / "zsh");  // the terminal's shell
    const bool has_nvim = fs::exists("/usr/bin/nvim");
    if (has_nvim) {
        fs::create_symlink("/usr/bin/nvim", square.parent_path() / "nvim");
    }
    Phone phone(options);
    CHECK(phone.window.open(phone.app));
    phone.settle();
    sq::Stage& stage = phone.app.stage;
    CHECK(sq::preferences::current() != nullptr);
    static_cast<void>(sqide::code_vim.set_bool(*sq::preferences::current(), false));

    sqide::set_workspace_path(app_dir.string());
    sqide::set_workspace_open(true);
    static_cast<void>(
        stage.telegraph().do_(sqide::addresses::open, std::string_view(app_dir.string())));

    // Forty keys, then: what they need at most is beside each.
    const auto letters = [&](const char* what, std::uint64_t most) {
        phone.counted(what, most, [&] {
            for (int i = 0; i < 20; ++i) {
                phone.type("e");
                phone.settle(2);
            }
            for (int i = 0; i < 20; ++i) {
                phone.key(sq::app::Key::backspace);
                phone.settle(2);
            }
        });
    };
    CHECK(sqide::open_native_file(stage, app_dir.string(), "sq_app/src/main.cpp", 0));
    static_cast<void>(stage.push<sqide::CodeScreen>());
    phone.settle(60);
    phone.scrolled("Code, scrolled");
    phone.tap(400.0F, 500.0F);
    phone.settle();
    letters("Code, 20 letters typed and erased", 4);
    phone.counted("Code, 10 new lines", 80, [&] {
        for (int i = 0; i < 10; ++i) {
            phone.key(sq::app::Key::enter);
        }
        phone.frames(10);
    });
    sqide::run_in_code(stage, "SqFiles");
    phone.settle(60);
    phone.scrolled("Files, scrolled");
    sqide::run_in_code(stage, "SqFiles");
    phone.settle();
    sqide::ask_code(sqide::CodeAsk::pane);
    phone.settle(60);
    letters("Commands, 20 letters searched", 8);
    phone.type("s");
    phone.settle();
    phone.scrolled("Commands, scrolled");

    static_cast<void>(stage.push<sq::SettingsScreen>());
    phone.settle(30);
    phone.focus_field();
    letters("Settings, 20 letters searched", 400);
    phone.type("e");
    phone.settle();
    phone.scrolled("Settings, scrolled");

    sqide::go_workspaces(stage);
    phone.settle(30);
    phone.scrolled("Workspaces, scrolled");
    sqide::go_home(stage);
    phone.settle(30);
    // Three hundred lines, then a failure: Home shows them.
    sqide::run_argv_on_home(stage,
                            {"/bin/sh", "-c",
                             "i=0; while [ $i -lt 300 ]; do echo line $i of the output; "
                             "i=$((i+1)); done; exit 1"},
                            "lines");
    phone.settle(200);
    phone.scrolled("Home, scrolled");
    sqide::set_editor_workspace(app_dir.string());
    sqide::go_editor(stage);
    phone.settle(30);
    phone.scrolled("GUI editor, scrolled");

    sqide::go_terminal(stage);
    phone.settle(60);
    phone.tap(300.0F, 1200.0F);
    phone.type("i=0; while [ $i -lt 300 ]; do echo line $i of the output; i=$((i+1)); done");
    phone.key(sq::app::Key::enter);
    phone.settle(60);
    phone.scrolled("Terminal, scrolled");
    letters("Terminal, 20 letters typed", 4);

    // Vim keys, as Code is until Settings says otherwise: each key goes to
    // nvim, and the lines it changed come back.
    if (has_nvim) {
        static_cast<void>(sqide::code_vim.set_bool(*sq::preferences::current(), true));
        CHECK(sqide::open_native_file(stage, app_dir.string(), "sq_app/src/main.cpp", 0));
        static_cast<void>(stage.push<sqide::CodeScreen>());
        phone.settle(600);
        phone.scrolled("Code with Vim keys, scrolled");
        phone.tap(400.0F, 500.0F);
        phone.type("i");
        phone.settle(50);
        letters("Code with Vim keys, 20 letters", 800);
        phone.key(sq::app::Key::escape);
        phone.settle(50);
        sqide::ask_code(sqide::CodeAsk::pane);
        phone.settle(200);
        letters("Commands with nvim's, 20 letters", 8);
    }

    if (failures != 0) {
        std::fprintf(stderr, "scroll_type_alloc_test: %d failed\n", failures);
        return 1;
    }
    std::printf("scroll_type_alloc_test: all passed\n");
    return 0;
}
