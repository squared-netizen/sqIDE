// sqIDE: the play window (sqgame's test play, sqgame docs/specs/test-play.md
// and editor-link.md). A plugin's tool answers `play` (squared's sq.tool,
// AnswerKind::play); this starts the game it names in sqIDE's play window,
// dev.squared.PlayActivity, an activity of sqIDE's own in a process of its
// own (android:process=":play"), whose host (sq_play/host.cpp) loads the
// game's library. Then it keeps the editor link: squared's console bridge in
// the game, reached with sq.console's BridgeClient on 127.0.0.1, with a port
// and a secret made for each Run.
//
// Run, in order: a build that must come first runs in the Runner (Home), and
// a failed one stops Run; the game still running is ended (its process
// SIGTERM, then SIGKILL after two seconds); the start file is written
// (files/play/start.json) with the bridge's port and secret; the play window
// is started through sqIDE's own tool API (its `activity` command); then the
// link connects as soon as the game listens. The state shows in Code's
// status line: starting, running with the game's date, stopped.
//
// Game commands (declared `"runs_in": "play"`) go over the link as one line
// each; their answer, up to the end mark, comes back as a note.
//
// All of it is the UI thread's, but for the steps that may wait (ending the
// old process, asking the tool API), which run on a thread of their own.
//
// This file is sqIDE's own (sqterm has none of it).

export module sqide:play;

import sq.function;
import std;
import sq.console;
import sq.data;
import sq.messaging;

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

/// Where a test play stands.
enum class PlayState : std::uint8_t {
    idle,      ///< no game since sqIDE started
    building,  ///< the build Run waits for is in the Runner
    starting,  ///< the play window asked for; the link not yet taken
    running,   ///< the link connected: the game is up
    stopped,   ///< the game ended, or never came up
};

/// One game command's answer, once its end mark came.
struct PlayAnswer {
    std::string title;  ///< what was typed (`:SqgameTimeSet`)
    std::string text;   ///< its lines; errors as "error: ..."
    bool error = false;
};

/// The Runner's last run, as the play window follows its build: read from
/// its snapshot only when the snapshot is new, so a frame that follows a
/// build allocates nothing (Jesse's log, Dec 30: Home re-read the whole
/// build output, megabytes, every frame).
struct RunnerNow {
    std::uint64_t id = 0;
    std::string state;  ///< running, done, failed, stopped; empty: none yet
    std::int64_t status = 0;
    std::uint64_t sequence = 0;  ///< the snapshot's last read
    /// The snapshot's id, state and status, if `snapshot_sequence` is new.
    void read(std::uint64_t snapshot_sequence, std::string_view json);
};

class PlayWindow final {
public:
    [[nodiscard]] static PlayWindow& the();

    PlayWindow() = default;
    ~PlayWindow();
    PlayWindow(const PlayWindow&) = delete;
    PlayWindow& operator=(const PlayWindow&) = delete;
    PlayWindow(PlayWindow&&) = delete;
    PlayWindow& operator=(PlayWindow&&) = delete;

    /// The app's own play folder (files/play) and prefix (files/usr). A game
    /// still running from before sqIDE's process was ended is taken up.
    void set_places(std::filesystem::path play_folder, std::filesystem::path prefix);

    /// Run: `start` is the start file's contents as the tool answered them
    /// (an object), maybe with `build` ({"argv": [...], "title"}), which runs
    /// first. `port` 0 picks a free one. What to say; empty when it went.
    /// `build` is handed to `run_build` to start in the Runner.
    /// `runs_before`: the Runner's run id as Run was asked (its snapshot's
    /// `id`); the build is the first run after it, however quickly it ends.
    [[nodiscard]] std::string start(
        const sq::data::JsonValue& start, std::uint16_t port,
        sq::FunctionRef<void(std::vector<std::string>, std::string)> run_build,
        std::uint64_t runs_before = 0);

    /// Stop: the game's process ended. What to say.
    [[nodiscard]] std::string stop();

    /// One game command line, sent over the link; false with `why` when no
    /// game is there to take it.
    bool send(std::string title, std::string_view line, std::string& why);

    /// Each frame: what changed. `runner` is the Runner's last output
    /// snapshot (JSON, or empty), so a build Run waits for is followed.
    /// Appends answers that came in; returns the status line to show when it
    /// changed (else empty).
    [[nodiscard]] std::string follow(const RunnerNow& runner, std::vector<PlayAnswer>& answers);

    /// Whether it wants frames (something is under way).
    [[nodiscard]] bool busy() const noexcept {
        return state_ == PlayState::building || state_ == PlayState::starting ||
               state_ == PlayState::running || ending_ != nullptr;
    }
    [[nodiscard]] PlayState state() const noexcept { return state_; }
    /// How many Runs were asked for in this process: a Run's number.
    [[nodiscard]] std::uint64_t runs() const noexcept { return runs_; }
    /// How it stands, in words ("sqgame: did not start: ..."); empty while idle.
    [[nodiscard]] std::string status() const {
        std::string out;
        status_into(out);
        return out;
    }
    /// For a test: how long a started game may take to link.
    void set_start_limit(std::chrono::milliseconds limit) noexcept { start_limit_ = limit; }

    /// The last game's crash log, its text; empty with why in `why`.
    [[nodiscard]] std::string crash_log(std::string& why) const;

    /// The commands the running game offers (`commands`), by console name;
    /// empty until it answered.
    [[nodiscard]] const std::vector<std::string>& game_commands() const noexcept {
        return game_commands_;
    }

private:
    struct Pending {
        std::string title;
        std::string sent;       ///< the line sent, which the game's Console says back first
        bool internal = false;  ///< sqIDE's own (time, commands): not shown
        std::string text{};
        bool error = false;
    };
    /// The thread that ends the old game and asks for the play window.
    struct Ending {
        std::atomic<bool> done = false;
        std::string why;  ///< the tool API's refusal, if any
    };

    void launch();
    /// The game a Run of an sqIDE before this one started, still running:
    /// Android ends sqIDE for its memory while the game is played. Its link's
    /// port and secret are in the start file, and it is followed from there.
    void take_up();
    void connect_link();
    /// What the window is doing, into `out`'s own storage: no new string
    /// each frame once it has held as much.
    void status_into(std::string& out) const;
    std::string shown_;  ///< status_into's, each follow

    std::filesystem::path play_;
    std::filesystem::path prefix_;
    PlayState state_ = PlayState::idle;
    sq::data::JsonValue start_{};  ///< kept while a build runs first
    std::uint16_t port_ = 0;
    std::string secret_;
    std::uint64_t build_after_ = 0;  ///< our build's run id, once seen
    std::uint64_t runs_before_ = 0;  ///< the Runner's run id as Run was asked
    std::uint64_t runs_ = 0;         ///< Runs asked for in this process
    /// How long the play window has to start its link before it reads as
    /// gone, counted while sqIDE looks (`waited_`): a game played for a minute
    /// before sqIDE is shown again was once "stopped" at the first look.
    std::chrono::milliseconds start_limit_{10'000};
    std::chrono::steady_clock::duration waited_{};
    std::chrono::steady_clock::time_point looked_{};
    std::chrono::steady_clock::time_point next_try_{};
    std::chrono::steady_clock::time_point next_time_{};
    std::shared_ptr<Ending> ending_;
    std::jthread ender_;
    sq::console::BridgeClient link_;
    std::deque<Pending> pending_;
    std::vector<sq::console::BridgeEvent> events_;
    std::string date_;
    std::string said_;  ///< the status line last returned
    std::string commands_json_;
    std::vector<std::string> game_commands_;
    bool took_over_ = false;
    bool taken_up_ = false;  ///< the game was running before this sqIDE (take_up)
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
