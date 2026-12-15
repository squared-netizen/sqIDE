// sqIDE: Code's commands, as Neovim has them. The Commands sheet is a ':'
// line: what is typed is completed as Tab completes it after ':' (a match
// tapped is put in), Run runs it as typed after ':', Pin keeps it in the
// right drawer. sqIDE's own commands are Ex commands too (`:SqBuild`,
// `:SqProblems`), so one name works in the sheet, after ':' in the code and
// in a pin. With Vim keys off there is no nvim: the line completes and runs
// sqIDE's own commands alone.
//
// The right drawer holds Commands… and the pins, nothing else; nothing is
// pinned until it is. The pins are Ex lines, kept in the preferences
// (`code.pins`, one to a line, in order).
//
// This file is sqIDE's own (sqterm has none of it).

export module sqide:commands;

import sqterm;
import :ui;
import :scroller;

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

/// The sheet's list under its line: the pins (a box to unpin, the line to
/// run, arrows to move it) while the line is empty; what the line completes
/// to while it is not, each match put into the line when tapped.
class CommandList final : public sq::gui::Widget {
public:
    /// `ran`: the sheet closes (a pin tapped), before the line runs.
    CommandList(ExLine& ex, sq::gui::TextField& line, std::function<void()> ran);

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void act(double delta_seconds) override;

private:
    void fill();

    ExLine& ex_;
    sq::gui::TextField& line_;
    std::function<void()> ran_;
    Scroller* scroller_ = nullptr;
    sq::gui::Table* rows_ = nullptr;  ///< the scroller's content: how tall the list wants to be
    std::string asked_;               ///< the line last asked about
    bool asking_ = false;             ///< an answer still to come
    std::vector<std::string> matches_;
    std::uint64_t generation_ = 0;  ///< the preferences', as the pins were shown
    bool dirty_ = true;
};

/// The right drawer's content: Commands… (the sheet), then the pins, each
/// a button that runs its line. Made again when the pins change.
class PinnedPanel final : public sq::gui::Widget {
public:
    /// `before`: what a button does first (the drawer closed); `sheet`: Commands….
    PinnedPanel(ExLine& ex, std::function<void()> before, std::function<void()> sheet);

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void act(double delta_seconds) override;

private:
    void fill();

    ExLine& ex_;
    std::function<void()> before_;
    std::function<void()> sheet_;
    Scroller* scroller_ = nullptr;
    sq::gui::Table* rows_ = nullptr;  ///< the scroller's content
    std::vector<std::string> shown_;  ///< the pins it was made from
    std::uint64_t generation_ = 0;
};

}  // namespace sqide
