// sqIDE: Code without Vim keys (native_code.cppm).
//
// This file is sqIDE's own (sqterm has none of it).

module;

#include <sys/stat.h>

module sqide;

import sqterm;
import sq.code;
import sq.data;
import sq.files;
import sq.nvim;
import sq.plugin;
import sq.text;
import sq.tool;
import std;

namespace sqide {

namespace {

/// Autosave: this long after the last edit.
constexpr double autosave_after = 2.0;
/// A pause in typing this long asks the server for completions.
constexpr double complete_after = 0.3;
/// The server's completions shown at most, best first.
constexpr std::size_t most_completions = 30;
/// While git answers, looked at this often.
constexpr double git_poll = 0.1;

/// What a file's edits are followed by: its workspace's language server
/// (none: a file it does not take), and its breakpoints, which move with them.
struct Sync {
    sq::code::LspClient* lsp = nullptr;
    std::string workspace;
    std::string path;
};

/// A workspace's debugging, the process's (a rotation keeps it).
struct Debugging {
    /// Each file's breakpoints: 0-based lines, sorted, once each.
    std::map<std::string, std::vector<std::uint32_t>, std::less<>> breakpoints;
    /// Moves on when any of them is set, taken away or moved by an edit.
    std::uint64_t generation = 1;
    /// The program last debugged (absolute; empty: none chosen yet).
    std::string program;
    /// The debugger, while a session is on (ended too: its output kept).
    std::unique_ptr<sq::code::DapClient> dap;
};

std::map<std::string, Debugging> debugging;

/// `lines` (sorted) kept on the code they mark as an edit puts `text` in
/// place of `from`..`to`: those after it move by the lines it adds or
/// takes, those in what it took go to its first line. True when any moved.
bool follow_edit(std::vector<std::uint32_t>& lines, sq::gui::TextPosition from,
                 sq::gui::TextPosition to, std::string_view text) {
    const auto added = static_cast<std::int64_t>(std::ranges::count(text, '\n'));
    const auto taken = static_cast<std::int64_t>(to.line - from.line);
    // A line break put in at a line's start moves that line's code down with it.
    const std::size_t moving_from = from.column == 0 && taken == 0 ? from.line : to.line + 1;
    bool moved = false;
    for (std::uint32_t& line : lines) {
        if (line >= moving_from) {
            if (added != taken) {
                line = static_cast<std::uint32_t>(static_cast<std::int64_t>(line) + added - taken);
                moved = true;
            }
        } else if (line > from.line && line <= to.line) {
            line = static_cast<std::uint32_t>(from.line);
            moved = true;
        }
    }
    if (moved) {
        const auto repeats = std::ranges::unique(lines);
        lines.erase(repeats.begin(), repeats.end());
    }
    return moved;
}

/// How often the open files are looked at on the disk, for a change made
/// outside Code (git, a formatter, another editor).
constexpr double disk_every = 1.0;
/// How long after the view changes the grid view's nvims are asked about:
/// one that took the quit has ended by then.
constexpr double grid_ask_after = 1.0;

/// A file as the disk has it: when it was last written, and its size.
struct Stamp {
    std::int64_t written_ns = 0;  ///< its modification time, in nanoseconds
    std::uintmax_t size = 0;
    bool exists = false;
    bool operator==(const Stamp&) const = default;
};

/// One stat, with nothing made: Code checks its open files' stamps every
/// few seconds (Jesse's log, 2026-12-29: std::filesystem made a path of
/// each, two allocations a check).
[[nodiscard]] Stamp stamp_of(const std::string& path) noexcept {
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) {
        return {};
    }
    return {.written_ns =
                (static_cast<std::int64_t>(st.st_mtim.tv_sec) * 1'000'000'000) + st.st_mtim.tv_nsec,
            .size = static_cast<std::uintmax_t>(st.st_size),
            .exists = true};
}

/// Where `what` is next found at or after `from`, going on past the end
/// from the top; nullopt: nowhere. Within lines (a find has no line break).
[[nodiscard]] std::optional<sq::gui::TextPosition> find_after(const sq::gui::TextModel& model,
                                                              std::string_view what,
                                                              sq::gui::TextPosition from) {
    const std::size_t lines = model.line_count();
    if (what.empty() || lines == 0) {
        return std::nullopt;
    }
    for (std::size_t k = 0; k <= lines; ++k) {
        const std::size_t line = (from.line + k) % lines;
        const std::string_view text = model.line(line);
        const std::size_t start = k == 0 ? std::min(from.column, text.size()) : 0;
        if (const std::size_t at = text.find(what, start); at != std::string_view::npos) {
            return sq::gui::TextPosition{.line = line, .column = at};
        }
    }
    return std::nullopt;
}

/// Where `what` is last found ending at or before `before`, going on back
/// past the top from the end; nullopt: nowhere.
[[nodiscard]] std::optional<sq::gui::TextPosition> find_before(const sq::gui::TextModel& model,
                                                               std::string_view what,
                                                               sq::gui::TextPosition before) {
    const std::size_t lines = model.line_count();
    if (what.empty() || lines == 0) {
        return std::nullopt;
    }
    const std::size_t first = std::min(before.line, lines - 1);
    for (std::size_t k = 0; k <= lines; ++k) {
        const std::size_t line = (first + lines - (k % lines)) % lines;
        std::string_view text = model.line(line);
        if (k == 0) {
            text = text.substr(0, std::min(before.column, text.size()));
        }
        if (const std::size_t at = text.rfind(what); at != std::string_view::npos) {
            return sq::gui::TextPosition{.line = line, .column = at};
        }
    }
    return std::nullopt;
}

/// How often `what` is found, and how many of those start before `at`.
[[nodiscard]] std::pair<std::size_t, std::size_t> count_found(const sq::gui::TextModel& model,
                                                              std::string_view what,
                                                              sq::gui::TextPosition at) {
    std::size_t all = 0;
    std::size_t before = 0;
    for (std::size_t line = 0; !what.empty() && line < model.line_count(); ++line) {
        const std::string_view text = model.line(line);
        for (std::size_t found = text.find(what); found != std::string_view::npos;
             found = text.find(what, found + what.size())) {
            ++all;
            if (sq::gui::TextPosition{.line = line, .column = found} < at) {
                ++before;
            }
        }
    }
    return {all, before};
}

/// A match of a Find's pattern: where it starts and how many bytes it takes
/// (within one line, as a Find with text is).
struct Found {
    sq::gui::TextPosition at;
    std::size_t size = 0;
    sq::text::PatternMatch match;
};

/// Each non-empty match of `pattern` in line `line` of `model`, in order,
/// given to `each` until it says false. A match that runs past the
/// pattern's limits is the error.
template <class Each>
sq::text::PatternResult<void> each_match(const sq::gui::TextModel& model,
                                         const sq::text::Pattern& pattern, std::size_t line,
                                         Each&& each) {
    const std::string_view text = model.line(line);
    for (std::size_t at = 0; at <= text.size();) {
        auto m = pattern.find(text, at);
        if (!m.has_value()) {
            return std::unexpected(m.error());
        }
        if (!m->has_value()) {
            break;
        }
        sq::text::PatternMatch& found = **m;
        if (found.end > found.begin) {
            const Found f{.at = {.line = line, .column = found.begin},
                          .size = found.end - found.begin,
                          .match = std::move(found)};
            if (!each(f)) {
                break;
            }
            at = f.at.column + f.size;
        } else {
            // An empty match: nothing to select; on a character.
            at = found.end +
                 (found.end < text.size() ? sq::text::decode_utf8(text, found.end).second : 1);
        }
    }
    return {};
}

/// The first match at or after `from`, going on past the end from the top.
sq::text::PatternResult<std::optional<Found>> pattern_after(const sq::gui::TextModel& model,
                                                            const sq::text::Pattern& pattern,
                                                            sq::gui::TextPosition from) {
    const std::size_t lines = model.line_count();
    for (std::size_t k = 0; k <= lines && lines > 0; ++k) {
        const std::size_t line = (from.line + k) % lines;
        std::optional<Found> first;
        auto done = each_match(model, pattern, line, [&](const Found& f) {
            if (k == 0 && f.at.column < from.column) {
                return true;  // before where it starts
            }
            first = f;
            return false;
        });
        if (!done.has_value()) {
            return std::unexpected(done.error());
        }
        if (first) {
            return first;
        }
    }
    return std::optional<Found>{};
}

/// The last match starting before `before`, going on back past the top from the end.
sq::text::PatternResult<std::optional<Found>> pattern_before(const sq::gui::TextModel& model,
                                                             const sq::text::Pattern& pattern,
                                                             sq::gui::TextPosition before) {
    const std::size_t lines = model.line_count();
    if (lines == 0) {
        return std::optional<Found>{};
    }
    const std::size_t first = std::min(before.line, lines - 1);
    for (std::size_t k = 0; k <= lines; ++k) {
        const std::size_t line = (first + lines - (k % lines)) % lines;
        std::optional<Found> last;
        auto done = each_match(model, pattern, line, [&](const Found& f) {
            if (k == 0 && f.at.column >= before.column) {
                return false;
            }
            last = f;
            return true;
        });
        if (!done.has_value()) {
            return std::unexpected(done.error());
        }
        if (last) {
            return last;
        }
    }
    return std::optional<Found>{};
}

/// Each match of `pattern` in `model`, with what `with` makes of it, the
/// last first (so the earlier ones' places still hold when made in turn).
sq::text::PatternResult<std::vector<sq::code::TextEdit>> pattern_edits(
    const sq::gui::TextModel& model, const sq::text::Pattern& pattern,
    const sq::text::Replacement& with) {
    std::vector<sq::code::TextEdit> edits;
    for (std::size_t line = 0; line < model.line_count(); ++line) {
        sq::text::PatternResult<void> failed{};
        auto done = each_match(model, pattern, line, [&](const Found& f) {
            sq::code::TextEdit e{.from = f.at, .to = {f.at.line, f.at.column + f.size}, .text = {}};
            if (auto made = with.expand(model.line(line), f.match, e.text); !made.has_value()) {
                failed = std::unexpected(made.error());
                return false;
            }
            edits.push_back(std::move(e));
            return true;
        });
        if (!done.has_value()) {
            return std::unexpected(done.error());
        }
        if (!failed.has_value()) {
            return std::unexpected(failed.error());
        }
    }
    std::ranges::reverse(edits);
    return edits;
}

/// A pattern's or a replacement's error as Find says it: where, then what.
[[nodiscard]] std::string pattern_said(const sq::text::PatternError& error, std::string_view source,
                                       std::string_view kind) {
    const sq::text::TextPlace place = sq::text::text_place(source, error.at);
    return std::string(kind) + " " + std::to_string(place.line) + ":" +
           std::to_string(place.column) + ": " + error.what();
}

/// `text` as Vim's pattern for itself (very nomagic: only a backslash is special),
/// `delimiter` escaped too (0 for none).
[[nodiscard]] std::string vim_pattern(std::string_view text, char delimiter) {
    std::string pattern = "\\V";
    for (const char c : text) {
        if (c == '\\' || (delimiter != 0 && c == delimiter)) {
            pattern += '\\';
        }
        pattern += c;
    }
    return pattern;
}

/// A file open in Code, and where it was left.
struct OpenFile {
    /// Its file, or nvim://<number> for one of nvim's buffers with no file
    /// (a quickfix list, :new, a terminal, a folder): those only with Vim keys.
    std::string path{};
    /// What its tab is called when it has no file ("Quickfix list").
    std::string title{};
    std::unique_ptr<sq::code::EditText> text{};
    /// The file as it was when opened or last saved here.
    Stamp disk{};
    /// Changed on the disk while it had edits here: a save asks first.
    bool disk_changed = false;
    /// The file as the disk has it now, its lines being found: it takes
    /// `text`'s place once they are (the edits had none to lose).
    std::unique_ptr<sq::code::EditText> reloading{};
    /// Its edits to the language server, when it has one (a C or C++ file);
    /// tried once its lines are all found.
    std::unique_ptr<Sync> sync{};
    bool sync_tried = false;
    /// Its text found cut short on the disk (a read met the missing pages):
    /// looked at once, at the next frame, not each frame after.
    bool cut_noticed = false;
    sq::gui::TextPosition caret{};
    float scroll_x = 0.0F;
    float scroll_y = 0.0F;
    /// How deep it is seen (its view): every line, or down to a depth.
    std::size_t depth = sq::code::CodeView::all_depths;
};

/// The most of nvim's completion menu listed (its keys reach the rest).
constexpr std::size_t most_vim_items = 50;

/// The native view's key row's Ctrl, while it is up: held for one key.
sq::gui::ToggleButton* native_ctrl = nullptr;

/// Ctrl held on the key row: true once, then let go.
[[nodiscard]] bool take_native_ctrl() noexcept {
    if (native_ctrl == nullptr || !native_ctrl->checked()) {
        return false;
    }
    native_ctrl->set_checked(false);
    return true;
}

/// The native view, while there is one: a key or text sent to nvim wakes
/// its frames (PipeFrames), for nvim's answer comes on a thread that wakes
/// nothing. Typed text never passes input_capture (the Ui gives it to the
/// focused widget alone), so the sink tells it.
NativeCode* native_awake = nullptr;

/// What the Commands panel asked of Code, for its next act (ask_code).
struct PendingAsk {
    CodeAsk ask = CodeAsk::run;
    std::string line;
    std::optional<std::size_t> pin;
    std::optional<CodeAt> at;
    bool from_home = false;
};
std::optional<PendingAsk> pending_ask;

/// nvim was asked something: the frames that take its answer, from now.
void wake_native() noexcept {
    if (native_awake != nullptr) {
        native_awake->woken();
    }
}

/// Vim keys: what the view sends nvim. Keys, taps and typed text as nvim
/// takes them (NvimMode), but text of more than one character with no
/// modifier held is a paste (the view's Paste, Ctrl+V, a keyboard's clipboard
/// or Paste key): put in whole with nvim_paste, so Vim's mappings,
/// abbreviations and auto-indent leave it as it was, and one undo takes it out.
class VimSink final : public sq::code::KeySink {
public:
    explicit VimSink(sq::code::NvimMode& vim) noexcept : vim_(vim) {}

    bool key(sq::app::Key key, sq::app::KeyModifiers modifiers) override {
        ++keys_;
        wake_native();
        return vim_.key(key, modifiers);
    }
    bool text(std::string_view text, sq::app::KeyModifiers modifiers) override {
        ++keys_;
        wake_native();
        // The key row's Ctrl, held for the next key typed (Ctrl+W, Ctrl+O).
        if (characters(text) == 1 && take_native_ctrl()) {
            modifiers.control = true;
        }
        const bool held = modifiers.control || modifiers.alt || modifiers.meta;
        if (held || characters(text) < 2) {
            return vim_.text(text, modifiers);
        }
        std::string pasted(text);
        std::erase(pasted, '\r');  // the text's line endings are \n
        vim_.client().notify("nvim_paste",
                             {sq::data::JsonValue(std::move(pasted)), sq::data::JsonValue(false),
                              sq::data::JsonValue(std::int64_t{-1})});
        return true;
    }
    void tapped(sq::gui::TextPosition at) override {
        ++keys_;
        wake_native();
        vim_.tapped(at);
    }
    void selected(sq::gui::TextPosition from, sq::gui::TextPosition to) override {
        ++keys_;
        wake_native();
        vim_.selected(from, to);  // nvim's visual mode over what a finger selected
    }
    /// Keys, text and taps sent so far: nvim's message shows until the next.
    [[nodiscard]] std::uint32_t keys() const noexcept { return keys_; }
    /// No keyboard from a tap on help or a list (a link, an entry): nvim says.
    [[nodiscard]] bool keyboard_on_tap() const noexcept override { return vim_.keyboard_on_tap(); }
    bool cut() override { return vim_.cut(); }

private:
    /// UTF-8's characters in `text`: its bytes that start one.
    [[nodiscard]] static std::size_t characters(std::string_view text) noexcept {
        return static_cast<std::size_t>(std::ranges::count_if(
            text, [](char c) { return (static_cast<unsigned char>(c) & 0xC0U) != 0x80U; }));
    }

    sq::code::NvimMode& vim_;
    std::uint32_t keys_ = 0;
};

/// clangd being started on a thread of its own (language_server): what it
/// made, read by the UI thread only once `done` says it is all there.
struct ServerStart {
    std::atomic<bool> done{false};
    std::unique_ptr<sq::code::LspClient> lsp;  ///< none: not installed, or it did not start
    sq::code::BraceStyle braces = sq::code::BraceStyle::attach;
    std::string snippets_folder;
};

/// A workspace's open files, and the one shown. The process's.
struct OpenFiles {
    /// Its language server (clangd), started with its first C or C++ file.
    std::unique_ptr<sq::code::LspClient> lsp;
    /// Its start, while it runs on its thread (language_server, adopt_server).
    std::shared_ptr<ServerStart> starting;
    /// Vim keys: its nvim, the view's text edited by it (over its RPC channel).
    std::unique_ptr<sq::code::NvimMode> vim;
    /// What the view sends `vim` (the view's key sink while Vim keys have it).
    std::unique_ptr<VimSink> vim_sink;
    /// The file nvim was last told to show.
    std::string vim_path;
    /// nvim asked to quit (Vim keys turned off): asked once.
    bool vim_quit_asked = false;
    /// sqIDE's own commands given to this nvim as Ex commands.
    bool commands_given = false;
    /// Save and close with Vim keys: nvim's answer awaited (its id; 0:
    /// none), which of `vim_closing` it could not write. The rest close then.
    std::uint32_t vim_closing_id = 0;
    std::vector<std::string> vim_closing;
    /// :SqCut or :SqCopy with Vim keys: nvim's answer awaited (its id; 0:
    /// none), the text for the clipboard.
    std::uint32_t vim_clip_id = 0;
    bool lsp_tried = false;
    /// The workspace's .clang-format brace style, read when clangd starts.
    sq::code::BraceStyle braces = sq::code::BraceStyle::attach;
    /// Where the person's own snippet forms are (~/.config/sqide/snippets).
    std::string snippets_folder;
    /// Started again after it stopped by itself, since the last by hand.
    int lsp_restarts = 0;
    std::vector<OpenFile> files;
    std::size_t shown = 0;
    /// A line asked for (a problem tapped), 1-based; 0: none.
    std::int64_t line = 0;
};

std::map<std::string, OpenFiles> opened;
std::string shown_workspace;
/// Moves on with each file opened, closed or shown: the widget shows it.
std::uint64_t generation = 1;

[[nodiscard]] OpenFiles* current() {
    const auto at = opened.find(shown_workspace);
    return at == opened.end() ? nullptr : &at->second;
}

[[nodiscard]] OpenFile* shown_file() {
    OpenFiles* files = current();
    return files == nullptr || files->shown >= files->files.size() ? nullptr
                                                                   : &files->files[files->shown];
}

/// How often the language server is checked for having stopped, and how
/// many times it is started again before it is left stopped.
constexpr double server_check_every = 2.0;
constexpr int most_server_restarts = 3;

/// The largest file given to the language server whole (bigger: colours by the lexer only).
constexpr std::size_t most_lsp_bytes = std::size_t{8} << 20U;

/// clangd, from the packages' prefix (llvm-tools), started for a workspace
/// on a thread of its own: started in the frame it took up to 174 ms (a
/// fork, its reader thread, its first messages, the brace style read;
/// Jesse's log, 2026-12-29). Until it is ready its files are kept without
/// it; adopt_server takes it at the frame after it is done.
[[nodiscard]] sq::code::LspClient* language_server(sq::Stage& stage, const std::string& workspace,
                                                   OpenFiles& open) {
    if (open.lsp != nullptr || open.lsp_tried) {
        return open.lsp.get();
    }
    open.lsp_tried = true;
    sq::files::FileSystem* files = stage.files();
    if (files == nullptr) {
        return nullptr;
    }
    using sq::files::FileType;
    sqterm::Places places;
    places.home = files->resolve_platform_path(FileType::Local, "home");
    places.tmp = files->resolve_platform_path(FileType::Local, "usr/tmp");
    places.prefix = files->resolve_platform_path(FileType::Local, "usr");
    auto start = std::make_shared<ServerStart>();
    open.starting = start;
    // Detached, holding its own share: dropped meanwhile (a restart, the
    // workspace closed), the server it made goes with the thread's share.
    std::thread([start, places = std::move(places), workspace] {
        const std::string clangd = places.prefix + "/bin/clangd";
        std::error_code error;
        if (std::filesystem::exists(clangd, error)) {  // else llvm-tools is not installed
            auto lsp = std::make_unique<sq::code::LspClient>();
            sq::code::LspClient::Options options;
            options.program = clangd;
            options.root = workspace;
            options.environment = environment(places);
            // compile_commands.json is the build's (sqmake's, or square intel's).
            options.arguments = {"--compile-commands-dir=build", "--header-insertion=never"};
            // Forms (a for loop, a call's arguments) as snippets, with their stops.
            options.snippets = true;
            if (lsp->start(options).has_value()) {
                // The project's brace style, for the forms put in (Settings may override).
                if (std::ifstream in(std::filesystem::path(workspace) / ".clang-format",
                                     std::ios::binary);
                    in) {
                    const std::string text{std::istreambuf_iterator<char>(in),
                                           std::istreambuf_iterator<char>()};
                    start->braces = sq::code::brace_style_of(text);
                }
                start->snippets_folder = places.home + "/.config/sqide/snippets";
                start->lsp = std::move(lsp);
            }
        }
        start->done.store(true, std::memory_order_release);
    }).detach();
    return nullptr;
}

/// `file` given to its workspace's language server, and its edits after:
/// once its lines are all found (never waited for), a C or C++ file of a
/// size clangd takes.
void sync_file(sq::Stage& stage, const std::string& workspace, OpenFiles& open, OpenFile& file) {
    if (file.sync_tried || !file.text->ready()) {
        return;
    }
    file.sync_tried = true;
    sq::code::LspClient* lsp = nullptr;
    if (sq::code::language_for(file.path) == sq::code::Language::cpp &&
        file.text->file().size() <= most_lsp_bytes && !file.text->modified()) {
        lsp = language_server(stage, workspace, open);
    }
    if (lsp != nullptr) {
        const std::string ext = std::filesystem::path(file.path).extension().string();
        lsp->open(file.path, ext == ".c" ? "c" : "cpp", file.text->file().raw());
    }
    file.sync = std::make_unique<Sync>(Sync{.lsp = lsp, .workspace = workspace, .path = file.path});
    file.text->set_on_edit(
        [](void* context, sq::gui::TextPosition from, sq::gui::TextPosition to,
           std::string_view text) noexcept {
            const auto& sync = *static_cast<Sync*>(context);
            if (sync.lsp != nullptr) {
                sync.lsp->change(sync.path, from, to, text);
            }
            const auto debug = debugging.find(sync.workspace);
            if (debug == debugging.end()) {
                return;
            }
            const auto marks = debug->second.breakpoints.find(sync.path);
            if (marks != debug->second.breakpoints.end() &&
                follow_edit(marks->second, from, to, text)) {
                ++debug->second.generation;
            }
        },
        file.sync.get());
}

/// `file` has a language server following its edits.
[[nodiscard]] bool served(const OpenFile& file) noexcept {
    return file.sync != nullptr && file.sync->lsp != nullptr;
}

/// `file` no longer the language server's (closed, renamed, deleted).
void unsync_file(OpenFile& file) {
    if (file.sync != nullptr) {
        file.text->set_on_edit(nullptr, nullptr);
        if (file.sync->lsp != nullptr) {
            file.sync->lsp->close(file.sync->path);
        }
        file.sync.reset();
    }
    file.sync_tried = false;
}

[[nodiscard]] std::string resolved(const std::string& workspace, const std::string& file) {
    if (file.empty()) {
        return workspace + "/sq_app/src/main.cpp";
    }
    return file.front() == '/' ? file : workspace + "/" + file;
}

[[nodiscard]] std::string base_name(const std::string& path) {
    return path.substr(path.find_last_of('/') + 1);
}

/// What `file`'s tab is called: its file's name, else nvim's title for it.
[[nodiscard]] std::string tab_name(const OpenFile& file) {
    return sq::code::NvimMode::no_file(file.path) ? file.title : base_name(file.path);
}

/// The workspace's nvim, started on `file` (Vim keys): as the terminal-grid
/// Code started it, listening on build/.nvim.sock for Home's problems.
[[nodiscard]] sq::code::NvimMode* vim_for(sq::Stage& stage, const std::string& workspace,
                                          OpenFiles& open, OpenFile& file) {
    if (open.vim != nullptr && open.vim->running()) {
        return open.vim.get();
    }
    sq::files::FileSystem* files = stage.files();
    if (files == nullptr || !file.text->ready()) {
        return nullptr;
    }
    using sq::files::FileType;
    sqterm::Places places;
    places.home = files->resolve_platform_path(FileType::Local, "home");
    places.tmp = files->resolve_platform_path(FileType::Local, "usr/tmp");
    places.prefix = files->resolve_platform_path(FileType::Local, "usr");
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::path(workspace) / "build", error);
    std::filesystem::remove(std::filesystem::path(workspace) / "build/.nvim.sock", error);
    auto vim = std::make_unique<sq::code::NvimMode>();
    sq::code::NvimMode::Options options;
    options.program = places.prefix.empty() ? std::string("nvim") : places.prefix + "/bin/nvim";
    options.environment = environment(places);
    options.directory = workspace;
    // One clangd: sqIDE's own; nvim-sqide starts none of its own here.
    options.arguments = {"--cmd", "let g:sqide_no_lsp = 1", "--listen", "build/.nvim.sock"};
    options.path = file.path;
    if (!vim->start(options, *file.text).has_value()) {
        return nullptr;
    }
    // nvim's edits and writes of the files not shown (:wall, :bufdo, a
    // rename across files) reach their own texts, found as they come.
    vim->set_text_for(
        [](void* context, std::string_view path) noexcept -> sq::code::EditText* {
            for (OpenFile& each : static_cast<OpenFiles*>(context)->files) {
                if (each.path == path) {
                    return each.text.get();
                }
            }
            return nullptr;
        },
        &open);
    // The new sink made before the old one goes, so the view never finds
    // the new at the old one's address and takes it for the one it has.
    auto sink = std::make_unique<VimSink>(*vim);
    open.vim_sink = std::move(sink);
    open.vim = std::move(vim);
    open.vim_path = file.path;
    open.vim_quit_asked = false;
    open.commands_given = false;  // a new nvim: given them again
    open.vim_closing_id = 0;      // the old one's answer will not come
    open.vim_closing.clear();
    open.vim_clip_id = 0;
    return open.vim.get();
}

/// Whether Vim keys have `view`: nvim's buffer is its text, nvim writes it.
[[nodiscard]] bool vim_has(const OpenFiles* files, const sq::code::CodeView& view) noexcept {
    return files != nullptr && files->vim != nullptr && files->vim_sink != nullptr &&
           view.key_sink() == files->vim_sink.get();
}

[[nodiscard]] bool listed(const std::vector<std::string>& paths, const std::string& path) {
    return std::ranges::find(paths, path) != paths.end();
}

/// The open files `keep` says no to, closed (their edits with them). With
/// Vim keys their buffers are wiped too, so a file opened again is the disk's.
void close_where(const std::function<bool(std::size_t)>& keep) {
    OpenFiles* open = current();
    if (open == nullptr) {
        return;
    }
    std::vector<OpenFile> kept;
    std::vector<std::string> closed;
    std::size_t shown = 0;
    for (std::size_t i = 0; i < open->files.size(); ++i) {
        if (keep(i)) {
            if (i <= open->shown) {
                shown = kept.size();
            }
            kept.push_back(std::move(open->files[i]));
        } else {
            unsync_file(open->files[i]);
            closed.push_back(std::move(open->files[i].path));
        }
    }
    if (open->vim != nullptr && !closed.empty()) {
        static_cast<void>(open->vim->close_buffers(closed, false));
        if (listed(closed, open->vim_path)) {
            open->vim_path.clear();  // nvim shows the tab before (its sq_buffer follows)
        }
    }
    open->files = std::move(kept);
    open->shown = std::min(shown, open->files.empty() ? 0 : open->files.size() - 1);
    ++generation;
}

/// nvim's buffers with no file: their tabs closed (Vim keys off, or the
/// nvim that had them gone), when there are any.
void close_no_file() {
    OpenFiles* open = current();
    if (open == nullptr || std::ranges::none_of(open->files, [](const OpenFile& f) {
            return sq::code::NvimMode::no_file(f.path);
        })) {
        return;
    }
    close_where(
        [open](std::size_t i) { return !sq::code::NvimMode::no_file(open->files[i].path); });
}

/// A file renamed or deleted (`to` empty), or a folder it was in, by the
/// file tree or a refactor: its tab follows, or goes when it is gone, the
/// tab shown kept (close_where). nvim's buffers follow as well. `edited`:
/// moved with its text changed (a refactor's), so it is read again as any
/// file changed on the disk is (check_disk), not taken as the same.
void follow_move(const std::string& from, const std::string& to, bool edited) {
    OpenFiles* open = current();
    if (open == nullptr) {
        return;
    }
    const auto under = [&from](const std::string& path) {
        return path == from || path.starts_with(from + "/");
    };
    if (to.empty()) {
        std::vector<std::string> gone;
        for (const OpenFile& file : open->files) {
            if (under(file.path)) {
                gone.push_back(file.path);
            }
        }
        close_where([open, &gone](std::size_t i) { return !listed(gone, open->files[i].path); });
        return;
    }
    for (OpenFile& file : open->files) {
        if (under(file.path)) {
            unsync_file(file);  // opened again under its new name, in act
            file.path = to + file.path.substr(from.size());
            if (!edited) {
                file.disk = stamp_of(file.path);  // moved, not changed
            }
        }
    }
    if (open->vim != nullptr) {
        open->vim->rename_buffers(from, to);
        if (under(open->vim_path)) {
            open->vim_path = to + open->vim_path.substr(from.size());
            for (OpenFile& file : open->files) {
                if (file.path == open->vim_path) {
                    open->vim->follow(file.path, *file.text);
                }
            }
        }
    }
    ++generation;
}

/// One of nvim's buffers with no file (`path`, nvim://<number>) shown in
/// its own tab, opened empty if it had none: nvim sends its lines once it
/// is followed.
void open_no_file(OpenFiles& open, const std::string& path, std::string title) {
    ++generation;
    for (std::size_t i = 0; i < open.files.size(); ++i) {
        if (open.files[i].path == path) {
            open.files[i].title = std::move(title);
            open.shown = i;
            return;
        }
    }
    open.files.push_back({.path = path,
                          .title = std::move(title),
                          .text = std::make_unique<sq::code::EditText>(),
                          .disk = {},
                          .sync = nullptr});
    open.shown = open.files.size() - 1;
    open.line = 0;
}

/// `file`'s edits written (the view's own, without Vim keys). False, and
/// why in `said` for the status line, when they cannot be, or when the file
/// changed on the disk since and `overwrite` does not say to write over that.
[[nodiscard]] bool save_file(OpenFile& file, std::string& said, bool overwrite = false) {
    if (sq::code::NvimMode::no_file(file.path)) {
        return true;  // one of nvim's buffers with no file: nothing to write
    }
    if (file.disk_changed && !overwrite) {
        said = "Not saved: " + base_name(file.path) + " changed on the disk since you opened it";
        return false;
    }
    std::string why;
    if (!file.text->save(file.path, why)) {
        said = "Not saved: " + why;
        std::println(std::cerr, "sqide: {}", why);
        return false;
    }
    file.disk = stamp_of(file.path);
    file.disk_changed = false;
    if (served(file)) {
        file.sync->lsp->saved(file.path);
    }
    return true;
}

}  // namespace

void files_moved(const std::string& from, const std::string& to) {
    follow_move(from, to, false);
}

void quit_nvim_if_saved(sq::nvim::NvimClient& nvim) {
    static constexpr std::string_view lua = R"lua(
for _, buf in ipairs(vim.api.nvim_list_bufs()) do
  if vim.api.nvim_buf_is_loaded(buf) then
    if vim.bo[buf].modified then return end
    if vim.bo[buf].buftype == 'terminal' and vim.fn.jobwait({vim.bo[buf].channel}, 0)[1] == -1 then return end
  end
end
-- The socket given up first, at once: the nvim started next listens there.
for _, address in ipairs(vim.fn.serverlist()) do pcall(vim.fn.serverstop, address) end
pcall(vim.cmd, 'qall')
)lua";
    nvim.notify("nvim_exec_lua",
                {sq::data::JsonValue(lua), sq::data::JsonValue(sq::data::JsonValue::Array{})});
}

void end_nvim(sq::nvim::NvimClient& nvim, bool save) {
    static constexpr std::string_view lua = R"lua(
local save = ...
for _, address in ipairs(vim.fn.serverlist()) do pcall(vim.fn.serverstop, address) end
if save then
  pcall(vim.cmd, 'silent! wall')
  for _, buf in ipairs(vim.api.nvim_list_bufs()) do
    if vim.api.nvim_buf_is_loaded(buf) and vim.bo[buf].modified then return end
  end
end
pcall(vim.cmd, 'qall!')
)lua";
    nvim.notify("nvim_exec_lua",
                {sq::data::JsonValue(lua),
                 sq::data::JsonValue(sq::data::JsonValue::Array{sq::data::JsonValue(save)})});
}

/// Grid view nvims the person chose to keep running: not asked about again
/// (the native view is made again on a rotation).
std::vector<std::string> grid_kept;

/// The language server let go: the files given again, and the server
/// started again, with the next frame's sync_file (when `again`).
void drop_server(OpenFiles& open, bool again) {
    for (OpenFile& file : open.files) {
        unsync_file(file);
    }
    // Ended on a thread of its own: a server slow to go never holds a frame.
    sq::code::LspClient::stop_later(std::move(open.lsp));
    open.starting.reset();  // one being started goes when its thread ends
    open.lsp_tried = !again;
}

/// The language server, once its thread has started it: taken, and the
/// files kept without it given to it (their sync made again this frame).
void adopt_server(OpenFiles& open) {
    if (open.starting == nullptr || !open.starting->done.load(std::memory_order_acquire)) {
        return;
    }
    const std::shared_ptr<ServerStart> start = std::exchange(open.starting, nullptr);
    if (start->lsp == nullptr) {
        return;  // not installed, or it did not start: the lexer's colours only
    }
    open.braces = start->braces;
    open.snippets_folder = std::move(start->snippets_folder);
    open.lsp = std::move(start->lsp);
    for (OpenFile& file : open.files) {
        unsync_file(file);
    }
}

void stop_native_helpers(const std::string& workspace) {
    const auto at = opened.find(workspace);
    if (at == opened.end()) {
        return;
    }
    OpenFiles& open = at->second;
    // The server holds nothing of the person's: its files given again with
    // the next one shown (sync_file).
    drop_server(open, true);
    if (open.vim != nullptr && open.vim->running()) {
        quit_nvim_if_saved(open.vim->client());
    }
}

/// `path` among `open`'s files, mapped and added (not shown) when it is not
/// yet; null when it cannot be read.
[[nodiscard]] OpenFile* load_file(sq::Stage& stage, OpenFiles& open, const std::string& path) {
    for (OpenFile& file : open.files) {
        if (file.path == path) {
            return &file;
        }
    }
    sq::files::FileSystem* files = stage.files();
    if (files == nullptr) {
        return nullptr;
    }
    const Stamp disk = stamp_of(path);
    sq::files::MapResult mapped = files->map(sq::files::FileType::Absolute, path);
    if (!mapped.has_value()) {
        return nullptr;
    }
    open.files.push_back({.path = path,
                          .text = std::make_unique<sq::code::EditText>(
                              std::make_unique<sq::code::MappedText>(std::move(*mapped))),
                          .disk = disk,
                          .sync = nullptr});
    ++generation;
    return &open.files.back();
}

bool open_native_file(sq::Stage& stage, const std::string& workspace, const std::string& file,
                      std::int64_t line) {
    sq::files::FileSystem* files = stage.files();
    if (files == nullptr || workspace.empty()) {
        return false;
    }
    if (!shown_workspace.empty() && shown_workspace != workspace) {
        stop_native_helpers(shown_workspace);  // one workspace's clangd and nvim at a time
    }
    OpenFiles& open = opened[workspace];
    shown_workspace = workspace;
    ++generation;
    if (file.empty() && !open.files.empty()) {
        open.line = line;
        return true;  // as it was left
    }
    const std::string path = resolved(workspace, file);
    for (std::size_t i = 0; i < open.files.size(); ++i) {
        if (open.files[i].path == path) {
            open.shown = i;
            open.line = line;
            return true;
        }
    }
    const Stamp disk = stamp_of(path);  // before the mapping: a change after it is seen
    sq::files::MapResult mapped = files->map(sq::files::FileType::Absolute, path);
    if (!mapped.has_value()) {
        return file.empty() || !open.files.empty();  // none named: Code, with no tab
    }
    open.files.push_back({.path = path,
                          .text = std::make_unique<sq::code::EditText>(
                              std::make_unique<sq::code::MappedText>(std::move(*mapped))),
                          .disk = disk,
                          .sync = nullptr});
    open.shown = open.files.size() - 1;
    open.line = line;
    return true;
}

bool NativeCode::Glyphs::prepare(std::uint16_t pixels) {
    sq::files::FileSystem* files = stage_.files();
    return files != nullptr && glyphs_.prepare(*files, pixels);
}

NativeCode::NativeCode(sq::Stage& stage, float font_units, int percent, GridNvims grid)
    : stage_(stage),
      terminal_glyphs_(sqterm::glyphs()),
      glyphs_(stage, terminal_glyphs_),
      drawers_(stage),
      grid_(std::move(grid)),
      font_units_(font_units),
      font_percent_(percent) {
    if (const sq::preferences::Preferences* kept = sqterm::preferences()) {
        font_generation_ = kept->generation();
    }
    auto view = std::make_unique<sq::code::CodeView>();
    view->set_font_size(font_units_ * static_cast<float>(font_percent_) / 100.0F);
    view->set_on_zoom(
        [](void* context, float size) noexcept {
            auto& self = *static_cast<NativeCode*>(context);
            self.zoom_size_ = size;
            self.zoom_wait_ = 0.0;
        },
        this);
    view->set_on_change(
        [](void* context, sq::code::CodeView& /*view*/) noexcept {
            auto& self = *static_cast<NativeCode*>(context);
            self.idle_ = 0.0;
            self.typed_ = 0.0;
        },
        this);
    view->set_on_diagnostic(
        [](void* context, sq::code::CodeView& /*view*/, std::size_t line) noexcept {
            static_cast<NativeCode*>(context)->show_problems(line);
        },
        this);
    view->set_on_save(
        [](void* context, sq::code::CodeView& /*view*/) noexcept {
            static_cast<NativeCode*>(context)->save();
        },
        this);
    // A tap on a line's number: a breakpoint there, or not.
    view->set_on_gutter(
        [](void* context, sq::code::CodeView& /*view*/, std::size_t line) noexcept {
            static_cast<NativeCode*>(context)->toggle_breakpoint(line);
        },
        this);
    // Alt+l over the ghost text: the best completion put in.
    view->set_on_ghost_taken(
        [](void* context, sq::code::CodeView& /*view*/) noexcept {
            static_cast<NativeCode*>(context)->pick_completion(0);
        },
        this);
    view->set_clipboard(stage_.clipboard());
    view_ = &static_cast<sq::code::CodeView&>(add_actor(std::move(view)));
    auto pane = std::make_unique<sq::gui::MarginContainer>();
    pane->set_visible(false);
    files_pane_ = &static_cast<sq::gui::MarginContainer&>(add_actor(std::move(pane)));
    auto strip = std::make_unique<Scroller>(Scroller::Axis::x);
    tabs_ = &static_cast<Scroller&>(add_actor(std::move(strip)));
    auto list = std::make_unique<CompletionList>();
    list->set_visible(false);
    list->set_on_pick(
        [](void* context, std::size_t index) noexcept {
            static_cast<NativeCode*>(context)->pick_completion(index);
        },
        this);
    completions_ = &static_cast<CompletionList&>(add_actor(std::move(list)));
    // Why a command was refused, a plugin's news: whole and copyable.
    auto status = message_text(stage);
    status->set_visible(false);
    status_ = &static_cast<sq::gui::SelectableText&>(add_actor(std::move(status)));
    auto cmdline = std::make_unique<sq::gui::TextField>();
    cmdline->set_read_only(true);
    cmdline->set_caret_shown(true);
    cmdline->set_clipboard(stage.clipboard());
    cmdline->set_on_paste(&NativeCode::cmdline_pasted, nullptr);
    cmdline->set_visible(false);
    cmdline_ = &static_cast<sq::gui::TextField&>(add_actor(std::move(cmdline)));
    make_symbols();
    make_key_row();
    make_debug_row();
    make_commands();
    // The right drawer: the pins, and Commands at its foot, which opens the
    // Commands pane in the code's place.
    std::vector<std::string> own;
    own.reserve(commands_.size());
    for (const Command& command : commands_) {
        own.push_back(command.name);
    }
    const CommandUse use{
        .run = [this](std::string line) { use_command(std::move(line)); },
        .hold = [this](std::string line, float x, float y,
                       std::optional<std::size_t> pin) { hold_command(line, x, y, pin); }};
    auto commands = std::make_unique<CommandsPane>(stage_, line_, std::move(own), use,
                                                   [this] { show_commands(false); });
    commands->set_visible(false);
    commands_pane_ = &static_cast<CommandsPane&>(add_actor(std::move(commands)));
    auto problems = std::make_unique<Scroller>(Scroller::Axis::y);
    problems->set_visible(false);
    problems_pane_ = &static_cast<Scroller&>(add_actor(std::move(problems)));
    auto health = std::make_unique<Scroller>(Scroller::Axis::y);
    health->set_visible(false);
    health_pane_ = &static_cast<Scroller&>(add_actor(std::move(health)));
    stage_.take_back(&NativeCode::took_back, this);  // the Health tab closes first
    // The right drawer: the open workspace's card alone (Drawers); the
    // Commands panel is the left drawer's, as on every screen (ask_code).
    drawers_.set(screen_items(stage_), std::vector<Item>{});
    // The left drawer: the workspace's files, behind its sqIDE card.
    drawers_.set_left_extra([this](sq::gui::Drawer& drawer) -> std::unique_ptr<sq::gui::Widget> {
        if (shown_workspace.empty()) {
            return nullptr;
        }
        sq::gui::Drawer* made = &drawer;
        return std::make_unique<FileTree>(
            stage_, shown_workspace,
            [this, made](const std::string& path) {
                made->close();
                static_cast<void>(open_native_file(stage_, shown_workspace, path, 0));
            },
            [](const std::string& from, const std::string& to) { follow_move(from, to, false); });
    });
    drawers_.attach(*this);
    native_awake = this;
}

NativeCode::~NativeCode() {
    stage_.take_back(nullptr, nullptr);
    if (!plugin_runs_.empty()) {
        // Code went while a plugin's call was out: its answer is not acted on.
        play_trace(
            std::format("Code: closed with {} plugin call(s) still out; their answers are lost",
                        plugin_runs_.size()));
    }
    for (auto& [ask, worker] : health_asks_) {
        worker.request_stop();  // their programs stopped: the joins are short
    }
    native_ctrl = nullptr;  // the key row goes with this widget
    if (native_awake == this) {
        native_awake = nullptr;
    }
    // Where the shown file was left, for when it is shown again.
    if (OpenFile* file = shown_file(); file != nullptr && view_->text() == file->text.get()) {
        file->caret = view_->caret();
        file->scroll_x = view_->scroll_x();
        file->scroll_y = view_->scroll_y();
    }
    if (sq::gui::Popups* popups = sq::gui::popups_of(*this)) {
        if (tab_menu_ != nullptr) {
            popups->close(*tab_menu_);
        }
        if (depth_menu_ != nullptr) {
            popups->close(*depth_menu_);
        }
        if (unsaved_menu_ != nullptr) {
            popups->close(*unsaved_menu_);
        }
        if (grid_menu_ != nullptr) {
            popups->close(*grid_menu_);
        }
        if (disk_menu_ != nullptr) {
            popups->close(*disk_menu_);
        }
    }
    // As the terminal's: the texture belongs to this activity's context.
    terminal_glyphs_.forget_texture();
}

void NativeCode::make_symbols() {
    auto row = std::make_unique<sq::gui::Table>();
    const sq::gui::Insets gap{.left = 2.0F, .top = 4.0F, .right = 2.0F, .bottom = 4.0F};
    // What each puts in; a pair puts the caret between its halves.
    // Vim keys want Escape, which a phone's keyboard has not: first.
    row->add(std::make_unique<sq::gui::Button>(
                 "Esc", [this] { static_cast<void>(view_->key_down(sq::app::Key::escape)); }))
        .pad(gap);
    const std::array<std::pair<std::string_view, std::string_view>, 8> keys{{
        {"→", "->"},
        {"=", "="},
        {".", "."},
        {"''", "''"},
        {"\"\"", "\"\""},
        {"()", "()"},
        {"{}", "{}"},
        {"[]", "[]"},
    }};
    for (const auto& [label, text] : keys) {
        const bool pair = text.size() == 2 && text != "->";
        row->add(std::make_unique<sq::gui::Button>(std::string(label),
                                                   [this, text = std::string(text), pair] {
                                                       static_cast<void>(view_->text_input(text));
                                                       if (pair) {
                                                           static_cast<void>(
                                                               view_->key_down(sq::app::Key::left));
                                                       }
                                                   }))
            .pad(gap);
    }
    auto strip = std::make_unique<Scroller>(Scroller::Axis::x);
    static_cast<void>(strip->set_content(std::move(row)));
    strip->set_visible(false);
    symbols_ = &static_cast<Scroller&>(add_actor(std::move(strip)));
}

void NativeCode::make_key_row() {
    using sq::app::Key;
    auto row = std::make_unique<sq::gui::Table>();
    const sq::gui::Insets gap{.left = 2.0F, .top = 4.0F, .right = 2.0F, .bottom = 4.0F};
    const auto add = [&](std::unique_ptr<sq::gui::Button> button, std::string_view icon) {
        if (!icon.empty()) {
            if (sq::gui::DrawablePtr drawn = icon_for(&stage_, icon)) {
                button->set_text({});
                button->set_icon(std::move(drawn));
            }
        }
        row->add(std::move(button)).fill().grow_x().pad(gap);
    };
    const auto key = [&](std::string label, Key k, std::string_view icon = {}) {
        add(std::make_unique<sq::gui::Button>(std::move(label), [this, k] { press(k); }), icon);
    };
    key("Esc", Key::escape);
    key("Tab", Key::tab);
    auto ctrl = std::make_unique<sq::gui::ToggleButton>("Ctrl");
    native_ctrl = ctrl.get();
    add(std::move(ctrl), {});
    key("Left", Key::left, "fa-arrow_left");
    key("Down", Key::down, "fa-arrow_down");
    key("Up", Key::up, "fa-arrow_up");
    key("Right", Key::right, "fa-arrow_right");
    add(std::make_unique<sq::gui::Button>(":", [this] { press_colon(); }), {});
    row->set_visible(false);
    key_row_ = &static_cast<sq::gui::Table&>(add_actor(std::move(row)));
}

void NativeCode::press_colon() {
    if (take_native_ctrl()) {
        static_cast<void>(view_->key_text(":", {.control = true}));
    } else {
        static_cast<void>(view_->text_input(":"));
    }
}

void NativeCode::press(sq::app::Key key) {
    sq::app::KeyModifiers modifiers{};
    modifiers.control = take_native_ctrl();
    static_cast<void>(view_->key_down(key, modifiers));
}

void NativeCode::show() {
    OpenFiles* files = current();
    OpenFile* file = shown_file();
    view_->set_text(file != nullptr ? file->text.get() : nullptr);
    view_->set_diagnostics({});
    diagnostics_seen_ = ~std::uint64_t{0};  // this file's, at the next frame
    completions_->set_visible(false);
    if (file == nullptr) {
        return;
    }
    view_->set_language(sq::code::language_for(file->path));
    view_->set_depth(file->depth);
    view_->set_key_sink(nullptr);  // Vim's again once it follows this file (follow_vim)
    view_->set_caret_shape(sq::code::CaretShape::bar);
    if (files->line > 0) {
        view_->set_caret({static_cast<std::size_t>(files->line - 1), 0});
        files->line = 0;
    } else {
        view_->set_scroll(file->scroll_x, file->scroll_y);
        view_->set_caret(file->caret);
    }
}

void NativeCode::save() {
    if (OpenFiles* files = current(); vim_has(files, *view_)) {
        // nvim's buffer is the text: it writes it, and says in the status
        // line when it cannot (a buffer with no file asks for a path).
        said_.clear();
        files->vim->save();
        return;
    }
    OpenFile* file = shown_file();
    if (file == nullptr || !file->text->modified()) {
        return;
    }
    if (file->disk_changed) {
        // Saving would write over the change made outside: asked first, at
        // the next frame (never from inside the key or the tap that saved).
        disk_path_ = file->path;
        ask_disk_ = true;
        return;
    }
    if (save_file(*file, said_)) {
        said_.clear();
    }
}

void NativeCode::follow_server(double delta_seconds) {
    OpenFiles* files = current();
    if (files == nullptr) {
        return;
    }
    if (files->starting != nullptr) {
        adopt_server(*files);
        request_frame_in(0.1);  // looked at again until it is ready
    }
    for (OpenFile& file : files->files) {
        sync_file(stage_, shown_workspace, *files, file);
    }
    if (!pending_edits_.empty()) {
        apply_pending();
    }
    sq::code::LspClient* lsp = files->lsp.get();
    if (lsp == nullptr) {
        return;
    }
    // A server that stopped by itself (a crash, killed for memory): started
    // again, a few times; then left stopped, and said once.
    server_checked_ += delta_seconds;
    if (server_checked_ >= server_check_every) {
        server_checked_ = 0.0;
        if (!lsp->running()) {
            // How it ended and what it said last, read before it goes: the
            // note once said only that it had stopped (Jesse, Dec 29, in
            // player), which nobody could act on.
            const std::string why = lsp->stopped_why();
            const bool again = files->lsp_restarts < most_server_restarts;
            files->lsp_restarts += again ? 1 : 0;
            forget_server();
            drop_server(*files, again);
            if (!again) {
                show_note("Language server stopped",
                          "clangd stopped " + std::to_string(most_server_restarts + 1) +
                              " times, so it is left stopped. :SqRestartServer starts it "
                              "again." +
                              (why.empty() ? std::string() : "\n\nThe last time, " + why));
            }
            return;
        }
    }
    lsp->poll();
    const OpenFile* shown = shown_file();
    if (shown != nullptr && lsp->diagnostics_version() != diagnostics_seen_) {
        diagnostics_seen_ = lsp->diagnostics_version();
        view_->set_diagnostics(lsp->diagnostics(shown->path));
    }
    // A pause in typing a name (or after `.`, `->`, `::`): its completions asked.
    if (typed_ >= 0.0) {
        typed_ += delta_seconds;
        if (typed_ < complete_after) {
            request_frame_in(complete_after - typed_);  // the pause's end, the screen still
        } else {
            typed_ = -1.0;
            // A name begun or a member reached (`app.`): the server asked,
            // what it gave before matched against the word meanwhile.
            if (fill_completions(); completion_asks_ && shown != nullptr && served(*shown)) {
                completion_asked_ = lsp->complete(shown->path, view_->caret());
            }
        }
    }
    if (lsp->completed_id() == completion_asked_ && completion_asked_ != completion_shown_) {
        completion_shown_ = completion_asked_;
        fill_completions();
        if (std::exchange(completion_said_, 0) == completion_shown_ && !completions_->visible() &&
            view_->ghost().empty()) {
            // :SqComplete asked: why nothing shows, rather than nothing.
            const std::string refused = lsp->refused();
            said_ = !refused.empty() ? "clangd: " + refused
                    : lsp->completions().empty()
                        ? "clangd has no completions here"
                        : "clangd's completions don't match \"" + completion_word_ + "\"";
            show_status(said_);
        }
    }
    if (definition_asked_ != 0 && lsp->defined_id() == definition_asked_) {
        definition_asked_ = 0;
        if (const auto& at = lsp->definition()) {
            static_cast<void>(open_native_file(stage_, shown_workspace, at->path,
                                               static_cast<std::int64_t>(at->at.line) + 1));
        }
    }
    const bool formatted = format_asked_ != 0 && lsp->edited_id() == format_asked_;
    const bool renamed = rename_asked_ != 0 && lsp->edited_id() == rename_asked_;
    if (formatted || renamed) {
        format_asked_ = formatted ? 0 : format_asked_;
        rename_asked_ = renamed ? 0 : rename_asked_;
        if (!lsp->refused().empty()) {
            show_note(renamed ? "Not renamed" : "Not formatted", lsp->refused());
        } else if (asked_text_ != nullptr && view_->text() == asked_text_ &&
                   asked_text_->version() != asked_version_) {
            show_note(renamed ? "Not renamed" : "Not formatted",
                      "The file changed while the language server worked on it. Try again.");
        } else if (renamed && lsp->edits().empty()) {
            show_note("Not renamed", "The language server found nothing to rename there.");
        } else {
            apply_edits(lsp->edits());
        }
        asked_text_ = nullptr;
    }
    if (hover_asked_ != 0 && lsp->hovered_id() == hover_asked_) {
        hover_asked_ = 0;
        if (!lsp->refused().empty()) {
            show_note("Info", lsp->refused());
        } else {
            show_note("Info", lsp->hover().empty() ? "Nothing known about what is at the cursor."
                                                   : lsp->hover());
        }
    }
    if (references_asked_ != 0 && lsp->referenced_id() == references_asked_) {
        references_asked_ = 0;
        if (!lsp->refused().empty()) {
            show_note("References", lsp->refused());
        } else {
            show_references();
        }
    }
    if (outline_asked_ != 0 && lsp->outlined_id() == outline_asked_) {
        outline_asked_ = 0;
        if (!lsp->refused().empty()) {
            show_note("Symbols", lsp->refused());
        } else {
            show_outline();
        }
    }
    if (symbols_asked_ != 0 && lsp->found_id() == symbols_asked_) {
        symbols_asked_ = 0;
        if (!lsp->refused().empty()) {
            show_note("Find symbol", lsp->refused());
        } else {
            show_found_symbols();
        }
    }
}

bool NativeCode::server_ready() {
    const OpenFiles* files = current();
    const OpenFile* shown = shown_file();
    if (files != nullptr && files->lsp != nullptr && shown != nullptr && served(*shown)) {
        return true;
    }
    show_note("No language server",
              "This needs clangd (llvm-tools) and a C or C++ file whose lines are all read.");
    return false;
}

void NativeCode::format_file() {
    if (!server_ready()) {
        return;
    }
    OpenFiles* files = current();
    const OpenFile* shown = shown_file();
    asked_text_ = shown->text.get();
    asked_version_ = shown->text->version();
    format_asked_ = files->lsp->format(shown->path, view_->tab_width(), view_->indent_tabs());
}

void NativeCode::ask_rename() {
    const sq::gui::TextModel* model = view_->model();
    if (model == nullptr || !server_ready()) {
        return;
    }
    // The name at the caret, as the field's start.
    rename_at_ = view_->caret();
    const std::string_view line = model->line(rename_at_.line);
    const auto [from, to] = word_at_caret();
    drawers_.close();
    auto sheet = new_sheet("Rename to");
    sheet->body()
        .add(std::make_unique<sq::gui::TextField>(std::string(line.substr(from, to - from))))
        .fill_x()
        .grow_x()
        .pad(4.0F);
    sheet->add_action(rename_action, "Rename");
    sheet->add_close("Cancel");
    show_sheet(std::move(sheet));
}

void NativeCode::show_hover() {
    if (!server_ready()) {
        return;
    }
    hover_asked_ = current()->lsp->hover(shown_file()->path, view_->caret());
}

void NativeCode::find_references() {
    if (!server_ready()) {
        return;
    }
    references_asked_ = current()->lsp->references(shown_file()->path, view_->caret());
}

void NativeCode::find_outline() {
    if (!server_ready()) {
        return;
    }
    outline_asked_ = current()->lsp->outline(shown_file()->path);
}

std::pair<std::size_t, std::size_t> NativeCode::word_at_caret() const {
    const sq::gui::TextModel* model = view_->model();
    if (model == nullptr) {
        return {0, 0};
    }
    const sq::gui::TextPosition at = view_->caret();
    const std::string_view line = model->line(at.line);
    const auto word = [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
    };
    std::size_t from = std::min(at.column, line.size());
    std::size_t to = from;
    while (from > 0 && word(line[from - 1])) {
        --from;
    }
    while (to < line.size() && word(line[to])) {
        ++to;
    }
    return {from, to};
}

void NativeCode::ask_symbol() {
    const sq::gui::TextModel* model = view_->model();
    if (model == nullptr || !server_ready()) {
        return;
    }
    const std::string_view line = model->line(view_->caret().line);
    const auto [from, to] = word_at_caret();
    drawers_.close();
    auto sheet = new_sheet("Find symbol");
    sheet->body()
        .add(std::make_unique<sq::gui::TextField>(std::string(line.substr(from, to - from))))
        .fill_x()
        .grow_x()
        .pad(4.0F);
    sheet->add_action(symbol_action, "Find");
    sheet->add_close("Cancel");
    show_sheet(std::move(sheet));
}

void NativeCode::apply_edits(std::vector<sq::code::LspEdit> edits) {
    OpenFiles* files = current();
    if (files == nullptr || edits.empty()) {
        return;
    }
    // Only the workspace's files are changed (never a system header's).
    const std::string inside = shown_workspace + "/";
    std::size_t outside = 0;
    std::erase_if(edits, [&](const sq::code::LspEdit& edit) {
        const bool out = !edit.path.starts_with(inside);
        outside += out ? 1U : 0U;
        return out;
    });
    if (outside != 0) {
        show_note("Some edits left out", std::to_string(outside) +
                                             " edits were in files outside this workspace, "
                                             "and those files were left as they are.");
    }
    if (edits.empty()) {
        return;
    }
    idle_ = 0.0;  // Autosave's pause, as after typing
    if (vim_has(files, *view_)) {
        // nvim's buffers are the text: each file's edits made there, the
        // last first so the earlier ones' places still hold.
        std::ranges::stable_sort(edits, [](const sq::code::LspEdit& a, const sq::code::LspEdit& b) {
            if (a.path != b.path) {
                return a.path < b.path;
            }
            return b.edit.from < a.edit.from;
        });
        using sq::data::JsonValue;
        JsonValue::Array list;
        for (const sq::code::LspEdit& edit : edits) {
            list.emplace_back(JsonValue::Array{
                JsonValue(edit.path), JsonValue(static_cast<std::int64_t>(edit.edit.from.line)),
                JsonValue(static_cast<std::int64_t>(edit.edit.from.column)),
                JsonValue(static_cast<std::int64_t>(edit.edit.to.line)),
                JsonValue(static_cast<std::int64_t>(edit.edit.to.column)),
                JsonValue(edit.edit.text)});
        }
        static constexpr std::string_view lua = R"(
local failed = 0
for _, e in ipairs(...) do
  local ok = pcall(function()
    local b = vim.fn.bufadd(e[1])
    vim.fn.bufload(b)
    vim.api.nvim_buf_set_text(b, e[2], e[3], e[4], e[5], vim.split(e[6], "
", { plain = true }))
  end)
  if not ok then failed = failed + 1 end
end
if failed > 0 then
  vim.api.nvim_echo({ { failed .. " edits could not be made", "ErrorMsg" } }, true, {})
end)";
        files->vim->client().notify(
            "nvim_exec_lua",
            {JsonValue(lua), JsonValue(JsonValue::Array{JsonValue(std::move(list))})});
        return;
    }
    pending_edits_.insert(pending_edits_.end(), std::make_move_iterator(edits.begin()),
                          std::make_move_iterator(edits.end()));
    apply_pending();
}

void NativeCode::apply_pending() {
    OpenFiles* files = current();
    if (files == nullptr) {
        pending_edits_.clear();
        return;
    }
    std::map<std::string, std::vector<sq::code::TextEdit>> by_file;
    for (sq::code::LspEdit& edit : pending_edits_) {
        by_file[edit.path].push_back(std::move(edit.edit));
    }
    pending_edits_.clear();
    std::vector<std::string> failed;
    for (auto& [path, list] : by_file) {
        OpenFile* file = load_file(stage_, *files, path);
        if (file == nullptr) {
            failed.push_back(base_name(path));
            continue;
        }
        if (!file->text->ready()) {
            for (sq::code::TextEdit& edit : list) {
                pending_edits_.push_back({.path = path, .edit = std::move(edit)});
            }
            continue;
        }
        const bool shown = view_->text() == file->text.get();
        const sq::gui::TextPosition caret = view_->caret();
        if (!file->text->replace_all(list)) {
            failed.push_back(base_name(path));
        } else if (shown) {
            view_->set_caret(file->text->clamp(caret));
        }
    }
    if (!failed.empty()) {
        std::string names;
        for (const std::string& name : failed) {
            names += names.empty() ? name : ", " + name;
        }
        show_note("Some edits not made", "These files could not be changed: " + names + ".");
    }
    if (!pending_edits_.empty()) {
        request_frame_in(0.05);  // their lines still being found
    }
}

void NativeCode::show_note(const std::string& title, const std::string& text) {
    auto sheet = new_sheet(title);
    // Text to read and copy (an error's words, a path), as Home's output:
    // a hold selects, the handles and a tap grow it, Copy copies.
    auto note = std::make_unique<sq::gui::SelectableText>(text);
    note->set_clipboard(stage_.clipboard());
    auto pane = std::make_unique<sq::gui::ScrollPane>();
    static_cast<void>(pane->set_content(std::move(note)));
    sheet->body().add(std::move(pane)).fill_x().grow_x().pad(4.0F);
    show_closable(std::move(sheet));
}

std::string NativeCode::workspace_name(const std::string& path) const {
    const std::string inside = shown_workspace + "/";
    return path.starts_with(inside) ? path.substr(inside.size()) : path;
}

void NativeCode::show_places(const std::string& title, const std::vector<Place>& places,
                             std::size_t total) {
    auto sheet = new_sheet(title);
    auto rows = std::make_unique<sq::gui::Table>();
    for (const Place& place : places) {
        auto button = std::make_unique<sq::gui::Button>(
            place.label, [this, path = place.path, line = place.line] {
                // The sheet goes once this tap is done: what it holds is read until then.
                close_sheet();
                static_cast<void>(open_native_file(stage_, shown_workspace, path,
                                                   static_cast<std::int64_t>(line) + 1));
            });
        rows->add(std::move(button)).fill_x().grow_x().pad(2.0F);
        rows->row();
    }
    if (total > places.size()) {
        rows->add(std::make_unique<sq::gui::Label>("and " + std::to_string(total - places.size()) +
                                                   " more"))
            .fill_x()
            .grow_x()
            .align(sq::gui::Alignment::start);
        rows->row();
    }
    // A long list scrolls inside the sheet (at most most of the screen).
    auto scroll = std::make_unique<sq::gui::ScrollPane>();
    static_cast<void>(scroll->set_content(std::move(rows)));
    sheet->body().add(std::move(scroll)).fill().grow();
    show_closable(std::move(sheet));
}

void NativeCode::show_references() {
    const OpenFiles* files = current();
    if (files == nullptr || files->lsp == nullptr) {
        return;
    }
    const std::vector<sq::code::LspLocation>& found = files->lsp->references();
    if (found.empty()) {
        show_note("References", "No uses found.");
        return;
    }
    std::vector<Place> places;
    places.reserve(std::min(found.size(), most_places));
    for (std::size_t i = 0; i < found.size() && i < most_places; ++i) {
        const sq::code::LspLocation& at = found[i];
        places.push_back({.label = workspace_name(at.path) + ":" + std::to_string(at.at.line + 1),
                          .path = at.path,
                          .line = static_cast<std::uint32_t>(at.at.line)});
    }
    show_places(std::to_string(found.size()) + (found.size() == 1 ? " use" : " uses"), places,
                found.size());
}

void NativeCode::show_outline() {
    const OpenFiles* files = current();
    const OpenFile* shown = shown_file();
    if (files == nullptr || files->lsp == nullptr || shown == nullptr) {
        return;
    }
    const std::vector<sq::code::LspSymbol>& found = files->lsp->outline();
    if (found.empty()) {
        show_note("Symbols", "The language server found no symbols in this file.");
        return;
    }
    // Nested symbols indented under theirs, a few levels at most (a phone's width).
    constexpr std::uint8_t deepest = 6;
    std::vector<Place> places;
    places.reserve(std::min(found.size(), most_places));
    for (std::size_t i = 0; i < found.size() && i < most_places; ++i) {
        const sq::code::LspSymbol& symbol = found[i];
        std::string label(2U * std::min(symbol.depth, deepest), ' ');
        label += symbol.name;
        label += "  ";
        label += sq::code::symbol_kind_name(symbol.kind);
        places.push_back({.label = std::move(label),
                          .path = symbol.place.path,
                          .line = static_cast<std::uint32_t>(symbol.place.at.line)});
    }
    show_places(workspace_name(shown->path) + ": " + std::to_string(found.size()) +
                    (found.size() == 1 ? " symbol" : " symbols"),
                places, found.size());
}

void NativeCode::show_found_symbols() {
    const OpenFiles* files = current();
    if (files == nullptr || files->lsp == nullptr) {
        return;
    }
    const std::vector<sq::code::LspSymbol>& found = files->lsp->found_symbols();
    if (found.empty()) {
        show_note("Find symbol", "No symbol of that name in the workspace.");
        return;
    }
    std::vector<Place> places;
    places.reserve(std::min(found.size(), most_places));
    for (std::size_t i = 0; i < found.size() && i < most_places; ++i) {
        const sq::code::LspSymbol& symbol = found[i];
        std::string label =
            symbol.detail.empty() ? symbol.name : symbol.detail + "::" + symbol.name;
        label += "  ";
        label += sq::code::symbol_kind_name(symbol.kind);
        label += "  ";
        label += workspace_name(symbol.place.path);
        label += ":";
        label += std::to_string(symbol.place.at.line + 1);
        places.push_back({.label = std::move(label),
                          .path = symbol.place.path,
                          .line = static_cast<std::uint32_t>(symbol.place.at.line)});
    }
    show_places(std::to_string(found.size()) + (found.size() == 1 ? " symbol" : " symbols"), places,
                found.size());
}

namespace {

[[nodiscard]] std::string_view severity_name(std::uint8_t severity) {
    return severity == 1 ? "error" : severity == 2 ? "warning" : "note";
}

/// The last run's problems with a place (made absolute), when it ran in
/// `workspace`.
[[nodiscard]] std::vector<sq::code::BuildProblem> build_problems_in(std::string_view run,
                                                                    const std::string& workspace) {
    std::vector<sq::code::BuildProblem> found;
    const auto parsed = sq::data::parse_json(run);  // the runner's snapshot
    if (!parsed.has_value()) {
        return found;
    }
    const std::string cwd = text_of(parsed->find("cwd"));
    if (cwd != workspace && !cwd.starts_with(workspace + "/")) {
        return found;  // another workspace's
    }
    for (sq::code::BuildProblem& p : sq::code::build_problems(text_of(parsed->find("output")))) {
        if (p.path.empty() || p.line == 0) {
            continue;  // a linker's own: nowhere to open
        }
        if (p.path.front() != '/') {
            p.path = cwd + "/" + p.path;
        }
        found.push_back(std::move(p));
    }
    return found;
}

/// Where a refactor's failure is, when sqedit names a place in a recipe
/// file or a grammar ("grammars/cpp.peg:3:7: expected ')'"): the innermost
/// such place, made absolute, and the message after it.
[[nodiscard]] std::optional<sq::code::BuildProblem> refactor_problem(std::string_view said,
                                                                     const std::string& workspace) {
    std::size_t best = std::string_view::npos;
    std::size_t after = 0;  // where the place's ':' after the file name is
    for (const std::string_view end : {std::string_view(".peg:"), std::string_view(".lua:")}) {
        const std::size_t at = said.rfind(end);
        if (at != std::string_view::npos && (best == std::string_view::npos || at > best)) {
            best = at;
            after = at + end.size() - 1;
        }
    }
    if (best == std::string_view::npos) {
        return std::nullopt;
    }
    std::size_t start = best;
    while (start > 0 && said[start - 1] != ' ') {
        --start;
    }
    sq::code::BuildProblem p;
    p.path = std::string(said.substr(start, after - start));
    std::size_t i = after;
    const auto number = [&said, &i]() -> std::uint32_t {
        if (i >= said.size() || said[i] != ':') {
            return 0;
        }
        std::uint32_t n = 0;
        const auto [end, error] =
            std::from_chars(said.data() + i + 1, said.data() + said.size(), n);
        if (error != std::errc{}) {
            return 0;
        }
        i = static_cast<std::size_t>(end - said.data());
        return n;
    };
    p.line = number();
    p.column = number();
    if (p.line == 0) {
        return std::nullopt;
    }
    if (i < said.size() && said[i] == ':') {
        ++i;
    }
    p.message = std::string(said.substr(std::min(said.size(), said.find_first_not_of(' ', i))));
    if (p.path.starts_with("./")) {
        p.path.erase(0, 2);
    }
    if (p.path.front() != '/') {
        p.path = workspace + "/" + p.path;
    }
    return p;
}

}  // namespace

void NativeCode::show_all_problems() {
    if (shown_workspace.empty()) {
        return;
    }
    if (problems_tab_on_) {
        show_problems_tab(true);  // Settings: the list is a tab of its own
        return;
    }
    auto sheet = new_sheet({});
    if (!fill_problems(sheet->body())) {
        show_note("Problems", "None: the last build and clangd found nothing.");
        return;
    }
    show_closable(std::move(sheet));
}

bool NativeCode::fill_problems(sq::gui::Table& into) {
    // clangd's in the same shape as the build's: one list, no surprises.
    std::vector<sq::code::BuildProblem> built;
    auto& t = stage_.telegraph();
    if (const auto shot = t.snapshot(addresses::output)) {
        built = build_problems_in(
            {reinterpret_cast<const char*>(shot->bytes.data()), shot->bytes.size()},
            shown_workspace);
    }
    std::vector<sq::code::BuildProblem> served;
    if (const OpenFiles* files = current(); files != nullptr && files->lsp != nullptr) {
        for (const std::string_view path : files->lsp->diagnosed()) {
            for (const sq::code::LspDiagnostic& d : files->lsp->diagnostics(path)) {
                served.push_back({.path = std::string(path),
                                  .line = static_cast<std::uint32_t>(d.from.line + 1),
                                  .column = static_cast<std::uint32_t>(d.from.column + 1),
                                  .severity = d.severity,
                                  .message = d.message});
            }
        }
    }
    problem_rows_.clear();
    if (built.empty() && served.empty() && refactor_problems_.empty()) {
        return false;
    }
    // A few of each: the rest counted.
    constexpr std::size_t most = 20;
    sq::gui::Table* body = &into;
    const std::string inside = shown_workspace + "/";
    problem_rows_.clear();
    const auto list = [&](const std::vector<sq::code::BuildProblem>& problems,
                          std::string_view from, bool served_here) {
        if (problems.empty()) {
            return;
        }
        std::size_t errors = 0;
        for (const sq::code::BuildProblem& p : problems) {
            errors += p.severity == 1 ? 1 : 0;
        }
        body
            ->add(std::make_unique<sq::gui::Label>(
                std::string(from) + ": " + std::to_string(problems.size()) +
                (problems.size() == 1 ? " problem" : " problems") +
                (errors > 0 ? ", " + std::to_string(errors) + (errors == 1 ? " error" : " errors")
                            : std::string())))
            .fill_x()
            .grow_x()
            .align(sq::gui::Alignment::start);
        body->row();
        const sq::code::LspClient* lsp = current() != nullptr ? current()->lsp.get() : nullptr;
        for (std::size_t i = 0; i < problems.size() && i < most; ++i) {
            const sq::code::BuildProblem& p = problems[i];
            const std::string name =
                p.path.starts_with(inside) ? p.path.substr(inside.size()) : p.path;
            // clangd's with a fix: a "+" ahead, as the gutter marks it.
            bool fixable = false;
            if (served_here && lsp != nullptr) {
                for (const sq::code::LspDiagnostic& d : lsp->diagnostics(p.path)) {
                    fixable = fixable || (d.from.line + 1 == p.line && !d.fixes.empty());
                }
            }
            const std::string place = name + ":" + std::to_string(p.line);
            // Text, wrapped and never cut: a tap on its file and line goes
            // there; a hold selects, and the menu's Copy copies.
            auto text = std::make_unique<sq::gui::SelectableText>(
                place + "  " + std::string(severity_name(p.severity)) + ": " + p.message +
                (fixable ? "  +fix" : ""));
            text->set_clipboard(stage_.clipboard());
            text->set_on_tap(
                [](void* context, sq::gui::SelectableText& tapped, std::size_t offset) noexcept {
                    static_cast<NativeCode*>(context)->problem_tapped(tapped, offset);
                },
                this);
            text->set_on_copy(
                [](void* context, sq::gui::SelectableText& /*text*/,
                   std::string_view /*copied*/) noexcept {
                    static_cast<NativeCode*>(context)->text_copied();
                },
                this);
            problem_rows_.push_back({.text = text.get(),
                                     .path = p.path,
                                     .line = p.line,
                                     .place = place.size(),
                                     .fixable = fixable});
            body->add(std::move(text)).fill_x().grow_x().pad(4.0F);
            body->row();
        }
        if (problems.size() > most) {
            body->add(std::make_unique<sq::gui::Label>(
                          "and " + std::to_string(problems.size() - most) + " more"))
                .fill_x()
                .grow_x()
                .align(sq::gui::Alignment::start);
            body->row();
        }
    };
    list(built, "Last build", false);
    list(served, "clangd", true);
    list(refactor_problems_, "Last refactor", false);
    return true;
}

void NativeCode::show_problems_tab(bool shown) {
    if (shown) {
        show_tree(false);  // one pane in the code's place at a time
        show_commands(false);
        close_health();  // gone, as when a file is shown
        problems_seen_ = ~std::uint64_t{0};  // filled now, as they stand
    }
    problems_shown_ = shown;
    problems_pane_->set_visible(shown);
    view_->set_visible(!shown && !tree_shown_ && !commands_shown_ && !health_shown_);
    tabs_valid_ = false;
    invalidate_layout();
}

void NativeCode::follow_problems_tab() {
    if (!problems_shown_) {
        return;
    }
    // Filled again when clangd's change (a build's or a refactor's come
    // with a tap on the tab).
    const OpenFiles* files = current();
    const std::uint64_t version =
        files != nullptr && files->lsp != nullptr ? files->lsp->diagnostics_version() : 0;
    if (version == problems_seen_) {
        return;
    }
    problems_seen_ = version;
    auto body = std::make_unique<sq::gui::Table>();
    if (!fill_problems(*body)) {
        body->add(
                std::make_unique<sq::gui::Label>("None: the last build and clangd found nothing."))
            .fill_x()
            .grow_x()
            .pad(4.0F);
    }
    static_cast<void>(problems_pane_->set_content(std::move(body)));
    invalidate_layout();
}

void NativeCode::problem_tapped(const sq::gui::SelectableText& text, std::size_t offset) {
    const auto row = std::ranges::find(problem_rows_, &text, &ProblemRow::text);
    if (row == problem_rows_.end()) {
        return;
    }
    const bool on_place = offset <= row->place;
    if (!on_place && !row->fixable) {
        return;  // the text itself: to read and select, not a button
    }
    const std::string path = row->path;
    const std::uint32_t line = row->line;
    if (problems_shown_) {
        show_problems_tab(false);  // the code in its place; the tab stays
    } else {
        close_sheet();  // gone once this tap is done (its rows with it)
        problem_rows_.clear();
    }
    static_cast<void>(
        open_native_file(stage_, shown_workspace, path, static_cast<std::int64_t>(line)));
    if (!on_place) {
        fixes_line_ = line - 1;  // its fixes once the file shows
    }
}

void NativeCode::text_copied() {
    said_ = "Copied";
    show_status(said_);
}

void NativeCode::follow_fixes() {
    const OpenFiles* files = current();
    const OpenFile* shown = shown_file();
    if (files == nullptr || files->lsp == nullptr || shown == nullptr || sheets_.get() != nullptr) {
        return;
    }
    const std::size_t line = view_->caret().line;
    if (fixes_line_ && *fixes_line_ == line) {
        fixes_line_.reset();
        fixes_opened_line_ = line;
        show_problems(line);
        return;
    }
    if (!fixes_open_by_themselves_) {
        return;
    }
    if (fixes_opened_line_ == line) {
        return;  // once a visit: the caret left and came back for another
    }
    fixes_opened_line_.reset();
    for (const sq::code::LspDiagnostic& d : files->lsp->diagnostics(shown->path)) {
        if (d.from.line == line && !d.fixes.empty()) {
            fixes_opened_line_ = line;
            show_problems(line);
            return;
        }
    }
}

std::unique_ptr<sq::gui::Sheet> NativeCode::new_sheet(std::string_view title) {
    auto sheet = std::make_unique<sq::gui::Sheet>();
    sheet->set_title(title);
    sheet->set_on_run(&NativeCode::sheet_ran, this);
    return sheet;
}

void NativeCode::show_sheet(std::unique_ptr<sq::gui::Sheet> sheet) {
    find_said_ = nullptr;  // open_find sets it again for its own
    static_cast<void>(sheets_.open(std::move(sheet), *this));
}

void NativeCode::show_closable(std::unique_ptr<sq::gui::Sheet> sheet) {
    sheet->add_close();
    show_sheet(std::move(sheet));
}

void NativeCode::close_sheet() {
    sheets_.close();
}

void NativeCode::sheet_ran(void* context, sq::gui::Sheet& sheet, std::uint32_t id) {
    auto& self = *static_cast<NativeCode*>(context);
    // The sheet is there until this returns (then gone, unless the action
    // stays): its field is read here; a sheet opened here stays.
    sq::gui::TextField* field = sheet.field();
    const std::string typed = field != nullptr ? field->text() : std::string();
    switch (static_cast<SheetAction>(id)) {
        case preview_replace_action: {
            if (self.replace_what_ == nullptr || self.replace_with_ == nullptr) {
                return;
            }
            std::string what = self.replace_what_->text();
            std::string with = self.replace_with_->text();
            self.replace_what_ = nullptr;
            self.replace_with_ = nullptr;
            self.plan_replace(std::move(what), std::move(with), self.find_pattern_);
            return;
        }
        case apply_replace_action:
            self.apply_replace();
            return;
        case preview_refactor_action:
            if (typed.find_first_not_of(" \t") != std::string::npos) {
                self.refactor(typed);
            }
            return;
        case rename_action: {
            OpenFiles* files = current();
            const OpenFile* shown = shown_file();
            if (typed.empty() || files == nullptr || files->lsp == nullptr || shown == nullptr ||
                !served(*shown)) {
                return;
            }
            self.asked_text_ = shown->text.get();
            self.asked_version_ = shown->text->version();
            self.rename_asked_ = files->lsp->rename(shown->path, self.rename_at_, typed);
            return;
        }
        case symbol_action:
            if (OpenFiles* files = current();
                !typed.empty() && files != nullptr && files->lsp != nullptr) {
                self.symbols_asked_ = files->lsp->find_symbols(typed);
            }
            return;
        case line_action: {
            const sq::gui::TextModel* model = self.view_->model();
            if (model == nullptr) {
                return;
            }
            // Digits only (spaces around them let be); past the end is the last line.
            const std::size_t from = typed.find_first_not_of(' ');
            const std::size_t to = typed.find_last_not_of(' ');
            std::size_t line = 0;
            if (from != std::string::npos) {
                const char* first = typed.data() + from;
                const char* end = typed.data() + to + 1;
                const auto [stop, error] = std::from_chars(first, end, line);
                if (error != std::errc{} || stop != end) {
                    line = 0;
                }
            }
            line = std::min(line, model->line_count());
            if (line != 0 && !self.vim_keys(std::to_string(line) + "G")) {
                self.view_->set_caret({line - 1, 0});
            }
            return;
        }
        case commit_action:
            if (typed.empty()) {
                self.show_note("Not committed", "A commit needs a message.");
                return;
            }
            self.save_all();  // what is shown is committed
            self.ask_git("commit", {}, false, typed);
            return;
        case commit_all_action:
            self.ask_commit();
            return;
        case history_action:
            self.ask_git("log");
            return;
        case breakpoint_action:
            self.toggle_breakpoint(self.problems_line_);
            return;
        case next_action:
        case previous_action:
            if (self.find_said_ != nullptr) {
                self.find_next(typed, id == previous_action, *self.find_said_);
            }
            return;
    }
}

void NativeCode::ask_git(std::string_view what, std::string_view path, bool untracked,
                         std::string_view message) {
    if (shown_workspace.empty()) {
        return;
    }
    drawers_.close();
    auto& t = stage_.telegraph();
    const auto shot = t.snapshot(addresses::git_state);
    git_seen_ = shot ? shot->sequence : 0;
    git_asked_ = std::string(what);
    const std::string request = "{\"cwd\": " + json_string(shown_workspace) +
                                ", \"what\": " + json_string(what) +
                                ", \"path\": " + json_string(path) +
                                ", \"untracked\": " + json_string(untracked ? "yes" : "no") +
                                ", \"message\": " + json_string(message) + "}";
    static_cast<void>(t.do_(addresses::git, std::string_view(request)));
    request_frame_in(git_poll);
}

void NativeCode::follow_git() {
    if (git_asked_.empty()) {
        return;
    }
    const auto wait = [this] {
        show_status("git: " + git_asked_ + "...");  // over nvim's line while it lasts
        request_frame_in(git_poll);
    };
    auto& t = stage_.telegraph();
    const auto shot = t.snapshot(addresses::git_state);
    if (!shot || shot->sequence == git_seen_) {
        wait();
        return;
    }
    git_seen_ = shot->sequence;
    const auto parsed = sq::data::parse_json(
        {reinterpret_cast<const char*>(shot->bytes.data()), shot->bytes.size()});
    if (!parsed.has_value() || text_of(parsed->find("cwd")) != shown_workspace ||
        text_of(parsed->find("what")) != git_asked_ ||
        text_of(parsed->find("state")) == "running") {
        wait();  // another's, or ours not yet
        return;
    }
    const std::string state = text_of(parsed->find("state"));
    const std::string what = std::exchange(git_asked_, std::string());
    show_status(said_);  // the git line away: a save's failure stays
    if (state != "done") {
        std::string said = text_of(parsed->find("said"));
        if (said.empty()) {
            said = "git stopped without saying why.";
        }
        show_note(what == "commit" ? "Not committed" : "Git", said);
        return;
    }
    const std::string output = text_of(parsed->find("output"));
    if (what == "status") {
        show_changes(sq::code::read_git_status(output));
    } else if (what == "log") {
        show_history(sq::code::read_git_log(output));
    } else if (what == "diff") {
        static_cast<void>(
            open_native_file(stage_, shown_workspace, text_of(parsed->find("file")), 1));
    } else if (what == "commit") {
        show_note("Committed", output);
    }
}

namespace {

/// A change in a few words: what became of the file, and whether it is staged.
[[nodiscard]] std::string change_name(const sq::code::GitChange& c) {
    using Kind = sq::code::GitChangeKind;
    if (c.kind == Kind::untracked) {
        return "new";
    }
    if (c.kind == Kind::unmerged) {
        return "conflict";
    }
    if (c.kind == Kind::renamed) {
        return "renamed from " + c.from;
    }
    const char letter = c.unstaged != '.' ? c.unstaged : c.staged;
    const std::string_view word = letter == 'A'   ? "added"
                                  : letter == 'D' ? "deleted"
                                  : letter == 'T' ? "type changed"
                                                  : "changed";
    return std::string(word) + (c.unstaged == '.' ? ", staged" : "");
}

}  // namespace

void NativeCode::show_changes(const sq::code::GitStatus& status) {
    // A sheet shows a few: the rest counted.
    constexpr std::size_t most = 30;
    std::string head =
        status.branch.empty() ? std::string("No branch (detached)") : "On " + status.branch;
    if (status.ahead > 0 || status.behind > 0) {
        head += ", " + std::to_string(status.ahead) + " ahead and " +
                std::to_string(status.behind) + " behind " + status.upstream;
    }
    auto sheet = new_sheet(head);
    sq::gui::Table* body = &sheet->body();
    if (status.changes.empty()) {
        body->add(std::make_unique<sq::gui::Label>("Nothing to commit."))
            .fill_x()
            .grow_x()
            .align(sq::gui::Alignment::start)
            .pad(4.0F);
        body->row();
    }
    for (std::size_t i = 0; i < status.changes.size() && i < most; ++i) {
        const sq::code::GitChange& c = status.changes[i];
        if (c.kind == sq::code::GitChangeKind::ignored) {
            continue;
        }
        body
            ->add(std::make_unique<sq::gui::Button>(
                c.path + "  " + change_name(c),
                [this, path = c.path, untracked = c.kind == sq::code::GitChangeKind::untracked] {
                    close_sheet();  // gone once this tap is done
                    ask_git("diff", path, untracked);
                }))
            .fill_x()
            .grow_x()
            .pad(2.0F);
        body->row();
    }
    if (status.changes.size() > most) {
        body->add(std::make_unique<sq::gui::Label>(
                      "and " + std::to_string(status.changes.size() - most) + " more"))
            .fill_x()
            .grow_x()
            .align(sq::gui::Alignment::start);
        body->row();
    }
    if (!status.changes.empty()) {
        sheet->add_action(commit_all_action, "Commit all");
    }
    sheet->add_action(history_action, "History");
    show_closable(std::move(sheet));
}

void NativeCode::show_history(const std::vector<sq::code::GitCommit>& commits) {
    if (commits.empty()) {
        show_note("History", "No commits yet.");
        return;
    }
    constexpr std::size_t longest = 72;  // characters of a subject
    auto sheet = new_sheet("The last " + std::to_string(commits.size()) +
                           (commits.size() == 1 ? " commit" : " commits"));
    sq::gui::Table* body = &sheet->body();
    for (const sq::code::GitCommit& c : commits) {
        const std::chrono::sys_days day = std::chrono::floor<std::chrono::days>(
            std::chrono::sys_seconds{std::chrono::seconds{c.time}});
        std::string subject = sq::gui::shortened(c.subject, longest);
        const std::chrono::year_month_day date{day};
        auto label = std::make_unique<sq::gui::Label>(
            c.short_hash + "  " + subject + "\n" + c.author + ", " +
            std::format("{:04}-{:02}-{:02}", static_cast<int>(date.year()),
                        static_cast<unsigned>(date.month()), static_cast<unsigned>(date.day())));
        label->set_overflow(sq::gui::TextOverflow::wrap);
        body->add(std::move(label)).fill_x().grow_x().pad(4.0F);
        body->row();
    }
    show_closable(std::move(sheet));
}

void NativeCode::ask_commit() {
    if (shown_workspace.empty()) {
        return;
    }
    drawers_.close();
    auto sheet = new_sheet("Commit all changes, with the message");
    sheet->body().add(std::make_unique<sq::gui::TextField>()).fill_x().grow_x().pad(4.0F);
    sheet->add_action(commit_action, "Commit");
    sheet->add_close("Cancel");
    show_sheet(std::move(sheet));
}

void NativeCode::follow_vim_edits() {
    const sq::code::EditText* text = view_->text();
    if (text == nullptr || !vim_has(current(), *view_)) {
        vim_text_ = nullptr;
        return;
    }
    const std::uint64_t version = text->version();
    const bool typing = view_->caret_shape() == sq::code::CaretShape::bar;
    if (!typing && completions_->visible()) {
        // Out of Insert mode: no list to pick from.
        completions_->set_visible(false);
        completion_word_.clear();
        typed_ = -1.0;
        invalidate_layout();
    }
    if (text != vim_text_) {
        // Another file shown, or Vim keys just on: nothing edited yet.
        vim_text_ = text;
        vim_version_ = version;
        return;
    }
    if (version == vim_version_) {
        return;
    }
    vim_version_ = version;
    idle_ = 0.0;
    if (typing) {
        typed_ = 0.0;
    }
}

bool NativeCode::vim_keys(std::string_view keys) {
    OpenFiles* files = current();
    if (!vim_has(files, *view_)) {
        return false;
    }
    // From normal mode, whatever mode nvim was in: its cursor and selection
    // are the view's, so the move is nvim's.
    files->vim->client().input("<C-\\><C-n>" + std::string(keys));
    return true;
}

void NativeCode::clip(bool cut) {
    OpenFiles* files = current();
    if (!vim_has(files, *view_)) {
        static_cast<void>(cut ? view_->cut() : view_->copy());
        return;
    }
    // Visual mode's selection, the last one as Vim's commands take it (:SqCut
    // typed after ':' has left visual mode): nvim's own delete or yank, its
    // register's text then the clipboard's. Nothing when none was made.
    static constexpr std::string_view lua = R"lua(
local cut = ...
if vim.fn.mode():find('^[vV\22]') then vim.cmd('normal! \27') end
if vim.fn.line("'<") == 0 then return vim.NIL end
vim.cmd('silent normal! gv' .. (cut and 'd' or 'y'))
return vim.fn.getreg('"')
)lua";
    files->vim_clip_id =
        files->vim->evaluate(lua, sq::data::JsonValue::Array{sq::data::JsonValue(cut)});
}

void NativeCode::undo(bool redo) {
    if (OpenFiles* files = current(); vim_has(files, *view_)) {
        files->vim->command(redo ? "redo" : "undo");  // nvim's undo: the text is its
        return;
    }
    static_cast<void>(redo ? view_->redo() : view_->undo());
}

void NativeCode::follow_vim() {
    OpenFiles* files = current();
    OpenFile* file = shown_file();
    if (files != nullptr && !vim_on_) {
        close_no_file();  // nvim's own: they go with Vim keys
        file = shown_file();
    }
    if (files == nullptr || file == nullptr || !vim_on_) {
        if (view_->key_sink() != nullptr) {
            view_->set_key_sink(nullptr);
            view_->set_caret_shape(sq::code::CaretShape::bar);
        }
        if (files != nullptr && files->vim != nullptr && !files->vim_quit_asked && !vim_on_ &&
            files->vim->running()) {
            // Vim keys off: nvim is not needed (it stays if anything in it is unsaved).
            files->vim_quit_asked = true;
            quit_nvim_if_saved(files->vim->client());
        }
        show_status(said_);  // a save that failed, else nothing
        return;
    }
    if (sq::code::NvimMode::no_file(file->path) &&
        (files->vim == nullptr || !files->vim->running())) {
        close_no_file();  // the nvim whose buffers they were is gone
        return;
    }
    sq::code::NvimMode* vim = vim_for(stage_, shown_workspace, *files, *file);
    if (vim == nullptr) {
        show_status(said_);
        return;  // its lines not all found yet, or nvim would not start
    }
    if (VimSink* sink = files->vim_sink.get(); view_->key_sink() != sink) {
        // nvim shows the file the tab shows, and its edits are mirrored there.
        if (files->vim_path != file->path) {
            vim->show(file->path);  // a file edited, or a buffer with no file shown
            files->vim_path = file->path;
        }
        vim->follow(file->path, *file->text);
        view_->set_key_sink(sink);
    }
    if (!files->commands_given) {
        // sqIDE's own commands as nvim's (`:SqBuild`): after ':' in the
        // code, in the Commands sheet and in a pin alike.
        std::vector<sq::code::NvimCommand> given;
        given.reserve(commands_.size());
        for (const Command& c : commands_) {
            given.push_back(
                {.name = c.name, .takes_args = static_cast<bool>(c.with_args), .first = c.first});
        }
        vim->define_commands(std::move(given));
        // A form's stops (vim.snippet): Alt+l to the next, Alt+h back (Jesse,
        // 2026-12-20); the keys pass on as they were when no form is open.
        static constexpr std::string_view snippet_keys = R"lua(
local function jump(direction, key)
  return function()
    if vim.snippet and vim.snippet.active({ direction = direction }) then
      return '<cmd>lua vim.snippet.jump(' .. direction .. ')<cr>'
    end
    return key
  end
end
vim.keymap.set({ 'i', 's' }, '<M-l>', jump(1, '<M-l>'), { expr = true })
vim.keymap.set({ 'i', 's' }, '<M-h>', jump(-1, '<M-h>'), { expr = true })
)lua";
        vim->client().notify("nvim_exec_lua", {sq::data::JsonValue(snippet_keys),
                                               sq::data::JsonValue(sq::data::JsonValue::Array{})});
        files->commands_given = true;
    }
    vim->poll(*view_);
    // What a command printed in more than a line (:ls, :registers, :!make):
    // whole in a sheet, as the status line cannot show it.
    if (output_vim_ != vim || output_seen_ != vim->output_version()) {
        const bool same = output_vim_ == vim;
        output_vim_ = vim;
        output_seen_ = vim->output_version();
        if (same && !vim->output().empty()) {
            show_note("Output", std::string(vim->output()));
        }
    }
    for (const sq::code::NvimCommandRun& ran : vim->take_commands()) {
        static_cast<void>(run_command(ran.name, ran.args));
    }
    // A file nvim wrote (:w, :wall, a close that saves) is as the disk has
    // it, not changed outside.
    for (const std::string& written : vim->take_written()) {
        for (OpenFile& each : files->files) {
            if (each.path == written) {
                each.disk = stamp_of(each.path);
                each.disk_changed = false;
            }
        }
    }
    if (files->vim_closing_id != 0) {
        if (const std::optional<sq::data::JsonValue> stayed = vim->answer(files->vim_closing_id)) {
            // Saved and closed: each nvim wrote goes; one it could not stays
            // open, its edits with it, why in nvim's message.
            std::vector<std::string> closing = std::exchange(files->vim_closing, {});
            files->vim_closing_id = 0;
            if (const sq::data::JsonValue::Array* left = stayed->array_if()) {
                for (const sq::data::JsonValue& path : *left) {
                    if (const std::string* name = path.string_if()) {
                        std::erase(closing, *name);
                    }
                }
            }
            close_where([files, &closing](std::size_t i) {
                return !listed(closing, files->files[i].path);
            });
            return;  // `file` may be gone: the tabs are shown anew next frame
        }
    }
    if (files->vim_clip_id != 0) {
        if (const std::optional<sq::data::JsonValue> clipped = vim->answer(files->vim_clip_id)) {
            files->vim_clip_id = 0;
            sq::app::ClipboardService* clip = stage_.clipboard();
            if (const std::string* text = clipped->string_if();
                text != nullptr && clip != nullptr) {
                static_cast<void>(clip->set_text(*text));
            } else {
                said_ = "Nothing selected: select it in visual mode (v), then cut or copy";
                show_status(said_);
            }
        }
    }
    if (std::optional<sq::code::NvimMode::Shown> other = vim->switched()) {
        // `:e`, a tag jump: that file's tab (opened if it was not). A buffer
        // with no file (:copen, :new, :terminal, a folder) gets one of its own.
        files->vim_path = other->path;
        if (sq::code::NvimMode::no_file(other->path)) {
            open_no_file(*files, other->path, std::move(other->title));
        } else {
            static_cast<void>(open_native_file(stage_, shown_workspace, other->path, 0));
        }
    }
    // Buffers with no file wiped in nvim (:bwipeout, :cclose of a location
    // list), and any buffer left with :q (no splits: :q shows the buffer
    // before): their tabs close.
    if (std::vector<std::string> gone = vim->take_gone(); !gone.empty()) {
        close_where([files, &gone](std::size_t i) { return !listed(gone, files->files[i].path); });
        if (listed(gone, files->vim_path)) {
            files->vim_path.clear();
        }
    }
    // The status line: what is typed after `:`, else the last message, else
    // the mode's. Built only when one of them moved (or another line took
    // its place: show_status forgets it then).
    const sq::nvim::NvimGrid& grid = vim->grid();
    // A message shows until the next key, text or tap after it (nvim keeps
    // E490 and the like until something writes over them); one that waits
    // for Enter stays.
    const std::uint32_t keys = files->vim_sink != nullptr ? files->vim_sink->keys() : 0;
    if (status_messages_ != grid.messages_version()) {
        message_keys_ = keys;
    }
    if (status_vim_ == vim && status_cmdline_ == grid.cmdline_version() &&
        status_messages_ == grid.messages_version() && status_said_ == said_ &&
        status_keys_ == keys) {
        return;
    }
    status_keys_ = keys;
    status_cmdline_ = grid.cmdline_version();
    status_messages_ = grid.messages_version();
    status_said_ = said_;
    std::string said;
    const sq::nvim::NvimCmdline& cmdline = grid.cmdline();
    if (cmdline.shown) {
        // In a field of its own: nvim's cursor shown, selectable and copyable.
        const std::string line =
            cmdline.first + cmdline.prompt +
            std::string(static_cast<std::size_t>(std::max<std::int64_t>(cmdline.indent, 0)), ' ') +
            cmdline.text;
        const std::size_t cursor =
            line.size() - cmdline.text.size() + std::min(cmdline.cursor, cmdline.text.size());
        show_status({});
        if (line != cmdline_->text() || !cmdline_->visible()) {
            cmdline_->set_text(line);
            cmdline_->set_visible(true);
            invalidate_layout();
        }
        if (!cmdline_->has_selection()) {
            cmdline_->set_cursor(cursor);
        }
        status_vim_ = vim;
        return;
    }
    if (cmdline_->visible()) {
        cmdline_->set_visible(false);
        invalidate_layout();
    }
    if (!grid.messages().empty() &&
        (keys == message_keys_ || grid.messages().back().kind == "return_prompt")) {
        said = grid.messages().back().text;
    } else if (!said_.empty()) {
        said = said_;  // a save of the view's own that failed (a close's)
    } else {
        said = std::string(grid.showmode());
    }
    show_status(said);
    status_vim_ = vim;  // after show_status, which forgets it
}

void NativeCode::cmdline_pasted(void* /*context*/, sq::gui::TextField& /*field*/,
                                std::string_view text) {
    OpenFiles* files = current();
    if (files == nullptr || files->vim == nullptr || text.empty()) {
        return;
    }
    // One line: a line break would run the command half typed.
    std::string line(text);
    std::ranges::replace(line, '\n', ' ');
    std::erase(line, '\r');
    static_cast<void>(files->vim->text(line, {}));
}

void NativeCode::show_status(const std::string& said) {
    status_vim_ = nullptr;  // another line, maybe: nvim's is built again next
    if (cmdline_->visible()) {
        cmdline_->set_visible(false);  // nvim's command line shows again if still open
        invalidate_layout();
    }
    if (said != status_->text() || said.empty() == status_->visible()) {
        set_message(*status_, said);
        status_->set_visible(!said.empty());
        invalidate_layout();
    }
}

void NativeCode::forget_server() {
    // Its answers' ids start again from the new one's.
    completion_asked_ = 0;
    completion_shown_ = 0;
    definition_asked_ = 0;
    format_asked_ = 0;
    rename_asked_ = 0;
    hover_asked_ = 0;
    references_asked_ = 0;
    outline_asked_ = 0;
    symbols_asked_ = 0;
    typed_ = -1.0;
    view_->set_diagnostics({});
    diagnostics_seen_ = ~std::uint64_t{0};
    if (!vim_popup_shown_ && completions_->visible()) {
        completions_->set_visible(false);
        invalidate_layout();
    }
}

void NativeCode::restart_server() {
    OpenFiles* files = current();
    if (files == nullptr) {
        return;
    }
    files->lsp_restarts = 0;
    forget_server();
    drop_server(*files, true);
}

void NativeCode::follow_vim_popup() {
    OpenFiles* files = current();
    const sq::nvim::NvimPopup* popup =
        files != nullptr && vim_has(files, *view_) ? &files->vim->grid().popup() : nullptr;
    if (popup == nullptr || !popup->shown) {
        if (vim_popup_shown_) {
            vim_popup_shown_ = false;
            completions_->set_visible(false);
            invalidate_layout();
        }
        return;
    }
    const std::uint32_t version = files->vim->grid().popup_version();
    if (vim_popup_shown_ && version == vim_popup_seen_) {
        return;
    }
    vim_popup_seen_ = version;
    // nvim's own list in place of the server's: what its keys move through
    // (Ctrl-N, Ctrl-P), the chosen one checked.
    vim_popup_shown_ = true;
    typed_ = -1.0;
    completion_word_.clear();
    completion_inserts_.clear();
    std::vector<CompletionList::Item> items;
    const std::size_t count = std::min(popup->items.size(), most_vim_items);
    items.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const sq::nvim::NvimPopupItem& item = popup->items[i];
        std::string detail = item.kind;
        if (!item.menu.empty()) {
            detail += (detail.empty() ? "" : "  ") + item.menu;
        }
        items.push_back({.label = item.word, .detail = std::move(detail)});
    }
    completions_->set_items(std::move(items));
    if (popup->selected >= 0 && static_cast<std::size_t>(popup->selected) < count) {
        completions_->set_chosen(static_cast<std::size_t>(popup->selected));
    }
    completions_->set_visible(count > 0);
    invalidate_layout();
}

void NativeCode::fill_completions() {
    completion_asks_ = false;
    if (vim_popup_shown_) {
        return;  // nvim's own menu is up: the server's list waits for it to close
    }
    // The name being typed, the word before the caret; after `.`, `->` or
    // `::`, an empty one (every member). With Vim keys, only in Insert mode:
    // other modes' keys are commands.
    const sq::gui::TextPosition caret = view_->caret();
    const sq::gui::TextModel* model = view_->model();
    const bool vim_typing =
        !vim_has(current(), *view_) || view_->caret_shape() == sq::code::CaretShape::bar;
    sq::code::CompletionContext context;
    if (model != nullptr && view_->editable() && !view_->has_selection() && vim_typing) {
        context = sq::code::completion_context(model->line(caret.line).substr(0, caret.column));
    }
    completion_word_ = std::string(context.word);
    completion_asks_ = context.asks();
    const OpenFiles* files = current();
    const sq::code::LspClient* lsp = files != nullptr ? files->lsp.get() : nullptr;
    std::vector<CompletionList::Item> items;
    std::vector<std::string> inserts;
    std::vector<bool> forms;
    // The person's own forms first (~/.config/sqide/snippets), for a word
    // begun: read once, again only when the file changed.
    if (const OpenFile* shown = shown_file(); files != nullptr && shown != nullptr &&
                                              !files->snippets_folder.empty() &&
                                              context.word.size() >= 2 && served(*shown)) {
        const std::string_view language =
            std::filesystem::path(shown->path).extension() == ".c" ? "c" : "cpp";
        for (const sq::code::SnippetForm& form : user_forms(files->snippets_folder, language)) {
            if (items.size() == most_completions) {
                break;
            }
            if (sq::code::completion_matches(context.word, form.prefix)) {
                items.push_back({.label = form.prefix,
                                 .detail = form.description.empty() ? form.name : form.description,
                                 .form = true});
                inserts.push_back(form.body);
                forms.push_back(true);
            }
        }
    }
    if (lsp != nullptr && context.wanted() && lsp->completed_id() == completion_shown_) {
        for (const sq::code::LspCompletion& item : lsp->completions()) {
            // In clangd's rank; what was typed since it answered matched as
            // clangd matches (any case, in order, from the start).
            if (items.size() == most_completions) {
                break;
            }
            if (sq::code::completion_matches(context.word, item.matched())) {
                items.push_back({.label = item.label, .detail = item.detail, .form = item.snippet});
                inserts.push_back(item.insert);
                forms.push_back(item.snippet);
            }
        }
    }
    if (completion_ghost_) {
        // No list: the best item's rest, faint after the caret.
        if (!inserts.empty()) {
            // A form shows its first line (Jesse, 2026-12-20: "i like it").
            show_ghost(forms.front()
                           ? std::string(sq::code::parse_snippet(inserts.front()).first_line())
                           : inserts.front(),
                       context.word);
            completion_inserts_ = std::move(inserts);
            completion_forms_ = std::move(forms);
            completion_typed_ = context.word.size();
        } else if (!view_->ghost().empty()) {
            view_->set_ghost({});
        }
        if (completions_->visible()) {
            completions_->set_visible(false);
        }
        invalidate_layout();
        return;
    }
    const bool shown = !items.empty();
    if (shown) {
        completion_inserts_ = std::move(inserts);
        completion_forms_ = std::move(forms);
        completion_typed_ = context.word.size();
        completions_->set_items(std::move(items));
    }
    if (shown != completions_->visible()) {
        completions_->set_visible(shown);
    }
    invalidate_layout();
}

void NativeCode::show_ghost(const std::string& insert, std::string_view word) {
    // Only at a line's end, and only what follows the word as typed: the
    // rest of a name clangd matched in another case, or out of order, would
    // not read as what Alt+l puts in.
    const sq::gui::TextPosition caret = view_->caret();
    const sq::gui::TextModel* model = view_->model();
    const sq::code::EditText* text = view_->text();
    std::string rest;
    if (model != nullptr && text != nullptr && caret.column == model->line(caret.line).size() &&
        insert.size() > word.size() && insert.starts_with(word)) {
        rest = insert.substr(word.size());
        ghost_caret_ = caret;
        ghost_version_ = text->version();
    }
    view_->set_ghost(std::move(rest));
}

void NativeCode::follow_ghost() {
    if (view_->ghost().empty()) {
        return;
    }
    const sq::code::EditText* text = view_->text();
    const bool typing =
        !vim_has(current(), *view_) || view_->caret_shape() == sq::code::CaretShape::bar;
    if (!completion_ghost_ || !typing || text == nullptr || text->version() != ghost_version_ ||
        !(view_->caret() == ghost_caret_)) {
        view_->set_ghost({});
    }
}

void NativeCode::pick_completion(std::size_t index) {
    if (vim_popup_shown_) {
        // Put in and the menu closed, as Ctrl-Y on that item.
        if (OpenFiles* open = current(); open != nullptr && open->vim != nullptr) {
            open->vim->client().select_popup_item(static_cast<std::int64_t>(index), true, true);
        }
        return;
    }
    if (index >= completion_inserts_.size()) {
        return;
    }
    const std::string insert = completion_inserts_[index];
    const std::size_t typed = completion_typed_;
    if (index < completion_forms_.size() && completion_forms_[index]) {
        put_form(insert, typed);
    } else if (OpenFiles* files = current(); vim_has(files, *view_)) {
        // The word typed so far replaced by the whole: with Vim keys,
        // backspaced and typed in Insert mode.
        if (view_->caret_shape() == sq::code::CaretShape::bar) {
            std::string keys;
            for (std::size_t i = 0; i < typed; ++i) {
                keys += "<BS>";
            }
            files->vim->client().input(keys + sq::nvim::text_keys(insert));
        }
    } else {
        const sq::gui::TextPosition at = view_->caret();
        view_->select({at.line, at.column - std::min(typed, at.column)}, at);
        view_->insert(insert);
    }
    typed_ = -1.0;
    completion_word_.clear();
    completions_->set_visible(false);
    view_->set_ghost({});
    invalidate_layout();
}

sq::code::SnippetShape NativeCode::snippet_shape() const {
    sq::code::SnippetShape shape;
    const OpenFiles* files = current();
    shape.braces = snippet_braces_ == 1   ? sq::code::BraceStyle::attach
                   : snippet_braces_ == 2 ? sq::code::BraceStyle::allman
                   : files != nullptr     ? files->braces
                                          : sq::code::BraceStyle::attach;
    shape.indent = view_->indent_tabs() ? std::string("\t") : std::string(view_->tab_width(), ' ');
    return shape;
}

const std::vector<sq::code::SnippetForm>& NativeCode::user_forms(const std::string& folder,
                                                                 std::string_view language) {
    UserForms& kept = user_forms_[std::string(language)];
    const std::filesystem::path file =
        std::filesystem::path(folder) / (std::string(language) + ".json");
    std::error_code error;
    const auto time = std::filesystem::last_write_time(file, error);
    const std::uintmax_t size = error ? 0 : std::filesystem::file_size(file, error);
    if (error) {
        kept.forms.clear();  // none (or gone)
        kept.read = false;
        return kept.forms;
    }
    if (kept.read && kept.time == time && kept.size == size) {
        return kept.forms;  // as read: typing never waits on the file
    }
    kept.read = true;
    kept.time = time;
    kept.size = size;
    std::ifstream in(file, std::ios::binary);
    const std::string json{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    std::string why;
    kept.forms = sq::code::read_snippet_file(json, why);
    if (!why.empty()) {
        said_ = file.filename().string() + ": " + why;
    }
    return kept.forms;
}

void NativeCode::put_form(const std::string& snippet, std::size_t typed) {
    const std::string shaped = sq::code::shape_snippet(snippet, snippet_shape());
    OpenFiles* files = current();
    if (vim_has(files, *view_)) {
        if (view_->caret_shape() != sq::code::CaretShape::bar) {
            return;  // not typing (Insert mode): nothing put in
        }
        // nvim's own snippets: the word typed taken out, the form put in,
        // its stops visited with Alt+l and Alt+h (the keys given with the
        // commands), its undo nvim's.
        static constexpr std::string_view lua = R"lua(
local typed, form = ...
local row, col = unpack(vim.api.nvim_win_get_cursor(0))
local start = math.max(0, col - typed)
vim.api.nvim_buf_set_text(0, row - 1, start, row - 1, col, {})
vim.api.nvim_win_set_cursor(0, { row, start })
vim.snippet.expand(form)
)lua";
        using sq::data::JsonValue;
        files->vim->client().notify(
            "nvim_exec_lua",
            {JsonValue(lua), JsonValue(JsonValue::Array{JsonValue(static_cast<std::int64_t>(typed)),
                                                        JsonValue(shaped)})});
        return;
    }
    // Without Vim keys: squared's own stops (the same Alt+l and Alt+h).
    static_cast<void>(view_->put_snippet(sq::code::parse_snippet(shaped), typed));
}

void NativeCode::complete_now() {
    OpenFiles* files = current();
    const OpenFile* shown = shown_file();
    if (files == nullptr || files->lsp == nullptr || shown == nullptr || !served(*shown)) {
        show_note("No completions here",
                  shown == nullptr ? "No file is shown."
                                   : "clangd isn't following this file: completion comes from "
                                     "clangd, for C and C++ files it can open.");
        return;
    }
    fill_completions();
    completion_asked_ = files->lsp->complete(shown->path, view_->caret());
    completion_said_ = completion_asked_;
}

void NativeCode::go_to_definition() {
    OpenFiles* files = current();
    const OpenFile* shown = shown_file();
    if (files == nullptr || files->lsp == nullptr || shown == nullptr || !served(*shown)) {
        return;
    }
    definition_asked_ = files->lsp->define(shown->path, view_->caret());
}

void NativeCode::show_problems(std::size_t line) {
    const OpenFiles* files = current();
    const OpenFile* shown = shown_file();
    if (files == nullptr || files->lsp == nullptr || shown == nullptr) {
        return;
    }
    auto sheet = new_sheet("Line " + std::to_string(line + 1));
    for (const sq::code::LspDiagnostic& d : files->lsp->diagnostics(shown->path)) {
        if (d.from.line != line) {
            continue;
        }
        const std::string_view kind = d.severity == 1   ? "error"
                                      : d.severity == 2 ? "warning"
                                                        : "note";
        // Text to read and copy (a hold selects, the menu's Copy copies), never cut.
        auto message =
            std::make_unique<sq::gui::SelectableText>(std::string(kind) + ": " + d.message);
        message->set_clipboard(stage_.clipboard());
        message->set_on_copy(
            [](void* context, sq::gui::SelectableText& /*text*/,
               std::string_view /*copied*/) noexcept {
                static_cast<NativeCode*>(context)->text_copied();
            },
            this);
        sheet->body().add(std::move(message)).fill_x().grow_x().pad(4.0F);
        sheet->body().row();
        // Its fixes, as clangd sent them: a tap makes one at once (u undoes it).
        for (const sq::code::LspFix& fix : d.fixes) {
            sheet->body()
                .add(std::make_unique<sq::gui::Button>(
                    "Fix: " + fix.title,
                    [this, edits = fix.edits] {
                        close_sheet();  // gone once this tap is done
                        apply_edits(edits);
                    }))
                .fill_x()
                .grow_x()
                .pad(2.0F);
            sheet->body().row();
        }
    }
    // A tap on this line's number came here, not to a breakpoint: one is offered.
    const std::span<const std::uint32_t> marks = view_->breakpoints();
    const bool marked = std::ranges::binary_search(marks, static_cast<std::uint32_t>(line));
    problems_line_ = line;
    sheet->add_action(breakpoint_action, marked ? "Remove breakpoint" : "Add breakpoint");
    show_closable(std::move(sheet));
}

void NativeCode::toggle_breakpoint(std::size_t line) {
    const OpenFile* shown = shown_file();
    if (shown == nullptr || shown_workspace.empty()) {
        return;
    }
    Debugging& debug = debugging[shown_workspace];
    std::vector<std::uint32_t>& lines = debug.breakpoints[shown->path];
    const auto at = static_cast<std::uint32_t>(line);
    const auto found = std::ranges::lower_bound(lines, at);
    if (found != lines.end() && *found == at) {
        lines.erase(found);
    } else {
        lines.insert(found, at);
    }
    ++debug.generation;
}

void NativeCode::follow_debugger() {
    using State = sq::code::DapClient::State;
    const OpenFile* shown = shown_file();
    const auto found = debugging.find(shown_workspace);
    Debugging* debug = found == debugging.end() ? nullptr : &found->second;
    const std::string_view path =
        shown != nullptr ? std::string_view(shown->path) : std::string_view();
    const std::uint64_t generation = debug != nullptr ? debug->generation : 0;
    // The shown file's breakpoints into the view, every file's into the debugger.
    if (generation != breakpoints_shown_ || path != breakpoints_path_) {
        breakpoints_shown_ = generation;
        breakpoints_path_ = path;
        std::span<const std::uint32_t> lines;
        if (debug != nullptr && shown != nullptr) {
            if (const auto at = debug->breakpoints.find(path); at != debug->breakpoints.end()) {
                lines = at->second;
            }
        }
        view_->set_breakpoints(lines);
    }
    sq::code::DapClient* dap = debug != nullptr ? debug->dap.get() : nullptr;
    const bool on = dap != nullptr && dap->state() != State::idle && dap->state() != State::ended;
    if (on != debug_row_->visible()) {
        debug_row_->set_visible(on);
        invalidate_layout();
    }
    if (dap == nullptr) {
        view_->set_execution_line(sq::code::CodeView::no_line);
        return;
    }
    if (generation != breakpoints_sent_) {
        breakpoints_sent_ = generation;
        for (const auto& [file, lines] : debug->breakpoints) {
            dap->set_breakpoints(file, lines);
        }
    }
    dap->poll();
    if (dap->version() != debug_seen_) {
        debug_seen_ = dap->version();
        const std::vector<sq::code::DapFrame>& frames = dap->frames();
        // Where it stopped (or the frame chosen in Variables): an adapter
        // may give a frame the same id at each stop, so its place says it.
        const auto place = [](const sq::code::DapFrame& f) {
            return f.path + ":" + std::to_string(f.line) + ":" + std::to_string(f.id);
        };
        if (dap->state() == State::stopped && dap->frame() < frames.size() &&
            place(frames[dap->frame()]) != debug_opened_) {
            // A new place: its file opened at its line, what it is said over the tabs.
            const sq::code::DapFrame& at = frames[dap->frame()];
            debug_opened_ = place(at);
            std::string said = "Stopped (" + dap->stop_reason() + ") in " + at.name;
            if (at.path.empty()) {
                said += ", no source";
            } else {
                static_cast<void>(open_native_file(stage_, shown_workspace, at.path,
                                                   static_cast<std::int64_t>(at.line) + 1));
            }
            show_status(said);
        } else if (dap->state() == State::running) {
            show_status("Running " + base_name(debug->program));
        } else if (dap->state() == State::ended) {
            const std::optional<std::int64_t> code = dap->exit_code();
            show_status(code.has_value() ? "Ended, exit code " + std::to_string(*code)
                                         : "The debugger stopped");
        }
        if (!dap->refused().empty()) {
            show_status("Debugger: " + dap->refused());
        }
        // The Variables sheet, while open, made again with what came.
        if (sheets_.get() != nullptr && sheets_.get() == variables_sheet_ &&
            dap->state() == State::stopped) {
            show_variables();
        }
    }
    // The stopped line's band, while the file it is in is shown.
    std::size_t line = sq::code::CodeView::no_line;
    if (dap->state() == State::stopped && shown != nullptr && dap->frame() < dap->frames().size() &&
        dap->frames()[dap->frame()].path == shown->path) {
        line = dap->frames()[dap->frame()].line;
    }
    view_->set_execution_line(line);
}

void NativeCode::start_debugging() {
    using State = sq::code::DapClient::State;
    if (shown_workspace.empty()) {
        return;
    }
    Debugging& debug = debugging[shown_workspace];
    if (debug.dap != nullptr && debug.dap->state() == State::stopped) {
        debug.dap->resume();
        return;
    }
    if (debug.dap != nullptr &&
        (debug.dap->state() == State::running || debug.dap->state() == State::starting)) {
        return;  // already on: Stop first
    }
    std::error_code error;
    if (debug.program.empty() || !std::filesystem::is_regular_file(debug.program, error)) {
        choose_program();
        return;
    }
    sq::files::FileSystem* files = stage_.files();
    if (files == nullptr) {
        return;
    }
    using sq::files::FileType;
    sqterm::Places places;
    places.home = files->resolve_platform_path(FileType::Local, "home");
    places.tmp = files->resolve_platform_path(FileType::Local, "usr/tmp");
    places.prefix = files->resolve_platform_path(FileType::Local, "usr");
    const std::string adapter = places.prefix + "/bin/lldb-dap";
    if (!std::filesystem::exists(adapter, error)) {
        show_note("Debugging needs lldb",
                  "lldb-dap is in the lldb package, which is not installed. In the Terminal: "
                  "pkg install lldb");
        return;
    }
    if (debug.dap != nullptr) {
        sq::code::DapClient::stop_later(std::move(debug.dap));
    }
    auto dap = std::make_unique<sq::code::DapClient>();
    for (const auto& [file, lines] : debug.breakpoints) {
        dap->set_breakpoints(file, lines);
    }
    sq::code::DapClient::Options options;
    options.adapter = adapter;
    options.program = debug.program;
    options.directory = shown_workspace;
    options.environment = environment(places);
    options.adapter_environment = options.environment;
    if (const auto started = dap->start(options); !started.has_value()) {
        show_note("Debugging did not start",
                  std::string("lldb-dap could not be started: ") + started.error().what());
        return;
    }
    debug.dap = std::move(dap);
    breakpoints_sent_ = debug.generation;
    debug_seen_ = 0;
    debug_opened_.clear();
    show_status("Starting " + base_name(debug.program));
}

void NativeCode::choose_program() {
    if (shown_workspace.empty()) {
        return;
    }
    // The build folder's programs: regular files that start as ELF does and
    // may be run, newest first (the one just built at the top).
    std::vector<std::pair<std::filesystem::file_time_type, std::string>> found;
    std::error_code error;
    const std::filesystem::path build = std::filesystem::path(shown_workspace) / "build";
    constexpr std::size_t most_looked_at = 5000;
    std::size_t looked_at = 0;
    for (auto it = std::filesystem::recursive_directory_iterator(
             build, std::filesystem::directory_options::skip_permission_denied, error);
         !error && it != std::filesystem::recursive_directory_iterator() &&
         looked_at < most_looked_at;
         it.increment(error), ++looked_at) {
        const std::filesystem::path& at = it->path();
        if (it->is_directory(error)) {
            if (at.filename().string().starts_with(".")) {
                it.disable_recursion_pending();  // build/.cache and the like
            }
            continue;
        }
        const std::string name = at.filename().string();
        if (!it->is_regular_file(error) || name.ends_with(".so") || name.ends_with(".o") ||
            name.ends_with(".a") ||
            (it->status(error).permissions() & std::filesystem::perms::owner_exec) ==
                std::filesystem::perms::none) {
            continue;
        }
        std::ifstream in(at, std::ios::binary);
        std::array<char, 4> magic{};
        if (!in.read(magic.data(), magic.size()) || std::string_view(magic.data(), magic.size()) !=
                                                        "\x7f"
                                                        "ELF") {
            continue;
        }
        found.emplace_back(it->last_write_time(error), at.string());
    }
    std::ranges::sort(found, std::greater<>{});
    if (found.empty()) {
        show_note("Nothing to debug yet",
                  "No programs are in this workspace's build folder. Build or Test it first, "
                  "then Start debugging.");
        return;
    }
    auto sheet = new_sheet("Debug which program?");
    auto rows = std::make_unique<sq::gui::Table>();
    for (std::size_t i = 0; i < found.size() && i < most_places; ++i) {
        auto button = std::make_unique<sq::gui::Button>(
            workspace_name(found[i].second), [this, program = found[i].second] {
                close_sheet();  // gone once this tap is done
                debugging[shown_workspace].program = program;
                start_debugging();
            });
        rows->add(std::move(button)).fill_x().grow_x().pad(2.0F);
        rows->row();
    }
    auto scroll = std::make_unique<sq::gui::ScrollPane>();
    static_cast<void>(scroll->set_content(std::move(rows)));
    sheet->body().add(std::move(scroll)).fill().grow();
    show_closable(std::move(sheet));
}

void NativeCode::stop_debugging() {
    const auto found = debugging.find(shown_workspace);
    if (found == debugging.end() || found->second.dap == nullptr) {
        return;
    }
    sq::code::DapClient::stop_later(std::move(found->second.dap));
    view_->set_execution_line(sq::code::CodeView::no_line);
    show_status("Debugging stopped");
}

void NativeCode::show_variables() {
    using State = sq::code::DapClient::State;
    const auto found = debugging.find(shown_workspace);
    const sq::code::DapClient* dap = found == debugging.end() ? nullptr : found->second.dap.get();
    if (dap == nullptr || dap->state() != State::stopped) {
        show_note("Variables",
                  "The program is not stopped. Set a breakpoint (tap a line's "
                  "number), then Start debugging.");
        return;
    }
    auto sheet = new_sheet({});
    auto rows = std::make_unique<sq::gui::Table>();
    const auto heading = [&](std::string text) {
        rows->add(std::make_unique<sq::gui::Label>(std::move(text)))
            .fill_x()
            .grow_x()
            .align(sq::gui::Alignment::start)
            .pad(sq::gui::Insets{.top = 6.0F});
        rows->row();
    };
    const auto variable = [&](const sq::code::DapVariable& v, std::string_view indent) {
        std::string text = std::string(indent) + v.name + " = " + v.value;
        if (!v.type.empty()) {
            text += "  (" + v.type + ")";
        }
        if (v.children == 0) {
            auto label = std::make_unique<sq::gui::Label>(std::move(text));
            label->set_overflow(sq::gui::TextOverflow::wrap);
            rows->add(std::move(label)).fill_x().grow_x().pad(2.0F);
        } else {
            rows->add(std::make_unique<sq::gui::Button>(
                          "+ " + text,
                          [reference = v.children] {
                              const auto at = debugging.find(shown_workspace);
                              if (at != debugging.end() && at->second.dap != nullptr) {
                                  at->second.dap->expand(reference);
                              }
                          }))
                .fill_x()
                .grow_x()
                .pad(2.0F);
        }
        rows->row();
    };
    heading("Locals");
    for (const sq::code::DapVariable& v : dap->locals()) {
        variable(v, "");
        if (v.children != 0) {
            for (const sq::code::DapVariable& child : dap->children(v.children)) {
                variable(child, "    ");
            }
        }
    }
    heading("Stack");
    const std::vector<sq::code::DapFrame>& frames = dap->frames();
    for (std::size_t i = 0; i < frames.size() && i < most_places; ++i) {
        const sq::code::DapFrame& f = frames[i];
        std::string text = (i == dap->frame() ? "> " : "  ") + f.name;
        if (!f.path.empty()) {
            text += "  " + base_name(f.path) + ":" + std::to_string(f.line + 1);
        }
        rows->add(std::make_unique<sq::gui::Button>(
                      std::move(text),
                      [i] {
                          const auto at = debugging.find(shown_workspace);
                          if (at != debugging.end() && at->second.dap != nullptr) {
                              at->second.dap->select_frame(i);
                          }
                      }))
            .fill_x()
            .grow_x()
            .pad(2.0F);
        rows->row();
    }
    auto scroll = std::make_unique<sq::gui::ScrollPane>();
    static_cast<void>(scroll->set_content(std::move(rows)));
    sheet->body().add(std::move(scroll)).fill().grow();
    show_closable(std::move(sheet));
    variables_sheet_ = sheets_.get();
}

void NativeCode::show_debug_output() {
    const auto found = debugging.find(shown_workspace);
    const sq::code::DapClient* dap = found == debugging.end() ? nullptr : found->second.dap.get();
    if (dap == nullptr) {
        show_note("Debug output", "Nothing has been debugged yet.");
        return;
    }
    show_note("Debug output", dap->output().empty() ? std::string("(none)") : dap->output());
}

void NativeCode::make_debug_row() {
    auto row = std::make_unique<sq::gui::Table>();
    const sq::gui::Insets gap{.left = 2.0F, .top = 4.0F, .right = 2.0F, .bottom = 4.0F};
    const auto add = [&](std::string label, std::string_view icon, std::function<void()> does) {
        auto button = std::make_unique<sq::gui::Button>(std::move(label), std::move(does));
        if (sq::gui::DrawablePtr drawn = icon_for(&stage_, icon)) {
            button->set_text({});
            button->set_icon(std::move(drawn));
        }
        row->add(std::move(button)).fill().grow_x().pad(gap);
    };
    const auto with_dap = [](void (sq::code::DapClient::*does)()) {
        return [does] {
            const auto at = debugging.find(shown_workspace);
            if (at != debugging.end() && at->second.dap != nullptr) {
                (at->second.dap.get()->*does)();
            }
        };
    };
    add("Continue", "fa-play", [this] { start_debugging(); });
    add("Pause", "fa-pause", with_dap(&sq::code::DapClient::pause));
    add("Step over", "fa-forward_step", with_dap(&sq::code::DapClient::step_over));
    add("Step in", "fa-arrow_turn_down", with_dap(&sq::code::DapClient::step_in));
    add("Step out", "fa-arrow_turn_up", with_dap(&sq::code::DapClient::step_out));
    add("Variables", "fa-list", [this] { show_variables(); });
    add("Stop", "fa-stop", [this] { stop_debugging(); });
    row->set_visible(false);
    debug_row_ = &static_cast<sq::gui::Table&>(add_actor(std::move(row)));
}

void NativeCode::save_all() {
    OpenFiles* files = current();
    if (files == nullptr) {
        return;
    }
    said_.clear();
    if (vim_has(files, *view_)) {
        // Not `silent!`: a file nvim cannot write is said in the status line,
        // not built as it was.
        files->vim->command("silent wall");
        return;
    }
    for (OpenFile& file : files->files) {
        if (file.text->modified()) {
            static_cast<void>(save_file(file, said_));  // what failed: said_, the last
        }
    }
}

void NativeCode::make_commands() {
    // Each is an Ex command (`:SqBuild`): Sq and what it does, so they
    // complete together after ":Sq", with Vim keys or without.
    sq::Stage* stage = &stage_;
    const auto build = [this, stage](std::string verb) {
        return [this, stage, verb] {
            save_all();  // what is built is what is shown
            run_on_home(*stage, verb);
        };
    };
    commands_ = {
        {"SqSave", [this] { save(); }},
        {"SqSaveAll", [this] { save_all(); }},
        {"SqClose",
         [this] {
             if (OpenFiles* open = current()) {
                 const std::size_t shown = open->shown;
                 close_files([shown](std::size_t i) { return i != shown; }, width() / 2.0F,
                             height() / 2.0F);
             }
         }},
        {"SqCloseAll",
         [this] {
             close_files([](std::size_t) { return false; }, width() / 2.0F, height() / 2.0F);
         }},
        {"SqUndo", [this] { undo(false); }},
        {"SqRedo", [this] { undo(true); }},
        {"SqSelectAll",
         [this] {
             if (!vim_keys("ggVG")) {
                 view_->select_all();
             }
         }},
        {"SqCut", [this] { clip(true); }},
        {"SqCopy", [this] { clip(false); }},
        {"SqPaste", [this] { static_cast<void>(view_->paste()); }},
        {"SqTop",
         [this] {
             if (!vim_keys("gg0")) {
                 view_->set_caret({0, 0});
             }
         }},
        {"SqEnd",
         [this] {
             if (vim_keys("G$")) {
                 return;
             }
             if (const sq::gui::TextModel* model = view_->model()) {
                 view_->set_caret(
                     {model->line_count() - 1, model->line(model->line_count() - 1).size()});
             }
         }},
        {"SqKeyboard", [stage] { stage->toggle_keyboard(); }},
        {"SqBuild", build("build")},
        {"SqRun", build("run")},
        {"SqTest", build("test")},
        {"SqInstall", build("install")},
        {"SqProblems", [this] { show_all_problems(); }},
        {"SqPluginStop", [this] { stop_plugins(); }},
        // Each plugin's health in the Health tab; one, by its id or title.
        {.name = "SqPluginCheck",
         .run = {},
         .with_args =
             [this](std::string_view line) {
                 const std::size_t from = line.find_first_not_of(" \t");
                 check_plugins(from == std::string_view::npos
                                   ? std::string_view{}
                                   : line.substr(from, line.find_last_not_of(" \t") + 1 - from));
             }},
        {"SqPluginTryLoad", [this] { try_load_library(); }},
        // Every plugin off, kept for the next start; and back on.
        {"SqPluginsOff",
         [this] {
             show_status(PluginLibraries::the().set_all_off(true));
             PluginCatalog::the().reload();
         }},
        {"SqPluginsOn",
         [this] {
             show_status(PluginLibraries::the().set_all_off(false));
             PluginCatalog::the().reload();
         }},
        // A plugin's library the last start crashed in, back on (its id;
        // nothing: which are off).
        {.name = "SqPluginOn",
         .run = {},
         .with_args =
             [this](std::string_view line) {
                 const std::size_t from = line.find_first_not_of(" \t");
                 const std::string_view id =
                     from == std::string_view::npos
                         ? std::string_view{}
                         : line.substr(from, line.find_last_not_of(" \t") + 1 - from);
                 show_status(PluginLibraries::the().turn_on(id));
             }},
        {"SqDebug", [this] { start_debugging(); }},
        {"SqDebugProgram", [this] { choose_program(); }},
        {"SqBreakpoint", [this] { toggle_breakpoint(view_->caret().line); }},
        {"SqBreakpointsClear",
         [] {
             if (const auto at = debugging.find(shown_workspace); at != debugging.end()) {
                 for (auto& [file, lines] : at->second.breakpoints) {
                     lines.clear();
                 }
                 ++at->second.generation;
             }
         }},
        {"SqVariables", [this] { show_variables(); }},
        {"SqDebugOutput", [this] { show_debug_output(); }},
        {"SqDebugStop", [this] { stop_debugging(); }},
        {"SqGitChanges", [this] { ask_git("status"); }},
        {"SqGitCommit", [this] { ask_commit(); }},
        {"SqGitHistory", [this] { ask_git("log"); }},
        {"SqLine", [this] { go_to_line(); }},
        // The workspace's files in the code's place; again, back to the code.
        {"SqFiles", [this] { show_tree(!tree_shown_); }},
        {.name = "SqDepth",
         .run = {},
         .with_args =
             [this](std::string_view line) {
                 // A number: down to it; nothing: the menu of depths, over
                 // the code's top; anything else: every line.
                 const std::size_t from = line.find_first_not_of(" \t");
                 if (from == std::string_view::npos) {
                     const sq::gui::Rectangle at = sq::gui::root_bounds(*view_);
                     ask_depth(at.x + (at.width * 0.5F), at.y);
                     return;
                 }
                 const std::string_view word =
                     from == std::string_view::npos
                         ? std::string_view{}
                         : line.substr(from, line.find_last_not_of(" \t") + 1 - from);
                 std::size_t depth = sq::code::CodeView::all_depths;
                 std::size_t n = 0;
                 const auto [end, error] =
                     std::from_chars(word.data(), word.data() + word.size(), n);
                 if (!word.empty() && error == std::errc{} && end == word.data() + word.size()) {
                     depth = n;
                 }
                 set_depth(depth);
             }},
        {"SqFind", [this] { open_find(); }},
        {"SqReplace", [this] { ask_replace(); }},
        {.name = "SqRefactor",
         .run = {},
         .with_args = [this](std::string_view line) { refactor(line); }},
        {"SqDefinition", [this] { go_to_definition(); }},
        {"SqReferences", [this] { find_references(); }},
        {"SqSymbols", [this] { find_outline(); }},
        {"SqFindSymbol", [this] { ask_symbol(); }},
        {"SqInfo", [this] { show_hover(); }},
        {"SqFormat", [this] { format_file(); }},
        {"SqRename", [this] { ask_rename(); }},
        {"SqRestartServer", [this] { restart_server(); }},
        {"SqComplete", [this] { complete_now(); }},
        {"SqHome", [stage] { go_home(*stage); }},
        {"SqTerminal", [stage] { go_terminal(*stage, InWorkspace::first_time); }},
        {"SqWorkspaces", [stage] { go_workspaces(*stage); }},
        {"SqSettings", [stage] { sqterm::show_settings(*stage); }},
    };
    own_commands_ = commands_.size();
}

void NativeCode::follow_plugins() {
    // What the plugins' libraries have to say (one left off, one that did
    // not load), once, in the status line.
    if (std::string news = PluginLibraries::the().take_news(); !news.empty()) {
        show_status(news);
    }
    PluginCatalog& catalog = PluginCatalog::the();
    // A file of a kind a removed plugin made says so, once, when shown.
    if (const OpenFile* shown = shown_file(); shown != nullptr && shown->path != made_by_seen_) {
        made_by_seen_ = shown->path;
        if (std::string note = catalog.made_by(shown->path); !note.empty()) {
            show_status(note);
        }
    }
    catalog.set_workspace(shown_workspace);  // its own plugins/, read when it changes
    static_cast<void>(catalog.follow());
    if (catalog.asking()) {
        request_frame_in(0.25);
    }
    if (plugins_seen_ == catalog.version()) {
        return;
    }
    plugins_seen_ = catalog.version();
    commands_.erase(commands_.begin() + static_cast<std::ptrdiff_t>(own_commands_),
                    commands_.end());
    std::vector<std::pair<std::string, std::vector<std::string>>> groups;
    for (const PluginCommand& command : catalog.commands()) {
        if (std::ranges::find(commands_, command.ex, &Command::name) != commands_.end()) {
            continue;  // one of sqIDE's own has its name
        }
        if (command.arguments.empty()) {
            commands_.push_back({.name = command.ex,
                                 .run = [this, command] { run_plugin(command, {}); },
                                 .with_args = {},
                                 .first = {}});
        } else {
            commands_.push_back(
                {.name = command.ex,
                 .run = {},
                 .with_args = [this, command](std::string_view line) { run_plugin(command, line); },
                 .first = {}});
        }
        // A game's commands under a heading of their own ("sqgame: game"),
        // listed always, run only while the game runs (sqgame-plugin.md 3).
        const std::string group =
            command.runs_in == "play" ? command.plugin + ": game" : command.plugin;
        if (groups.empty() || groups.back().first != group) {
            groups.emplace_back(group, std::vector<std::string>{});
        }
        groups.back().second.push_back(command.ex);
    }
    if (commands_pane_ != nullptr) {
        commands_pane_->set_plugins(std::move(groups));
    }
    for (auto& [root, files] : opened) {
        files.commands_given = false;  // nvim given the plugins' commands
    }
    if (const std::vector<std::string> failures = catalog.failures(); !failures.empty()) {
        show_status(failures.front());
    }
}

void NativeCode::run_plugin(const PluginCommand& command, std::string_view line) {
    drawers_.close();
    std::string why;
    if (command.runs_in == "play") {
        // A game command: the line as the game's console takes it, over the
        // editor link (sqgame's editor-link.md, section 3).
        PlayWindow& play = PlayWindow::the();
        const std::vector<std::string>& offered = play.game_commands();
        if (!offered.empty() && std::ranges::find(offered, command.console) == offered.end()) {
            show_status(std::format("The running game does not offer {}; it is not sent.",
                                    command.console));
            return;
        }
        std::string sent = command.console;
        if (const std::size_t start = line.find_first_not_of(" \t");
            start != std::string_view::npos) {
            sent += ' ';
            sent += line.substr(start);
        }
        if (!play.send(":" + command.ex, sent, why)) {
            show_status(why);
            return;
        }
        show_status(":" + command.ex + "...");
        request_frame_in(0.1);
        return;
    }
    std::optional<sq::data::JsonValue> args = plugin_arguments(command, line, why);
    if (!args.has_value()) {
        show_status(why);
        return;
    }
    // Where you are, and the plugin's own settings: sent with the call.
    sq::data::JsonValue::Object context{
        {"workspace", sq::data::JsonValue(shown_workspace)},
        {"settings", PluginCatalog::the().settings_of(command.id)},
    };
    // Its own folder, the one place it keeps files: Remove deletes it.
    if (sq::files::FileSystem* files = stage_.files(); files != nullptr) {
        if (const std::string data = PluginCatalog::the().data_of(command.id); !data.empty()) {
            context.emplace("data", sq::data::JsonValue(files->resolve_platform_path(
                                        sq::files::FileType::Local, data)));
        }
    }
    if (const OpenFile* shown = shown_file(); shown != nullptr && view_->model() != nullptr) {
        const sq::gui::TextPosition caret = view_->caret();
        context.emplace("file", sq::data::JsonValue(workspace_name(shown->path)));
        context.emplace("line", sq::data::JsonValue(static_cast<std::uint64_t>(caret.line + 1)));
        context.emplace("column",
                        sq::data::JsonValue(static_cast<std::uint64_t>(caret.column + 1)));
        if (view_->has_selection()) {
            const auto at = [](sq::gui::TextPosition p) {
                return sq::data::JsonValue(sq::data::JsonValue::Array{
                    sq::data::JsonValue(static_cast<std::uint64_t>(p.line + 1)),
                    sq::data::JsonValue(static_cast<std::uint64_t>(p.column + 1))});
            };
            const sq::gui::TextPosition anchor = view_->anchor();
            const bool forward = anchor < caret;
            context.emplace("selection",
                            sq::data::JsonValue(sq::data::JsonValue::Object{
                                {"from", at(forward ? anchor : caret)},
                                {"to", at(forward ? caret : anchor)},
                                {"text", sq::data::JsonValue(view_->selected_text())}}));
        }
    }
    play_trace(std::format("Code: calling `{} call` command {} for workspace {}", command.program,
                           command.command, shown_workspace));
    auto run = std::make_shared<PluginRun>();
    run->title = ":" + command.ex;
    run->plugin_id = command.id;
    run->from_home = running_from_home_;
    show_status(run->title + "... (:SqPluginStop stops it)");
    std::jthread worker([run, command, args = std::move(*args),
                         context = sq::data::JsonValue(std::move(context)),
                         root = shown_workspace](const std::stop_token& stop) {
        const auto got = sq::tool::call({.program = command.program,
                                         .command = command.command,
                                         .args = args,
                                         .context = context,
                                         .stop = stop});
        if (!got.has_value()) {
            run->text = got.error().code == sq::tool::ToolErrorCode::NotFound
                            ? command.plugin + "'s program is not installed (Packages has it)."
                        : got.error().code == sq::tool::ToolErrorCode::Cancelled
                            ? run->title + " stopped"
                            : command.plugin + ": " + got.error().what();
        } else if (!command.versions.empty() && !got->version.empty() &&
                   !sq::tool::version_in(got->version, command.versions)) {
            // Its cartridge was made for other versions of the program: act on nothing.
            run->text =
                std::format("{}: its program is {}, and it was made for {}. Update it in Packages.",
                            command.plugin, got->version, command.versions);
        } else if (!got->ok) {
            run->text = got->message.empty() ? command.plugin + ": " + got->code : got->message;
        } else {
            run->ok = true;
            run->answer = sq::tool::answer_of(got->result);
            if (run->answer.kind == sq::tool::AnswerKind::edits) {
                // Read here, off the UI thread; shown for a yes as a refactor's is.
                run->plan = std::make_shared<ReplacePlan>();
                run->plan->nothing = run->title + " changes nothing.";
                read_plan(run->answer.plan, root, *run->plan, stop);
                run->plan->done = true;
            }
        }
        run->done = true;
    });
    plugin_runs_.emplace_back(std::move(run), std::move(worker));
    request_frame_in(0.1);
}

void NativeCode::stop_plugins() {
    for (auto& [run, worker] : plugin_runs_) {
        worker.request_stop();
    }
    if (plugin_runs_.empty()) {
        show_status("No plugin command is running.");
    }
}

void NativeCode::check_plugins(std::string_view id) {
    std::vector<sq::PluginName> plugins = PluginCatalog::the().plugins();
    if (!id.empty()) {
        std::erase_if(plugins, [id](const sq::PluginName& one) {
            return one.id != id && one.title != id;
        });
        if (plugins.empty()) {
            show_status(std::format("No plugin is called {}.", id));
            return;
        }
    }
    for (auto& [ask, worker] : health_asks_) {
        worker.request_stop();  // the last asks, no longer wanted
    }
    health_asks_.clear();
    health_.clear();
    const PluginLibraries& libraries = PluginLibraries::the();
    sq::files::FileSystem* files = stage_.files();
    for (const sq::PluginName& plugin : plugins) {
        sq::PluginHealth health{.id = plugin.id,
                                .title = plugin.title,
                                .program = plugin.program,
                                .versions = plugin.versions,
                                .library = plugin.library};
        if (!plugin.library.empty()) {
            const bool loaded = std::ranges::any_of(
                libraries.loaded(), [&](const LoadedLibrary& one) { return one.id == plugin.id; });
            const bool off = std::ranges::find(libraries.off(), plugin.id) != libraries.off().end();
            health.library_state = loaded ? sq::LibraryState::loaded
                                   : off  ? sq::LibraryState::off
                                          : sq::LibraryState::not_loaded;
            if (off) {
                health.library_note = std::format(":SqPluginOn {} turns it on.", plugin.id);
            } else if (!loaded) {
                health.library_note =
                    std::format("pkg install {} installs it; sqIDE loads it at its next start.",
                                plugin.library);
            }
        }
        health_.push_back(std::move(health));
        if (plugin.program.empty()) {
            continue;
        }
        // Its program's own `health`, on a thread of its own.
        sq::data::JsonValue::Object context{{"workspace", sq::data::JsonValue(shown_workspace)}};
        if (const std::string data = PluginCatalog::the().data_of(plugin.id);
            files != nullptr && !data.empty()) {
            context.emplace("data", sq::data::JsonValue(files->resolve_platform_path(
                                        sq::files::FileType::Local, data)));
        }
        auto ask = std::make_shared<HealthAsk>();
        ask->id = plugin.id;
        std::jthread worker([ask, program = plugin.program,
                             context = sq::data::JsonValue(std::move(context))](
                                const std::stop_token& stop) {
            const auto got = sq::tool::call({.program = program,
                                             .command = "health",
                                             .args = {},
                                             .context = context,
                                             .stop = stop,
                                             .most_time = std::chrono::seconds{10}});
            if (!got.has_value()) {
                ask->found = got.error().code != sq::tool::ToolErrorCode::NotFound;
                if (ask->found) {
                    ask->failure = got.error().what();
                }
            } else if (!got->ok) {
                ask->version = got->version;
                ask->failure = got->message.empty() ? got->code : got->message;
            } else {
                ask->version = got->version;
                ask->lines = sq::tool::health_of(got->result);
            }
            ask->done = true;
        });
        health_asks_.emplace_back(std::move(ask), std::move(worker));
    }
    health_open_ = true;
    health_dirty_ = true;
    show_health(true);
}

void NativeCode::show_health(bool shown) {
    if (shown) {
        show_tree(false);  // one pane in the code's place at a time
        show_commands(false);
        if (problems_shown_) {
            problems_shown_ = false;
            problems_pane_->set_visible(false);
        }
    }
    health_shown_ = shown && health_open_;
    health_pane_->set_visible(health_shown_);
    view_->set_visible(!health_shown_ && !tree_shown_ && !commands_shown_ && !problems_shown_);
    tabs_valid_ = false;
    invalidate_layout();
}

void NativeCode::close_health() {
    if (!health_open_) {
        return;
    }
    for (auto& [ask, worker] : health_asks_) {
        worker.request_stop();
    }
    health_asks_.clear();
    health_.clear();
    health_open_ = false;
    show_health(false);
}

void NativeCode::follow_health() {
    if (!health_open_) {
        return;
    }
    bool waiting = false;
    for (auto& [ask, worker] : health_asks_) {
        if (!ask->done) {
            waiting = true;
            continue;
        }
        const auto at = std::ranges::find(health_, ask->id, &sq::PluginHealth::id);
        if (at == health_.end() || at->answered || !at->program_found) {
            continue;  // taken already
        }
        at->program_found = ask->found;
        at->version = ask->version;
        at->failure = ask->failure;
        at->lines = ask->lines;
        at->answered = ask->found;
        health_dirty_ = true;
    }
    if (waiting) {
        request_frame_in(0.25);
    }
    if (!health_dirty_) {
        return;
    }
    health_dirty_ = false;
    static_cast<void>(health_pane_->set_content(sq::make_health_view(health_)));
    invalidate_layout();
}

bool NativeCode::took_back(void* context) noexcept {
    auto& self = *static_cast<NativeCode*>(context);
    if (!self.health_open_) {
        return false;
    }
    self.close_health();  // back to what was there before it
    return true;
}

void NativeCode::try_load_library() {
    // Plugin Sprint 3: a library pkg installed in this app's own files,
    // loaded through squared's sq.plugin as every plugin library is.
    // sqterm's sqplugin-hello package is that library.
    const std::string title = "Load a plugin library";
    sq::files::FileSystem* files = stage_.files();
    if (files == nullptr) {
        return;
    }
    const std::filesystem::path path = PluginLibraries::path_of(
        files->resolve_platform_path(sq::files::FileType::Local, "usr"), "sqplugin-hello");
    std::string detail;
    std::string warning; // built from another squared: loaded, and said
    // Kept loaded until the app exits, as every plugin library is; a second
    // try loads the same one again (the system's loader counts it once).
    const sq::plugin::PluginResult<sq::plugin::Library*> got =
        sq::plugin::load(path, &detail, &warning);
    if (!got.has_value()) {
        if (got.error().code == sq::plugin::PluginErrorCode::NotFound) {
            show_note(title,
                      "The test library is not installed. In the Terminal: pkg install "
                      "sqplugin-hello (or pkg upgrade), then :SqPluginTryLoad again.");
            return;
        }
        show_note(title, std::format("{} did not load: {}{}", path.string(), got.error().what(),
                                     detail.empty() ? std::string{} : ": " + detail));
        return;
    }
    sq::plugin::Library& library = **got;
    const void* greeting = library.query("sqplugin-hello.greeting", 1);
    show_note(title,
              std::format("Loaded {} from this app's files through sq.plugin (interface {}). "
                          "It is {}, and it answered: {}{}",
                          path.string(), sq::plugin::interface_version, library.id(),
                          greeting != nullptr ? static_cast<const char*>(greeting)
                                              : "nothing (no greeting interface)",
                          warning.empty() ? std::string{} : "\n\nWarning: " + warning));
}

void NativeCode::follow_plugin_run() {
    if (plugin_runs_.empty()) {
        return;
    }
    request_frame_in(0.1);
    for (std::size_t i = 0; i < plugin_runs_.size();) {
        if (!plugin_runs_[i].first->done) {
            ++i;
            continue;
        }
        plugin_runs_[i].second.join();
        const std::shared_ptr<PluginRun> run = std::move(plugin_runs_[i].first);
        plugin_runs_.erase(plugin_runs_.begin() + static_cast<std::ptrdiff_t>(i));
        play_trace(std::format("Code: {} answered: {}{}", run->title, run->ok ? "ok" : "failed: ",
                               run->ok ? std::format(" (kind {}, play action {}, has build {})",
                                                     static_cast<int>(run->answer.kind),
                                                     static_cast<int>(run->answer.action),
                                                     run->answer.start.find("build") != nullptr)
                                       : run->text));
        if (!run->ok) {
            say_failed(*run, run->text);
            continue;
        }
        const sq::tool::ToolAnswer& answer = run->answer;
        show_status(run->title + " done");
        switch (answer.kind) {
            case sq::tool::AnswerKind::text:
                show_note(run->title, answer.text.empty() ? "Done." : answer.text);
                break;
            case sq::tool::AnswerKind::open:
                static_cast<void>(open_native_file(stage_, shown_workspace, answer.path,
                                                   std::max<std::int64_t>(answer.line, 1)));
                break;
            case sq::tool::AnswerKind::edits:
                // Shown as a refactor's plan: applied only on your tap.
                if (replace_plan_ != nullptr) {
                    show_status("A replace is still being planned; " + run->title +
                                "'s edits were not shown.");
                } else {
                    replace_plan_ = run->plan;
                }
                break;
            case sq::tool::AnswerKind::list: {
                if (answer.items.empty()) {
                    show_note(answer.title.empty() ? run->title : answer.title, "Nothing.");
                    break;
                }
                std::vector<Place> places;
                for (const sq::tool::AnswerItem& item : answer.items) {
                    if (places.size() == most_places) {
                        break;
                    }
                    places.push_back({.label = item.label,
                                      .path = item.path,
                                      .line = static_cast<std::uint32_t>(
                                          std::clamp<std::int64_t>(item.line, 0, 1 << 30))});
                }
                show_places(answer.title.empty() ? run->title : answer.title, places,
                            answer.items.size());
                break;
            }
            case sq::tool::AnswerKind::run:
                run_argv_on_home(stage_, answer.argv,
                                 answer.title.empty() ? run->title : answer.title);
                break;
            case sq::tool::AnswerKind::play:
                follow_play_answer(*run);
                break;
        }
    }
}

void NativeCode::say_failed(const PluginRun& run, const std::string& why) {
    if (run.from_home) {
        say_on_home(why);  // where its button was (Jesse, Dec 29: Code shown, no reason)
        go_home(stage_);
        return;
    }
    show_status(why);
}

void NativeCode::follow_play_answer(const PluginRun& run) {
    PlayWindow& play = PlayWindow::the();
    switch (run.answer.action) {
        case sq::tool::PlayAction::start: {
            // The plugin's own link_port setting; 0 (or none) picks a free one.
            std::uint16_t port = 0;
            const sq::data::JsonValue settings = PluginCatalog::the().settings_of(run.plugin_id);
            if (const sq::data::JsonValue* p = settings.find("link_port"); p != nullptr) {
                if (const auto* n = p->unsigned_integer_if(); n != nullptr && *n <= 65535) {
                    port = static_cast<std::uint16_t>(*n);
                } else if (const auto* i = p->signed_integer_if(); i != nullptr && *i > 0 && *i <= 65535) {
                    port = static_cast<std::uint16_t>(*i);
                } else if (const auto* d = p->real_if(); d != nullptr && *d >= 1.0 && *d <= 65535.0) {
                    port = static_cast<std::uint16_t>(*d);
                }
            }
            // The Runner's last run id: the build is the next.
            std::uint64_t runs_before = 0;
            if (const auto shot = stage_.telegraph().snapshot(addresses::output)) {
                const auto parsed = sq::data::parse_json(std::string_view(
                    reinterpret_cast<const char*>(shot->bytes.data()), shot->bytes.size()));
                const sq::data::JsonValue* id = parsed.has_value() ? parsed->find("id") : nullptr;
                if (const auto* n = id != nullptr ? id->unsigned_integer_if() : nullptr) {
                    runs_before = *n;
                } else if (const auto* i = id != nullptr ? id->signed_integer_if() : nullptr;
                           i != nullptr && *i > 0) {
                    runs_before = static_cast<std::uint64_t>(*i);
                }
            }
            const std::string why = play.start(
                run.answer.start, port,
                [this, title = run.title](std::vector<std::string> argv, std::string named) {
                    run_argv_on_home(stage_, std::move(argv),
                                     named.empty() ? title + ": the build" : named);
                },
                runs_before);
            play_trace("Code: play start: " + (why.empty() ? std::string("taken") : why));
            if (!why.empty()) {
                say_failed(run, run.title + ": " + why);
            } else if (run.from_home && play.state() == PlayState::starting) {
                // No build to wait for (the library is up to date, as after
                // Build debug): Home, where its button was, follows the
                // window and says what came of it, as after a build.
                go_home(stage_);
            }
            play_checked_ = false;
            request_frame_in(0.1);
            break;
        }
        case sq::tool::PlayAction::stop:
            show_status(play.stop());
            request_frame_in(0.1);
            break;
        case sq::tool::PlayAction::log: {
            std::string why;
            const std::string text = play.crash_log(why);
            if (text.empty()) {
                show_status(why);
            } else {
                show_note("The last game's crash log", text);
            }
            break;
        }
    }
}

void NativeCode::follow_play() {
    PlayWindow& play = PlayWindow::the();
    if (!play.busy()) {
        return;
    }
    if (play.state() == PlayState::building) {
        if (const auto shot = stage_.telegraph().snapshot(addresses::output)) {
            // Read only when the snapshot is new.
            runner_.read(shot->sequence,
                         std::string_view(reinterpret_cast<const char*>(shot->bytes.data()),
                                          shot->bytes.size()));
        }
    }
    std::vector<PlayAnswer> answers;
    if (const std::string said = play.follow(runner_, answers); !said.empty()) {
        show_status(said);
    }
    for (const PlayAnswer& answer : answers) {
        show_note(answer.title, answer.text);
    }
    // What the running game offers, against what its plugin declares: a
    // command in one and not the other is said, never run blindly
    // (editor-link.md, section 4).
    if (play.state() != PlayState::running) {
        play_checked_ = false;
    } else if (!play_checked_ && !play.game_commands().empty()) {
        play_checked_ = true;
        const std::vector<std::string>& offered = play.game_commands();
        std::vector<std::string> declared;
        for (const PluginCommand& command : PluginCatalog::the().commands()) {
            if (command.runs_in == "play") {
                declared.push_back(command.console);
            }
        }
        std::string missing;
        std::string extra;
        for (const std::string& name : declared) {
            if (std::ranges::find(offered, name) == offered.end()) {
                missing += (missing.empty() ? "" : ", ") + name;
            }
        }
        for (const std::string& name : offered) {
            if (std::ranges::find(declared, name) == declared.end()) {
                extra += (extra.empty() ? "" : ", ") + name;
            }
        }
        if (!missing.empty() || !extra.empty()) {
            std::string text;
            if (!missing.empty()) {
                text += "The plugin declares commands this game does not offer, so they are not "
                        "sent: " + missing + ".";
            }
            if (!extra.empty()) {
                text += std::string(text.empty() ? "" : "\n\n") +
                        "This game offers commands the plugin does not declare (type them in "
                        "the game's console): " + extra + ".";
            }
            show_note("The game and its plugin differ", text);
        }
    }
    if (play.busy()) {
        request_frame_in(0.25);
    }
}

bool NativeCode::run_command(std::string_view name, std::string_view args) {
    const auto at = std::ranges::find(commands_, name, &Command::name);
    if (at == commands_.end()) {
        return false;
    }
    // Copied first: a command may change commands_.
    if (at->with_args) {
        const std::function<void(std::string_view)> run = at->with_args;
        run(args);
        return true;
    }
    if (!at->run || !args.empty()) {
        return false;  // as nvim: a command that takes none, given some
    }
    const std::function<void()> run = at->run;
    run();
    return true;
}

void NativeCode::go_to_line() {
    const sq::gui::TextModel* model = view_->model();
    if (model == nullptr) {
        return;
    }
    drawers_.close();
    auto sheet = new_sheet("Go to line (1 to " + std::to_string(model->line_count()) + ")");
    sheet->body()
        .add(std::make_unique<sq::gui::TextField>(std::to_string(view_->caret().line + 1)))
        .fill_x()
        .grow_x()
        .pad(4.0F);
    sheet->add_action(line_action, "Go");
    sheet->add_close("Cancel");
    show_sheet(std::move(sheet));
}

void NativeCode::find_next(std::string_view what, bool back, sq::gui::SelectableText& said) {
    const sq::gui::TextModel* model = view_->model();
    if (what.empty() || model == nullptr) {
        return;
    }
    if (find_pattern_) {
        find_pattern_next(what, back, said);
        return;
    }
    if (vim_keys(sq::nvim::text_keys(std::string(back ? "?" : "/") +
                                     vim_pattern(what, back ? '?' : '/')) +
                 "<CR>")) {
        said.set_text({});  // nvim says where it is
        return;
    }
    const sq::gui::TextPosition start = std::min(view_->anchor(), view_->caret());
    const sq::gui::TextPosition end = std::max(view_->anchor(), view_->caret());
    const std::optional<sq::gui::TextPosition> found =
        back ? find_before(*model, what, start) : find_after(*model, what, end);
    if (!found) {
        said.set_text("Not found");
        return;
    }
    view_->select(*found, {found->line, found->column + what.size()});
    const auto [all, before] = count_found(*model, what, *found);
    said.set_text(std::to_string(before + 1) + " of " + std::to_string(all));
}

void NativeCode::find_pattern_next(std::string_view what, bool back, sq::gui::SelectableText& said) {
    const sq::gui::TextModel* model = view_->model();
    auto pattern = sq::text::Pattern::compile(what);
    if (!pattern.has_value()) {
        said.set_text(pattern_said(pattern.error(), what, "Pattern"));
        return;
    }
    const sq::gui::TextPosition start = std::min(view_->anchor(), view_->caret());
    const sq::gui::TextPosition end = std::max(view_->anchor(), view_->caret());
    OpenFiles* files = current();
    const bool vim = vim_has(files, *view_);
    // With Vim keys nvim's cursor is a character, not a selection: on from
    // the one after it.
    const sq::gui::TextPosition after =
        vim ? sq::gui::TextPosition{start.line, start.column + 1} : end;
    auto found =
        back ? pattern_before(*model, *pattern, start) : pattern_after(*model, *pattern, after);
    if (!found.has_value()) {
        said.set_text(std::string("Pattern: ") + found.error().what());
        return;
    }
    if (!*found) {
        said.set_text("Not found");
        return;
    }
    const Found& f = **found;
    if (vim) {
        using sq::data::JsonValue;
        files->vim->client().notify(
            "nvim_win_set_cursor",
            {JsonValue(std::int64_t{0}),
             JsonValue(JsonValue::Array{JsonValue(static_cast<std::int64_t>(f.at.line + 1)),
                                        JsonValue(static_cast<std::int64_t>(f.at.column))})});
    } else {
        view_->select(f.at, {f.at.line, f.at.column + f.size});
    }
    std::size_t all = 0;
    std::size_t before = 0;
    for (std::size_t line = 0; line < model->line_count(); ++line) {
        auto counted = each_match(*model, *pattern, line, [&](const Found& each) {
            ++all;
            before += each.at < f.at ? 1 : 0;
            return true;
        });
        if (!counted.has_value()) {
            said.set_text(std::string("Pattern: ") + counted.error().what());
            return;
        }
    }
    said.set_text(std::to_string(before + 1) + " of " + std::to_string(all));
}

void NativeCode::replace_pattern(std::string_view what, std::string_view with, bool all,
                                 sq::gui::SelectableText& said) {
    const sq::gui::TextModel* model = view_->model();
    if (what.empty() || model == nullptr) {
        return;
    }
    auto pattern = sq::text::Pattern::compile(what);
    if (!pattern.has_value()) {
        said.set_text(pattern_said(pattern.error(), what, "Pattern"));
        return;
    }
    auto replacement = sq::text::Replacement::compile(with);
    if (!replacement.has_value()) {
        said.set_text(pattern_said(replacement.error(), with, "Replacement"));
        return;
    }
    OpenFiles* files = current();
    const bool vim = vim_has(files, *view_);
    sq::code::EditText* text = view_->text();
    if (!vim && (text == nullptr || !view_->editable())) {
        return;
    }
    std::vector<sq::code::TextEdit> edits;
    if (all) {
        auto made = pattern_edits(*model, *pattern, *replacement);
        if (!made.has_value()) {
            said.set_text(made.error().code == sq::text::PatternErrorCode::NoSuchCaptureNumber ||
                                  made.error().code == sq::text::PatternErrorCode::NoSuchCaptureName
                              ? pattern_said(made.error(), with, "Replacement")
                              : std::string("Pattern: ") + made.error().what());
            return;
        }
        edits = std::move(*made);
    } else {
        // The match at the selection (or nvim's cursor), else the next one.
        const sq::gui::TextPosition start = std::min(view_->anchor(), view_->caret());
        auto found = pattern_after(*model, *pattern, start);
        if (!found.has_value()) {
            said.set_text(std::string("Pattern: ") + found.error().what());
            return;
        }
        if (*found) {
            const Found& f = **found;
            sq::code::TextEdit e{.from = f.at, .to = {f.at.line, f.at.column + f.size}, .text = {}};
            if (auto made = replacement->expand(model->line(f.at.line), f.match, e.text);
                !made.has_value()) {
                said.set_text(pattern_said(made.error(), with, "Replacement"));
                return;
            }
            edits.push_back(std::move(e));
        }
    }
    if (edits.empty()) {
        said.set_text("Not found");
        return;
    }
    idle_ = 0.0;  // Autosave's pause, as after typing
    typed_ = 0.0;
    if (vim) {
        // nvim's buffer is the text: every edit in one Lua call, one undo
        // step, the last first so the earlier ones' places still hold.
        using sq::data::JsonValue;
        JsonValue::Array list;
        for (const sq::code::TextEdit& e : edits) {
            list.emplace_back(JsonValue::Array{JsonValue(static_cast<std::int64_t>(e.from.line)),
                                               JsonValue(static_cast<std::int64_t>(e.from.column)),
                                               JsonValue(static_cast<std::int64_t>(e.to.line)),
                                               JsonValue(static_cast<std::int64_t>(e.to.column)),
                                               JsonValue(e.text)});
        }
        static constexpr std::string_view lua = R"(
for _, e in ipairs(...) do
  vim.api.nvim_buf_set_text(0, e[1], e[2], e[3], e[4], vim.split(e[5], "\n", { plain = true }))
end)";
        files->vim->client().notify(
            "nvim_exec_lua",
            {JsonValue(lua), JsonValue(JsonValue::Array{JsonValue(std::move(list))})});
    } else {
        // Every edit at once, as a rename's are: one undo step, and only the
        // lines they touch made again.
        if (const auto at = text->replace_all(edits); at && !all) {
            view_->set_caret(*at);
        } else {
            view_->set_caret(text->clamp(view_->caret()));
        }
    }
    if (all) {
        said.set_text(std::to_string(edits.size()) + " replaced");
    } else if (!vim) {
        find_pattern_next(what, false, said);
    } else {
        said.set_text({});
    }
}

namespace {
/// :SqReplace's look through a workspace: its files, not those under a
/// folder that starts with '.' (.git, .cache) or its build folder, and not
/// a file too large to be source or that holds a NUL (a binary).
constexpr std::size_t replace_most_files = 20000;
constexpr std::uintmax_t replace_largest_file = std::uintmax_t{8} << 20U;
constexpr std::size_t replace_lines_shown = 300;

/// `text`'s changes, as edits at lines and columns (bytes), in order.
std::vector<sq::code::TextEdit> as_edits(std::string_view text,
                                         const std::vector<sq::text::TextChange>& changes) {
    std::vector<sq::code::TextEdit> edits;
    edits.reserve(changes.size());
    std::size_t line = 0;
    std::size_t line_start = 0;
    std::size_t scanned = 0;
    const auto place = [&](std::size_t at) {
        for (; scanned < at; ++scanned) {
            if (text[scanned] == '\n') {
                ++line;
                line_start = scanned + 1;
            }
        }
        return sq::gui::TextPosition{line, at - line_start};
    };
    for (const sq::text::TextChange& c : changes) {
        const sq::gui::TextPosition from = place(static_cast<std::size_t>(c.begin));
        const sq::gui::TextPosition to = place(static_cast<std::size_t>(c.end));
        edits.push_back({.from = from, .to = to, .text = c.text});
    }
    return edits;
}

/// A change as the preview shows it: where, what goes, what comes.
std::string change_line(std::string_view name, std::size_t line, std::string_view old_text,
                        std::string_view new_text) {
    constexpr std::size_t most = 40;
    const auto cut = [](std::string_view s) {
        std::string out;
        for (const char c : s.substr(0, most)) {
            out += c == '\n' ? ' ' : c;
        }
        return s.size() > most ? out + "..." : out;
    };
    return std::string(name) + ":" + std::to_string(line + 1) + "  " + cut(old_text) + " -> " +
           cut(new_text);
}

}  // namespace

namespace {

/// How long sqedit may take: listing its recipes, and planning or making one.
constexpr std::chrono::milliseconds recipes_most_time{10'000};
constexpr std::chrono::milliseconds refactor_most_time{60'000};

/// What sqedit said when it could not, or why it could not be asked; one
/// too old for recipes (before 0.4) said so, as that is what to do about it.
std::string sqedit_said(const sq::tool::ToolResult<sq::tool::ToolResponse>& got) {
    if (!got.has_value()) {
        if (got.error().code == sq::tool::ToolErrorCode::NotFound) {
            return "sqedit is not installed (Packages has it).";
        }
        return std::string("sqedit: ") + got.error().what();
    }
    if (got->code == "command") {
        return "This sqedit has no recipes: refactors need sqedit 0.4 or later.";
    }
    return got->message.empty() ? "sqedit: " + got->code : got->message;
}

const std::string* text_of(const sq::data::JsonValue& in, std::string_view key) {
    const sq::data::JsonValue* at = in.find(key);
    return at != nullptr ? at->string_if() : nullptr;
}

std::optional<std::uint64_t> whole_of(const sq::data::JsonValue& in, std::string_view key) {
    const sq::data::JsonValue* at = in.find(key);
    if (at == nullptr) {
        return std::nullopt;
    }
    if (const std::uint64_t* n = at->unsigned_integer_if()) {
        return *n;
    }
    if (const std::int64_t* n = at->signed_integer_if(); n != nullptr && *n >= 0) {
        return static_cast<std::uint64_t>(*n);
    }
    return std::nullopt;
}

/// A line's words, split at spaces and tabs.
std::vector<std::string> words_of(std::string_view line) {
    std::vector<std::string> out;
    while (!line.empty()) {
        const std::size_t start = line.find_first_not_of(" \t");
        if (start == std::string_view::npos) {
            break;
        }
        line.remove_prefix(start);
        const std::size_t end = std::min(line.find_first_of(" \t"), line.size());
        out.emplace_back(line.substr(0, end));
        line.remove_prefix(end);
    }
    return out;
}

}  // namespace

void NativeCode::ask_recipes() {
    recipes_root_ = shown_workspace;
    if (shown_workspace.empty()) {
        return;
    }
    if (recipe_worker_.joinable()) {
        recipe_worker_.request_stop();
        recipe_worker_.join();
    }
    auto list = std::make_shared<RecipeList>();
    recipe_list_ = list;
    // Stopped when Code goes: Android made the window again while sqedit was
    // asked, and sqIDE waited out its ten seconds ("sqIDE isn't responding").
    recipe_worker_ = std::jthread([list, root = shown_workspace](const std::stop_token& stop) {
        const auto got = sq::tool::call({.program = "sqedit",
                                         .command = "recipe.list",
                                         .args = sq::data::JsonValue(sq::data::JsonValue::Object{
                                             {"root", sq::data::JsonValue(root)}}),
                                         .stop = stop,
                                         .most_time = recipes_most_time});
        if (!got.has_value() || !got->ok) {
            list->failed = sqedit_said(got);
            list->done = true;
            return;
        }
        const sq::data::JsonValue* recipes = got->result.find("recipes");
        if (const sq::data::JsonValue::Array* each =
                recipes != nullptr ? recipes->array_if() : nullptr) {
            for (const sq::data::JsonValue& r : *each) {
                const std::string* name = text_of(r, "name");
                if (name == nullptr) {
                    continue;
                }
                Recipe recipe{.name = *name};
                if (const std::string* summary = text_of(r, "summary")) {
                    recipe.summary = *summary;
                }
                if (const sq::data::JsonValue* args = r.find("args")) {
                    if (const sq::data::JsonValue::Array* names = args->array_if()) {
                        for (const sq::data::JsonValue& a : *names) {
                            if (const std::string* arg = a.string_if()) {
                                recipe.args.push_back(*arg);
                            }
                        }
                    }
                }
                list->recipes.push_back(std::move(recipe));
            }
        }
        list->done = true;
    });
    request_frame_in(0.1);
}

void NativeCode::follow_recipes() {
    if (recipes_root_ != shown_workspace) {
        ask_recipes();
    }
    if (recipe_list_ == nullptr) {
        return;
    }
    if (!recipe_list_->done) {
        request_frame_in(0.1);
        return;
    }
    recipe_worker_.join();
    const std::shared_ptr<RecipeList> list = std::exchange(recipe_list_, nullptr);
    recipes_ = std::move(list->recipes);
    recipes_failed_ = std::move(list->failed);
    const auto at = std::ranges::find(commands_, std::string_view("SqRefactor"), &Command::name);
    if (at != commands_.end()) {
        at->first.clear();
        for (const Recipe& r : recipes_) {
            at->first.push_back(r.name);
        }
    }
    if (OpenFiles* files = current()) {
        files->commands_given = false;  // nvim given the names to complete from
    }
}

void NativeCode::refactor(std::string_view line) {
    if (shown_workspace.empty()) {
        return;
    }
    drawers_.close();
    std::vector<std::string> words = words_of(line);
    if (words.empty()) {
        // Which recipe: each listed, a tap putting its name in the line.
        auto sheet = new_sheet("Refactor");
        sq::gui::Table* body = &sheet->body();
        auto field = std::make_unique<sq::gui::TextField>();
        sq::gui::TextField* typed = field.get();
        body->add(std::move(field)).fill_x().grow_x().pad(4.0F);
        body->row();
        auto rows = std::make_unique<sq::gui::Table>();
        if (recipes_.empty()) {
            auto said = std::make_unique<sq::gui::Label>(
                recipes_failed_.empty() ? std::string("No recipes yet: sqedit is being asked.")
                                        : recipes_failed_);
            said->set_muted(true);
            said->set_overflow(sq::gui::TextOverflow::wrap);
            rows->add(std::move(said)).fill_x().grow_x().align(sq::gui::Alignment::start);
            rows->row();
        }
        for (const Recipe& r : recipes_) {
            std::string usage = r.name;
            for (const std::string& a : r.args) {
                usage += " <" + a + ">";
            }
            rows->add(std::make_unique<sq::gui::Button>(
                          usage, [typed, name = r.name] { typed->set_text(name + " "); }))
                .fill_x()
                .grow_x()
                .align(sq::gui::Alignment::start)
                .pad(2.0F);
            rows->row();
            if (!r.summary.empty()) {
                auto summary = std::make_unique<sq::gui::Label>(r.summary);
                summary->set_muted(true);
                summary->set_overflow(sq::gui::TextOverflow::wrap);
                rows->add(std::move(summary))
                    .fill_x()
                    .grow_x()
                    .align(sq::gui::Alignment::start)
                    .pad(2.0F);
                rows->row();
            }
        }
        auto scroll = std::make_unique<sq::gui::ScrollPane>();
        static_cast<void>(scroll->set_content(std::move(rows)));
        body->add(std::move(scroll)).fill().grow();
        sheet->add_action(preview_refactor_action, "Preview");
        sheet->add_close("Cancel");
        show_sheet(std::move(sheet));
        return;
    }
    save_all();  // what is planned over is what is shown
    if (replace_worker_.joinable()) {
        replace_worker_.request_stop();
        replace_worker_.join();
    }
    auto plan = std::make_shared<ReplacePlan>();
    replace_plan_ = plan;
    show_status("Planning " + words.front() + "...");
    sq::data::JsonValue::Array args;
    for (std::size_t i = 1; i < words.size(); ++i) {
        args.emplace_back(words[i]);
    }
    sq::data::JsonValue request(sq::data::JsonValue::Object{
        {"root", sq::data::JsonValue(shown_workspace)},
        {"name", sq::data::JsonValue(words.front())},
        {"args", sq::data::JsonValue(std::move(args))},
    });
    replace_worker_ = std::jthread([plan, root = shown_workspace, request = std::move(request),
                                    name = words.front()](const std::stop_token& stop) {
        auto got = sq::tool::call({.program = "sqedit",
                                   .command = "recipe.plan",
                                   .args = request,
                                   .stop = stop,
                                   .most_time = refactor_most_time});
        if (!got.has_value() || !got->ok) {
            plan->failed = sqedit_said(got);
            plan->done = true;
            return;
        }
        plan->nothing = "The " + name + " recipe changes nothing here.";
        read_plan(got->result, root, *plan, stop);
        plan->done = true;
    });
    request_frame_in(0.05);
}

void NativeCode::read_plan(const sq::data::JsonValue& result, const std::string& root,
                           ReplacePlan& plan, const std::stop_token& stop) {
    const std::string inside = root + "/";
    const auto shown_name = [&inside](const std::string& path) {
        return std::string_view(path).substr(path.starts_with(inside) ? inside.size() : 0);
    };
    if (const sq::data::JsonValue* moves = result.find("moves")) {
        if (const sq::data::JsonValue::Array* each = moves->array_if()) {
            for (const sq::data::JsonValue& m : *each) {
                const std::string* from = text_of(m, "from");
                const std::string* to = text_of(m, "to");
                if (from != nullptr && to != nullptr) {
                    plan.moves.emplace_back(*from, *to);
                    plan.shown.push_back("move " + std::string(shown_name(*from)) + " -> " +
                                         std::string(shown_name(*to)));
                }
            }
        }
    }
    const sq::data::JsonValue* files = result.find("files");
    const sq::data::JsonValue::Array* listed = files != nullptr ? files->array_if() : nullptr;
    for (std::size_t f = 0; listed != nullptr && f < listed->size() && !stop.stop_requested();
         ++f) {
        const sq::data::JsonValue& file = (*listed)[f];
        const std::string* path = text_of(file, "path");
        const std::string* hash = text_of(file, "hash");
        const std::optional<std::uint64_t> size = whole_of(file, "size");
        const sq::data::JsonValue* changed = file.find("changes");
        const sq::data::JsonValue::Array* changes =
            changed != nullptr ? changed->array_if() : nullptr;
        if (path == nullptr || hash == nullptr || !size || changes == nullptr) {
            plan.failed = "sqedit's plan could not be read.";
            break;
        }
        ++plan.looked_at;
        std::ifstream in(*path, std::ios::binary);
        const std::string text(std::istreambuf_iterator<char>(in), {});
        sq::text::TextStamp stamp{.size = *size};
        const auto [end, error] =
            std::from_chars(hash->data(), hash->data() + hash->size(), stamp.hash, 16);
        if (error != std::errc{} || sq::text::stamp_of(text) != stamp) {
            plan.failed = std::string(shown_name(*path)) + " changed while it was planned.";
            break;
        }
        std::vector<sq::text::TextChange> made;
        made.reserve(changes->size());
        for (const sq::data::JsonValue& c : *changes) {
            const std::optional<std::uint64_t> begin = whole_of(c, "begin");
            const std::optional<std::uint64_t> stop_at = whole_of(c, "end");
            const std::string* put = text_of(c, "new");
            if (!begin || !stop_at || put == nullptr || *begin > *stop_at ||
                *stop_at > text.size()) {
                plan.failed = "sqedit's plan could not be read.";
                break;
            }
            made.push_back({.begin = *begin, .end = *stop_at, .text = *put});
        }
        if (!plan.failed.empty()) {
            break;
        }
        PlannedFile planned{.path = *path, .stamp = stamp, .edits = as_edits(text, made)};
        for (std::size_t i = 0; i < made.size() && plan.shown.size() < replace_lines_shown; ++i) {
            const sq::text::TextChange& c = made[i];
            plan.shown.push_back(
                change_line(shown_name(*path), planned.edits[i].from.line,
                            std::string_view(text).substr(c.begin, c.end - c.begin), c.text));
        }
        plan.count += made.size();
        plan.files.push_back(std::move(planned));
    }
    if (!plan.failed.empty()) {
        plan.files.clear();
        plan.moves.clear();
    } else if (!plan.moves.empty()) {
        plan.sqedit_plan = result;  // made by sqedit, moves and all
    }
}

void NativeCode::follow_refactor() {
    if (refactor_made_ == nullptr) {
        return;
    }
    if (!refactor_made_->done) {
        request_frame_in(0.05);
        return;
    }
    refactor_worker_.join();
    const std::shared_ptr<RefactorMade> made = std::exchange(refactor_made_, nullptr);
    show_status({});
    if (!made->failed.empty()) {
        show_note("Nothing changed", made->failed);
        return;
    }
    for (const auto& [from, to] : made->moves) {
        follow_move(from, to, true);  // read again where open (check_disk)
    }
    disk_check_ = disk_every;  // the edited files read again now, not in a second
    said_ = std::to_string(made->count) + (made->count == 1 ? " change, " : " changes, ") +
            std::to_string(made->moves.size()) +
            (made->moves.size() == 1 ? " file moved" : " files moved");
    show_status(said_);
    request_frame_in(0.05);
}

void NativeCode::ask_replace() {
    if (shown_workspace.empty()) {
        return;
    }
    drawers_.close();
    save_all();  // what is planned over is what is shown (nvim writes while this is typed)
    std::string selected = view_->model() != nullptr ? view_->selected_text() : std::string();
    if (selected.find('\n') != std::string::npos) {
        selected.clear();
    }
    auto sheet = new_sheet("Replace in every file");
    sq::gui::Table* body = &sheet->body();
    auto what = std::make_unique<sq::gui::TextField>(std::move(selected));
    replace_what_ = what.get();
    body->add(std::move(what)).fill_x().grow_x().pad(4.0F);
    body->row();
    body->add(std::make_unique<sq::gui::Label>("Replace with"))
        .fill_x()
        .grow_x()
        .align(sq::gui::Alignment::start);
    body->row();
    auto with = std::make_unique<sq::gui::TextField>();
    replace_with_ = with.get();
    body->add(std::move(with)).fill_x().grow_x().pad(4.0F);
    body->row();
    auto pattern_box = std::make_unique<sq::gui::CheckBox>("Pattern", find_pattern_);
    pattern_box->set_on_change([this](bool on) { find_pattern_ = on; });
    body->add(std::move(pattern_box)).align(sq::gui::Alignment::start).pad(4.0F);
    sheet->add_action(preview_replace_action, "Preview");
    sheet->add_close("Cancel");
    show_sheet(std::move(sheet));
}

void NativeCode::plan_replace(std::string what, std::string with, bool pattern) {
    if (what.empty() || shown_workspace.empty()) {
        return;
    }
    // Checked here, so a mistake is said at once: the thread compiles its own.
    if (pattern) {
        if (auto p = sq::text::Pattern::compile(what); !p.has_value()) {
            show_note("Not replaced", pattern_said(p.error(), what, "Pattern"));
            return;
        }
    }
    if (auto r = sq::text::Replacement::compile(with); !r.has_value()) {
        show_note("Not replaced", pattern_said(r.error(), with, "Replacement"));
        return;
    }
    save_all();
    if (replace_worker_.joinable()) {
        replace_worker_.request_stop();
        replace_worker_.join();
    }
    auto plan = std::make_shared<ReplacePlan>();
    replace_plan_ = plan;
    show_status("Looking through the files...");
    replace_worker_ = std::jthread([plan, root = shown_workspace, what = std::move(what),
                                    with = std::move(with), pattern](const std::stop_token& stop) {
        namespace fs = std::filesystem;
        auto compiled =
            pattern ? sq::text::Pattern::compile(what)
                    : sq::text::PatternResult<sq::text::Pattern>(sq::text::Pattern::literal(what));
        auto replacement = sq::text::Replacement::compile(with);
        if (!compiled.has_value() || !replacement.has_value()) {
            plan->done = true;
            return;
        }
        const std::string inside = root + "/";
        std::error_code error;
        std::vector<std::string> paths;
        for (auto it = fs::recursive_directory_iterator(
                 root, fs::directory_options::skip_permission_denied, error);
             !error && it != fs::recursive_directory_iterator(); it.increment(error)) {
            if (stop.stop_requested()) {
                plan->done = true;
                return;
            }
            const std::string name = it->path().filename().string();
            if (it->is_directory(error)) {
                if (name.starts_with(".") || (it.depth() == 0 && name == "build")) {
                    it.disable_recursion_pending();
                }
                continue;
            }
            if (!it->is_regular_file(error) || it->file_size(error) > replace_largest_file) {
                continue;
            }
            if (paths.size() == replace_most_files) {
                plan->cut = true;
                break;
            }
            paths.push_back(it->path().string());
        }
        std::ranges::sort(paths);
        for (const std::string& path : paths) {
            if (stop.stop_requested()) {
                break;
            }
            ++plan->looked_at;
            std::ifstream in(path, std::ios::binary);
            std::string text(std::istreambuf_iterator<char>(in), {});
            if (!in.good() && !in.eof()) {
                continue;
            }
            if (text.find('\0') != std::string::npos) {
                continue;  // a binary
            }
            auto changes = sq::text::plan_changes(text, *compiled, *replacement);
            if (!changes.has_value()) {
                const sq::text::PatternErrorCode code = changes.error().code;
                const bool in_with = code == sq::text::PatternErrorCode::NoSuchCaptureNumber ||
                                     code == sq::text::PatternErrorCode::NoSuchCaptureName;
                plan->failed = (path.starts_with(inside) ? path.substr(inside.size()) : path) +
                               ": " + (in_with ? "replacement: " : "pattern: ") +
                               changes.error().what();
                plan->files.clear();
                break;
            }
            if (changes->empty()) {
                continue;
            }
            PlannedFile file{
                .path = path, .stamp = sq::text::stamp_of(text), .edits = as_edits(text, *changes)};
            const std::string_view name =
                std::string_view(path).substr(path.starts_with(inside) ? inside.size() : 0);
            for (std::size_t i = 0; i < changes->size() && plan->shown.size() < replace_lines_shown;
                 ++i) {
                const sq::text::TextChange& c = (*changes)[i];
                plan->shown.push_back(
                    change_line(name, file.edits[i].from.line,
                                std::string_view(text).substr(c.begin, c.end - c.begin), c.text));
            }
            plan->count += changes->size();
            plan->files.push_back(std::move(file));
        }
        plan->done = true;
    });
    request_frame_in(0.05);
}

void NativeCode::follow_replace() {
    if (replace_plan_ == nullptr) {
        return;
    }
    if (!replace_plan_->done) {
        request_frame_in(0.05);
        return;
    }
    if (replace_worker_.joinable()) {
        replace_worker_.join();  // none when a plugin's edits gave the plan
    }
    show_status({});
    const ReplacePlan& plan = *replace_plan_;
    refactor_problems_.clear();
    if (!plan.failed.empty()) {
        // A mistake in a recipe or a grammar goes in Problems too, where a tap opens it.
        if (auto p = refactor_problem(plan.failed, shown_workspace)) {
            refactor_problems_.push_back(std::move(*p));
        }
        show_note("Not replaced",
                  refactor_problems_.empty() ? plan.failed : plan.failed + " (in Problems too)");
        replace_plan_.reset();
        return;
    }
    if (plan.count == 0 && plan.moves.empty() && !plan.nothing.empty()) {
        show_note("Nothing to change", plan.nothing);
        replace_plan_.reset();
        return;
    }
    if (plan.count == 0 && plan.moves.empty()) {
        show_note("Nothing to replace",
                  "No file of the " + std::to_string(plan.looked_at) + " looked through has it." +
                      (plan.cut ? " (Only the first " + std::to_string(replace_most_files) +
                                      " files are looked through.)"
                                : std::string()));
        replace_plan_.reset();
        return;
    }
    std::string title =
        std::to_string(plan.count) + (plan.count == 1 ? " change in " : " changes in ") +
        std::to_string(plan.files.size()) + (plan.files.size() == 1 ? " file" : " files");
    if (!plan.moves.empty()) {
        title += ", " + std::to_string(plan.moves.size()) + " moved";
    }
    auto sheet = new_sheet(title);
    auto rows = std::make_unique<sq::gui::Table>();
    for (const std::string& line : plan.shown) {
        auto label = std::make_unique<sq::gui::Label>(line);
        label->set_overflow(sq::gui::TextOverflow::ellipsis);
        rows->add(std::move(label)).fill_x().grow_x().align(sq::gui::Alignment::start).pad(2.0F);
        rows->row();
    }
    if (plan.count > plan.shown.size()) {
        auto more = std::make_unique<sq::gui::Label>(
            "and " + std::to_string(plan.count - plan.shown.size()) + " more");
        more->set_muted(true);
        rows->add(std::move(more)).fill_x().grow_x().align(sq::gui::Alignment::start);
        rows->row();
    }
    if (plan.cut) {
        auto cut = std::make_unique<sq::gui::Label>(
            "Only the first " + std::to_string(replace_most_files) + " files were looked through.");
        cut->set_muted(true);
        rows->add(std::move(cut)).fill_x().grow_x().align(sq::gui::Alignment::start);
        rows->row();
    }
    auto scroll = std::make_unique<sq::gui::ScrollPane>();
    static_cast<void>(scroll->set_content(std::move(rows)));
    sheet->body().add(std::move(scroll)).fill().grow();
    sheet->add_action(apply_replace_action, plan.nothing.empty() ? "Replace" : "Change");
    sheet->add_close("Cancel");
    show_sheet(std::move(sheet));
}

void NativeCode::apply_replace() {
    if (replace_plan_ == nullptr || !replace_plan_->done) {
        return;
    }
    const std::shared_ptr<ReplacePlan> plan = std::exchange(replace_plan_, nullptr);
    // Every file still as it was planned, or none changed: a file written
    // since (here, by git, by a formatter) would take edits at wrong places.
    std::vector<std::string> moved;
    for (const PlannedFile& file : plan->files) {
        std::ifstream in(file.path, std::ios::binary);
        const std::string text(std::istreambuf_iterator<char>(in), {});
        if (sq::text::stamp_of(text) != file.stamp) {
            moved.push_back(workspace_name(file.path));
        }
    }
    if (OpenFiles* files = current(); files != nullptr && !vim_has(files, *view_)) {
        for (const OpenFile& open : files->files) {
            if (open.text->modified() &&
                std::ranges::contains(plan->files, open.path, &PlannedFile::path)) {
                moved.push_back(workspace_name(open.path));
            }
        }
    }
    if (!moved.empty()) {
        std::string names;
        for (const std::string& name : moved) {
            names += names.empty() ? name : ", " + name;
        }
        show_note("Nothing replaced",
                  "These files changed since the preview: " + names + ". Preview again (" +
                      (plan->nothing.empty() ? ":SqReplace" : ":SqRefactor") + ").");
        return;
    }
    if (!plan->moves.empty()) {
        // Files moved as well: sqedit makes it all on the disk, every file or
        // none, then the moves; the open files follow (follow_refactor).
        if (refactor_worker_.joinable()) {
            refactor_worker_.join();
        }
        auto made = std::make_shared<RefactorMade>();
        made->moves = plan->moves;
        made->count = plan->count;
        refactor_made_ = made;
        show_status("Changing the files...");
        refactor_worker_ = std::jthread([made, plan] {
            const auto got = sq::tool::call({.program = "sqedit",
                                             .command = "replace.apply",
                                             .args = plan->sqedit_plan,
                                             .most_time = refactor_most_time});
            if (!got.has_value() || !got->ok) {
                made->failed = sqedit_said(got);
            }
            made->done = true;
        });
        request_frame_in(0.05);
        return;
    }
    std::vector<sq::code::LspEdit> edits;
    edits.reserve(plan->count);
    for (PlannedFile& file : plan->files) {
        for (sq::code::TextEdit& edit : file.edits) {
            edits.push_back({.path = file.path, .edit = std::move(edit)});
        }
    }
    apply_edits(std::move(edits));
}

void NativeCode::open_find() {
    if (view_->model() == nullptr) {
        return;
    }
    drawers_.close();
    // What is selected, when it is on one line, is what to find.
    std::string selected = view_->selected_text();
    if (selected.find('\n') != std::string::npos) {
        selected.clear();
    }
    auto sheet = new_sheet("Find");
    sq::gui::Table* body = &sheet->body();
    const auto heading = [body](std::string text) {
        body->add(std::make_unique<sq::gui::Label>(std::move(text)))
            .fill_x()
            .grow_x()
            .align(sq::gui::Alignment::start);
        body->row();
    };
    auto find_field = std::make_unique<sq::gui::TextField>(std::move(selected));
    sq::gui::TextField* find = find_field.get();
    body->add(std::move(find_field)).fill_x().grow_x().pad(4.0F);
    body->row();
    heading("Replace with");
    auto replace_field = std::make_unique<sq::gui::TextField>();
    sq::gui::TextField* replace = replace_field.get();
    body->add(std::move(replace_field)).fill_x().grow_x().pad(4.0F);
    body->row();
    // What to find read as a pattern ({:name: %w+ :} '=' ...), and the
    // replacement's {1} and {name} filled in: sqedit's, from sq.text.
    auto pattern_box = std::make_unique<sq::gui::CheckBox>("Pattern", find_pattern_);
    pattern_box->set_on_change([this](bool on) { find_pattern_ = on; });
    body->add(std::move(pattern_box)).align(sq::gui::Alignment::start).pad(4.0F);
    body->row();
    auto said_label = message_text(stage_, {}, true);
    sq::gui::SelectableText* said = said_label.get();
    body->add(std::move(said_label)).fill_x().grow_x().pad(4.0F);
    body->row();
    // Replace and Replace all keep the sheet open: a row of their own, over
    // the actions (Next, the main one, Previous and Close).
    const auto buttons = [body](std::string left, sq::gui::Button::Callback left_tap,
                                std::string right, sq::gui::Button::Callback right_tap) {
        auto row = std::make_unique<sq::gui::Table>();
        row->add(std::make_unique<sq::gui::Button>(std::move(left), std::move(left_tap)))
            .fill_x()
            .grow_x()
            .pad(4.0F);
        row->add(std::make_unique<sq::gui::Button>(std::move(right), std::move(right_tap)))
            .fill_x()
            .grow_x()
            .pad(4.0F);
        body->add(std::move(row)).fill_x().grow_x();
        body->row();
    };
    buttons(
        "Replace",
        [this, find, replace, said] {
            const std::string what = find->text();
            const std::string with = replace->text();
            if (what.empty()) {
                return;
            }
            if (find_pattern_) {
                replace_pattern(what, with, false, *said);
                return;
            }
            if (OpenFiles* files = current(); vim_has(files, *view_)) {
                // The search set to it, then nvim's cgn: the one at the
                // cursor, else the next, changed (and . does it again).
                // Asked in one Lua call, and only when there is one: typed
                // keys after a cgn that found nothing would run as Normal
                // mode commands (a replacement "dd" deleting a line).
                static constexpr std::string_view lua = R"lua(
local pattern, with = ...
vim.fn.setreg('/', pattern)
if vim.fn.search(pattern, 'cnw') == 0 then
  vim.api.nvim_echo({ { 'E486: Pattern not found: ' .. pattern, 'ErrorMsg' } }, true, {})
  return
end
vim.cmd('normal! cgn' .. with)
)lua";
                using sq::data::JsonValue;
                files->vim->client().notify(
                    "nvim_exec_lua",
                    {JsonValue(lua), JsonValue(JsonValue::Array{JsonValue(vim_pattern(what, 0)),
                                                                JsonValue(with)})});
                said->set_text({});
                return;
            }
            // The selection, when it is what to find, replaced; then the next selected.
            if (sq::code::EditText* text = view_->text();
                text != nullptr && view_->editable() && view_->selected_text() == what) {
                const sq::gui::TextPosition at =
                    text->replace_range(view_->anchor(), view_->caret(), with);
                view_->set_caret(at);
                idle_ = 0.0;
                typed_ = 0.0;
            }
            find_next(what, false, *said);
        },
        "Replace all",
        [this, find, replace, said] {
            const std::string what = find->text();
            const std::string with = replace->text();
            const sq::gui::TextModel* model = view_->model();
            if (what.empty() || model == nullptr) {
                return;
            }
            if (find_pattern_) {
                replace_pattern(what, with, true, *said);
                return;
            }
            if (OpenFiles* files = current(); vim_has(files, *view_)) {
                std::string put;
                for (const char c : with) {
                    if (c == '\\' || c == '/' || c == '&' || c == '~') {
                        put += '\\';
                    }
                    put += c;
                }
                static_cast<void>(vim_keys(
                    sq::nvim::text_keys(":%s/" + vim_pattern(what, '/') + "/" + put + "/g") +
                    "<CR>"));
                said->set_text({});
                return;
            }
            sq::code::EditText* text = view_->text();
            if (text == nullptr || !view_->editable()) {
                return;
            }
            // The whole text made again and put in at once: one undo step.
            std::string all;
            std::size_t replaced = 0;
            for (std::size_t line = 0; line < model->line_count(); ++line) {
                const std::string_view from = model->line(line);
                std::size_t done = 0;
                for (std::size_t at = from.find(what); at != std::string_view::npos;
                     at = from.find(what, done)) {
                    all.append(from.substr(done, at - done));
                    all += with;
                    done = at + what.size();
                    ++replaced;
                }
                all.append(from.substr(done));
                if (line + 1 < model->line_count()) {
                    all += '\n';
                }
            }
            if (replaced == 0) {
                said->set_text("Not found");
                return;
            }
            const sq::gui::TextPosition caret = view_->caret();
            const std::size_t last = model->line_count() - 1;
            static_cast<void>(text->replace_range({0, 0}, {last, model->line(last).size()}, all));
            view_->set_caret(text->clamp(caret));
            idle_ = 0.0;
            typed_ = 0.0;
            said->set_text(std::to_string(replaced) + " replaced");
        });
    sheet->add_action(next_action, "Next", {.stays = true});
    sheet->add_action(previous_action, "Previous", {.stays = true});
    sheet->add_close();
    show_sheet(std::move(sheet));
    find_said_ = said;
}

void NativeCode::Line::ask(std::string_view line) {
    ready_.reset();
    asked_of_ = nullptr;
    if (OpenFiles* files = current(); files != nullptr && files->vim != nullptr) {
        asked_of_ = files->vim.get();
        asked_ = files->vim->complete(line);
        return;
    }
    // No nvim (Vim keys off): sqIDE's own commands, by the start of their name.
    std::vector<std::string> found;
    const auto lower = [](char c) noexcept {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    };
    const auto starts = [&lower](std::string_view whole, std::string_view start) {
        return whole.size() >= start.size() &&
               std::ranges::equal(start, whole.substr(0, start.size()), {}, lower, lower);
    };
    std::string_view rest = line;
    while (!rest.empty() && (rest.front() == ' ' || rest.front() == ':')) {
        rest.remove_prefix(1);
    }
    const std::size_t gap = rest.find_first_of(" \t");
    if (gap == std::string_view::npos) {
        for (const Command& c : code_.commands_) {
            if (starts(c.name, rest)) {
                found.push_back(c.name);
            }
        }
    } else {
        // The first argument of a command that takes them: from its list.
        const std::string_view name = rest.substr(0, gap);
        std::string_view arg = rest.substr(gap);
        while (!arg.empty() && (arg.front() == ' ' || arg.front() == '\t')) {
            arg.remove_prefix(1);
        }
        const auto at = std::ranges::find(code_.commands_, name, &Command::name);
        if (at != code_.commands_.end() && arg.find_first_of(" \t") == std::string_view::npos) {
            for (const std::string& each : at->first) {
                if (starts(each, arg)) {
                    found.push_back(each);
                }
            }
        }
    }
    ready_ = std::move(found);
}

std::optional<std::vector<std::string>> NativeCode::Line::matches() {
    if (ready_) {
        return std::exchange(ready_, std::nullopt);
    }
    OpenFiles* files = current();
    if (asked_of_ == nullptr || files == nullptr || files->vim.get() != asked_of_) {
        return asked_of_ == nullptr ? std::nullopt : std::optional(std::vector<std::string>{});
    }
    std::optional<sq::data::JsonValue> got = files->vim->answer(asked_);
    if (!got) {
        return std::nullopt;
    }
    asked_of_ = nullptr;
    std::vector<std::string> out;
    if (const sq::data::JsonValue::Array* list = got->array_if()) {
        out.reserve(list->size());
        for (const sq::data::JsonValue& each : *list) {
            if (const std::string* match = each.string_if()) {
                out.push_back(*match);
            }
        }
    }
    return out;
}

/// An Ex line's command: its first word, without blanks or ':' before it
/// (below, by ask_code).
std::string_view command_name(std::string_view line) noexcept;

void NativeCode::Line::run(std::string_view line) {
    if (OpenFiles* files = current(); files != nullptr && files->vim != nullptr) {
        // sqIDE's and the plugins' own commands run here, not in nvim: nvim
        // started just now has not been given them yet ("E492: Not an editor
        // command", Jesse, Dec 29 and 30, :SqgameRun and :SqgameLog).
        const std::string_view name = command_name(line);
        if (std::ranges::find(code_.commands_, name, &Command::name) == code_.commands_.end()) {
            files->vim->run(line);  // as typed after ':'; its messages show over the tabs
            return;
        }
    }
    std::string_view name = line;
    while (!name.empty() && (name.front() == ' ' || name.front() == ':')) {
        name.remove_prefix(1);
    }
    while (!name.empty() && name.back() == ' ') {
        name.remove_suffix(1);
    }
    std::string_view args;
    if (const std::size_t gap = name.find_first_of(" \t"); gap != std::string_view::npos) {
        args = name.substr(gap + 1);
        name = name.substr(0, gap);
        while (!args.empty() && (args.front() == ' ' || args.front() == '\t')) {
            args.remove_prefix(1);
        }
    }
    if (!code_.run_command(name, args)) {
        code_.said_ = code_.why_no_command(name);
        code_.show_status(code_.said_);
    }
}

std::string NativeCode::why_no_command(std::string_view name) const {
    const std::string asked = ":" + std::string(name);
    if (PluginLibraries::the().all_off()) {
        return asked + " is not here: plugins are off, so none of their commands are. " +
               ":SqPluginsOn turns them on.";
    }
    const PluginCatalog& catalog = PluginCatalog::the();
    if (catalog.asking()) {
        return asked + " is not here yet: the plugins are still being read. Try it again in a "
                       "moment.";
    }
    std::string said = asked + " is not one of sqIDE's commands or the plugins' (" +
                       std::to_string(catalog.commands().size()) + " plugin commands, for " +
                       (shown_workspace.empty() ? std::string("no workspace") : shown_workspace) +
                       "). With Vim keys off, Code runs only those.";
    if (const std::vector<std::string> failures = catalog.failures(); !failures.empty()) {
        said += " A plugin could not be read: " + failures.front();
    }
    return said;
}

void NativeCode::show_commands(bool shown) {
    if (shown) {
        show_tree(false);  // one pane in the code's place at a time
        if (problems_shown_) {
            problems_shown_ = false;
            problems_pane_->set_visible(false);
        }
    }
    if (shown && health_shown_) {
        health_shown_ = false;  // under Commands; its tab stays
        health_pane_->set_visible(false);
    }
    commands_shown_ = shown;
    commands_pane_->set_visible(shown);
    view_->set_visible(!shown && !tree_shown_ && !problems_shown_ && !health_shown_);
    if (shown) {
        commands_pane_->opened();
    }
    tabs_valid_ = false;
    invalidate_layout();
}

bool NativeCode::takes_arguments(std::string_view name) const {
    if (!name.starts_with("Sq")) {
        return true;  // Neovim's: many do, and nvim says when one takes none
    }
    const auto at = std::ranges::find(commands_, name, &Command::name);
    return at != commands_.end() && static_cast<bool>(at->with_args);
}

void NativeCode::use_command(std::string line) {
    const std::string run = with_last_arguments(line);
    const std::size_t from = run.find_first_not_of(" :");
    const std::string_view rest = std::string_view(run).substr(std::min(from, run.size()));
    const std::string_view name = rest.substr(0, std::min(rest.find(' '), rest.size()));
    // One of sqIDE's that needs arguments, with none given or kept: its form.
    if (name.starts_with("Sq") && rest.find(' ') == std::string_view::npos) {
        const auto at = std::ranges::find(commands_, name, &Command::name);
        if (at != commands_.end() && !at->run && at->with_args) {
            const sq::gui::Rectangle here = sq::gui::root_bounds(*this);
            hold_command(run, here.x + (here.width * 0.5F), here.y + (here.height * 0.3F),
                         std::nullopt);
            return;
        }
    }
    drawers_.close();
    if (commands_shown_) {
        show_commands(false);
    }
    line_.run(run);
}

void NativeCode::hold_command(const std::string& line, float root_x, float root_y,
                              std::optional<std::size_t> pin) {
    const std::size_t from = line.find_first_not_of(" :");
    const std::string_view rest = std::string_view(line).substr(std::min(from, line.size()));
    const std::string name(rest.substr(0, std::min(rest.find(' '), rest.size())));
    open_command(*this, stage_, line, root_x, root_y, pin, takes_arguments(name),
                 [this](std::string run) {
                     drawers_.close();
                     if (commands_shown_) {
                         show_commands(false);
                     }
                     line_.run(run);
                 });
}

namespace {

/// What a tab's context menu offers.
enum TabChoice : std::uint32_t { close_this, close_others, close_all };

/// What the question before closing unsaved files offers.
enum UnsavedChoice : std::uint32_t { save_close, discard, keep_open };

/// What the question before saving over a change made outside offers.
enum DiskChoice : std::uint32_t { overwrite, reload, keep_edits };

}  // namespace

void NativeCode::ask_close(std::size_t index, float root_x, float root_y) {
    const OpenFiles* files = current();
    if (files == nullptr || index >= files->files.size()) {
        return;
    }
    const OpenFile& file = files->files[index];
    // Which closes lose unsaved changes: drawn in the danger colour.
    bool others_modified = false;
    for (std::size_t i = 0; i < files->files.size(); ++i) {
        others_modified = others_modified || (i != index && files->files[i].text->modified());
    }
    const bool modified = file.text->modified();
    auto menu = std::make_unique<sq::gui::ContextMenu>();
    menu->set_title(tab_name(file) + (modified ? " · unsaved changes" : ""));
    menu->add(close_this, "Close", {}, {.danger = modified}, 'c');
    menu->add(close_others, "Close others", {},
              {.disabled = files->files.size() < 2, .danger = others_modified}, 'o');
    menu->add(close_all, "Close all", {}, {.danger = modified || others_modified}, 'a');
    menu->set_on_choose(&NativeCode::close_chosen, this);
    // By path, not index: what is open may change while the menu is.
    tab_held_ = file.path;
    if (tab_menu_ != nullptr) {
        tab_menu_->close();  // from a hold (act), never a tap: gone at once
    }
    const sq::gui::Rectangle at = sq::gui::root_bounds(*this);
    held_x_ = root_x - at.x;
    held_y_ = root_y - at.y;
    tab_menu_ = sq::gui::ContextMenu::open(
        std::move(menu), *this, held_x_, held_y_,
        [](void* context) noexcept { static_cast<NativeCode*>(context)->tab_menu_ = nullptr; },
        this);
}

void NativeCode::close_chosen(void* context, std::uint32_t id) {
    auto& self = *static_cast<NativeCode*>(context);
    const OpenFiles* files = current();
    if (files == nullptr) {
        return;
    }
    std::size_t index = files->files.size();
    for (std::size_t i = 0; i < files->files.size(); ++i) {
        if (files->files[i].path == self.tab_held_) {
            index = i;
        }
    }
    if (index == files->files.size()) {
        return;  // closed already
    }
    // Which to keep: every file but `index` (Close), only it (Close
    // others), none (Close all). The tabs are made again in act.
    switch (id) {
        case close_this:
            self.close_files([index](std::size_t i) { return i != index; }, self.held_x_,
                             self.held_y_);
            break;
        case close_others:
            self.close_files([index](std::size_t i) { return i == index; }, self.held_x_,
                             self.held_y_);
            break;
        case close_all:
            self.close_files([](std::size_t /*i*/) { return false; }, self.held_x_, self.held_y_);
            break;
        default:
            break;
    }
}

void NativeCode::close_files(const std::function<bool(std::size_t)>& keep, float x, float y) {
    const OpenFiles* files = current();
    if (files == nullptr) {
        return;
    }
    std::vector<std::string> closing;
    bool unsaved = false;
    for (std::size_t i = 0; i < files->files.size(); ++i) {
        if (!keep(i)) {
            closing.push_back(files->files[i].path);
            unsaved = unsaved || files->files[i].text->modified();
        }
    }
    if (!unsaved) {
        close_where(keep);
        return;
    }
    // Their edits would go with them: asked first, at the next frame (act),
    // never from inside the tap or the menu that asked for the close.
    closing_ = std::move(closing);
    ask_x_ = x;
    ask_y_ = y;
    ask_unsaved_ = true;
}

void NativeCode::ask_unsaved() {
    const OpenFiles* files = current();
    if (files == nullptr) {
        return;
    }
    std::vector<std::string> names;
    for (const OpenFile& file : files->files) {
        if (listed(closing_, file.path) && file.text->modified()) {
            names.push_back(tab_name(file));
        }
    }
    if (names.empty()) {
        // Saved since (Autosave, Vim's :w): nothing to lose now.
        const std::vector<std::string> closing = std::exchange(closing_, {});
        close_where(
            [files, &closing](std::size_t i) { return !listed(closing, files->files[i].path); });
        return;
    }
    auto menu = std::make_unique<sq::gui::ContextMenu>();
    menu->set_title(names.size() == 1
                        ? names.front() + " has unsaved changes"
                        : std::to_string(names.size()) + " files have unsaved changes");
    menu->add(save_close, "Save and close", {}, {}, 's');
    menu->add(discard, "Close without saving", {}, {.danger = true}, 'd');
    menu->add(keep_open, "Cancel", {}, {}, 'n');
    menu->set_on_choose(&NativeCode::unsaved_chosen, this);
    if (unsaved_menu_ != nullptr) {
        unsaved_menu_->close();
    }
    unsaved_menu_ = sq::gui::ContextMenu::open(
        std::move(menu), *this, ask_x_, ask_y_,
        [](void* context) noexcept { static_cast<NativeCode*>(context)->unsaved_menu_ = nullptr; },
        this);
}

void NativeCode::ask_grid() {
    std::vector<std::string> left = grid_.running();
    grid_.running = nullptr;  // asked once
    std::erase_if(left, [](const std::string& workspace) { return listed(grid_kept, workspace); });
    if (left.empty()) {
        return;
    }
    grid_left_ = std::move(left);
    auto menu = std::make_unique<sq::gui::ContextMenu>();
    menu->set_title(grid_left_.size() == 1
                        ? "The grid view's Neovim is still open in " + base_name(grid_left_.front())
                        : "The grid view's Neovim is still open in " +
                              std::to_string(grid_left_.size()) + " workspaces");
    menu->add(save_close, "Save and quit it", {}, {}, 's');
    menu->add(discard, "Quit without saving", {}, {.danger = true}, 'd');
    menu->add(keep_open, "Keep it running", {}, {}, 'n');
    menu->set_on_choose(&NativeCode::grid_chosen, this);
    if (grid_menu_ != nullptr) {
        grid_menu_->close();
    }
    grid_menu_ = sq::gui::ContextMenu::open(
        std::move(menu), *this, width() / 2.0F, height() / 2.0F,
        [](void* context) noexcept { static_cast<NativeCode*>(context)->grid_menu_ = nullptr; },
        this);
}

void NativeCode::grid_chosen(void* context, std::uint32_t id) {
    auto& self = *static_cast<NativeCode*>(context);
    const std::vector<std::string> left = std::exchange(self.grid_left_, {});
    if (id != save_close && id != discard) {
        // Kept: its unsaved changes or its job are there in the grid view.
        grid_kept.insert(grid_kept.end(), left.begin(), left.end());
        return;
    }
    for (const std::string& workspace : left) {
        if (self.grid_.end) {
            self.grid_.end(workspace, id == save_close);
        }
    }
}

void NativeCode::unsaved_chosen(void* context, std::uint32_t id) {
    auto& self = *static_cast<NativeCode*>(context);
    std::vector<std::string> closing = std::exchange(self.closing_, {});
    OpenFiles* files = current();
    if (files == nullptr || (id != save_close && id != discard)) {
        return;  // Cancel: every file stays open, its edits with it
    }
    const bool save = id == save_close;
    if (save && vim_has(files, *self.view_)) {
        // nvim's buffers are the text: nvim writes and closes them, and
        // which it could not write is known from its answer (follow_vim),
        // when the rest close. Without saving, close_where wipes them.
        files->vim_closing_id = files->vim->close_buffers(closing, true);
        files->vim_closing = std::move(closing);
        return;
    }
    if (save) {
        // A file that cannot be written stays open, why in the status line.
        for (OpenFile& file : files->files) {
            if (listed(closing, file.path) && file.text->modified() &&
                !save_file(file, self.said_)) {
                std::erase(closing, file.path);
            }
        }
    }
    close_where(
        [files, &closing](std::size_t i) { return !listed(closing, files->files[i].path); });
    if (std::ranges::none_of(files->files,
                             [](const OpenFile& file) { return file.text->modified(); })) {
        self.said_.clear();  // nothing left unsaved: a failure said before is over
    }
}

void NativeCode::check_disk(double delta_seconds) {
    OpenFiles* files = current();
    sq::files::FileSystem* disk = stage_.files();
    if (files == nullptr || disk == nullptr) {
        return;
    }
    const bool vim = vim_has(files, *view_);
    bool checktime = false;
    // A file read again takes the old text's place once its lines are all
    // found (the view never shows a file half found).
    for (OpenFile& file : files->files) {
        if (file.reloading == nullptr || !file.reloading->ready()) {
            continue;
        }
        if (file.text->modified()) {
            // Edited while it was being read: those edits stay, and a save asks.
            file.reloading.reset();
            file.disk_changed = true;
            continue;
        }
        unsync_file(file);  // the server's copy is the old one: given the new (follow_server)
        const bool shown = view_->text() == file.text.get();
        if (shown) {
            file.caret = view_->caret();
            file.scroll_x = view_->scroll_x();
            file.scroll_y = view_->scroll_y();
        }
        file.text = std::move(file.reloading);
        file.disk_changed = false;
        if (files->vim != nullptr && files->vim_path == file.path) {
            files->vim->follow(file.path, *file.text);  // never the old text, gone
        }
        if (shown) {
            view_->set_text(file.text.get());
            view_->set_scroll(file.scroll_x, file.scroll_y);
            view_->set_caret(file.caret);
            diagnostics_seen_ = ~std::uint64_t{0};
        }
        checktime = checktime || vim;  // nvim reads it again too
    }
    // A file cut short under its text is looked at now, not at the next
    // second's check: until it is, its missing lines read as zeros.
    for (OpenFile& file : files->files) {
        if (!file.cut_noticed && file.text->file().cut_short()) {
            file.cut_noticed = true;
            disk_check_ = disk_every;
        }
    }
    disk_check_ += delta_seconds;
    if (disk_check_ >= disk_every) {
        disk_check_ = 0.0;
        for (OpenFile& file : files->files) {
            const Stamp now = stamp_of(file.path);
            if (now == file.disk) {
                continue;
            }
            file.disk = now;
            if (!now.exists) {
                said_ = base_name(file.path) + " is gone from the disk: saving writes it again";
                continue;
            }
            if (file.text->modified()) {
                file.disk_changed = true;
                if (file.text->file().cut_short()) {
                    // Saving is refused (EditText::save): the unedited lines read as zeros.
                    said_ =
                        base_name(file.path) +
                        " was cut short on the disk: part of it reads as zeros here, so reload it";
                    continue;
                }
                if (vim) {
                    checktime = true;  // nvim says so, and asks before it writes
                } else {
                    said_ = base_name(file.path) + " changed on the disk: saving asks first";
                }
                continue;
            }
            // No edits to lose: read as the disk has it now.
            sq::files::MapResult mapped = disk->map(sq::files::FileType::Absolute, file.path);
            if (mapped.has_value()) {
                file.reloading = std::make_unique<sq::code::EditText>(
                    std::make_unique<sq::code::MappedText>(std::move(*mapped)));
            }
        }
    }
    if (checktime && files->vim != nullptr) {
        files->vim->command("checktime");
    }
}

void NativeCode::ask_disk() {
    const OpenFiles* files = current();
    if (files == nullptr) {
        return;
    }
    auto menu = std::make_unique<sq::gui::ContextMenu>();
    menu->set_title(base_name(disk_path_) + " changed on the disk since you opened it");
    menu->add(overwrite, "Overwrite it with my edits", {}, {.danger = true}, 'o');
    menu->add(reload, "Reload it, dropping my edits", {}, {.danger = true}, 'r');
    menu->add(keep_edits, "Cancel", {}, {}, 'n');
    menu->set_on_choose(&NativeCode::disk_chosen, this);
    if (disk_menu_ != nullptr) {
        disk_menu_->close();
    }
    disk_menu_ = sq::gui::ContextMenu::open(
        std::move(menu), *this, width() * 0.5F, height() * 0.5F,
        [](void* context) noexcept { static_cast<NativeCode*>(context)->disk_menu_ = nullptr; },
        this);
}

void NativeCode::disk_chosen(void* context, std::uint32_t id) {
    auto& self = *static_cast<NativeCode*>(context);
    OpenFiles* files = current();
    sq::files::FileSystem* disk = self.stage_.files();
    if (files == nullptr || disk == nullptr) {
        return;
    }
    // By path: what is open may have changed while the menu was.
    const auto at = std::ranges::find(files->files, self.disk_path_, &OpenFile::path);
    if (at == files->files.end()) {
        return;
    }
    OpenFile& file = *at;
    if (id == overwrite) {
        if (save_file(file, self.said_, true)) {
            self.said_.clear();
        }
    } else if (id == reload) {
        sq::files::MapResult mapped = disk->map(sq::files::FileType::Absolute, file.path);
        if (!mapped.has_value()) {
            self.said_ = base_name(file.path) + " cannot be read again";
            return;
        }
        // Its edits dropped: the text as the disk has it, in place at once.
        unsync_file(file);
        const bool shown = self.view_->text() == file.text.get();
        if (shown) {
            file.caret = self.view_->caret();
            file.scroll_x = self.view_->scroll_x();
            file.scroll_y = self.view_->scroll_y();
        }
        file.text = std::make_unique<sq::code::EditText>(
            std::make_unique<sq::code::MappedText>(std::move(*mapped)));
        if (files->vim != nullptr && files->vim_path == file.path) {
            files->vim->follow(file.path, *file.text);  // never the old text, gone
        }
        file.reloading.reset();
        file.disk = stamp_of(file.path);
        file.disk_changed = false;
        self.said_.clear();
        if (shown) {
            self.view_->set_text(file.text.get());  // at once: the old text is gone
            self.view_->set_scroll(file.scroll_x, file.scroll_y);
            self.view_->set_caret(file.caret);
            self.diagnostics_seen_ = ~std::uint64_t{0};
        }
    }
}

void NativeCode::fill_tabs() {
    OpenFiles* files = current();
    const std::size_t count = files != nullptr ? files->files.size() : 0;
    bool same = tabs_valid_ &&
                tabs_tree_ == (tree_shown_ || commands_shown_ || problems_shown_ || health_shown_) &&
                tabs_problems_ == problems_tab_on_ && tabs_health_ == health_open_ &&
                tabs_files_ == files &&
                tabs_generation_ == generation && tabs_modified_.size() == count &&
                (files == nullptr || tabs_index_ == files->shown);
    for (std::size_t i = 0; same && i < count; ++i) {
        same = tabs_modified_[i] == files->files[i].text->modified();
    }
    if (same) {
        return;  // a quiet frame: nothing built
    }
    tabs_valid_ = true;
    tabs_files_ = files;
    tabs_generation_ = generation;
    tabs_index_ = files != nullptr ? files->shown : 0;
    tabs_modified_.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        tabs_modified_[i] = files->files[i].text->modified();
    }
    tabs_tree_ = tree_shown_ || commands_shown_ || problems_shown_ || health_shown_;
    tabs_problems_ = problems_tab_on_;
    tabs_health_ = health_open_;
    // Files first, whenever a workspace is shown: its tree in the view's place.
    const bool any = !shown_workspace.empty();
    tabs_->set_visible(any);
    invalidate_layout();
    if (!any) {
        return;
    }
    auto row = std::make_unique<sq::gui::Table>();
    const sq::gui::Insets gap{.left = 2.0F, .top = 4.0F, .right = 2.0F, .bottom = 4.0F};
    // File tabs alone: Commands is at the right drawer's foot.
    const std::size_t count_files = files != nullptr ? files->files.size() : 0;
    for (std::size_t i = 0; i < count_files; ++i) {
        const OpenFile& file = files->files[i];
        // Its name, a dot while it has unsaved changes.
        std::string label = tab_name(file) + (file.text->modified() ? " ●" : "");
        auto tab = std::make_unique<Held<sq::gui::ToggleButton>>(
            [this, i](float x, float y) { ask_close(i, x, y); }, std::move(label),
            !tree_shown_ && !commands_shown_ && !problems_shown_ && !health_shown_ &&
                i == files->shown);
        tab->set_on_change([this, i](bool /*checked*/) {
            show_tree(false);
            show_commands(false);
            show_problems_tab(false);
            close_health();  // going to a file closes it
            if (OpenFiles* open = current(); open != nullptr && i < open->files.size()) {
                open->shown = i;
                ++generation;
            }
            tabs_valid_ = false;
        });
        row->add(std::move(tab)).pad(gap);
    }
    // Settings' Problems tab, pinned after the files: the list in the code's place.
    if (problems_tab_on_) {
        auto tab = std::make_unique<sq::gui::ToggleButton>("Problems", problems_shown_);
        tab->set_on_change([this](bool /*checked*/) {
            show_problems_tab(!problems_shown_);
            tabs_valid_ = false;
        });
        row->add(std::move(tab)).pad(gap);
    }
    // The Health tab, while open (:SqPluginCheck): after the last tab; a
    // long press closes it.
    if (health_open_) {
        auto tab = std::make_unique<Held<sq::gui::ToggleButton>>(
            [this](float /*x*/, float /*y*/) {
                close_health();
                tabs_valid_ = false;
            },
            "Health", health_shown_);
        tab->set_on_change([this](bool /*checked*/) {
            show_health(true);
            tabs_valid_ = false;
        });
        row->add(std::move(tab)).pad(gap);
    }
    // New, after the last tab (Jesse, 2026-12-23): beside the file shown,
    // else at the workspace's top; the file made opens in its own tab.
    auto add = std::make_unique<sq::gui::Button>("+");
    add->set_on_click([this] {
        const OpenFile* file = shown_file();
        std::string folder = shown_workspace;
        if (file != nullptr && !file->path.starts_with("nvim://")) {
            folder = std::filesystem::path(file->path).parent_path().string();
        }
        ask_new_file(stage_, folder,
                     [&stage = stage_, root = shown_workspace](const std::string& path) {
                         open_code_editor(stage, root, path, 0);
                     });
    });
    row->add(std::move(add)).pad(gap);
    static_cast<void>(tabs_->set_content(std::move(row)));
}

namespace {

/// The depths offered: every line, then the outermost few.
constexpr std::uint32_t depth_all = 100;
constexpr std::uint32_t most_offered_depth = 5;

}  // namespace

void NativeCode::set_depth(std::size_t depth) {
    OpenFile* file = shown_file();
    if (file == nullptr) {
        return;
    }
    file->depth = depth;
    view_->set_depth(depth);
    tabs_valid_ = false;
}

void NativeCode::ask_depth(float root_x, float root_y) {
    const OpenFile* file = shown_file();
    if (file == nullptr) {
        return;
    }
    auto menu = std::make_unique<sq::gui::ContextMenu>();
    menu->set_title("Show lines down to depth");
    menu->add(depth_all, "All lines", {},
              {.disabled = file->depth == sq::code::CodeView::all_depths}, 'a');
    for (std::uint32_t d = 0; d <= most_offered_depth; ++d) {
        menu->add(d, std::to_string(d), {}, {.disabled = file->depth == d},
                  static_cast<char>('0' + d));
    }
    menu->set_on_choose(&NativeCode::depth_chosen, this);
    if (depth_menu_ != nullptr) {
        depth_menu_->close();
    }
    const sq::gui::Rectangle at = sq::gui::root_bounds(*this);
    depth_menu_ = sq::gui::ContextMenu::open(
        std::move(menu), *this, root_x - at.x, root_y - at.y,
        [](void* context) noexcept { static_cast<NativeCode*>(context)->depth_menu_ = nullptr; },
        this);
}

void NativeCode::depth_chosen(void* context, std::uint32_t id) {
    auto& self = *static_cast<NativeCode*>(context);
    self.set_depth(id == depth_all ? sq::code::CodeView::all_depths : std::size_t{id});
}

void NativeCode::show_tree(bool shown) {
    if (shown && tree_root_ != shown_workspace) {
        // Made for this workspace; another's tree goes with it.
        tree_root_ = shown_workspace;
        static_cast<void>(files_pane_->set_content(std::make_unique<FileTree>(
            stage_, shown_workspace,
            [this](const std::string& path) {
                static_cast<void>(open_native_file(stage_, shown_workspace, path, 0));
                show_tree(false);
            },
            [](const std::string& from, const std::string& to) { follow_move(from, to, false); })));
    }
    tree_shown_ = shown && !shown_workspace.empty();
    if (tree_shown_ && commands_shown_) {
        commands_shown_ = false;  // one pane in the code's place at a time
        commands_pane_->set_visible(false);
    }
    if (tree_shown_ && problems_shown_) {
        problems_shown_ = false;
        problems_pane_->set_visible(false);
    }
    if (tree_shown_ && health_shown_) {
        health_shown_ = false;
        health_pane_->set_visible(false);
    }
    files_pane_->set_visible(tree_shown_);
    view_->set_visible(!tree_shown_ && !commands_shown_ && !problems_shown_ && !health_shown_);
    invalidate_layout();
}

sq::gui::Size NativeCode::preferred_size(sq::gui::Painter& /*painter*/,
                                         const sq::gui::Skin& /*skin*/) const {
    return {320.0F, 240.0F};  // it grows to fill the screen
}

void NativeCode::follow_font(double delta_seconds) {
    sq::preferences::Preferences* kept = sqterm::preferences();
    if (kept == nullptr) {
        return;
    }
    if (zoom_wait_ >= 0.0) {
        zoom_wait_ += delta_seconds;
        if (zoom_wait_ < 0.5) {
            return;
        }
        // A pinch rested: its size is Code's font size now, in Settings'
        // steps (the grid view's too), for every workspace.
        zoom_wait_ = -1.0;
        const auto steps = std::lround(zoom_size_ * 100.0F / font_units_ / 5.0F);
        font_percent_ = std::clamp(static_cast<int>(steps) * 5, 50, 300);
        static_cast<void>(code_font.set_number(*kept, font_percent_));
        font_generation_ = kept->generation();
        return;
    }
    if (kept->generation() == font_generation_) {
        return;
    }
    // The preferences changed (Settings, maybe its font size): read again.
    font_generation_ = kept->generation();
    const auto percent = static_cast<int>(std::lround(code_font.get_number(kept)));
    if (percent != font_percent_ && percent > 0) {
        font_percent_ = percent;
        view_->set_font_size(font_units_ * static_cast<float>(font_percent_) / 100.0F);
    }
}

void NativeCode::follow_editing() {
    const sq::preferences::Preferences* kept = sqterm::preferences();
    if (kept == nullptr || kept->generation() == editing_generation_) {
        return;
    }
    editing_generation_ = kept->generation();
    view_->set_tab_width(static_cast<std::uint8_t>(std::lround(code_tab_width.get_number(kept))));
    view_->set_indent_tabs(code_indent_tabs.get_bool(kept));
    view_->set_auto_close(code_auto_close.get_bool(kept));
    view_->set_wrap(code_wrap.get_bool(kept));
    vim_on_ = code_vim.get_bool(kept);
    symbols_on_ = code_symbols.get_bool(kept);
    key_row_on_ = code_key_row.get_bool(kept);
    autosave_on_ = code_autosave.get_bool(kept);
    completions_above_keys_ = code_completion_place.get_choice(kept) == completion_places[0];
    completion_ghost_ = code_completion_place.get_choice(kept) == completion_places[2];
    {
        const std::string_view braces = code_snippet_braces.get_choice(kept);
        snippet_braces_ = braces == snippet_brace_choices[1]   ? 1
                          : braces == snippet_brace_choices[2] ? 2
                                                               : 0;
    }
    fixes_open_by_themselves_ = code_fixes_open.get_choice(kept) == fixes_open_choices[1];
    problems_tab_on_ = code_problems_tab.get_bool(kept);
    if (!problems_tab_on_ && problems_shown_) {
        show_problems_tab(false);
    }
    completions_->set_shape(completions_above_keys_ ? CompletionList::Shape::strip
                                                    : CompletionList::Shape::column);
}

/// An Ex line's command: its first word, without blanks or ':' before it.
std::string_view command_name(std::string_view line) noexcept {
    while (!line.empty() && (line.front() == ' ' || line.front() == ':')) {
        line.remove_prefix(1);
    }
    return line.substr(0, std::min(line.find_first_of(" \t"), line.size()));
}

void ask_code(CodeAsk ask, std::string line, std::optional<std::size_t> pin,
              std::optional<CodeAt> at, bool from_home) {
    pending_ask = PendingAsk{
        .ask = ask, .line = std::move(line), .pin = pin, .at = at, .from_home = from_home};
    if (native_awake != nullptr) {
        native_awake->request_frame();  // shown now: taken in this act
    }
}

void forget_code_ask() noexcept {
    pending_ask.reset();
}

void NativeCode::act(double delta_seconds) {
    if (pending_ask) {
        // The plugins' commands first: Code may be shown just now, for this
        // ask (Home's Play window), its list not yet taken from the
        // catalog; it said "not one of the plugins'" while they were there
        // (Jesse, Dec 29). While they are still being read, it waits.
        follow_plugins();
    }
    if (pending_ask && pending_ask->from_home && !traced_waiting_ &&
        PluginCatalog::the().asking()) {
        traced_waiting_ = true;
        play_trace("Code: waiting for the plugins' commands to be read");
    }
    if (pending_ask && (pending_ask->ask == CodeAsk::pane || !PluginCatalog::the().asking())) {
        traced_waiting_ = false;
        // From the Commands panel, on this screen or another (it showed this).
        const PendingAsk asked = std::move(*pending_ask);
        pending_ask.reset();
        switch (asked.ask) {
            case CodeAsk::run:
                if (asked.from_home) {
                    const std::string_view name = command_name(asked.line);
                    play_trace(std::format("Code: {} commands known; running :{}", commands_.size(),
                                           name));
                    if (std::ranges::find(commands_, name, &Command::name) == commands_.end()) {
                        play_trace("Code: :" + std::string(name) +
                                   " is not a known command: " + why_no_command(name));
                        say_on_home(why_no_command(name));  // Home, not Code, is where it was
                        go_home(stage_);
                        break;
                    }
                    // Run here, not through nvim: with Vim keys on, nvim
                    // just started has not been given the plugins' commands
                    // yet ("E492: Not an editor command: SqgameRun", Jesse,
                    // Dec 29), and its answer could not come back to Home.
                    std::string_view rest = std::string_view(asked.line);
                    rest.remove_prefix(std::min(rest.find(name) + name.size(), rest.size()));
                    while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) {
                        rest.remove_prefix(1);
                    }
                    drawers_.close();
                    running_from_home_ = true;
                    const bool ran = run_command(name, rest);
                    running_from_home_ = false;
                    if (!ran) {
                        say_on_home(":" + std::string(name) + " takes no arguments here.");
                        go_home(stage_);
                    }
                    break;
                }
                use_command(asked.line);
                break;
            case CodeAsk::hold: {
                const sq::gui::Rectangle here = sq::gui::root_bounds(*this);
                const CodeAt at = asked.at.value_or(
                    CodeAt{here.x + (here.width * 0.5F), here.y + (here.height * 0.3F)});
                hold_command(asked.line, at.x, at.y, asked.pin);
                break;
            }
            case CodeAsk::pane:
                show_commands(true);
                break;
        }
    }
    if (shown_ != generation) {
        // The file shown before keeps where it was left.
        if (OpenFiles* files = current()) {
            for (OpenFile& file : files->files) {
                if (view_->text() == file.text.get()) {
                    file.caret = view_->caret();
                    file.scroll_x = view_->scroll_x();
                    file.scroll_y = view_->scroll_y();
                }
            }
        }
        shown_ = generation;
        show();
        tabs_valid_ = false;  // checked as the files have it, not as a tap left it
        if (tree_shown_ && tree_root_ != shown_workspace) {
            show_tree(true);  // another workspace's files: its tree
        } else if (shown_file() == nullptr && !tree_shown_ && !commands_shown_ &&
                   !problems_shown_ && !health_shown_) {
            show_tree(true);  // no file open: its files, to open one (not an empty screen)
        }
    }
    fill_tabs();
    if (grid_.running) {
        // A grid view nvim that took the quit ends within a moment; one
        // still running then holds something, and the person is asked.
        grid_wait_ += delta_seconds;
        if (grid_wait_ >= grid_ask_after) {
            ask_grid();
        } else {
            request_frame_in(grid_ask_after - grid_wait_);
        }
    }
    if (ask_unsaved_) {
        ask_unsaved_ = false;
        ask_unsaved();
    }
    if (ask_disk_) {
        ask_disk_ = false;
        ask_disk();
    }
    check_disk(delta_seconds);
    follow_font(delta_seconds);
    follow_editing();
    follow_server(delta_seconds);
    follow_fixes();
    follow_problems_tab();
    follow_health();
    follow_vim();
    follow_vim_edits();
    follow_vim_popup();
    follow_ghost();
    follow_git();
    follow_debugger();
    follow_replace();
    follow_recipes();
    follow_refactor();
    follow_plugins();
    follow_plugin_run();
    follow_play();
    if (OpenFiles* files = current()) {
        const OpenFile* file = shown_file();
        const auto debug = debugging.find(shown_workspace);
        const bool waiting = files->lsp != nullptr || files->vim != nullptr ||
                             (file != nullptr && !file->text->ready()) ||
                             (debug != debugging.end() && debug->second.dap != nullptr);
        pipe_frames_.act(*this, delta_seconds, waiting);
    }
    if (symbols_on_ != symbols_->visible()) {
        symbols_->set_visible(symbols_on_);
        invalidate_layout();
    }
    // The key row over the soft keyboard, while it is up (Settings has it).
    if (const bool keys = key_row_on_ && stage_.keyboard_shown(); keys != key_row_->visible()) {
        key_row_->set_visible(keys);
        if (!keys) {
            static_cast<void>(take_native_ctrl());  // a Ctrl held goes with the row
        }
        invalidate_layout();
    }
    if (idle_ >= 0.0) {
        idle_ += delta_seconds;
        if (idle_ >= autosave_after) {
            idle_ = -1.0;
            const OpenFile* file = shown_file();
            if (autosave_on_ && (file == nullptr || !file->disk_changed)) {
                save();  // never over a change made outside: that is asked, by hand
            }
        } else {
            request_frame_in(autosave_after - idle_);  // the save on time, the screen still
        }
    }
    sq::gui::Widget::act(delta_seconds);
}

void NativeCode::woken() noexcept {
    pipe_frames_.poked();
    request_frame();
}

void NativeCode::input_capture(sq::gui::InputEvent& event) {
    pipe_frames_.poked();
    sq::gui::Widget::input_capture(event);
}

void NativeCode::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    if (const float scale = stage_.pixels_per_unit(); scale != pixels_per_unit_) {
        pixels_per_unit_ = scale;
        view_->set_glyphs(&glyphs_, scale);
    }
    // From the foot up, where the thumbs are: the key row (over the
    // keyboard), the symbol row, the tabs, the debug row while debugging,
    // then the code above them.
    float foot = height();
    for (sq::gui::Widget* strip :
         {static_cast<sq::gui::Widget*>(key_row_), static_cast<sq::gui::Widget*>(symbols_),
          static_cast<sq::gui::Widget*>(tabs_), static_cast<sq::gui::Widget*>(debug_row_),
          static_cast<sq::gui::Widget*>(status_), static_cast<sq::gui::Widget*>(cmdline_)}) {
        if (!strip->visible()) {
            continue;
        }
        const float h = strip == status_ ? status_->height_for_width(painter, skin, width() - 16.0F)
                                         : strip->preferred_size(painter, skin).height;
        foot = std::max(0.0F, foot - h);
        strip->set_bounds(strip == status_ ? 8.0F : 0.0F, foot,
                          strip == status_ ? width() - 16.0F : width(), h);
        strip->invalidate_layout();
        strip->validate_layout(painter, skin);
    }
    view_->set_bounds(0.0F, 0.0F, width(), foot);
    for (sq::gui::Widget* pane :
         {static_cast<sq::gui::Widget*>(files_pane_), static_cast<sq::gui::Widget*>(commands_pane_),
          static_cast<sq::gui::Widget*>(problems_pane_), static_cast<sq::gui::Widget*>(health_pane_)}) {
        if (pane->visible()) {
            pane->set_bounds(0.0F, 0.0F, width(), foot);
            pane->invalidate_layout();
            pane->validate_layout(painter, skin);
        }
    }
    if (completions_->visible()) {
        const sq::gui::Size wanted = completions_->preferred_size(painter, skin);
        if (completions_above_keys_) {
            // A strip over the code's foot, just above the bottom strips
            // (and so the keyboard): under the thumbs, the code not moved.
            // Never over the caret's line: just above it then.
            const float h = std::min(wanted.height, foot);
            const float caret_bottom = view_->caret_point().second;
            const float top = caret_bottom <= foot - h
                                  ? foot - h
                                  : std::max(0.0F, caret_bottom - view_->line_height() - h);
            completions_->set_bounds(0.0F, top, width(), h);
        } else {
            // Under the caret (above it when there is no room below).
            const auto [cx, cy] = view_->caret_point();
            const float w = std::min(std::max(wanted.width, 160.0F), width());
            const float h = std::min(wanted.height, foot * 0.4F);
            const float top = cy + h <= foot ? cy : std::max(0.0F, cy - view_->line_height() - h);
            completions_->set_bounds(std::clamp(cx, 0.0F, std::max(0.0F, width() - w)), top, w, h);
        }
        completions_->invalidate_layout();
        completions_->validate_layout(painter, skin);
    }
    drawers_.place(width(), height(), painter, skin);
    sq::gui::Widget::layout(painter, skin);
}

void NativeCode::paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
                       float stage_y) const {
    // The strips on the skin's own ground.
    for (const sq::gui::Widget* strip :
         {static_cast<const sq::gui::Widget*>(key_row_),
          static_cast<const sq::gui::Widget*>(symbols_), static_cast<const sq::gui::Widget*>(tabs_),
          static_cast<const sq::gui::Widget*>(debug_row_),
          static_cast<const sq::gui::Widget*>(status_),
          static_cast<const sq::gui::Widget*>(cmdline_)}) {
        if (strip->visible()) {
            paint_background(painter, skin,
                             {stage_x, stage_y + strip->y(), width(), strip->height()});
        }
    }
    sq::gui::Widget::paint(painter, skin, stage_x, stage_y);
}

}  // namespace sqide
