// sqIDE: the Runner, the model's part that runs a long command (a build, a
// run, a test) without holding the model up: the child's output is a pipe
// the model's loop watches (Telegraph::watch), as the Shell's pty is, so
// the terminal keeps going while sqmake builds.
//
// This file is sqIDE's own (sqterm has none of it).
//
//   run.start  {"cwd": PATH, "argv": ["sqmake", "test"], "title": "Test",
//              "for": WHO}: one at a time; argv[0] from the prefix's bin/
//              unless a path. "for": the part of the model that waits for it
//              (Play's build), told by run.ended; left out by a screen
//   run.stop   its process group, SIGTERM
//   run.output {"id", "title", "command", "cwd", "state": "running" | "done"
//              | "failed" | "stopped", "status", "output": its last 16 KiB,
//              escapes taken out}
//
//   run.ended  {"for", "state": "done" | "failed" | "stopped" | "busy"}: one
//              with a "for" ended, or was not started, another running
//
// The child gets the environment the Shell gives zsh (environment()), so
// sqmake finds the prefix's toolchain as it does in the terminal.

export module sqide:runner;

import sq.term;
import sq.time;
import sqterm;
import :programs;

export namespace sqide {

namespace addresses {
/// Run a command: {"cwd", "argv", "title"}.
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::do_> run{"run.start"};
/// One that was asked `for` ended, or did not start (read_run_ended).
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::event> run_ended{"run.ended"};
/// Stop the one running.
inline constexpr sq::messaging::Key<void, sq::messaging::do_> stop{"run.stop"};
/// What it is doing, and what it wrote.
inline constexpr sq::messaging::SnapshotKey output{"run.output"};
}  // namespace addresses

/// run.start's text. `asker`: the part of the model that waits for it; empty: none.
[[nodiscard]] std::string run_request(std::string_view cwd, std::span<const std::string> argv,
                                      std::string_view title, std::string_view asker = {});
struct RunEnded {
    std::string asker;
    std::string state;
};
/// run.ended's text read.
[[nodiscard]] std::optional<RunEnded> read_run_ended(std::string_view text);

/// The model's part that runs one long command at a time.
class Runner final {
public:
    static constexpr auto takes = sq::messaging::names_of(addresses::run, addresses::stop);
    static constexpr auto hears = sq::messaging::names_of(sqterm::addresses::ready);

    explicit Runner(sqterm::Places places);

    void receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received);
    void readable(sq::messaging::Telegraph& t, int fd);
    [[nodiscard]] bool watches(int fd) const noexcept { return fd >= 0 && fd == watched_; }
    [[nodiscard]] std::optional<sq::time::TimePoint> wake_at() const noexcept { return look_; }
    void due(sq::messaging::Telegraph& t, sq::time::TimePoint now);

private:
    void start(sq::messaging::Telegraph& t, std::string_view request);
    /// Its output has ended: finish once it has too, looked at again until then.
    void ending(sq::messaging::Telegraph& t);
    void finish(sq::messaging::Telegraph& t);
    void publish(sq::messaging::Telegraph& t);
    void take(std::string_view bytes);

    void say_ended(sq::messaging::Telegraph& t, std::string_view asker, std::string_view state);

    sqterm::Places places_;
    UntilReady ready_;
    sq::term::PipedProcess process_;
    int watched_ = -1;  ///< its output's descriptor, while it is watched
    std::optional<sq::time::TimePoint> look_;
    std::uint64_t id_ = 0;
    std::string title_;
    std::string command_;
    std::string cwd_;
    std::string asker_;  ///< who waits for it (run.start's "for")
    std::string state_ = "idle";
    int status_ = 0;
    std::string output_;
    std::string escape_;  ///< an escape sequence cut by a read
    bool cr_ = false;     ///< a \r last: \r\n is one line end, a lone \r one too
    bool stopped_ = false;
};

}  // namespace sqide
