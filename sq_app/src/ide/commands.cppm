// sqIDE: Code's commands, as the reference's Commands sheet has them: every
// command a screen can do, found by a search, in sections with their counts
// (folded until tapped), each with its shortcut; the pinned ones first, in
// their order, each with a box to unpin and arrows to move it. The pinned
// commands are also the right drawer's buttons. The pins are kept in the
// preferences (`code.pinned`: their ids, in order).
//
// This file is sqIDE's own (sqterm has none of it).

export module sqide:commands;

import sqterm;
import :ui;
import :scroller;

export namespace sqide {

/// Something a screen does, by name.
struct Command {
    std::string id;        ///< what the pins keep
    std::string name;      ///< what it says
    std::string section;   ///< File, Edit, Run, Navigate
    std::string shortcut;  ///< Ctrl+S; empty for none
    std::function<void()> run;
};

/// The pins kept, by id, in order; `fallback` when none are kept.
[[nodiscard]] std::vector<std::string> pinned_commands(std::string_view fallback);
void pin_commands(const std::vector<std::string>& ids);

/// The commands that are pinned, in their order.
[[nodiscard]] std::vector<const Command*> pinned_of(const std::vector<Command>& commands,
                                                    std::string_view fallback);

/// The sheet's list: the pinned, then the sections, as `search` (the
/// sheet's field) filters them. A command tapped: `ran` (the sheet closes),
/// then it runs.
class CommandList final : public sq::gui::Widget {
public:
    CommandList(const std::vector<Command>& commands, std::string fallback,
                const sq::gui::TextField& search, std::function<void()> ran);

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void act(double delta_seconds) override;

private:
    void fill();

    const std::vector<Command>& commands_;
    std::string fallback_;
    const sq::gui::TextField& search_;
    std::function<void()> ran_;
    Scroller* scroller_ = nullptr;
    std::string searched_;
    std::set<std::string> open_sections_;
    bool dirty_ = true;
};

/// The right drawer's content: the pinned commands, each a button, then
/// Commands…, which opens the sheet. Made again when the pins change.
class PinnedPanel final : public sq::gui::Widget {
public:
    /// `before`: what a button does first (the drawer closed); `sheet`: Commands….
    PinnedPanel(const std::vector<Command>& commands, std::string fallback,
                std::function<void()> before, std::function<void()> sheet);

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void act(double delta_seconds) override;

private:
    void fill();

    const std::vector<Command>& commands_;
    std::string fallback_;
    std::function<void()> before_;
    std::function<void()> sheet_;
    sq::gui::Table* rows_ = nullptr;
    std::string shown_;
    std::uint64_t generation_ = 0;
};

}  // namespace sqide
