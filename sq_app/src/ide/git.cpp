// sqIDE: Git (git.cppm says what it is).
//
// This file is sqIDE's own (sqterm has none of it).

module;

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

module sqide;

import sqterm;
import sq.code;

namespace sqide {

namespace {

/// How long each ask may take, and how much of git's output is kept: a
/// status or a diff of a huge tree is cut, not held whole.
constexpr int quick_ms = 15'000;
constexpr int commit_ms = 60'000;  // a commit's hooks
constexpr std::size_t most_bytes = std::size_t{4} << 20U;
constexpr std::string_view log_count = "50";

[[nodiscard]] ProgramRan run_git(const sqterm::Places& places, const std::string& cwd,
                                 std::initializer_list<std::string_view> arguments, int most_ms,
                                 const std::stop_token& stop) {
    ProgramRan ran = run_program(places,
                                 {.name = "git",
                                  .arguments = {arguments.begin(), arguments.end()},
                                  .directory = cwd,
                                  // No password asked of no one; a status leaves the
                                  // index to the terminal's git.
                                  .also = {"GIT_TERMINAL_PROMPT=0", "GIT_OPTIONAL_LOCKS=0"},
                                  .most_ms = most_ms,
                                  .most_bytes = most_bytes},
                                 stop);
    if (ran.missing()) {
        ran.errors = "git is not installed: pkg install git";
    } else if (ran.cut_short) {
        ran.errors += ran.errors.empty() || ran.errors.ends_with('\n') ? "" : "\n";
        ran.errors += "(cut short: it took too long or wrote too much)\n";
    }
    return ran;
}

/// A path inside the workspace: relative, no "..".
[[nodiscard]] bool inside(std::string_view path) {
    if (path.empty() || path.front() == '/') {
        return false;
    }
    std::size_t at = 0;
    while (at <= path.size()) {
        const std::size_t end = std::min(path.find('/', at), path.size());
        if (path.substr(at, end - at) == "..") {
            return false;
        }
        at = end + 1;
    }
    return true;
}

/// Where `path`'s diff is written: one file per path, written over each time.
[[nodiscard]] std::string diff_file(const sqterm::Places& places, std::string_view path) {
    std::string name;
    for (const char c : path) {
        name += c == '/' ? std::string("__") : std::string(1, c);
    }
    return places.tmp + "/sqide-git/" + name + ".diff";
}

/// `text` written to `path` whole: to a file beside it, then moved over it,
/// so a diff Code has mapped keeps its old lines until it is read again.
[[nodiscard]] bool write_file(const std::string& path, std::string_view text) {
    std::error_code ignored;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ignored);
    const std::string next = path + ".next";
    const int fd = ::open(next.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        return false;
    }
    std::size_t done = 0;
    while (done < text.size()) {
        const ssize_t n = ::write(fd, text.data() + done, text.size() - done);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            ::close(fd);
            return false;
        }
        done += static_cast<std::size_t>(n);
    }
    return ::close(fd) == 0 && ::rename(next.c_str(), path.c_str()) == 0;
}

/// `ask`'s diff, written to a file of its own; why not in what it returns.
[[nodiscard]] GitAnswer diff_of(const GitAsk& ask, const sqterm::Places& places,
                                const std::stop_token& stop) {
    GitAnswer answer{.cwd = ask.cwd, .what = ask.what};
    // status names paths from the repository's top, which may be above cwd.
    const ProgramRan top =
        run_git(places, ask.cwd, {"rev-parse", "--show-toplevel"}, quick_ms, stop);
    const std::string root = top.well() && top.output.ends_with('\n')
                                 ? top.output.substr(0, top.output.size() - 1)
                                 : ask.cwd;
    if (!inside(ask.path)) {
        answer.said = "not a file in this repository: " + ask.path;
        return answer;
    }
    ProgramRan ran;
    if (ask.untracked) {
        // A new file: all of it added. git says 1 when the two differ.
        ran = run_git(places, root, {"diff", "--no-index", "--", "/dev/null", ask.path}, quick_ms,
                      stop);
        ran.status = ran.status == 1 ? 0 : ran.status;
    } else {
        ran = run_git(places, root, {"diff", "HEAD", "--", ask.path}, quick_ms, stop);
        if (!ran.well()) {
            // No commit yet: what is staged, and what is not.
            ran = run_git(places, root, {"diff", "--cached", "--", ask.path}, quick_ms, stop);
            const ProgramRan rest =
                run_git(places, root, {"diff", "--", ask.path}, quick_ms, stop);
            ran.output += rest.output;
            ran.status = ran.status != 0 ? ran.status : rest.status;
        }
    }
    answer.said = std::move(ran.errors);
    if (!ran.well()) {
        return answer;
    }
    answer.file = diff_file(places, ask.path);
    if (ran.output.empty()) {
        ran.output = "No changes in " + ask.path + ".\n";
    }
    if (!write_file(answer.file, ran.output)) {
        answer.said = "the diff could not be written to " + answer.file;
        return answer;
    }
    answer.done = true;
    return answer;
}

/// One ask answered: on a job's thread.
[[nodiscard]] GitAnswer answer_of(const GitAsk& ask, const sqterm::Places& places,
                                  const std::stop_token& stop) {
    ProgramRan ran;
    switch (ask.what) {
        case GitWhat::status: {
            // Each new file named, not its folder: each one's diff can be shown.
            const auto& a = sq::code::git_status_arguments;
            ran = run_git(places, ask.cwd, {a[0], a[1], a[2], a[3], "--untracked-files=all"},
                          quick_ms, stop);
            break;
        }
        case GitWhat::log:
            ran = run_git(places, ask.cwd, {"log", "-n", log_count, sq::code::git_log_format},
                          quick_ms, stop);
            break;
        case GitWhat::diff:
            return diff_of(ask, places, stop);
        case GitWhat::commit:
            if (ask.message.empty()) {
                ran.errors = "a commit needs a message";
                break;
            }
            ran = run_git(places, ask.cwd, {"add", "-A"}, quick_ms, stop);
            if (ran.well()) {
                ran = run_git(places, ask.cwd, {"commit", "-m", ask.message}, commit_ms, stop);
            }
            break;
    }
    return {.cwd = ask.cwd,
            .what = ask.what,
            .done = ran.well(),
            .said = std::move(ran.errors),
            .output = std::move(ran.output)};
}

}  // namespace

std::string_view name_of(GitWhat what) noexcept {
    switch (what) {
        case GitWhat::status:
            return "status";
        case GitWhat::log:
            return "log";
        case GitWhat::diff:
            return "diff";
        case GitWhat::commit:
            return "commit";
    }
    return {};
}

void Git::receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received) {
    std::optional<GitAsk> ask = unpack(received, addresses::git_ask);
    if (!ask) {
        return;
    }
    // One workspace's in order: a status asked after a commit has it.
    const auto turn = sq::messaging::in_order(ask->cwd);
    const bool commit = ask->what == GitWhat::commit;
    auto job = [ask = std::move(*ask), places = places_](const std::stop_token& stop) {
        return answer_of(ask, places, stop);
    };
    const auto told = [](Git& /*me*/, sq::messaging::Telegraph& to, GitAnswer answer) {
        static_cast<void>(to.send(addresses::git_answered, std::move(answer)));
    };
    if (commit) {
        t.work(*this, std::move(job), told, turn, sq::messaging::finish);
    } else {
        asked_.keep(t.work(*this, std::move(job), told, turn));
    }
}

}  // namespace sqide
