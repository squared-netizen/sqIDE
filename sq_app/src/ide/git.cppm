// sqIDE: Git, the model's part that runs git for Code's drawer (status, a
// file's diff, a commit, the log) without holding the model up: each ask
// runs on a thread of its own, made for it and joined when it is done (no
// thread waits between asks), and its end is a byte on a pipe the model's
// loop watches (Telegraph::watch), as the Runner's output is.
//
// This file is sqIDE's own (sqterm has none of it).
//
//   git.ask    {"cwd": PATH, "what": "status" | "log" | "diff" | "commit",
//              "path": a file, for diff (relative to cwd),
//              "message": for commit}: one at a time, another asked
//              meanwhile is kept and runs next (the last one asked)
//   git.state  {"id", "cwd", "what", "state": "running" | "done" |
//              "failed", "status": git's exit code, "said": git's stderr
//              (or why it did not run), "output": its stdout (status and
//              log in squared's forms for sq.code to read; commit's
//              summary), "file": for diff, where the diff was written}
//
// git is the prefix's, run with the environment the Shell gives zsh
// (environment()) and no prompt for a password (GIT_TERMINAL_PROMPT=0).
// A diff goes to a file in the prefix's tmp, so Code shows it as any file
// (sq.code colours .diff), and only the open file's lines are held.

export module sqide:git;

import sqterm;

export namespace sqide {

namespace addresses {
/// Ask git something: {"cwd", "what", "path", "message"}.
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::do_> git{"git.ask"};
/// git's last answer.
inline constexpr sq::messaging::SnapshotKey git_state{"git.state"};
}  // namespace addresses

/// The model's part that runs git, one ask at a time.
class Git final {
public:
    static constexpr std::array takes{addresses::git.name()};

    explicit Git(sqterm::Places places);
    ~Git();
    Git(const Git&) = delete;
    Git& operator=(const Git&) = delete;
    Git(Git&&) = delete;
    Git& operator=(Git&&) = delete;

    void receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received);
    void readable(sq::messaging::Telegraph& t, int fd);
    [[nodiscard]] bool watches(int fd) const noexcept { return fd >= 0 && fd == done_in_; }

private:
    /// `request` started on a thread of its own; its state published as running.
    void start(sq::messaging::Telegraph& t, std::string request);

    sqterm::Places places_;
    std::vector<std::string> environment_;
    std::jthread worker_;
    std::string answer_;  ///< the worker's git.state, read once it has ended
    std::string next_;    ///< an ask that came while one ran: the last one
    std::uint64_t id_ = 0;
    int done_in_ = -1;  ///< the pipe the worker's end is said on: ours
    int done_out_ = -1;
};

}  // namespace sqide
