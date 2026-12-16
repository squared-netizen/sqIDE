// sqIDE: Code's commands, as Neovim has them. The Commands sheet is a ':'
// line over a tree of every command by group, which the line searches (a
// line with an argument: what Tab completes it to after ':'); a command
// tapped is put in, Run runs it as typed after ':', Pin keeps it in the
// right drawer. sqIDE's own commands are Ex commands too (`:SqBuild`,
// `:SqProblems`), so one name works in the sheet, after ':' in the code and
// in a pin. With Vim keys off there is no nvim: the line completes and runs
// sqIDE's own commands alone.
//
// The Commands button is on the bottom bar, before the tabs; the right
// drawer holds the pins, nothing else, and nothing is pinned until it is
// (Files and Depth among them: :SqFiles, :SqDepth). The pins are Ex lines, kept in the preferences
// (`code.pins`, one to a line, in order).
//
// Any command held, in the sheet or in the drawer, opens its quickref: its
// entry in the help, in a pane under the finger (a pin's also offers
// Unpin, Move up and Move down there). sqIDE's own commands are described
// in one place, packages/nvim-sqide/sqide/doc/sqide.txt, in Neovim's help
// format, so `:help :SqBuild` reads the same entry; Neovim's own come from
// Neovim's help.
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

/// Where the sheet's line goes: nvim's command line, or sqIDE's own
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

/// The sheet's pane under its line: every command in a tree by group
/// (Pinned, File, Edit, Code, Refactor, Build, Debug, Git, Go to, App, and
/// Neovim's own by kind, with All), a group's commands shown when it is
/// tapped open. What is typed searches it: a command shows when each word
/// is in its name or its group's, so "git" shows Git's commands and
/// "neovim buf" Neovim's buffer ones. Once the line has an argument, the
/// tree is what the line completes to. A command tapped is put into the
/// line, Run runs it; a command held opens its quickref.
class CommandTree final : public sq::gui::Widget, private sq::gui::TreeModel {
public:
    /// `own`: sqIDE's own commands' names (`SqBuild`), each under its group.
    CommandTree(sq::Stage& stage, ExLine& ex, sq::gui::TextField& line,
                std::vector<std::string> own);
    ~CommandTree() override;
    CommandTree(const CommandTree&) = delete;
    CommandTree& operator=(const CommandTree&) = delete;
    CommandTree(CommandTree&&) = delete;
    CommandTree& operator=(CommandTree&&) = delete;

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void act(double delta_seconds) override;

private:
    /// A row: a group (a branch) or a command, a pin, a match (a leaf).
    struct Node {
        std::string text;
        std::uint64_t parent = TreeModel::root;
        bool branch = false;
        bool open = false;
        /// A leaf's: what it puts into the line; a pin's index in the pins + 1.
        std::string line{};
        std::size_t pin = 0;
    };

    void children(sq::gui::Tree& tree, std::uint64_t parent, sq::gui::TreeChildren& out) override;
    void activated(sq::gui::Tree& tree, std::uint64_t id) override;
    void held(sq::gui::Tree& tree, std::uint64_t id, float x, float y) override;

    void fill();
    /// Add a group under `parent` (0: the top) with `names`, those that pass
    /// the search; none: no group. Its id.
    std::uint64_t group(std::string title, std::uint64_t parent,
                        const std::vector<std::string>& names, bool open);

    sq::Stage& stage_;
    ExLine& ex_;
    sq::gui::TextField& line_;
    std::vector<std::string> own_;
    sq::gui::Tree* tree_ = nullptr;
    std::vector<Node> nodes_;           ///< id - 1 is the index
    std::vector<std::string> nvim_{};   ///< every Ex command nvim has, once asked
    bool asked_all_ = false;            ///< nvim's list asked for
    std::string asked_;                 ///< the line last asked about (an argument's)
    std::string shown_;                 ///< the line the tree was made for
    bool asking_ = false;               ///< an answer still to come
    std::vector<std::string> matches_;  ///< what the line with an argument completes to
    std::uint64_t generation_ = 0;      ///< the preferences', as the pins were shown
    bool dirty_ = true;
};

/// The right drawer's content: the pins, each a button that runs its line,
/// held: its quickref (nothing until one is pinned; Commands is on the
/// bottom bar). Made again when the pins change.
class PinnedPanel final : public sq::gui::Widget {
public:
    /// `before`: what a button does first (the drawer closed).
    PinnedPanel(sq::Stage& stage, ExLine& ex, std::function<void()> before);

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void act(double delta_seconds) override;

private:
    void fill();

    sq::Stage& stage_;
    ExLine& ex_;
    std::function<void()> before_;
    Scroller* scroller_ = nullptr;
    sq::gui::Table* rows_ = nullptr;  ///< the scroller's content
    std::vector<std::string> shown_;  ///< the pins it was made from
    std::uint64_t generation_ = 0;
};

}  // namespace sqide
