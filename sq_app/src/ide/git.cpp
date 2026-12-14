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
import sq.data;
import sq.term;

namespace sqide {

namespace {

/// How long each ask may take, and how much of git's output is kept: a
/// status or a diff of a huge tree is cut, not held whole.
constexpr int quick_ms = 15'000;
constexpr int commit_ms = 60'000;  // a commit's hooks
constexpr std::size_t most_bytes = std::size_t{4} << 20U;
constexpr std::string_view log_count = "50";

/// What one git command did.
struct Ran {
    bool ran = false;  ///< it started (else `said` says why not)
    int status = 0;
    std::string output;
    std::string said;
};

[[nodiscard]] Ran run_git(const std::vector<std::string>& environment, const std::string& cwd,
                          std::initializer_list<std::string_view> arguments, int timeout_ms) {
    const std::vector<std::string_view> args(arguments);
    const std::vector<std::string_view> env(environment.begin(), environment.end());
    Ran ran;
    auto result = sq::term::run_to_end(
        {.program = "git", .arguments = args, .environment = env, .directory = cwd},
        {.timeout_ms = timeout_ms, .most_bytes = most_bytes});
    if (!result.has_value()) {
        ran.said = "git could not be started";
        return ran;
    }
    ran.ran = true;
    ran.status = result->exit.signal != 0 ? 128 + result->exit.signal : result->exit.code;
    ran.output = std::move(result->output);
    ran.said = std::move(result->errors);
    if (result->cut_short) {
        ran.said += ran.said.empty() || ran.said.ends_with('\n') ? "" : "\n";
        ran.said += "(cut short: it took too long or wrote too much)\n";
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

/// One ask answered, as git.state's text: on the worker's thread.
[[nodiscard]] std::string answer(std::string_view request, std::uint64_t id,
                                 const sqterm::Places& places,
                                 const std::vector<std::string>& environment) {
    const auto parsed = sq::data::parse_json(request);
    const auto field = [&parsed](std::string_view name) {
        return parsed.has_value() ? text_of(parsed->find(name)) : std::string();
    };
    const std::string cwd = field("cwd");
    const std::string what = field("what");
    const std::string path = field("path");
    Ran ran;
    std::string file;
    if (cwd.empty()) {
        ran.said = "no workspace to ask git about";
    } else if (what == "status") {
        // Each new file named, not its folder: each one's diff can be shown.
        const auto& a = sq::code::git_status_arguments;
        ran =
            run_git(environment, cwd, {a[0], a[1], a[2], a[3], "--untracked-files=all"}, quick_ms);
    } else if (what == "log") {
        ran =
            run_git(environment, cwd, {"log", "-n", log_count, sq::code::git_log_format}, quick_ms);
    } else if (what == "diff") {
        // status names paths from the repository's top, which may be above cwd.
        const Ran top = run_git(environment, cwd, {"rev-parse", "--show-toplevel"}, quick_ms);
        const std::string root = top.ran && top.status == 0 && top.output.ends_with('\n')
                                     ? top.output.substr(0, top.output.size() - 1)
                                     : cwd;
        if (!inside(path)) {
            ran.said = "not a file in this repository: " + path;
        } else if (field("untracked") == "yes") {
            // A new file: all of it added. git says 1 when the two differ.
            ran = run_git(environment, root, {"diff", "--no-index", "--", "/dev/null", path},
                          quick_ms);
            ran.status = ran.status == 1 ? 0 : ran.status;
        } else {
            ran = run_git(environment, root, {"diff", "HEAD", "--", path}, quick_ms);
            if (ran.ran && ran.status != 0) {
                // No commit yet: what is staged, and what is not.
                Ran staged = run_git(environment, root, {"diff", "--cached", "--", path}, quick_ms);
                const Ran rest = run_git(environment, root, {"diff", "--", path}, quick_ms);
                staged.output += rest.output;
                staged.status = staged.status != 0 ? staged.status : rest.status;
                ran = std::move(staged);
            }
        }
        if (ran.ran && ran.status == 0) {
            file = diff_file(places, path);
            if (ran.output.empty()) {
                ran.output = "No changes in " + path + ".\n";
            }
            if (!write_file(file, ran.output)) {
                ran.said = "the diff could not be written to " + file;
                ran.status = 1;
                file.clear();
            }
            ran.output.clear();  // in the file: not held twice
        }
    } else if (what == "commit") {
        const std::string message = field("message");
        if (message.empty()) {
            ran.said = "a commit needs a message";
        } else {
            ran = run_git(environment, cwd, {"add", "-A"}, quick_ms);
            if (ran.ran && ran.status == 0) {
                ran = run_git(environment, cwd, {"commit", "-m", message}, commit_ms);
            }
        }
    } else {
        ran.said = "git cannot be asked " + what;
    }
    const bool done = ran.ran && ran.status == 0;
    return "{\"id\": " + std::to_string(id) + ", \"cwd\": " + json_string(cwd) +
           ", \"what\": " + json_string(what) + ", \"path\": " + json_string(path) +
           ", \"state\": " + json_string(done ? "done" : "failed") +
           ", \"status\": " + std::to_string(ran.status) + ", \"said\": " + json_string(ran.said) +
           ", \"output\": " + json_string(ran.output) + ", \"file\": " + json_string(file) + "}";
}

void publish(sq::messaging::Telegraph& t, std::string_view text) {
    const std::span<std::byte> room = t.snapshot(addresses::git_state, text.size());
    if (room.size() < text.size()) {
        return;
    }
    std::memcpy(room.data(), text.data(), text.size());
    static_cast<void>(t.publish(addresses::git_state, text.size()));
}

}  // namespace

Git::Git(sqterm::Places places) : places_(std::move(places)), environment_(environment(places_)) {
    environment_.emplace_back("GIT_TERMINAL_PROMPT=0");  // no password asked of no one
    environment_.emplace_back(
        "GIT_OPTIONAL_LOCKS=0");  // a status leaves the index to the terminal's git
}

Git::~Git() {
    if (worker_.joinable()) {
        worker_.join();  // git ends within its limit
    }
    if (done_in_ >= 0) {
        ::close(done_in_);
        ::close(done_out_);
    }
}

void Git::receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received) {
    if (received.telegram.address().name != addresses::git.name()) {
        return;
    }
    std::string request(reinterpret_cast<const char*>(received.data.data()), received.data.size());
    if (worker_.joinable()) {
        next_ = std::move(request);  // after this one: the last asked
        return;
    }
    start(t, std::move(request));
}

void Git::start(sq::messaging::Telegraph& t, std::string request) {
    ++id_;
    const auto parsed = sq::data::parse_json(request);
    const std::string cwd = parsed.has_value() ? text_of(parsed->find("cwd")) : std::string();
    const std::string what = parsed.has_value() ? text_of(parsed->find("what")) : std::string();
    const std::string head = "{\"id\": " + std::to_string(id_) + ", \"cwd\": " + json_string(cwd) +
                             ", \"what\": " + json_string(what) + ", \"state\": ";
    if (done_in_ < 0) {
        std::array<int, 2> ends{-1, -1};
        if (::pipe2(ends.data(), O_CLOEXEC | O_NONBLOCK) != 0) {
            publish(t, head + "\"failed\", \"said\": \"sqIDE: no pipe for git\"}");
            return;
        }
        if (!t.watch(ends[0])) {
            ::close(ends[0]);
            ::close(ends[1]);
            publish(t, head + "\"failed\", \"said\": \"sqIDE: cannot watch git\"}");
            return;
        }
        done_in_ = ends[0];
        done_out_ = ends[1];
    }
    publish(t, head + "\"running\"}");
    worker_ = std::jthread([this, request = std::move(request), id = id_] {
        answer_ = answer(request, id, places_, environment_);
        const char done = 1;
        while (::write(done_out_, &done, 1) < 0 && errno == EINTR) {
        }
    });
}

void Git::readable(sq::messaging::Telegraph& t, int fd) {
    if (fd != done_in_) {
        return;
    }
    std::array<char, 16> drained{};
    while (::read(done_in_, drained.data(), drained.size()) > 0) {
    }
    if (!worker_.joinable()) {
        return;
    }
    worker_.join();  // its answer_ is ours from here
    publish(t, answer_);
    answer_ = std::string();  // not held between asks
    if (!next_.empty()) {
        start(t, std::exchange(next_, std::string()));
    }
}

}  // namespace sqide
