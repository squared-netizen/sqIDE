// sqIDE: Scroller, a widget that scrolls one other along one axis, dragged
// from anywhere in it, its buttons included: as squared's List does, a
// finger that moves more than `slop` on a button scrolls instead of tapping.
//
// This file is sqIDE's own (sqterm has none of it).
//
// It can also hand a finger on: one that goes down on one of its content's
// widgets and leaves across, toward `out` (the GUI editor's palette, toward
// the canvas), is told to its owner (set_on_drag_out) until it is lifted,
// the button under it let go.

module;

#include "../sqterm.hpp"

export module sqide:scroller;

import std;

export namespace sqide {

class Scroller final : public sq::gui::Widget {
public:
    enum class Axis : std::uint8_t { x, y };
    enum class DragPhase : std::uint8_t { begin, move, drop, cancel };
    /// A finger handed on: the content's widget it went down on, and where it
    /// is (stage coordinates).
    using DragOut = void (*)(void* context, sq::gui::Widget& pressed, float stage_x, float stage_y,
                             DragPhase phase) noexcept;

    /// How far a finger moves, in logical units, before it scrolls.
    static constexpr float slop = 10.0F;

    explicit Scroller(Axis axis = Axis::y);

    /// The one widget it scrolls; ownership moves to the scroller.
    sq::gui::Widget& set_content(std::unique_ptr<sq::gui::Widget> content);
    [[nodiscard]] sq::gui::Widget* content() noexcept { return content_; }

    [[nodiscard]] Axis axis() const noexcept { return axis_; }
    /// How far along it is scrolled, kept inside the content.
    void set_scroll(float offset) noexcept;
    [[nodiscard]] float scroll() const noexcept { return scroll_; }

    /// A finger leaving across toward `direction` (+1: toward larger x or y,
    /// -1: smaller) is handed to `out`; nullptr for none.
    void set_on_drag_out(DragOut out, void* context, float direction) noexcept;

    /// Across: the content's; along: nothing (it grows to the room it is given).
    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    [[nodiscard]] sq::gui::Size minimum_size(sq::gui::Painter& painter,
                                             const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    /// Dragged where none of its content took the finger.
    bool pointer_event(const sq::gui::PointerEvent& event) override;

private:
    enum class State : std::uint8_t { none, pressing, scrolling, out };
    void watch(sq::gui::InputEvent& event);
    void scroll_by(float delta) noexcept;
    [[nodiscard]] float most_scroll() const noexcept;
    [[nodiscard]] sq::gui::Widget* child_of(sq::gui::Actor* actor) noexcept;

    Axis axis_;
    sq::gui::Widget* content_ = nullptr;
    float scroll_ = 0.0F;
    std::optional<std::int64_t> pointer_;
    State state_ = State::none;
    float start_along_ = 0.0F;
    float start_across_ = 0.0F;
    float last_ = 0.0F;
    sq::gui::Widget* pressed_ = nullptr;
    DragOut out_ = nullptr;
    void* out_context_ = nullptr;
    float out_direction_ = 1.0F;
    std::optional<std::int64_t> own_pointer_;  ///< pointer_event's drag
    float own_last_ = 0.0F;
};

}  // namespace sqide
