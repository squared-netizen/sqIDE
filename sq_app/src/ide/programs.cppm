// sqIDE: a program from the prefix, run to its end (square, sqpg, git, nvim's
// own client): what the model's parts ask for off their thread, as jobs
// (Telegraph::work). Nothing here starts a thread, and nothing but a job
// calls it: it waits for the program.
//
// This file is sqIDE's own (sqterm has none of it).

export module sqide:programs;

import sqterm;
import std;

export namespace sqide {

/// The environment a command from the prefix needs, "NAME=value" each: the
/// one the Shell gives zsh (HOME, PREFIX, PATH, TMPDIR, ...).
[[nodiscard]] std::vector<std::string> environment(const sqterm::Places& places);

/// What to run, and how.
struct Program {
    std::string_view name;  ///< found on the prefix's PATH ("square")
    std::vector<std::string> arguments = {};
    std::string directory = {};                     ///< where it starts; empty: wherever the app is
    std::vector<std::string> also = {};             ///< more of its environment, NAME=value each
    int most_ms = std::numeric_limits<int>::max();  ///< ended when it takes longer
    std::size_t most_bytes = std::size_t{16} << 20U;
};

/// What it wrote, and how it ended.
struct ProgramRan {
    int status = -1;     ///< its exit status; 127: there is no such program
    std::string output;  ///< its stdout
    std::string errors;  ///< its stderr
    bool cut_short = false;

    [[nodiscard]] bool well() const noexcept { return status == 0; }
    [[nodiscard]] bool missing() const noexcept { return status == 127; }
    /// Its stderr, then its stdout: why it did not do it, a tool's JSON after
    /// its line.
    [[nodiscard]] std::string said() const { return errors + output; }
};

/// Runs it to its end, or until `stop`. A job's thread.
[[nodiscard]] ProgramRan run_program(const sqterm::Places& places, const Program& program,
                                     const std::stop_token& stop = {});

/// What `received` carries, as text.
[[nodiscard]] inline std::string_view words_of(const sq::messaging::Received& received) noexcept {
    return {reinterpret_cast<const char*>(received.data.data()), received.data.size()};
}

/// `text` published as `key`'s latest: a model's answer a screen made later
/// still finds.
void publish_text(sq::messaging::Telegraph& t, const sq::messaging::SnapshotKey& key,
                  std::string_view text);

/// Jobs of which each is wanted, whatever is asked after it: kept here until
/// told, and asked to stop when their model goes.
class Jobs final {
public:
    void keep(sq::messaging::Job job) {
        std::erase_if(jobs_, [](const sq::messaging::Job& one) { return !one.running(); });
        jobs_.push_back(std::move(job));
    }

private:
    std::vector<sq::messaging::Job> jobs_;
};

/// What is asked before the prefix's programs are all there (the Shell
/// unpacks them as the app starts, and says term.ready): kept, and asked then.
class UntilReady final {
public:
    /// Whether it was kept: not ready yet.
    [[nodiscard]] bool hold(sq::messaging::Name name, std::string_view text) {
        if (!ready_) {
            held_.emplace_back(name, text);
        }
        return !ready_;
    }
    /// Ready: each one kept, to `ask`, in the order they came.
    void now(const auto& ask) {
        ready_ = true;
        for (const auto& [name, text] : std::exchange(held_, {})) {
            ask(name, std::string_view(text));
        }
    }

private:
    bool ready_ = false;
    std::vector<std::pair<sq::messaging::Name, std::string>> held_;
};

}  // namespace sqide
