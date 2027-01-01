// sqIDE: the play window (sqgame's test play, sqgame docs/specs/test-play.md
// and editor-link.md). A plugin's tool answers `play` (squared's sq.tool,
// AnswerKind::play); this starts the game it names in sqIDE's play window,
// dev.squared.PlayActivity, an activity of sqIDE's own in a process of its
// own (android:process=":play"), whose host (sq_play/host.cpp) loads the
// game's library. Then it keeps the editor link: squared's console bridge in
// the game, reached with sq.console's BridgeClient on 127.0.0.1, with a port
// and a secret made for each Run.
//
// Run, in order: a build that must come first runs in the Runner (Home
// shows it), and a failed one stops Run; the game still running is ended
// (its process SIGTERM, then SIGKILL after two seconds); the start file is
// written (files/play/start.json) with the bridge's port and secret; the
// play window is started through sqIDE's own tool API (its `activity`
// command); then the link connects as soon as the game listens.
//
// Game commands (declared `"runs_in": "play"`) go over the link as one line
// each; their answer, up to the end mark, comes back as a note.
//
//   PlayWindow  how a Run goes, and the link: no thread, no screen
//   Play        the model's part that has it: it hears the build end, has
//               the window asked for by a job (Telegraph::work), watches the
//               link, and says how the game stands (play.now) and what it
//               answers (play.answered). So a Run goes on whatever screen is
//               shown, and no screen draws a frame to follow it.
//   play_now()  how it stands, as the screens read it. UI thread.
//
// This file is sqIDE's own (sqterm has none of it).

export module sqide:play;

import std;
import sqterm;
import sq.console;
import sq.data;
import sq.messaging;
import sq.stage;
import sq.time;
import sq.tool;
import :runner;

export namespace sqide {

/**
 * @brief One line in the play window's trace, files/play/trace.txt: each
 * step from Home's button to the window, so one try on a phone shows where a
 * Run stopped (Jesse, Dec 30: Play window failed, and no file said why).
 * `begin` starts the file again: a button press, a typed :SqgameRun. Safe
 * from any thread; nothing if sqIDE has no files folder. Kept to the newest
 * 200 lines.
 */
void play_trace(std::string_view line, bool begin = false) noexcept;

/// Where it is written. In squared_main, before any of it.
void set_play_trace(std::filesystem::path folder);

/// Where a test play stands.
enum class PlayState : std::uint8_t {
    idle,      ///< no game since sqIDE started
    building,  ///< the build Run waits for is in the Runner
    starting,  ///< the play window asked for; the link not yet taken
    running,   ///< the link connected: the game is up
    stopped,   ///< the game ended, or never came up
};

/// What a Run, a game command, Stop or the log came to.
struct PlayAnswer {
    std::string title = {};  ///< what was typed (`:SqgameTimeSet`); empty: none
    std::string text = {};   ///< its lines; errors as "error: ..."
    bool error = false;
    bool from_home = false;  ///< a Home button's: said there
    bool line = false;       ///< a line for the status, not a note
};

/// How the play window stands, for the screens.
struct PlayNow {
    PlayState state = PlayState::idle;
    std::uint64_t runs = 0;   ///< Runs asked for: a Run's number
    bool from_home = false;   ///< the last Run was a Home button's
    bool busy = false;        ///< something is under way: a build, a start, a game, its end
    std::string status = {};  ///< in words ("sqgame: did not start: ..."); empty while idle
    /// The commands the running game offers, by console name; empty until it answered.
    std::vector<std::string> game_commands = {};

    bool operator==(const PlayNow&) const = default;
};

/// A plugin's `play` answer (squared's sq.tool, AnswerKind::play), to act on.
struct PlayAsk {
    sq::tool::PlayAction action = sq::tool::PlayAction::start;
    /// For start: the start file's contents (an object), maybe with `build`
    /// ({"argv": [...], "title"}), which runs first.
    sq::data::JsonValue start{};
    std::uint16_t port = 0;  ///< the link's; 0: a free one
    std::string title = {};  ///< the command that asked (`:SqgameRun`)
    std::string root = {};   ///< the workspace: where the build runs
    bool from_home = false;
};

namespace addresses {
inline constexpr sq::messaging::ParcelKey<PlayAsk> play_ask{"play.ask"};
/// The game ended.
inline constexpr sq::messaging::Key<void, sq::messaging::do_> play_stop{"play.stop"};
/// A game command: what was typed, a tab, the line for the game's console.
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::do_> play_send{"play.send"};
inline constexpr sq::messaging::ParcelKey<PlayNow> play_now{"play.now"};
inline constexpr sq::messaging::ParcelKey<PlayAnswer> play_answered{"play.answered"};
}  // namespace addresses

/// How it stands, as the model last said. UI thread.
[[nodiscard]] const PlayNow& play_now() noexcept;
/// Moves on each time it changes.
[[nodiscard]] std::uint64_t play_now_version() noexcept;
/// The screens told of it from here on. In squared_main.
void start_play(sq::Stage& stage);

/// How a Run goes: no thread of its own, and nothing here waits. Whoever has
/// it does what it asks for (`build`, `take_step`) and says what came of it.
class PlayWindow final {
public:
    PlayWindow() = default;
    ~PlayWindow();
    PlayWindow(const PlayWindow&) = delete;
    PlayWindow& operator=(const PlayWindow&) = delete;
    PlayWindow(PlayWindow&&) = delete;
    PlayWindow& operator=(PlayWindow&&) = delete;

    /// The app's own play folder (files/play) and prefix (files/usr). A game
    /// still running from before sqIDE's process was ended is taken up.
    void set_places(std::filesystem::path play_folder, std::filesystem::path prefix);

    struct Build {
        std::vector<std::string> argv;
        std::string title;
    };
    /// Run: `start` is the start file's contents as the tool answered them.
    /// `port` 0 picks a free one. What to say; empty when it went. A build
    /// that comes first is in `build`, to run: then `built`.
    [[nodiscard]] std::string start(const sq::data::JsonValue& start, std::uint16_t port,
                                    std::optional<Build>& build);
    /// The build ended: `well`, and Run goes on, or not and it stops.
    void built(bool well, std::vector<PlayAnswer>& answers);

    /// What must be done off this thread next (`do_play_step`), once: the old game
    /// ended, then the window asked for, when `opens`.
    struct Step {
        std::filesystem::path prefix;
        std::string process;
        bool opens = false;
    };
    [[nodiscard]] std::optional<Step> take_step() noexcept { return std::exchange(step_, {}); }
    /// That step is done: `why` the window did not open, if it did not.
    void stepped(const std::string& why, std::vector<PlayAnswer>& answers);

    /// Stop: the game's process ended (`take_step`). What to say.
    [[nodiscard]] std::string stop();

    /// One game command line, sent over the link; false with `why` when no
    /// game is there to take it.
    bool send(std::string title, std::string_view line, std::string& why);

    /// The link read and made, the start given up on when it takes too long.
    void follow(std::vector<PlayAnswer>& answers);
    /// How long until follow() has something to look at by itself; nothing:
    /// only what the link says (`fd`), or never.
    [[nodiscard]] std::optional<std::chrono::milliseconds> look_again() const;
    /// The link's socket, to wait on; -1: none.
    [[nodiscard]] int fd() const noexcept { return link_.fd(); }
    /// Whether anyone looks: a game nobody is told of is asked no date.
    void watched(bool on) noexcept { watched_ = on; }

    /// Whether something is under way.
    [[nodiscard]] bool busy() const noexcept {
        return state_ == PlayState::building || state_ == PlayState::starting ||
               state_ == PlayState::running || stepping_;
    }
    [[nodiscard]] PlayState state() const noexcept { return state_; }
    [[nodiscard]] PlayNow now() const;
    /// How it stands, in words; empty while idle.
    [[nodiscard]] std::string status() const;

    /// The last game's crash log, its text; empty with why in `why`.
    [[nodiscard]] std::string crash_log(std::string& why) const;

private:
    struct Pending {
        std::string title;
        std::string sent;       ///< the line sent, which the game's Console says back first
        bool internal = false;  ///< sqIDE's own (time, commands): not shown
        std::string text{};
        bool error = false;
    };

    void launch();
    /// The game a Run of an sqIDE before this one started, still running:
    /// Android ends sqIDE for its memory while the game is played. Its link's
    /// port and secret are in the start file, and it is followed from there.
    void take_up();
    void connect_link();
    void answered(Pending done, std::vector<PlayAnswer>& answers);

    std::filesystem::path play_;
    std::filesystem::path prefix_;
    PlayState state_ = PlayState::idle;
    sq::data::JsonValue start_{};  ///< kept while a build runs first
    std::uint16_t port_ = 0;
    std::string secret_;
    std::uint64_t runs_ = 0;
    std::chrono::steady_clock::duration waited_{};  ///< for the link, of the time looked at
    std::chrono::steady_clock::time_point looked_{};
    std::chrono::steady_clock::time_point next_try_{};
    std::chrono::steady_clock::time_point next_time_{};
    std::optional<Step> step_;
    bool stepping_ = false;  ///< a step is being done, or waits to be
    bool watched_ = true;
    sq::console::BridgeClient link_;
    std::deque<Pending> pending_;
    std::vector<sq::console::BridgeEvent> events_;
    std::string date_;
    std::vector<std::string> game_commands_;
    bool took_over_ = false;
    bool taken_up_ = false;  ///< the game was running before this sqIDE (take_up)
};

/// `step` done: waits for the old game to end and for Android's answer, or
/// until `stop`. Why the window did not open; empty: it did. A job's.
[[nodiscard]] std::string do_play_step(const PlayWindow::Step& step, const std::stop_token& stop);

/// The model's part.
class Play final {
public:
    static constexpr auto takes =
        sq::messaging::names_of(addresses::play_ask, addresses::play_stop, addresses::play_send);
    static constexpr auto hears = sq::messaging::names_of(addresses::run_ended);

    struct Folders {
        std::filesystem::path play;    ///< files/play; empty: none
        std::filesystem::path prefix;  ///< files/usr
    };
    explicit Play(Folders folders);

    void start(sq::messaging::Telegraph& t);
    void receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received);
    void readable(sq::messaging::Telegraph& t, int fd);
    [[nodiscard]] bool watches(int fd) const noexcept { return fd >= 0 && fd == watched_; }
    [[nodiscard]] std::optional<sq::time::TimePoint> wake_at() const noexcept { return next_; }
    void due(sq::messaging::Telegraph& t, sq::time::TimePoint now);
    void background(sq::messaging::Telegraph& t);
    void foreground(sq::messaging::Telegraph& t, std::uint64_t elapsed);

private:
    void ask(sq::messaging::Telegraph& t, PlayAsk asked);
    /// The link followed; what the window asks for begun, what it says said,
    /// and when to look again.
    void go_on(sq::messaging::Telegraph& t, std::vector<PlayAnswer> answers = {});

    PlayWindow window_;
    std::optional<PlayNow> said_;  ///< how it stood when last said
    std::string title_;
    bool from_home_ = false;
    bool shown_ = true;  ///< sqIDE is in front
    int watched_ = -1;
    std::optional<sq::time::TimePoint> next_;
    sq::messaging::Job stepping_;
};

/// The process name of sqIDE's play window: its own (/proc/self/cmdline)
/// and ":play".
[[nodiscard]] std::string play_process_name();

/// The pids of processes named `name` (/proc/*/cmdline), this user's.
[[nodiscard]] std::vector<int> processes_named(std::string_view name);

/// A secret for the editor link: `count` letters and digits from /dev/urandom.
[[nodiscard]] std::string make_secret(std::size_t count = 32);

/// A free port on 127.0.0.1, or 0.
[[nodiscard]] std::uint16_t free_port();

}  // namespace sqide
