// sqIDE: Code's commands, as Neovim has them, in the Commands pane: the
// right drawer, opened by its tag or by Commands, first on the bottom bar.
// It is a ':' line over the pins and every command by section, which the
// line searches (a line with an argument: what Tab completes it to after
// ':'); a command tapped is put in, Run runs it as typed after ':', its box
// pins it. sqIDE's own commands are Ex commands too (`:SqBuild`,
// `:SqProblems`), so one name works in the pane, after ':' in the code and
// in a pin. With Vim keys off there is no nvim: the line completes and runs
// sqIDE's own commands alone.
//
// Nothing is pinned until it is (Files and Depth among what can be:
// :SqFiles, :SqDepth). The pins are Ex lines, kept in the preferences
// (`code.pins`, one to a line, in order).
//
// Any command held opens its quickref: its entry in the help, in a pane
// under the finger (a pin's also offers Unpin, Move up and Move down there). sqIDE's own commands
// are described in one place, packages/nvim-sqide/sqide/doc/sqide.txt, in Neovim's help format, so
// `:help :SqBuild` reads the same entry; Neovim's own come from Neovim's help.
//
// This file is sqIDE's own (sqterm has none of it).

export module sqide:commands;

import sqterm;
import :ui;
import :scroller;
import :file_tree;

export namespace sqide {

/// One of sqIDE's own commands: its Ex name (`SqBuild`; a capital first, as
/// nvim's user commands must have) and what it does.
struct Command {
    std::string name;
    std::function<void()> run;
    /// A command that takes arguments (`:SqRefactor module a.b a.c`): what it
    /// does with them, everything after its name (in place of run, which
    /// such a command has none of); `first`, what its first argument
    /// completes from.
    std::function<void(std::string_view)> with_args{};
    std::vector<std::string> first{};
};

/// What a quickref pane offers under its entry: a pin's Unpin, Move up, Move down.
struct QuickrefAction {
    std::string label;
    std::function<void()> run;
};

/// A command's quickref: its help entry, for the name `line` starts with
/// (`SqBuild`, `write`, `w`; a ':' before it, an argument after it, are
/// left out). Said so when there is none.
[[nodiscard]] std::string quickref(sq::Stage& stage, std::string_view line);

/// The quickref pane for `line`, opened for `owner` at (`root_x`, `root_y`),
/// in the root's units (where the finger is); `actions` as buttons under it.
/// A tap away closes it.
void open_quickref(sq::gui::Widget& owner, sq::Stage& stage, std::string_view line, float root_x,
                   float root_y, std::vector<QuickrefAction> actions = {});

/// The pin at `index`'s actions in a quickref pane: Unpin, then Move up and
/// Move down where it can move.
[[nodiscard]] std::vector<QuickrefAction> pin_actions(std::size_t index);

/// The pins, Ex lines, in their order.
[[nodiscard]] std::vector<std::string> pinned_lines();
void pin_lines(const std::vector<std::string>& lines);

/// Where the pane's line goes: nvim's command line, or sqIDE's own
/// commands alone (Vim keys off).
class ExLine {
public:
    ExLine() = default;
    virtual ~ExLine() = default;
    ExLine(const ExLine&) = delete;
    ExLine& operator=(const ExLine&) = delete;
    ExLine(ExLine&&) = delete;
    ExLine& operator=(ExLine&&) = delete;

    /// What `line` completes to, asked; `matches` gives it once it came.
    virtual void ask(std::string_view line) = 0;
    /// The matches last asked for, once (none: not come yet).
    [[nodiscard]] virtual std::optional<std::vector<std::string>> matches() = 0;
    /// `line` run, as typed after ':'.
    virtual void run(std::string_view line) = 0;
};

/// Code's Commands pane, the right drawer's content (the bottom bar's
/// Commands opens it). At its top a ':' line, which searches and runs, with
/// Run beside it; then the pins, under Pinned, each run by a tap, unpinned
/// by its box, moved by its arrows; then every command in sections, each
/// with its icon and how many it holds, shut until tapped open: sqIDE's own
/// by group (File, Edit, Code, Refactor, Build, Debug, Git, Go to, App),
/// then Neovim's by kind, with All. A command is a row: its pin box, its
/// icon and name, and its key in Normal mode where it has one; tapped, it
/// fills the line (an argument can follow), held, its quickref.
///
/// What is typed searches: a command shows when each word is in its name
/// or its section's, and every section with one opens. Once the line has
/// an argument, the rows are what the line completes to. Only open
/// sections have rows, and All shows the first `most_matches` until the
/// search narrows it, so the pane holds little however many commands nvim has.
class CommandsPane final : public sq::gui::Widget {
public:
    /// `own`: sqIDE's own commands' names (`SqBuild`), each under its group;
    /// `before`: what running a line does first (the drawer closed).
    CommandsPane(sq::Stage& stage, ExLine& ex, std::vector<std::string> own,
                 std::function<void()> before);

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void act(double delta_seconds) override;

    /// The plugins' commands, each plugin's under its title, after sqIDE's
    /// own sections; the rows made again.
    void set_plugins(std::vector<std::pair<std::string, std::vector<std::string>>> groups);

    /// The most rows a section shows before the search narrows it.
    static constexpr std::size_t most_matches = 100;

private:
    /// A section's rows: `names` those that pass the search, of `total`.
    struct Section {
        std::string key;  ///< what opens it: its title, or "Neovim/Files"
        std::string title;
        std::string_view icon;
        std::vector<std::string> names;
        std::size_t total = 0;
        int depth = 0;  ///< 1: under Neovim
    };

    void fill();
    void add_header(sq::gui::Table& rows, const std::string& key, const std::string& title,
                    std::string_view icon, std::size_t count, bool open, int depth);
    void add_command(sq::gui::Table& rows, const std::string& line, std::string_view icon,
                     int depth, bool pinned);
    void add_pin(sq::gui::Table& rows, std::size_t index);
    /// The line run as typed after ':' (the drawer closed first).
    void run(std::string line);
    [[nodiscard]] bool is_open(const std::string& key) const;

    sq::Stage& stage_;
    ExLine& ex_;
    std::vector<std::string> own_;
    std::vector<std::pair<std::string, std::vector<std::string>>> plugins_;
    std::function<void()> before_;
    sq::gui::Table* top_ = nullptr;  ///< the line and Run
    sq::gui::TextField* line_ = nullptr;
    Scroller* scroller_ = nullptr;
    std::vector<std::string> opened_;   ///< sections tapped open (their keys)
    std::vector<std::string> pins_;     ///< the pins as last shown
    std::vector<std::string> nvim_{};   ///< every Ex command nvim has, once asked
    bool asked_all_ = false;            ///< nvim's list asked for
    double retry_ = 0.0;                ///< seconds since it was, while none came
    std::string asked_;                 ///< the line last asked about (an argument's)
    std::string shown_;                 ///< the line the rows were made for
    bool asking_ = false;               ///< an answer still to come
    std::vector<std::string> matches_;  ///< what the line with an argument completes to
    std::uint64_t generation_ = 0;      ///< the preferences', as the pins were shown
    bool dirty_ = true;
};

}  // namespace sqide
