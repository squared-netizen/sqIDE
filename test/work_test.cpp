// Work off the frames, and what happens to it when the person moves on: a
// screen closed, a workspace changed, the window made again by Android,
// while a program is still answering. No frame waits for it, no answer is
// lost, and none is shown twice. sqIDE starts no thread for any of it: its
// models have it done as jobs (Telegraph::work), and answer with parcels
// (squared's docs/programmer/messaging.md; what went wrong before:
// docs/design/research/background-work.md there).
//
// The programs are stand-ins: scripts in the app's own prefix that take
// their time.
//
// The app is sqIDE's own (squared_main), opened headless (sq.walk).

#include <signal.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

import sq.data;
import sq.text;
import sq.walk;
import sqide;

import std;

/// The Stage's widgets: internal to squared, a test's to look at (its probe).
struct sq::detail::StageProbe final {
    [[nodiscard]] static sq::gui::Ui* ui(sq::Stage& stage) noexcept { return stage.ui(); }
};

namespace {

int failures = 0;

#define CHECK(...)                                                                  \
    do {                                                                            \
        if (!(__VA_ARGS__)) {                                                       \
            std::fprintf(stderr, "work_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
            ++failures;                                                             \
        }                                                                           \
    } while (false)

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

/// The longest a frame may take here: none waits for a program.
constexpr milliseconds longest_frame{100};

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

std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void script(const fs::path& file, std::string_view text) {
    write(file, "#!/bin/sh\n" + std::string(text));
    fs::permissions(file, fs::perms::owner_all);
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

/// The app, its window, and the longest any frame of it took.
struct Phone {
    explicit Phone(const fs::path& local) {
        options.assets = fs::absolute("sq_android/assets").string();
        options.local = local.string();
        window.emplace(options);
        CHECK(window->open(app));
        frames(1);
    }

    sq::walk::Headless::Options options;
    std::optional<sq::walk::Headless> window;
    sq::App app;
    milliseconds slowest{0};

    void frames(int count) {
        for (int i = 0; i < count; ++i) {
            timed([this] { window->frame(app); });
        }
    }
    /// No frame since the last look waited for a program.
    void quick(int line) {
        if (slowest >= longest_frame) {
            std::fprintf(stderr, "work_test.cpp:%d: a frame took %lld ms\n", line,
                         static_cast<long long>(slowest.count()));
            ++failures;
        }
        slowest = milliseconds(0);
    }
    void timed(const auto& act) {
        const Clock::time_point from = Clock::now();
        act();
        slowest = std::max(slowest, std::chrono::duration_cast<milliseconds>(Clock::now() - from));
    }
    /// Frames until `there`, at most `most`: whether it came.
    bool until(const auto& there, milliseconds most) {
        const Clock::time_point end = Clock::now() + most;
        while (Clock::now() < end) {
            frames(1);
            if (there()) {
                return true;
            }
            std::this_thread::sleep_for(milliseconds(5));
        }
        return false;
    }
    /// Android makes the window again: the app kept what it gave it to keep.
    void again() {
        std::vector<std::byte> kept(64 * 1024);
        kept.resize(app.save_state(kept));
        timed([this] { app.dispose(); });
        window.reset();
        window.emplace(options);
        CHECK(window->open(app, kept));
        frames(2);
    }
    /// What is on the screen and in what is open over it.
    [[nodiscard]] bool shows(std::string_view part) {
        sq::gui::Ui* ui = sq::detail::StageProbe::ui(app.stage);
        bool found = false;
        const auto look = [&](sq::gui::Actor& from) {
            each<sq::gui::SelectableText>(from, [&](sq::gui::SelectableText& text) {
                found = found || (text.visible() && std::string_view(text.text()).contains(part));
            });
            each<sq::gui::Label>(from, [&](sq::gui::Label& text) {
                found = found || std::string_view(text.text()).contains(part);
            });
        };
        if (ui != nullptr && ui->content() != nullptr) {
            look(*ui->content());
            if (sq::gui::Widget* top = ui->top()) {
                look(*top);
            }
        }
        return found;
    }
    [[nodiscard]] sq::gui::Sheet* sheet() {
        sq::gui::Ui* ui = sq::detail::StageProbe::ui(app.stage);
        return ui != nullptr ? dynamic_cast<sq::gui::Sheet*>(ui->top()) : nullptr;
    }
    void open(const fs::path& workspace, std::string_view file) {
        sqide::set_workspace_path(workspace.string());
        sqide::set_workspace_open(true);
        CHECK(sqide::open_native_file(app.stage, workspace.string(), std::string(file), 0));
        if (!app.stage.showing<sqide::CodeScreen>()) {
            static_cast<void>(app.stage.push<sqide::CodeScreen>());
        }
        frames(4);
    }
};

}  // namespace

int main() {
    ::signal(SIGPIPE, SIG_IGN);
    const fs::path local = fresh("work-local");
    const fs::path bin = local / "usr" / "bin";
    const fs::path one = fresh("work-one");
    write(one / "SQ-INF" / "manifest.json", R"({"kind": "workspace", "title": "one"})");
    const std::string source = "int first;\nint second;\n";
    write(one / "a.cpp", source);
    write(one / "plugins" / "p" / "SQ-INF" / "manifest.json",
          R"({"title": "slow", "consumers": {"squared": {"plugin": {"program": "work-slow"},)"
          R"("declares": {"command": [{"id": "say", "summary": "Say"},)"
          R"({"id": "play", "home": "run", "summary": "Play"}]}}}})");
    const fs::path two = fresh("work-two");
    write(two / "SQ-INF" / "manifest.json", R"({"kind": "workspace", "title": "two"})");
    write(two / "b.cpp", "int other;\n");

    // sqedit: its recipes slow to come, a plan at once.
    const sq::text::TextStamp stamp = sq::text::stamp_of(source);
    const std::string plan = std::format(
        R"({{"sq": 1, "ok": true, "result": {{"files": [{{"path": "{}", "size": {}, "hash": "{:x}", )"
        R"("changes": [{{"begin": 4, "end": 9, "new": "third"}}]}}]}}}})",
        (one / "a.cpp").string(), stamp.size, stamp.hash);
    script(bin / "sqedit",
           "in=$(/bin/cat)\ncase \"$in\" in\n*recipe.plan*) echo '" + plan +
               "' ;;\n*) exec /bin/sleep 4 ;;\nesac\n");
    // A plugin that thinks for a moment, then says something, or plays.
    script(bin / "work-slow",
           "in=$(/bin/cat)\n/bin/sleep 0.6\ncase \"$in\" in\n"
           "*'\"play\"'*) echo '{\"sq\": 1, \"ok\": true, \"result\": {\"kind\": \"play\", "
           "\"action\": \"start\", \"start\": {\"version\": 1, \"build\": {\"argv\": [\"/bin/sleep\", "
           "\"0.6\"], \"title\": \"Building\"}}}}' ;;\n"
           "*) echo '{\"sq\": 1, \"ok\": true, \"result\": \"said by the plugin\"}' ;;\nesac\n");
    // square: slow to look, as a clone or a big folder is.
    script(bin / "square", "/bin/sleep 1.5\necho '{\"workspaces\": []}'\n");
    script(bin / "git", "/bin/sleep 0.3\necho '# branch.head main'\n");

    Phone phone(local);

    // The model answers others while square is still looking: a run started
    // meanwhile starts at once (the terminal's typing goes the same way).
    {
        static_cast<void>(phone.app.stage.telegraph().do_(sqide::addresses::refresh));
        static_cast<void>(phone.app.stage.telegraph().do_(
            sqide::addresses::run,
            std::string_view(R"({"cwd": "/", "argv": ["/bin/echo", "ran"], "title": "Echo"})")));
        const Clock::time_point from = Clock::now();
        const bool ran = phone.until(
            [&] {
                const auto shot = phone.app.stage.telegraph().snapshot(sqide::addresses::output);
                return shot.has_value() &&
                       std::string_view(reinterpret_cast<const char*>(shot->bytes.data()),
                                        shot->bytes.size())
                           .contains("\"done\"");
            },
            milliseconds(8000));
        CHECK(ran);
        const auto took = std::chrono::duration_cast<milliseconds>(Clock::now() - from);
        std::printf("a run asked while square looks: %lld ms\n",
                    static_cast<long long>(took.count()));
        CHECK(took < milliseconds(700));
    }

    // A refactor's plan: one sheet, the same one from frame to frame, so a
    // finger down on its button comes up on it.
    phone.open(one, "a.cpp");
    sqide::run_in_code(phone.app.stage, ":SqRefactor any");
    CHECK(phone.until([&] { return phone.sheet() != nullptr; }, milliseconds(3000)));
    phone.frames(2);
    {
        const sq::gui::Sheet* shown = phone.sheet();
        bool same = shown != nullptr;
        for (int i = 0; i < 5; ++i) {
            phone.frames(1);
            same = same && phone.sheet() == shown;
        }
        CHECK(same);
    }

    // Code left while sqedit is still asked for its recipes: at once.
    phone.quick(__LINE__);
    phone.timed([&] { sqide::go_home(phone.app.stage); });
    phone.frames(3);
    CHECK(phone.app.stage.showing<sqide::HomeScreen>());
    phone.quick(__LINE__);

    // Another workspace opened while the last one's recipes are asked for.
    phone.open(one, "a.cpp");
    phone.open(two, "b.cpp");
    phone.frames(3);
    phone.quick(__LINE__);

    // git asked, then the workspace changed: nothing waits for its answer.
    phone.open(one, "a.cpp");
    sqide::run_in_code(phone.app.stage, ":SqGitChanges");
    CHECK(phone.until([&] { return phone.shows("git: status"); }, milliseconds(2000)));
    phone.open(two, "b.cpp");
    CHECK(phone.until([&] { return !phone.shows("git: status"); }, milliseconds(2000)));

    // A plugin's answer that comes after Android made the window again.
    phone.open(one, "a.cpp");
    phone.frames(20);
    sqide::run_in_code(phone.app.stage, ":WorkSlowSay");
    CHECK(phone.until([&] { return phone.shows(":WorkSlowSay..."); }, milliseconds(2000)));
    phone.again();
    CHECK(phone.app.stage.showing<sqide::CodeScreen>());
    CHECK(phone.until([&] { return phone.shows("said by the plugin"); }, milliseconds(3000)));

    // Android's side of the ask for the window: it hears, and says nothing.
    const fs::path socket_folder = local / "usr" / "var" / "run";
    fs::create_directories(socket_folder);
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const std::string where = (socket_folder / "sqterm.sock").string();
    where.copy(address.sun_path, sizeof(address.sun_path) - 1);
    const int listener = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    CHECK(::bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0);
    CHECK(::listen(listener, 4) == 0);
    std::jthread silent([listener] {
        const int fd = ::accept(listener, nullptr, nullptr);
        std::this_thread::sleep_for(std::chrono::seconds(12));
        ::close(fd);
    });
    silent.detach();

    // Play window asked for from Home, then the terminal opened while the
    // game builds: the window is asked for all the same.
    const fs::path trace = local / "play" / "trace.txt";
    const fs::path started = local / "play" / "start.json";
    CHECK(!fs::exists(started));
    sqide::go_home(phone.app.stage);
    phone.frames(4);
    sqide::run_from_home(phone.app.stage, ":WorkSlowPlay");
    CHECK(phone.until([&] { return read(trace).contains("build first"); }, milliseconds(4000)));
    phone.frames(6);
    sqide::go_terminal(phone.app.stage, sqide::InWorkspace::first_time);
    CHECK(phone.until([&] { return fs::exists(started); }, milliseconds(4000)));

    // Stop while Android has not answered the ask for the window.
    std::this_thread::sleep_for(milliseconds(300));
    phone.timed([&] {
        static_cast<void>(phone.app.stage.telegraph().do_(sqide::addresses::play_stop));
    });
    CHECK(phone.until([] { return sqide::play_now().state == sqide::PlayState::stopped; },
                      milliseconds(1000)));
    phone.quick(__LINE__);

    if (failures != 0) {
        std::fprintf(stderr, "work_test: %d failed\n", failures);
        return 1;
    }
    std::printf("work_test: all passed\n");
    return 0;
}
