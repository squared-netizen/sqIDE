// sqIDE: the play window (play.cppm says how).

module;

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

module sqide;

import sq.console;
import sq.data;
import sq.function;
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

/// The processes named `name` ended: SIGTERM, then SIGKILL after two seconds.
void end_processes(std::string_view name) {
    const std::vector<int> pids = processes_named(name);
    for (const int pid : pids) {
        ::kill(pid, SIGTERM);
    }
    const auto until = Clock::now() + end_limit;
    while (Clock::now() < until && !processes_named(name).empty()) {
        std::this_thread::sleep_for(std::chrono::milliseconds{50});
    }
    for (const int pid : processes_named(name)) {
        ::kill(pid, SIGKILL);
    }
}

/// One request to sqIDE's own tool API (squared's sq.android, at
/// <prefix>/var/run/sqterm.sock): empty when it answered ok, else why not.
std::string ask_tool_api(const std::filesystem::path& prefix, const std::string& request) {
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
    for (;;) {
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
std::mutex trace_lock;
std::filesystem::path trace_folder;  // set_places's, under trace_lock
std::size_t trace_lines = 0;
}  // namespace

void play_trace(std::string_view line, bool begin) noexcept {
    try {
        const std::scoped_lock hold(trace_lock);
        if (trace_folder.empty()) {
            return;
        }
        if (!begin && trace_lines >= 200) {
            return;
        }
        std::error_code ec;
        std::filesystem::create_directories(trace_folder, ec);
        std::ofstream out(trace_folder / "trace.txt",
                          std::ios::binary | (begin ? std::ios::trunc : std::ios::app));
        const auto now =
            std::chrono::floor<std::chrono::milliseconds>(std::chrono::system_clock::now());
        out << std::format("{:%T} ", now) << line << '\n';
        trace_lines = begin ? 1 : trace_lines + 1;
    } catch (...) {
        // A trace that could not be written: the Run goes on all the same.
    }
}

PlayWindow& PlayWindow::the() {
    static PlayWindow window;
    return window;
}

PlayWindow::~PlayWindow() {
    link_.close();
}

void PlayWindow::set_places(std::filesystem::path play_folder, std::filesystem::path prefix) {
    play_ = std::move(play_folder);
    prefix_ = std::move(prefix);
    {
        const std::scoped_lock hold(trace_lock);
        trace_folder = play_;
    }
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
    state_ = PlayState::starting;
    taken_up_ = true;
    looked_ = Clock::now();
    waited_ = {};
    next_try_ = looked_;
    play_trace("PlayWindow: a game was running before sqIDE started: its link taken up again");
}

std::string PlayWindow::start(
    const JsonValue& start, std::uint16_t port,
    sq::FunctionRef<void(std::vector<std::string>, std::string)> run_build,
    std::uint64_t runs_before) {
    play_trace(std::format("PlayWindow: start (runs before {})", runs_before));
    if (play_.empty()) {
        return "sqIDE has no files folder for the play window";
    }
    if (start.object_if() == nullptr) {
        return "the plugin's start is not an object";
    }
    if (ending_ != nullptr && !ending_->done.load()) {
        return "the last Run is still starting";
    }
    link_.close();
    pending_.clear();
    ++runs_;
    start_ = start;
    port_ = port != 0 ? port : free_port();
    if (port_ == 0) {
        return "no free port for the editor link";
    }
    secret_ = make_secret();
    if (secret_.size() != 32) {
        return "no secret for the editor link (/dev/urandom)";
    }
    // A build first: Run goes on when the Runner says it is done.
    if (const JsonValue* build = start.find("build"); build != nullptr) {
        std::vector<std::string> argv;
        if (const JsonValue::Array* words = build->find("argv") != nullptr
                                                ? build->find("argv")->array_if()
                                                : nullptr) {
            for (const JsonValue& w : *words) {
                if (w.string_if() != nullptr) {
                    argv.push_back(*w.string_if());
                }
            }
        }
        if (!argv.empty()) {
            runs_before_ = runs_before;
            build_after_ = 0;
            state_ = PlayState::building;
            std::string words;
            for (const std::string& w : argv) {
                words += (words.empty() ? "" : " ") + w;
            }
            play_trace("PlayWindow: build first, on Home's Run card: " + words);
            run_build(std::move(argv), json_text(build->find("title")));
            return {};
        }
    }
    launch();
    return {};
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
    commands_json_.clear();
    game_commands_.clear();
    // Off the UI thread: the old game ended (up to two seconds), then the
    // play window asked for.
    auto ending = std::make_shared<Ending>();
    ending_ = ending;
    if (ender_.joinable()) {
        ender_.join();
    }
    ender_ = std::jthread([ending, prefix = prefix_, name = play_process_name()] {
        end_processes(name);
        play_trace("PlayWindow: asking Android for the play window (dev.squared.PlayActivity)");
        ending->why = ask_tool_api(
            prefix, R"({"sq": 1, "command": "activity", "args": {"class": "dev.squared.PlayActivity"}})");
        play_trace("PlayWindow: the ask for the window: " +
                   (ending->why.empty() ? std::string("taken") : ending->why));
        ending->done = true;
    });
}

std::string PlayWindow::stop() {
    link_.close();
    pending_.clear();
    const std::string name = play_process_name();
    const bool any = !processes_named(name).empty();
    if (ender_.joinable()) {
        ender_.join();
    }
    auto ending = std::make_shared<Ending>();
    ending_ = ending;
    ender_ = std::jthread([ending, name] {
        end_processes(name);
        ending->done = true;
    });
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

void PlayWindow::status_into(std::string& out) const {
    switch (state_) {
        case PlayState::idle:
            out.clear();
            return;
        case PlayState::building:
            out.assign("sqgame: building");
            return;
        case PlayState::starting:
            out.assign(taken_up_ ? "sqgame: running" : "sqgame: starting");
            return;
        case PlayState::running:
            out.assign("sqgame: running");
            if (!date_.empty()) {
                out.append(", ").append(date_);
            }
            return;
        case PlayState::stopped: {
            std::error_code ec;
            if (took_over_) {
                out.assign("sqgame: another console took the game's link");
                return;
            }
            if (std::filesystem::exists(play_ / "host.txt", ec)) {
                std::string why = read_all(play_ / "host.txt");
                while (!why.empty() && (why.back() == '\n' || why.back() == '\r')) {
                    why.pop_back();
                }
                out.assign("sqgame: did not start: ").append(why);
                return;
            }
            out.assign(std::filesystem::exists(play_ / "crash.txt", ec)
                           ? "sqgame: stopped (:SqgameLog shows the crash log)"
                           : "sqgame: stopped");
            return;
        }
    }
    out.clear();
}

void RunnerNow::read(std::uint64_t snapshot_sequence, std::string_view json) {
    if (snapshot_sequence == sequence && sequence != 0) {
        return;  // read already: nothing new
    }
    sequence = snapshot_sequence;
    const auto parsed = sq::data::parse_json(json);
    if (!parsed.has_value()) {
        return;
    }
    id = whole_of(parsed->find("id"));
    state = json_text(parsed->find("state"));
    status = static_cast<std::int64_t>(whole_of(parsed->find("status")));
}

std::string PlayWindow::follow(const RunnerNow& runner, std::vector<PlayAnswer>& answers) {
    const Clock::time_point now = Clock::now();
    if (state_ == PlayState::building && !runner.state.empty()) {
        // The Runner's last run: our build is the first one after Run asked.
        {
            const std::uint64_t id = runner.id;
            const std::string& ran = runner.state;
            // The first run after Run was asked, seen running or already
            // ended (a build with nothing to do ends before a frame sees it
            // run, and Run once waited for it for good).
            if (build_after_ == 0 && (ran == "running" || id > runs_before_)) {
                build_after_ = id;
                play_trace(
                    std::format("PlayWindow: following the build, Runner run {} ({})", id, ran));
            }
            if (build_after_ != 0 && id == build_after_ && (ran == "done" || ran == "failed" || ran == "stopped")) {
                build_after_ = 0;
                play_trace(
                    std::format("PlayWindow: the build ended: {}, status {}", ran, runner.status));
                if (ran == "done" && runner.status == 0) {
                    launch();
                } else {
                    state_ = PlayState::stopped;
                    answers.push_back({.title = "Run",
                                       .text = "The build did not finish, so Run stopped. Home shows why.",
                                       .error = true});
                }
            }
        }
    }
    if (ending_ != nullptr && ending_->done.load()) {
        if (!ending_->why.empty() && state_ == PlayState::starting) {
            state_ = PlayState::stopped;
            answers.push_back({.title = "Run",
                               .text = "The play window did not open: " + ending_->why,
                               .error = true});
        }
        ending_.reset();
    }
    if (state_ == PlayState::starting && ending_ == nullptr) {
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
        if (waited_ > (taken_up_ ? take_up_look : start_limit_) ||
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
                    Pending p = std::move(pending_.front());
                    pending_.pop_front();
                    if (p.title == "commands" && p.internal) {
                        commands_json_ = p.text;
                        game_commands_.clear();
                        if (const auto list = sq::data::parse_json(commands_json_); list.has_value()) {
                            if (const JsonValue* c = list->find("command");
                                c != nullptr && c->array_if() != nullptr) {
                                for (const JsonValue& one : *c->array_if()) {
                                    game_commands_.push_back(json_text(one.find("console")));
                                }
                            }
                        }
                    } else if (p.title == "time" && p.internal) {
                        date_ = p.text.substr(0, p.text.find('\n'));
                    } else if (!p.internal) {
                        answers.push_back({.title = std::move(p.title),
                                           .text = p.text.empty() ? std::string("Done.") : std::move(p.text),
                                           .error = p.error});
                    }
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
    // The game's date, once a second while it runs.
    if (state_ == PlayState::running && now >= next_time_ && pending_.size() < 4) {
        if (link_.send("time")) {
            pending_.push_back({.title = "time", .sent = "time", .internal = true});
        }
        next_time_ = now + std::chrono::seconds{1};
    }
    status_into(shown_);
    if (shown_ == said_) {
        return {};
    }
    said_.assign(shown_);
    return shown_;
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

}  // namespace sqide
