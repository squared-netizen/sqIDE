// A Home button that runs a plugin's command, in a workspace held by
// another (sqgame's player, its plugins sqgame's): Code runs it as it is
// shown, where it once said ":SqgameRun is not one of sqIDE's commands or
// the plugins'" (Jesse, 2026-12-29, Play window on player's Home), its list
// not yet taken from the plugins. One Code cannot run says why on Home,
// shown again, rather than leaving Code shown. Then (Jesse, later that day:
// "play window still takes me to main"), end to end: the plugin really runs
// and answers as sqgame's Run does, and the play window is asked to start
// (its build on Home's Run card); one that fails says why on Home.
//
// The app is sqIDE's own (squared_main), opened headless (sq.walk).

#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

import sq.console;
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
            std::fprintf(stderr, "home_run_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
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

#define CHECK_SHOWS(stage, part)              \
    do {                                      \
        const int before = failures;          \
        CHECK(shows(stage, part));            \
        if (failures != before) {             \
            say_screen(stage);                \
        }                                     \
    } while (false)

/// What the screen says, and the play window's state: for a check that failed.
void say_screen(sq::Stage& stage) {
    const sqide::PlayNow& play = sqide::play_now();
    std::fprintf(stderr, "  on %s; Run %llu, state %d, \"%s\"\n", std::string(stage.top_name()).c_str(),
                 static_cast<unsigned long long>(play.runs), static_cast<int>(play.state),
                 play.status.c_str());
    for (const auto& text : stage.texts()) {
        std::fprintf(stderr, "  | %s\n", std::string(text.text).c_str());
    }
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

/// The phone's part of Play window: the tool API's socket, which says yes to
/// opening the window, and the game's Console on the port and secret
/// start.json gives it, as the player opens it.
class Phone final {
public:
    Phone(fs::path socket, fs::path start) : start_(std::move(start)) {
        fs::create_directories(socket.parent_path());
        fs::remove(socket);
        sockaddr_un at{};
        at.sun_family = AF_UNIX;
        ::strncpy(at.sun_path, socket.c_str(), sizeof(at.sun_path) - 1);
        listener_ = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        CHECK(::bind(listener_, reinterpret_cast<sockaddr*>(&at), sizeof(at)) == 0);
        CHECK(::listen(listener_, 1) == 0);
        thread_ = std::jthread([this](const std::stop_token& stop) { run(stop); });
    }
    ~Phone() {
        thread_ = {};
        ::close(listener_);
    }
    Phone(const Phone&) = delete;
    Phone& operator=(const Phone&) = delete;

private:
    static void watch(void* context, int fd, bool read, bool write) noexcept {
        auto& self = *static_cast<Phone*>(context);
        std::erase_if(self.watched_, [fd](const pollfd& w) { return w.fd == fd; });
        if (read || write) {
            self.watched_.push_back({fd, static_cast<short>(POLLIN | (write ? POLLOUT : 0)), 0});
        }
    }
    static void command(void* context, std::string_view line) noexcept {
        auto& self = *static_cast<Phone*>(context);
        self.console_.print("safe area (px): left 0");  // the game's own log, between
        self.console_.run(line);
    }

    void run(const std::stop_token& stop) {
        while (!stop.stop_requested()) {
            pollfd asked{listener_, POLLIN, 0};
            if (::poll(&asked, 1, 10) > 0) {
                const int fd = ::accept4(listener_, nullptr, nullptr, SOCK_CLOEXEC);
                std::array<char, 512> request{};
                while (::read(fd, request.data(), request.size()) > 0) {
                }
                constexpr std::string_view yes = "{\"sq\": 1, \"ok\": true}\n";
                static_cast<void>(::write(fd, yes.data(), yes.size()));
                ::close(fd);
                open_game();
            }
            std::vector<pollfd> ready = watched_;
            if (!ready.empty() && ::poll(ready.data(), ready.size(), 10) > 0) {
                for (const pollfd& r : ready) {
                    if (r.revents != 0) {
                        static_cast<void>(bridge_.ready(r.fd, (r.revents & ~POLLOUT) != 0,
                                                        (r.revents & POLLOUT) != 0));
                    }
                }
            }
        }
        bridge_.close();
    }

    void open_game() {
        std::ifstream file(start_);
        const std::string text{std::istreambuf_iterator<char>(file), {}};
        const auto start = sq::data::parse_json(text);
        const sq::data::JsonValue* bridge = start.has_value() ? start->find("bridge") : nullptr;
        const sq::data::JsonValue* port = bridge != nullptr ? bridge->find("port") : nullptr;
        const sq::data::JsonValue* secret = bridge != nullptr ? bridge->find("secret") : nullptr;
        const std::uint64_t* at = port != nullptr ? port->unsigned_integer_if() : nullptr;
        CHECK(at != nullptr && secret != nullptr && secret->string_if() != nullptr);
        if (at == nullptr || secret == nullptr || secret->string_if() == nullptr) {
            return;
        }
        static_cast<void>(console_.add(
            "time", "the game's date",
            [](sq::console::Console& console, const sq::console::Args&, void*) {
                console.print("3 March 2184, 08:00");
            }));
        console_.set_mirror(
            [](void* b, sq::console::Level level, std::string_view line) noexcept {
                static_cast<sq::console::Bridge*>(b)->send(level, line);
            },
            &bridge_);
        secret_ = *secret->string_if();
        CHECK(bridge_.open({.port = static_cast<std::uint16_t>(*at), .secret = secret_},
                           {.watch = watch, .command = command, .context = this}) ==
              sq::console::BridgeStatus::listening);
    }

    fs::path start_;
    int listener_ = -1;
    std::vector<pollfd> watched_;
    std::string secret_;
    sq::console::Console console_;
    sq::console::Bridge bridge_;
    std::jthread thread_;
};

}  // namespace

int main() {
    // A game workspace holding a player, the game's plugin in the game's
    // plugins/ alone.
    const fs::path game = fresh("home-run-game");
    write(game / "SQ-INF" / "manifest.json", R"({"kind": "workspace", "title": "game"})");
    write(game / "plugins" / "plugin.game" / "SQ-INF" / "manifest.json",
          R"({"title": "game", "consumers": {"squared": {)"
          R"("plugin": {"program": "sqide-test-game"},)"
          R"("declares": {"command": [{"id": "run", "home": "run", "label": "Play window",)"
          R"("summary": "Run it"}, {"id": "broken", "home": "run", "summary": "Fail"},)"
          R"({"id": "now", "home": "run", "summary": "Run now"}]}}}})");
    const fs::path player = game / "player";
    write(player / "SQ-INF" / "manifest.json", R"({"kind": "workspace", "title": "player"})");
    write(player / "main.cpp", "int main() {}\n");

    // The game's program: what it was asked kept, and an answer.
    // The program where a phone has it: the app's own prefix (files/usr/bin,
    // where `sqmake install-tool` puts sqgame's), not on the app's PATH,
    // which Android starts without it (Jesse, Dec 30: "sqgame's program is
    // not installed" from Play window, the program there all the same).
    const fs::path local = fresh("home-run-local");
    const fs::path bin = local / "usr" / "bin";
    fs::create_directories(bin);
    const fs::path asked = bin / "asked.json";
    // Run answers as sqgame's does: the play window to start, after a build.
    // Now answers as it does when the library is up to date (after Build
    // debug): the window to start, no build. Broken answers as a game that
    // cannot start: its reason. Asked by command, as the request names it.
    const std::string script = R"(#!/bin/sh
PATH=/usr/bin:/bin
printf %s "$HOME" > 'ASKED.home'
cat > 'ASKED.part'
mv 'ASKED.part' 'ASKED'
if grep -q '"command": *"now"' 'ASKED'; then
  echo '{"sq": 1, "ok": true, "result": {"kind": "play", "action": "start", "start": {"version": 1}}}'
  exit 0
fi
if grep -q '"command": *"broken"' 'ASKED'; then
  echo '{"sq": 1, "ok": false, "error": {"code": "no_campaign", "message": "no campaign in this workspace"}}'
  exit 0
fi
echo '{"sq": 1, "ok": true, "result": {"kind": "play", "action": "start", "start": {"build": {"argv": ["/bin/true"], "title": "Building the game"}}}}'
)";
    std::string text = script;
    ::setenv("HOME", "/", 1);  // as Android starts an app
    for (std::size_t at = text.find("ASKED"); at != std::string::npos; at = text.find("ASKED")) {
        text.replace(at, 5, asked.string());
    }
    write(bin / "sqide-test-game", text);
    fs::permissions(bin / "sqide-test-game", fs::perms::owner_all);
    // square, as much as Home asks of it: the player opened, and its name.
    // Slow, as on a busy machine: what it says comes after the first Run.
    write(bin / "square", "#!/bin/sh\n/bin/sleep 1.5\necho '{\"id\": \"player\", \"title\": \"player\"}'\n");
    fs::permissions(bin / "square", fs::perms::owner_all);

    sq::walk::Headless::Options options;
    options.assets = fs::absolute("sq_android/assets").string();
    options.local = local.string();
    sq::walk::Headless window(options);
    sq::App app;
    CHECK(window.open(app));
    window.frame(app);
    sqide::set_workspace_path(player.string());
    sqide::set_workspace_open(true);
    // Opened as Workspaces opens it: Home's answer from the model.
    static_cast<void>(
        app.stage.telegraph().do_(sqide::addresses::open, std::string_view(player.string())));
    sqide::go_home(app.stage);
    for (int i = 0; i < 4; ++i) {
        window.frame(app);
    }
    CHECK(app.stage.showing<sqide::HomeScreen>());

    // The game's Run, as Home's Play window runs it (named for its program):
    // Code shown, and the command found there and called, for the player
    // (sqgame's program looks up from it for the game).
    sqide::run_from_home(app.stage, ":SqideTestGameRun");
    for (int i = 0; i < 20 && !app.stage.showing<sqide::CodeScreen>(); ++i) {
        window.frame(app);
    }
    CHECK(app.stage.showing<sqide::CodeScreen>());
    std::string request;
    for (int i = 0; i < 200 && request.empty(); ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        std::ifstream in(asked);
        request.assign(std::istreambuf_iterator<char>(in), {});
    }
    const sq::data::JsonParseResult sent = sq::data::parse_json(request);
    CHECK(sent.has_value());
    const sq::data::JsonValue* context = sent.has_value() ? sent->find("context") : nullptr;
    const sq::data::JsonValue* workspace =
        context != nullptr ? context->find("workspace") : nullptr;
    CHECK(workspace != nullptr && workspace->string_if() != nullptr &&
          fs::path(*workspace->string_if()) == player);
    // Its home is the Terminal's, not Android's.
    {
        std::ifstream in(asked.string() + ".home");
        std::string home;
        std::getline(in, home);
        CHECK(home == (local / "home").string());
    }
    // Its answer taken: the play window asked to start (its build first,
    // on Home's Run card), and nothing said to have failed.
    const auto state = [] { return sqide::play_now().state; };
    const auto busy = [] { return sqide::play_now().busy; };
    const auto stop = [&] {
        static_cast<void>(app.stage.telegraph().do_(sqide::addresses::play_stop));
        window.frame(app);
        for (int i = 0; i < 300 && busy(); ++i) {
            window.frame(app);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK(!busy());
    };
    // All of it at once, and only then a frame: what the window said is on
    // Home, and stays there when square's answer comes after it (on a slow
    // machine it was wiped off, and the Run ended with no word).
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    for (int i = 0; i < 200 && !busy(); ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(sqide::play_now().runs == 1);  // building, or past it: /bin/true is quick
    for (int i = 0; i < 20 && !app.stage.showing<sqide::HomeScreen>(); ++i) {
        window.frame(app);
    }
    CHECK(app.stage.showing<sqide::HomeScreen>());
    CHECK(!shows(app.stage, "SqideTestGameRun:"));
    // The build done on Home's Run card, Home goes on to the window: here,
    // with no Android to open it, it says why it did not open. It once
    // stayed at the build for good, Code that asked for it being gone
    // (Jesse, Dec 29: Play window "flashed and brought me back to home").
    for (int i = 0; i < 600 && state() == sqide::PlayState::building; ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(state() != sqide::PlayState::building);
    for (int i = 0; i < 300 && !shows(app.stage, "play window did not open"); ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK_SHOWS(app.stage, "play window did not open");
    stop();

    // A game that cannot start: Home again, with the game's reason.
    std::filesystem::remove(asked);
    sqide::run_from_home(app.stage, ":SqideTestGameBroken");
    for (int i = 0; i < 300 && !shows(app.stage, "no campaign in this workspace"); ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(app.stage.showing<sqide::HomeScreen>());
    CHECK_SHOWS(app.stage, "no campaign in this workspace");

    // The library up to date, so no build (after Build debug, as on
    // Jesse's phone, Dec 30): Home again, following the window, and saying
    // what came of it; it once stayed in Code, or said nothing.
    sqide::run_from_home(app.stage, ":SqideTestGameNow");
    for (int i = 0; i < 400 && !shows(app.stage, "play window did not open"); ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(app.stage.showing<sqide::HomeScreen>());
    CHECK_SHOWS(app.stage, "play window did not open");
    stop();

    // A Run that ended while no Home followed it (on the phone: the window
    // closed at once and Android made sqIDE's window again): the next Home
    // says how, once.
    sqide::run_in_code(app.stage, ":SqideTestGameNow");
    for (int i = 0; i < 400 && sqide::play_now().runs < 3; ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    for (int i = 0; i < 400 && busy(); ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(app.stage.showing<sqide::CodeScreen>());
    CHECK(state() == sqide::PlayState::stopped);
    for (int i = 0; i < 4; ++i) {
        window.frame(app);  // its answer, which Code shows
    }
    sqide::go_home(app.stage);
    for (int i = 0; i < 10; ++i) {
        window.frame(app);
    }
    CHECK_SHOWS(app.stage, "sqgame: stopped");

    // The window opened and its game answering: Home says it runs, with the
    // game's date (it once said "running, > time": the Console's echo of the
    // question); and a Home made while it runs (sqIDE left and come back to,
    // its activity made again) says it too.
    {
        const Phone phone(bin.parent_path() / "var" / "run" / "sqterm.sock",
                          local / "play" / "start.json");
        sqide::run_from_home(app.stage, ":SqideTestGameNow");
        for (int i = 0; i < 600 && !shows(app.stage, "running, 3 March 2184"); ++i) {
            window.frame(app);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK_SHOWS(app.stage, "sqgame: running, 3 March 2184, 08:00");
        sqide::go_workspaces(app.stage);
        for (int i = 0; i < 20; ++i) {
            window.frame(app);
        }
        CHECK(!app.stage.showing<sqide::HomeScreen>());
        sqide::go_home(app.stage);
        for (int i = 0; i < 20; ++i) {
            window.frame(app);
        }
        CHECK(app.stage.showing<sqide::HomeScreen>());
        CHECK_SHOWS(app.stage, "sqgame: running, 3 March 2184, 08:00");
        // sqIDE's process ended for its memory while the game is played: the
        // next sqIDE (here, another PlayWindow) takes the game's link up from
        // the start file, where Home once said nothing of a running game. The
        // game's process here is a sleep by the play window's name.
        const std::string name = sqide::play_process_name();
        const pid_t game_process = ::fork();
        if (game_process == 0) {
            ::execl("/bin/sleep", name.c_str(), "60", nullptr);
            ::_exit(127);
        }
        for (int i = 0; i < 200 && sqide::processes_named(name).empty(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        {
            sqide::PlayWindow next;
            next.set_places(local / "play", bin.parent_path());
            CHECK(next.state() == sqide::PlayState::starting);
            std::vector<sqide::PlayAnswer> answers;
            for (int i = 0; i < 300 && next.status() != "sqgame: running, 3 March 2184, 08:00"; ++i) {
                next.follow(answers);
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            CHECK(next.status() == "sqgame: running, 3 March 2184, 08:00");
        }
        // Frozen by Android, as a game nobody sees is: its link takes no one
        // (here, a port no one answers), and it runs all the same.
        {
            const fs::path frozen = fresh("home-run-frozen");
            std::ifstream in(local / "play" / "start.json");
            std::string text{std::istreambuf_iterator<char>(in), {}};
            const std::size_t at = text.find("\"port\": ");
            CHECK(at != std::string::npos);
            text.replace(at, text.find_first_of(",\n}", at) - at,
                         std::format("\"port\": {}", sqide::free_port()));
            write(frozen / "start.json", text);
            sqide::PlayWindow next;
            next.set_places(frozen, bin.parent_path());
            std::vector<sqide::PlayAnswer> answers;
            for (int i = 0; i < 300; ++i) {
                next.follow(answers);
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            CHECK(next.status() == "sqgame: running");
            ::kill(game_process, SIGKILL);
            ::waitpid(game_process, nullptr, 0);
            for (int i = 0; i < 300 && next.busy(); ++i) {
                next.follow(answers);
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            CHECK(next.status() == "sqgame: stopped");
        }
        // No game running: nothing to take up.
        {
            sqide::PlayWindow next;
            next.set_places(local / "play", bin.parent_path());
            CHECK(next.state() == sqide::PlayState::idle);
        }
        stop();
    }

    // Played for a while, sqIDE behind it drawing no frame: back in sqIDE the
    // game is running, not stopped.
    {
        const Phone phone(bin.parent_path() / "var" / "run" / "sqterm.sock",
                          local / "play" / "start.json");
        sqide::run_from_home(app.stage, ":SqideTestGameNow");
        for (int i = 0; i < 300 && state() != sqide::PlayState::starting; ++i) {
            window.frame(app);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK(state() == sqide::PlayState::starting);
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        for (int i = 0; i < 90 && !shows(app.stage, "sqgame: running"); ++i) {
            window.frame(app);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK_SHOWS(app.stage, "sqgame: running");
        stop();
    }

    // A line no one has: back to Home, which says why.
    sqide::go_home(app.stage);
    window.frame(app);
    sqide::run_from_home(app.stage, ":GameNoSuchThing");
    for (int i = 0; i < 60 && !shows(app.stage, ":GameNoSuchThing"); ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(app.stage.showing<sqide::HomeScreen>());
    CHECK_SHOWS(app.stage, ":GameNoSuchThing is not one of");

    if (failures != 0) {
        std::fprintf(stderr, "home_run_test: %d failed\n", failures);
        return 1;
    }
    std::printf("home_run_test: all passed\n");
    return 0;
}
