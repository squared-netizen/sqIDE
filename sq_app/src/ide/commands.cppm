// sqIDE: Code's commands, as Neovim has them. The right drawer is the quick
// one: the pins, a list that grows down from its top and then scrolls, and
// Commands at its foot. Commands opens the Commands pane in the code's
// place (as Files does): a ':' line that searches as it is typed and runs on
// Enter, over the pins and every command by group, shut until tapped open
// (sqIDE's own by group, the plugins', then Neovim's by kind, with All).
//
// Every row is one of squared's Tree rows: one height from the skin, the
// width it is given, a long name ended with "…"; only a group has an icon.
// A tap runs a command at once: with the arguments it was last run with,
// where it takes some (kept in the preferences, `code.args`); one that needs
// them and has none yet opens its form instead. Held, a command opens its
// pane: the form for its arguments, its help entry, and Pin or Unpin (a
// pin's also Move up and Move down). sqIDE's own commands are Ex commands
// too (`:SqBuild`, `:SqProblems`), so one name works in the pane, after ':'
// in the code and in a pin. With Vim keys off there is no nvim: the line
// completes and runs sqIDE's own commands alone.
//
// Nothing is pinned until it is (Files and Depth among what can be:
// :SqFiles, :SqDepth). The pins are Ex lines, their arguments with them,
// kept in the preferences (`code.pins`, one to a line, in order).
//
// sqIDE's own commands are described in one place,
// packages/nvim-sqide/sqide/doc/sqide.txt, in Neovim's help format, so
// `:help :SqBuild` reads the same entry; Neovim's own come from Neovim's help.
//
// This file is sqIDE's own (sqterm has none of it).

export module sqide:commands;

import sq.function;
import sq.text;
import sqterm;
import :ui;
import :scroller;
import :file_tree;

export namespace sqide {

/// One of sqIDE's own commands: its Ex name (`SqBuild`; a capital first, as
/// nvim's user commands must have) and what it does.
struct Command {
    std::string name;
    sq::Callback<void()> run;
    /// A command that takes arguments (`:SqRefactor module a.b a.c`): what it
    /// does with them, everything after its name (in place of run, which
    /// such a command has none of); `first`, what its first argument
    /// completes from.
    sq::Callback<void(std::string_view)> with_args{};
    std::vector<std::string> first{};
};

/// What a quickref pane offers under its entry: a pin's Unpin, Move up, Move down.
struct QuickrefAction {
    std::string label;
    sq::Callback<void()> run;
};

/// A command's arguments in its pane: what they are now, and what Run does
/// with them (the pane closes after).
struct ArgumentForm {
    std::string arguments;
    sq::Callback<void(std::string)> run;
};

/// The arguments `name` (`SqRefactor`, `substitute`) was last run with: empty
/// when none (or never run with any).
[[nodiscard]] std::string last_arguments(std::string_view name);
/// Keep `arguments` as `name`'s last (empty: forget them).
void remember_arguments(std::string_view name, std::string_view arguments);

/// A command's quickref: its help entry, for the name `line` starts with
/// (`SqBuild`, `write`, `w`; a ':' before it, an argument after it, are
/// left out). Said so when there is none.
[[nodiscard]] std::string quickref(sq::Stage& stage, std::string_view line);

/// The quickref pane for `line`, opened for `owner` at (`root_x`, `root_y`),
/// in the root's units (where the finger is); `actions` as buttons under it.
/// A tap away closes it.
/// With `form`, its arguments' field and Run first, over the entry.
void open_quickref(sq::gui::Widget& owner, sq::Stage& stage, std::string_view line, float root_x,
                   float root_y, std::vector<QuickrefAction> actions = {},
                   std::optional<ArgumentForm> form = std::nullopt);

/// The pane a held command opens, where the finger is (`root_x`, `root_y`):
/// the form for its arguments where it `takes_arguments` (its last ones in
/// it; Run keeps them as its last and runs the line through `run`), its
/// help entry, and Pin, or Unpin when it is pinned (`pin`: its index among
/// the pins, which also offers Move up and Move down).
void open_command(sq::gui::Widget& owner, sq::Stage& stage, const std::string& line, float root_x,
                  float root_y, std::optional<std::size_t> pin, bool takes_arguments,
                  sq::Callback<void(std::string)> run);

/// The line a tap on `line` runs: as it is when it has an argument already;
/// else with the arguments it was last run with from its form, if any.
[[nodiscard]] std::string with_last_arguments(const std::string& line);

/// The pin at `index`'s actions in a quickref pane: Unpin, then Move up and
/// Move down where it can move.
[[nodiscard]] std::vector<QuickrefAction> pin_actions(std::size_t index);

/// The pins, Ex lines, in their order.
[[nodiscard]] std::vector<std::string> pinned_lines();
void pin_lines(const std::vector<std::string>& lines);
/// Every pin that runs one of `commands` (Ex names, without ':') unpinned:
/// a removed plugin's go with it.
void unpin_commands(const std::vector<std::string>& commands);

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
    /// Whether nvim is behind it, with commands of its own to ask for.
    [[nodiscard]] virtual bool has_nvim() const noexcept = 0;
    /// The matches last asked for, once (none: not come yet).
    [[nodiscard]] virtual std::optional<std::vector<std::string>> matches() = 0;
    /// `line` run, as typed after ':'.
    virtual void run(std::string_view line) = 0;
};

/// How a command is used, the same from the drawer and the pane: `run`
/// runs a line as typed after ':'; `opens` the pane held for `line`, at
/// (`root_x`, `root_y`) in the root's units (`pin`: its index among the
/// pins, for Unpin and the moves).
struct CommandUse {
    sq::Callback<void(std::string)> run;
    sq::Callback<void(std::string line, float root_x, float root_y, std::optional<std::size_t> pin)>
        hold;
};

/// The right drawer: the pins, a list as tall as they are that scrolls once
/// it reaches Commands, and Commands at the foot, where the thumb is. Every
/// row one height and the drawer's width. A pin tapped runs (`use.run`),
/// held opens its pane (`use.hold`); Commands opens the Commands pane
/// (`commands`). Nothing else: no pins, no rows.
class CommandsDrawer final : public sq::gui::Widget, private sq::gui::TreeModel {
public:
    CommandsDrawer(sq::Stage& stage, CommandUse use, sq::Callback<void()> commands);

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void act(double delta_seconds) override;

private:
    void children(sq::gui::Tree& tree, std::uint64_t parent, sq::gui::TreeChildren& out) override;
    void activated(sq::gui::Tree& tree, std::uint64_t id) override;
    void held(sq::gui::Tree& tree, std::uint64_t id, float x, float y) override;

    CommandUse use_;
    sq::gui::Tree* pins_tree_ = nullptr;
    sq::gui::Button* commands_ = nullptr;
    std::vector<std::string> pins_;  ///< as shown
    std::uint64_t generation_ = 0;   ///< the preferences', as they were shown
};

/// Code's Commands pane, shown in the code's place, the screen's height
/// above the tabs: a ':' line, which searches as it is typed and runs what
/// is typed on Enter, with Close beside it; then the pins, under Pinned;
/// then every command by group, shut until tapped open: sqIDE's own
/// (File, Edit, Code, Refactor, Build, Debug, Git, Go to, App), the
/// plugins', then Neovim's by kind, with All. A group is a row with its icon
/// and how many it holds; a command a row with its name and its key in
/// Normal mode where it has one. Tapped, a command runs (`use.run`, with its
/// last arguments where it takes some); held, its pane opens (`use.hold`).
///
/// What is typed searches: a command shows when each word is in its name
/// or its group's, and every group with one opens. Once the line has an
/// argument, the rows are what the line completes to. A group shows the
/// first `most_matches` until the search narrows it, so the pane holds
/// little however many commands nvim has.
class CommandsPane final : public sq::gui::Widget, private sq::gui::TreeModel {
public:
    /// `own`: sqIDE's own commands' names (`SqBuild`), each under its group;
    /// `close`: what Close (and a command run) does.
    CommandsPane(sq::Stage& stage, ExLine& ex, std::vector<std::string> own, CommandUse use,
                 sq::Callback<void()> close);

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void act(double delta_seconds) override;
    void input_capture(sq::gui::InputEvent& event) override;

    /// The plugins' commands, each plugin's under its title, after sqIDE's
    /// own groups; the rows made again.
    void set_plugins(std::vector<std::pair<std::string, std::vector<std::string>>> groups);

    /// Shown: the line emptied and focused, the keyboard up for it.
    void opened();

    /// The most rows a group shows before the search narrows it.
    static constexpr std::size_t most_matches = 100;

private:
    /// A group of rows: `count` lines of `lines_`, from `first`: those that
    /// pass the search, of `total`.
    struct Group {
        std::string_view title;
        std::uint16_t icon = 0;  ///< the tree's number for it
        std::size_t first = 0;
        std::size_t count = 0;
        std::size_t total = 0;
        std::size_t parent = no_parent;  ///< a group's index: Neovim's kinds
        bool open = false;
        bool pins = false;  ///< the pins: a row's pin index is its place here
    };
    static constexpr std::size_t no_parent = std::numeric_limits<std::size_t>::max();

    void fill();
    /// Before what the rows name changes: made again at the next frame.
    void forget_rows() noexcept;
    /// The lines of `lines_` from `first` made a group, unless there are none.
    Group& add_group(std::string_view title, std::size_t first, std::size_t total,
                     std::size_t parent = no_parent);
    /// `name` one of `lines_` when the search finds it in it, or in `over`.
    void add_line(std::string_view name, std::initializer_list<std::string_view> over);
    [[nodiscard]] std::span<const std::string_view> lines_of(const Group& group) const noexcept {
        return std::span(lines_).subspan(group.first, group.count);
    }
    /// What keeps a group open, in opened_: its title, or "Neovim/Files".
    [[nodiscard]] std::string key_of(const Group& group) const;
    [[nodiscard]] std::uint16_t icon(std::string_view name);
    void children(sq::gui::Tree& tree, std::uint64_t parent, sq::gui::TreeChildren& out) override;
    void activated(sq::gui::Tree& tree, std::uint64_t id) override;
    void toggled(sq::gui::Tree& tree, std::uint64_t id, bool open) override;
    void held(sq::gui::Tree& tree, std::uint64_t id, float x, float y) override;
    /// A group tapped open: its title, after `Neovim/` for one of Neovim's kinds.
    [[nodiscard]] bool is_open(std::string_view title, bool in_neovim = false) const;
    void run(std::string line);

    sq::Stage& stage_;
    ExLine& ex_;
    std::vector<std::string> own_;
    CommandUse use_;
    sq::Callback<void()> close_;
    std::vector<std::pair<std::string, std::vector<std::string>>> plugins_;
    /// Close and squared's search bar (words, sqedit's match, or a command
    /// line), its field the line that runs.
    sq::gui::SearchBar* top_ = nullptr;
    sq::gui::TextField* line_ = nullptr;
    sq::gui::Tree* tree_ = nullptr;
    /// The rows, made again as the line changes (a letter typed): names of
    /// what is kept here (own_, plugins_, nvim_, pins_, completed_), not
    /// copies, so their room is all they need.
    std::vector<Group> groups_;
    std::vector<std::string_view> lines_;
    std::vector<std::string> pins_;       ///< the pins, as the rows show them
    std::vector<std::string> completed_;  ///< what a line with an argument completes to, whole
    sq::text::Query query_;               ///< shown_, read
    std::vector<std::pair<std::string, std::uint16_t>> icons_;  ///< added to the tree, by name
    std::vector<std::string> opened_;   ///< groups tapped open (their keys)
    std::vector<std::string> nvim_{};   ///< every Ex command nvim has, once asked
    bool asked_all_ = false;            ///< nvim's list asked for
    double retry_ = 0.0;                ///< seconds since it was, while none came
    std::string asked_;                 ///< the line last asked about (an argument's)
    std::string shown_;                 ///< the line the rows were made for
    bool asking_ = false;               ///< an answer still to come
    bool listing_ = false;              ///< the answer to come is nvim's whole list
    std::vector<std::string> matches_;  ///< what the line with an argument completes to
    std::uint64_t generation_ = 0;      ///< the preferences', as the pins were shown
    bool dirty_ = true;
    bool pins_read_ = false;  ///< pins_ read, at generation_
};

}  // namespace sqide
