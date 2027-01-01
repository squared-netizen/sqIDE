// sqIDE: the play window (play.cppm says how).

module;

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

module sqide;

import sq.console;
import sq.data;
import sq.time;
import sq.tool;
import std;

namespace sqide {

namespace {

using sq::data::JsonValue;
using Clock = std::chrono::steady_clock;

/// The most of the time since the last look that counts as looking: the play
/// window covers sqIDE, which draws no frame and tries no link meanwhile.
constexpr auto look_most = std::chrono::milliseconds{500};
/// How often a game taken up, its link not yet answered, is looked for.
constexpr auto take_up_look = std::chrono::seconds{2};
/// How long a game has after SIGTERM before SIGKILL.
constexpr auto end_limit = std::chrono::seconds{2};

std::string read_all(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/// How often the play window starting is looked at, its link not yet made.
constexpr auto start_look = std::chrono::milliseconds{100};
/// How long the play window has to start its link before it reads as gone,
/// counted while sqIDE looks (`waited_`): a game played for a minute before
/// sqIDE is shown again was once "stopped" at the first look.
constexpr auto start_limit = std::chrono::seconds{10};
/// How long Android has to answer the ask for the window.
constexpr auto window_limit = std::chrono::seconds{30};

/// The processes named `name` ended: SIGTERM, then SIGKILL after two
/// seconds. Left at that when stopped.
void end_processes(std::string_view name, const std::stop_token& stop) {
    const std::vector<int> pids = processes_named(name);
    for (const int pid : pids) {
        ::kill(pid, SIGTERM);
    }
    const auto until = Clock::now() + end_limit;
    while (!stop.stop_requested() && Clock::now() < until && !processes_named(name).empty()) {
        std::this_thread::sleep_for(std::chrono::milliseconds{50});
    }
    for (const int pid : processes_named(name)) {
        ::kill(pid, SIGKILL);
    }
}

/// One request to sqIDE's own tool API (squared's sq.android, at
/// <prefix>/var/run/sqterm.sock): empty when it answered ok, else why not.
std::string ask_tool_api(const std::filesystem::path& prefix, const std::string& request,
                         const std::stop_token& stop) {
    const std::string path = (prefix / "var" / "run" / "sqterm.sock").string();
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (path.size() >= sizeof(address.sun_path)) {
        return "the tool API's path is too long";
    }
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0 || ::connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        if (fd >= 0) {
            ::close(fd);
        }
        return "sqIDE's tool API is not there (" + path + ")";
    }
    const std::string line = request + "\n";
    std::size_t sent = 0;
    while (sent < line.size()) {
        const ssize_t n = ::send(fd, line.data() + sent, line.size() - sent, MSG_NOSIGNAL);
        if (n <= 0) {
            break;
        }
        sent += static_cast<std::size_t>(n);
    }
    ::shutdown(fd, SHUT_WR);
    std::string response;
    std::array<char, 4096> buffer{};
    const auto until = Clock::now() + window_limit;
    for (;;) {
        // Looked at often, so that a Stop never waits for Android.
        pollfd ready{fd, POLLIN, 0};
        if (const int got = ::poll(&ready, 1, 100); got == 0) {
            if (stop.stop_requested() || Clock::now() >= until) {
                break;
            }
            continue;
        }
        const ssize_t n = ::read(fd, buffer.data(), buffer.size());
        if (n <= 0) {
            break;
        }
        response.append(buffer.data(), static_cast<std::size_t>(n));
    }
    ::close(fd);
    const auto parsed = sq::data::parse_json(response);
    if (!parsed.has_value()) {
        return "sqIDE's tool API answered nothing readable";
    }
    const JsonValue* ok = parsed->find("ok");
    if (ok != nullptr && ok->boolean_if() != nullptr && *ok->boolean_if()) {
        return {};
    }
    const JsonValue* error = parsed->find("error");
    const JsonValue* message = error != nullptr ? error->find("message") : nullptr;
    return message != nullptr && message->string_if() != nullptr ? *message->string_if()
                                                                  : std::string("it said no");
}

std::uint64_t whole_of(const JsonValue* v) {
    if (v == nullptr) {
        return 0;
    }
    if (const auto* u = v->unsigned_integer_if()) {
        return *u;
    }
    if (const auto* s = v->signed_integer_if()) {
        return *s > 0 ? static_cast<std::uint64_t>(*s) : 0;
    }
    return 0;
}

std::string json_text(const JsonValue* v) {
    return v != nullptr && v->string_if() != nullptr ? *v->string_if() : std::string();
}

}  // namespace

std::string play_process_name() {
    std::string self = read_all("/proc/self/cmdline");
    self = self.substr(0, self.find('\0'));
    if (const std::size_t colon = self.find(':'); colon != std::string::npos) {
        self.resize(colon);  // a process of its own: its app's name before ':'
    }
    return self + ":play";
}

std::vector<int> processes_named(std::string_view name) {
    std::vector<int> out;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator("/proc", ec)) {
        const std::string pid = entry.path().filename().string();
        if (pid.empty() || !std::ranges::all_of(pid, [](char c) { return c >= '0' && c <= '9'; })) {
            continue;
        }
        std::string cmdline = read_all(entry.path() / "cmdline");
        cmdline = cmdline.substr(0, cmdline.find('\0'));
        if (cmdline == name) {
            out.push_back(std::stoi(pid));
        }
    }
    return out;
}

std::string make_secret(std::size_t count) {
    constexpr std::string_view letters =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    std::string out;
    std::ifstream random("/dev/urandom", std::ios::binary);
    while (out.size() < count) {
        char c = 0;
        if (!random.get(c)) {
            break;
        }
        // 62 letters: bytes past 247 are dropped so each is as likely.
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 248) {
            out.push_back(letters[byte % letters.size()]);
        }
    }
    return out;
}

std::uint16_t free_port() {
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return 0;
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t length = sizeof(address);
    std::uint16_t port = 0;
    if (::bind(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0 &&
        ::getsockname(fd, reinterpret_cast<sockaddr*>(&address), &length) == 0) {
        port = ntohs(address.sin_port);
    }
    ::close(fd);
    return port;
}

namespace {
/// The trace's: written by the screens, the models and their jobs. Never
/// destroyed: a job may still say its last line as the process ends.
struct Trace {
    std::mutex lock;
    std::filesystem::path folder;
    std::size_t lines = 0;
};
Trace& the_trace() {
    static Trace& trace = *new Trace;
    return trace;
}
}  // namespace

void set_play_trace(std::filesystem::path folder) {
    Trace& trace = the_trace();
    const std::scoped_lock hold(trace.lock);
    trace.folder = std::move(folder);
}

void play_trace(std::string_view line, bool begin) noexcept {
    Trace& trace = the_trace();
    const std::scoped_lock hold(trace.lock);
    if (trace.folder.empty() || (!begin && trace.lines >= 200)) {
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(trace.folder, ec);
    std::ofstream out(trace.folder / "trace.txt",
                      std::ios::binary | (begin ? std::ios::trunc : std::ios::app));
    const auto now =
        std::chrono::floor<std::chrono::milliseconds>(std::chrono::system_clock::now());
    out << std::format("{:%T} ", now) << line << '\n';
    trace.lines = begin ? 1 : trace.lines + 1;
}

PlayWindow::~PlayWindow() {
    link_.close();
}

void PlayWindow::set_places(std::filesystem::path play_folder, std::filesystem::path prefix) {
    play_ = std::move(play_folder);
    prefix_ = std::move(prefix);
    take_up();
}

void PlayWindow::take_up() {
    std::error_code ec;
    const std::filesystem::path written = play_ / "start.json";
    if (state_ != PlayState::idle || !std::filesystem::exists(written, ec) ||
        processes_named(play_process_name()).empty()) {
        return;
    }
    const auto file = sq::data::parse_json(read_all(written));
    const JsonValue* bridge = file.has_value() ? file->find("bridge") : nullptr;
    const std::uint64_t port = bridge != nullptr ? whole_of(bridge->find("port")) : 0;
    std::string secret = bridge != nullptr ? json_text(bridge->find("secret")) : std::string();
    if (port == 0 || port > 65535 || secret.size() != 32) {
        return;
    }
    port_ = static_cast<std::uint16_t>(port);
    secret_ = std::move(secret);
    ++runs_;  // a Run like any other: how it ends is said, once
    state_ = PlayState::starting;
    taken_up_ = true;
    looked_ = Clock::now();
    waited_ = {};
    next_try_ = looked_;
    play_trace("PlayWindow: a game was running before sqIDE started: its link taken up again");
}

std::string PlayWindow::start(const JsonValue& start, std::uint16_t port,
                              std::optional<Build>& build) {
    if (play_.empty()) {
        return "sqIDE has no files folder for the play window";
    }
    if (start.object_if() == nullptr) {
        return "the plugin's start is not an object";
    }
    link_.close();
    pending_.clear();
    ++runs_;
    play_trace(std::format("PlayWindow: start (Run {})", runs_));
    start_ = start;
    port_ = port != 0 ? port : free_port();
    if (port_ == 0) {
        return "no free port for the editor link";
    }
    secret_ = make_secret();
    if (secret_.size() != 32) {
        return "no secret for the editor link (/dev/urandom)";
    }
    // A build first: Run goes on when it has ended (built).
    if (const JsonValue* first = start.find("build"); first != nullptr) {
        Build wanted{.argv = {}, .title = json_text(first->find("title"))};
        const JsonValue* argv = first->find("argv");
        std::string line;
        if (const JsonValue::Array* words = argv != nullptr ? argv->array_if() : nullptr) {
            for (const JsonValue& w : *words) {
                if (w.string_if() != nullptr) {
                    wanted.argv.push_back(*w.string_if());
                    line += (line.empty() ? "" : " ") + *w.string_if();
                }
            }
        }
        if (!wanted.argv.empty()) {
            state_ = PlayState::building;
            play_trace("PlayWindow: build first, on Home's Run card: " + line);
            build = std::move(wanted);
            return {};
        }
    }
    launch();
    return {};
}

void PlayWindow::built(bool well, std::vector<PlayAnswer>& answers) {
    if (state_ != PlayState::building) {
        return;
    }
    if (well) {
        launch();
        return;
    }
    state_ = PlayState::stopped;
    answers.push_back({.title = "Run",
                       .text = "The build did not finish, so Run stopped. Home shows why.",
                       .error = true});
}

void PlayWindow::launch() {
    // The start file: the tool's, without `build`, with the link's port and secret.
    JsonValue::Object file;
    if (const JsonValue::Object* given = start_.object_if(); given != nullptr) {
        for (const auto& [key, value] : *given) {
            if (key != "build" && key != "bridge") {
                file.emplace(key, value);
            }
        }
    }
    file.insert_or_assign("bridge", JsonValue(JsonValue::Object{
                                        {"port", JsonValue(static_cast<std::uint64_t>(port_))},
                                        {"secret", JsonValue(secret_)}}));
    std::error_code ec;
    std::filesystem::create_directories(play_, ec);
    std::filesystem::remove(play_ / "host.txt", ec);
    {
        sq::data::JsonWriteOptions options;
        options.pretty = true;
        const auto written = sq::data::write_json(JsonValue(std::move(file)), options);
        std::ofstream out(play_ / "start.json", std::ios::binary | std::ios::trunc);
        out << (written.has_value() ? *written : std::string());
        out.flush();
        play_trace(std::format("PlayWindow: {} {}", (play_ / "start.json").string(),
                               out ? "written" : "NOT written"));
    }
    state_ = PlayState::starting;
    looked_ = Clock::now();
    waited_ = {};
    next_try_ = looked_ + std::chrono::milliseconds{500};
    took_over_ = false;
    taken_up_ = false;
    date_.clear();
    game_commands_.clear();
    step_ = Step{.prefix = prefix_, .process = play_process_name(), .opens = true};
    stepping_ = true;
}

std::string do_play_step(const PlayWindow::Step& step, const std::stop_token& stop) {
    end_processes(step.process, stop);
    if (!step.opens || stop.stop_requested()) {
        return {};
    }
    play_trace("PlayWindow: asking Android for the play window (dev.squared.PlayActivity)");
    std::string why = ask_tool_api(
        step.prefix,
        R"({"sq": 1, "command": "activity", "args": {"class": "dev.squared.PlayActivity"}})", stop);
    play_trace("PlayWindow: the ask for the window: " + (why.empty() ? std::string("taken") : why));
    return why;
}

void PlayWindow::stepped(const std::string& why, std::vector<PlayAnswer>& answers) {
    stepping_ = false;
    if (!why.empty() && state_ == PlayState::starting) {
        state_ = PlayState::stopped;
        answers.push_back(
            {.title = "Run", .text = "The play window did not open: " + why, .error = true});
    }
    looked_ = Clock::now();
}

std::string PlayWindow::stop() {
    link_.close();
    pending_.clear();
    const std::string name = play_process_name();
    const bool any = !processes_named(name).empty();
    step_ = Step{.prefix = prefix_, .process = name};
    stepping_ = true;
    if (state_ != PlayState::idle) {
        state_ = PlayState::stopped;
    }
    return any ? "sqgame: stopped" : "No game is running.";
}

bool PlayWindow::send(std::string title, std::string_view line, std::string& why) {
    if (state_ != PlayState::running || link_.state() != sq::console::BridgeClientState::connected) {
        why = "No game is running; Run starts one.";
        return false;
    }
    if (!link_.send(line)) {
        why = "The game is not taking commands just now.";
        return false;
    }
    pending_.push_back({.title = std::move(title), .sent = std::string(line)});
    return true;
}

void PlayWindow::connect_link() {
    if (!link_.connect(port_, secret_, true, (play_ / "pulled").string())) {
        next_try_ = Clock::now() + std::chrono::milliseconds{500};
    }
}

std::string PlayWindow::status() const {
    switch (state_) {
        case PlayState::idle:
            return {};
        case PlayState::building:
            return "sqgame: building";
        case PlayState::starting:
            return taken_up_ ? "sqgame: running" : "sqgame: starting";
        case PlayState::running:
            return date_.empty() ? std::string("sqgame: running") : "sqgame: running, " + date_;
        case PlayState::stopped:
            break;
    }
    std::error_code ec;
    if (took_over_) {
        return "sqgame: another console took the game's link";
    }
    if (std::filesystem::exists(play_ / "host.txt", ec)) {
        std::string why = read_all(play_ / "host.txt");
        while (!why.empty() && (why.back() == '\n' || why.back() == '\r')) {
            why.pop_back();
        }
        return "sqgame: did not start: " + why;
    }
    return std::filesystem::exists(play_ / "crash.txt", ec)
               ? "sqgame: stopped (:SqgameLog shows the crash log)"
               : "sqgame: stopped";
}

PlayNow PlayWindow::now() const {
    return {.state = state_,
            .runs = runs_,
            .busy = busy(),
            .status = status(),
            .game_commands = game_commands_};
}

std::optional<std::chrono::milliseconds> PlayWindow::look_again() const {
    if (state_ == PlayState::starting && !stepping_) {
        return start_look;
    }
    if (state_ == PlayState::running && watched_) {
        return std::max(std::chrono::milliseconds{0},
                        std::chrono::ceil<std::chrono::milliseconds>(next_time_ - Clock::now()));
    }
    return std::nullopt;
}

void PlayWindow::answered(Pending done, std::vector<PlayAnswer>& answers) {
    if (!done.internal) {
        answers.push_back({.title = std::move(done.title),
                           .text = done.text.empty() ? std::string("Done.") : std::move(done.text),
                           .error = done.error});
        return;
    }
    if (done.title == "time") {
        date_ = done.text.substr(0, done.text.find('\n'));
        return;
    }
    game_commands_.clear();
    const auto list = sq::data::parse_json(done.text);
    const JsonValue* commands = list.has_value() ? list->find("command") : nullptr;
    if (commands != nullptr && commands->array_if() != nullptr) {
        for (const JsonValue& one : *commands->array_if()) {
            game_commands_.push_back(json_text(one.find("console")));
        }
    }
}

void PlayWindow::follow(std::vector<PlayAnswer>& answers) {
    const Clock::time_point now = Clock::now();
    if (state_ == PlayState::starting && !stepping_) {
        if (link_.state() == sq::console::BridgeClientState::closed && now >= next_try_) {
            connect_link();
        }
        std::error_code ec;
        waited_ += std::min<Clock::duration>(now - looked_, look_most);
        looked_ = now;
        // A game taken up may be frozen, as Android does to what nobody sees:
        // it answers its link once it is shown again, and runs until then.
        if (taken_up_ && waited_ > take_up_look && !processes_named(play_process_name()).empty()) {
            waited_ = {};
        }
        if (waited_ > (taken_up_ ? take_up_look : start_limit) ||
            std::filesystem::exists(play_ / "host.txt", ec)) {
            play_trace(std::filesystem::exists(play_ / "host.txt", ec)
                           ? "PlayWindow: the window's host refused (host.txt says why)"
                           : "PlayWindow: no game link came in time; stopped");
            link_.close();
            state_ = PlayState::stopped;
        }
    }
    events_.clear();
    link_.poll(events_);
    for (const sq::console::BridgeEvent& e : events_) {
        using Kind = sq::console::BridgeEvent::Kind;
        switch (e.kind) {
            case Kind::connected:
                state_ = PlayState::running;
                play_trace("PlayWindow: the game's link connected: running");
                // What the game offers, checked against the plugin.
                if (link_.send("commands")) {
                    pending_.push_back({.title = "commands", .sent = "commands", .internal = true});
                }
                next_time_ = now;
                break;
            case Kind::line:
                if (!pending_.empty()) {
                    Pending& p = pending_.front();
                    if (e.text == "> " + p.sent) {
                        // The Console's echo of the line: its answer follows, and
                        // what came before it was the game's own log ("sqgame:
                        // running, safe area (px): ...").
                        p.text.clear();
                        p.error = false;
                        break;
                    }
                    if (!p.text.empty()) {
                        p.text += '\n';
                    }
                    p.text += e.level == sq::console::Level::error ? "error: " + e.text : e.text;
                    p.error = p.error || e.level == sq::console::Level::error;
                }
                break;
            case Kind::done:
                if (!pending_.empty()) {
                    Pending done = std::move(pending_.front());
                    pending_.pop_front();
                    answered(std::move(done), answers);
                }
                break;
            case Kind::file:
                break;
            case Kind::closed:
                if (state_ == PlayState::running) {
                    state_ = PlayState::stopped;
                    // The game's process still there: another console took the link.
                    took_over_ = !processes_named(play_process_name()).empty();
                }
                pending_.clear();
                break;
        }
    }
    // The game's date, once a second while it runs and someone looks.
    if (watched_ && state_ == PlayState::running && now >= next_time_ && pending_.size() < 4) {
        if (link_.send("time")) {
            pending_.push_back({.title = "time", .sent = "time", .internal = true});
        }
        next_time_ = now + std::chrono::seconds{1};
    }
}

std::string PlayWindow::crash_log(std::string& why) const {
    std::error_code ec;
    for (const char* name : {"crash.txt", "crash-previous.txt"}) {
        if (std::filesystem::exists(play_ / name, ec)) {
            return read_all(play_ / name);
        }
    }
    if (std::filesystem::exists(play_ / "host.txt", ec)) {
        return read_all(play_ / "host.txt");
    }
    why = "No crash log: the last game did not crash.";
    return {};
}

// ---- the screens' view of it ---------------------------------------------------------------------

namespace {
PlayNow shown_now;  // the UI thread's
std::uint64_t shown_version = 0;
}  // namespace

const PlayNow& play_now() noexcept {
    return shown_now;
}

std::uint64_t play_now_version() noexcept {
    return shown_version;
}

void start_play(sq::Stage& stage) {
    shown_now = {};
    stage
        .take(addresses::play_now,
              [](PlayNow now) {
                  shown_now = std::move(now);
                  ++shown_version;
              })
        .keep();
}

// ---- the model's part ----------------------------------------------------------------------------

Play::Play(Folders folders) {
    window_.set_places(std::move(folders.play), std::move(folders.prefix));
}

void Play::start(sq::messaging::Telegraph& t) {
    go_on(t);
}

void Play::receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received) {
    const sq::messaging::Name to = received.telegram.address().name;
    std::vector<PlayAnswer> answers;
    if (auto asked = unpack(received, addresses::play_ask)) {
        ask(t, std::move(*asked));
        return;
    }
    if (to == addresses::play_stop.name()) {
        answers.push_back({.text = window_.stop(), .line = true});
    } else if (to == addresses::play_send.name()) {
        const std::string_view text = words_of(received);
        const std::size_t tab = std::min(text.find('\t'), text.size());
        std::string why;
        if (!window_.send(std::string(text.substr(0, tab)),
                          text.substr(std::min(tab + 1, text.size())), why)) {
            answers.push_back({.text = std::move(why), .error = true, .line = true});
        }
    } else if (to == addresses::run_ended.name()) {
        const std::optional<RunEnded> ended = read_run_ended(words_of(received));
        if (ended && ended->asker == "play") {
            play_trace("Play: the build ended: " + ended->state);
            window_.built(ended->state == "done", answers);
        }
    }
    go_on(t, std::move(answers));
}

void Play::ask(sq::messaging::Telegraph& t, PlayAsk asked) {
    std::vector<PlayAnswer> answers;
    switch (asked.action) {
        case sq::tool::PlayAction::start: {
            std::optional<PlayWindow::Build> build;
            std::string why = window_.start(asked.start, asked.port, build);
            title_ = asked.title;
            from_home_ = asked.from_home;
            play_trace("Play: start: " + (why.empty() ? std::string("taken") : why));
            if (!why.empty()) {
                answers.push_back({.text = asked.title + ": " + why, .error = true, .line = true});
            } else if (build) {
                if (build->title.empty()) {
                    build->title = asked.title + ": the build";
                }
                static_cast<void>(
                    t.do_(addresses::run,
                          std::string_view(run_request(asked.root, build->argv, build->title, "play"))));
            }
            break;
        }
        case sq::tool::PlayAction::stop:
            answers.push_back({.text = window_.stop(), .line = true});
            break;
        case sq::tool::PlayAction::log: {
            std::string why;
            std::string text = window_.crash_log(why);
            if (text.empty()) {
                answers.push_back({.text = std::move(why), .line = true});
            } else {
                answers.push_back({.title = "The last game's crash log", .text = std::move(text)});
            }
            break;
        }
    }
    for (PlayAnswer& answer : answers) {
        answer.from_home = asked.from_home;
    }
    go_on(t, std::move(answers));
}

void Play::readable(sq::messaging::Telegraph& t, int /*fd*/) {
    go_on(t);
}

void Play::due(sq::messaging::Telegraph& t, sq::time::TimePoint /*now*/) {
    go_on(t);
}

void Play::background(sq::messaging::Telegraph& t) {
    shown_ = false;
    go_on(t);
}

void Play::foreground(sq::messaging::Telegraph& t, std::uint64_t /*elapsed*/) {
    shown_ = true;
    go_on(t);
}

void Play::go_on(sq::messaging::Telegraph& t, std::vector<PlayAnswer> answers) {
    // Followed again at once while it gets further: a link just made has its
    // first words to say.
    PlayState before = PlayState::idle;
    window_.watched(shown_);
    do {
        before = window_.state();
        window_.follow(answers);
    } while (window_.state() != before);
    if (std::optional<PlayWindow::Step> step = window_.take_step()) {
        // The one before it, not done yet, is not wanted any more: Stop
        // never waits for Android to answer an ask for the window.
        stepping_ = t.work(
            *this,
            [step = std::move(*step)](const std::stop_token& stop) {
                return do_play_step(step, stop);
            },
            [](Play& me, sq::messaging::Telegraph& tt, const std::string& why) {
                std::vector<PlayAnswer> said;
                me.window_.stepped(why, said);
                for (PlayAnswer& one : said) {
                    one.from_home = me.from_home_;
                }
                me.go_on(tt, std::move(said));
            });
    }
    // A game behind sqIDE is read while sqIDE is in front; played, it covers
    // sqIDE, and what it says waits in its socket until someone looks.
    const int fd = shown_ || window_.state() != PlayState::running ? window_.fd() : -1;
    if (fd != watched_) {
        if (watched_ >= 0) {
            t.unwatch(watched_);
        }
        watched_ = fd >= 0 && t.watch(fd) ? fd : -1;
    }
    const auto again = window_.look_again();
    next_ = again ? std::optional(sq::time::now() + *again) : std::nullopt;
    PlayNow now = window_.now();
    now.from_home = from_home_;
    if (now != said_) {
        said_ = now;
        const sq::messaging::SendResult sent = t.send(addresses::play_now, std::move(now));
        if (sent == sq::messaging::SendResult::full || sent == sq::messaging::SendResult::blocked) {
            said_.reset();  // said again at the next look
        }
    }
    for (PlayAnswer& answer : answers) {
        static_cast<void>(t.send(addresses::play_answered, std::move(answer)));
    }
}

}  // namespace sqide
