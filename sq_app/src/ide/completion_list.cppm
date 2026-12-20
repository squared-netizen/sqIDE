// sqIDE: CompletionList, the completions to pick from while typing, on a
// ground the code shows through a little (Jesse, 2026-12-19: "it should
// scroll and the background should be somewhat translucent").
//
// Two shapes, as Settings' Code section places it: a strip of names in one
// row just above the keyboard, under the thumbs (the default), or a column
// of rows under the caret. A tap picks one; a drag along it scrolls. It never
// takes focus, so the code view keeps the keyboard.
//
// Each item is text the widget paints itself, not a button: a button's
// ground is the skin's and opaque, and the painter has no alpha of its own.
//
// This file is sqIDE's own (sqterm has none of it).

export module sqide:completion_list;

import sqterm;
import std;

export namespace sqide {

class CompletionList final : public sq::gui::Widget {
public:
    enum class Shape : std::uint8_t { strip, column };
    struct Item {
        std::string label;
        std::string detail;  ///< shown muted after the label in a column; not in a strip
        /// A form (a snippet: a loop, a call with its arguments as stops),
        /// marked so, not a name alone (Jesse, 2026-12-20: "different
        /// options in a popup with an indicator for which one it is").
        bool form = false;
    };
    /// What marks a form, before its label, in the accent colour.
    static constexpr std::string_view form_mark = "{} ";
    /// Told the index of the item tapped.
    using Picked = void (*)(void* context, std::size_t index) noexcept;

    /// How opaque the ground is: the code shows through a little.
    static constexpr float ground_alpha = 0.82F;
    /// Rows a column shows before it scrolls.
    static constexpr std::size_t most_rows = 6;
    /// Space around an item's text, in logical units.
    static constexpr float pad = 10.0F;
    /// A strip's least height: a thumb's target.
    static constexpr float strip_least = 40.0F;

    explicit CompletionList(Shape shape = Shape::strip) noexcept : shape_(shape) {}

    void set_shape(Shape shape) noexcept;
    [[nodiscard]] Shape shape() const noexcept { return shape_; }
    /// The items, best first; the scroll back at the start.
    void set_items(std::vector<Item> items);
    [[nodiscard]] std::size_t size() const noexcept { return items_.size(); }
    /// The item marked as the one keys would put in (nvim's menu: Ctrl-N,
    /// Ctrl-P move it); none for the server's list. Kept in view.
    void set_chosen(std::optional<std::size_t> chosen) noexcept;
    void set_on_pick(Picked picked, void* context) noexcept {
        picked_ = picked;
        picked_context_ = context;
    }

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
               float stage_y) const override;
    bool pointer_event(const sq::gui::PointerEvent& event) override;
    /// As a button is: a touch on it leaves the focus where it was, so the
    /// code view keeps the keyboard while the list is scrolled or tapped.
    [[nodiscard]] bool focusable() const noexcept override { return true; }
    [[nodiscard]] bool focus_on_touch() const noexcept override { return false; }

private:
    /// Each item's start along the list, and one past the last's end.
    void measure(sq::gui::Painter& painter, const sq::gui::Skin& skin) const;
    [[nodiscard]] float length() const noexcept { return starts_.empty() ? 0.0F : starts_.back(); }
    [[nodiscard]] float room() const noexcept {
        return shape_ == Shape::strip ? width() : height();
    }
    [[nodiscard]] float most_scroll() const noexcept { return std::max(0.0F, length() - room()); }
    [[nodiscard]] std::optional<std::size_t> item_at(float along) const noexcept;

    Shape shape_;
    std::vector<Item> items_;
    mutable std::vector<float> starts_;
    mutable float row_h_ = 0.0F;
    mutable bool measured_ = false;
    float scroll_ = 0.0F;
    std::optional<std::int64_t> pointer_;
    float down_along_ = 0.0F;
    float last_along_ = 0.0F;
    bool dragging_ = false;
    std::optional<std::size_t> pressed_;
    std::optional<std::size_t> chosen_;
    bool reveal_chosen_ = false;
    Picked picked_ = nullptr;
    void* picked_context_ = nullptr;
};

}  // namespace sqide
