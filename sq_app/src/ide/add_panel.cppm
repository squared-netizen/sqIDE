// sqIDE: what the GUI editor's Add opens: every widget there is to add, a
// button each, under where it will go (sqgui's
// docs/plans/gui-editor-decisions.md, D5). A popup over the preview; a tap
// on one adds it and closes the panel.
//
// This file is sqIDE's own (sqterm has none of it).

export module sqide:add_panel;

import sqterm;
import :palette;
import std;
import sqgui.structure;

export namespace sqide {

class AddPanel final : public sq::gui::Widget {
public:
    struct Hooks {
        void* context = nullptr;
        /// Entry `entry` of the palette, `where` of the target.
        void (*add)(void* context, std::size_t entry, sqgui::Where where) = nullptr;
        /// The problems' button: the descriptors that are wrong.
        void (*problems)(void* context) = nullptr;
    };
    /// A place there is a choice of, and its word: Before, After.
    struct Place {
        sqgui::Where where = sqgui::Where::after;
        std::string_view word;
    };

    /// `target`: what it goes beside, in words; `places`: where it may go,
    /// `chosen` the one it opens on.
    AddPanel(sq::Stage& stage, const Palette& palette, std::string target,
             std::span<const Place> places, std::size_t chosen, Hooks hooks, sq::gui::Size size);
    ~AddPanel() override;

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x,
               float y) const override;
    /// A tap between its buttons stays on it.
    bool pointer_event(const sq::gui::PointerEvent& /*event*/) override { return true; }

private:
    Hooks hooks_;
    sq::gui::Size size_;
    sqgui::Where where_;
    sq::gui::Table* body_ = nullptr;
    std::unique_ptr<sq::gui::ButtonGroup> group_;
};

}  // namespace sqide
