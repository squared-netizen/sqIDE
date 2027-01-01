// sqIDE: Git, the model's part that runs git for Code's drawer (status, a
// file's diff, a commit, the log) without holding the model up: each ask is
// a job (Telegraph::work), one workspace's done in the order they were asked,
// and each is answered.
//
// This file is sqIDE's own (sqterm has none of it).
//
//   git.ask       a GitAsk, from Code
//   git.answered  its GitAnswer, to Code: kept for it while Android makes
//                 the window again
//
// git is the prefix's, run with the environment the Shell gives zsh
// (environment()) and no prompt for a password (GIT_TERMINAL_PROMPT=0).
// A diff goes to a file in the prefix's tmp, so Code shows it as any file
// (sq.code colours .diff), and only the open file's lines are held.

export module sqide:git;

import sqterm;
import :programs;

export namespace sqide {

enum class GitWhat : std::uint8_t { status, log, diff, commit };

/// What git is asked, in the workspace at `cwd`.
struct GitAsk {
    std::string cwd;
    GitWhat what = GitWhat::status;
    std::string path = {};     ///< for diff: a file, relative to the repository's top
    bool untracked = false;    ///< it is a new file, which git does not know yet
    std::string message = {};  ///< for commit
};

struct GitAnswer {
    std::string cwd;  ///< the ask's
    GitWhat what = GitWhat::status;
    bool done = false;
    std::string said = {};    ///< git's stderr, or why it did not run
    std::string output = {};  ///< its stdout: status and log for sq.code to read
    std::string file = {};    ///< for diff: where it was written
};

/// "status", "log": as git's own commands are called.
[[nodiscard]] std::string_view name_of(GitWhat what) noexcept;

namespace addresses {
/// Ask git something.
inline constexpr sq::messaging::ParcelKey<GitAsk> git_ask{"git.ask"};
/// What came of it.
inline constexpr sq::messaging::ParcelKey<GitAnswer> git_answered{"git.answered"};
}  // namespace addresses

/// The model's part that runs git.
class Git final {
public:
    static constexpr auto takes = sq::messaging::names_of(addresses::git_ask);

    explicit Git(sqterm::Places places) : places_(std::move(places)) {}

    void receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received);

private:
    sqterm::Places places_;
    Jobs asked_;
};

}  // namespace sqide
