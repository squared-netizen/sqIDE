// sqIDE: the GUI editor's outline: the layout as a tree, a line for each
// widget, what a container holds indented under it (sqgui's
// docs/plans/gui-editor-on-the-go.md, D30).
//
// This file is sqIDE's own (sqterm has none of it).
//
//   A line is an icon and a few words. The first widget of a table's row has
//   the row's number before it. A container has a mark, > or v: a tap there
//   shuts or opens it. A tap on the words chooses the widget; twice, its
//   words are edited. Held, it is chosen, and then dragged to a place drawn
//   as the finger goes, or let go where it is for the commands' menu (a
//   right-click opens it too). A finger that moves before the hold scrolls.
//   The preview answers the same touches the same way.
//
// It draws itself, in one widget: a layout of a hundred cells is one actor,
// and a still frame makes nothing. The editor gives it its lines (`Item`),
// the open ones only, and hears what was touched (`Hooks`) as places in the
// file.

export module sqide:outline;

import sqterm;
import std;
import sqgui.structure;

export namespace sqide {

/// Where a dragged widget goes: beside, over, under or into the thing at `path`.
struct DropSpot {
    std::string path;
    sqgui::Where where = sqgui::Where::after;
    bool operator==(const DropSpot&) const = default;
};

class Outline final : public sq::gui::Widget {
public:
    struct Item {
        std::string path;    ///< the widget it is
        std::string words;   ///< its own, its address's, or its type
        std::string detail;  ///< said quietly after them: where a layer's is pinned
        std::string number;  ///< its row's, on the row's first; else empty
        sq::gui::DrawablePtr icon;
        std::uint8_t depth = 0;
        bool branch = false;  ///< holds others: opened and shut
        bool open = false;
        bool in_row = false;        ///< in a table's row: a new row can go over and under it
        bool ends_row = false;      ///< the last of its row
        bool empty = false;         ///< a space: an empty cell, taken by what is put on it
        bool hidden = false;        ///< not shown at the preview's size (its "when")
        bool marked = false;        ///< the audit found something
        bool holds_choice = false;  ///< shut, with what is chosen in it
    };
    struct Hooks {
        void* context = nullptr;
        void (*choose)(void* context, const std::string& path) = nullptr;
        void (*open)(void* context, const std::string& path) = nullptr;
        /// A container's mark tapped: shut it, or open it.
        void (*toggle)(void* context, const std::string& path) = nullptr;
        /// Held and let go, or a right-click: where, on the stage.
        void (*menu)(void* context, const std::string& path, float x, float y) = nullptr;
        void (*drop)(void* context, const std::string& path, const DropSpot& where) = nullptr;
        /// Dropped where nothing is drawn.
        void (*missed)(void* context) = nullptr;
    };

    explicit Outline(Hooks hooks) noexcept : hooks_(hooks) {}

    void set_items(std::vector<Item> items);
    [[nodiscard]] const std::vector<Item>& items() const noexcept { return items_; }
    /// The place drawn as chosen, a widget's or a row's; nothing is told.
    void set_chosen(std::string path);
    /// A line's height: a finger's, in this window's units.
    void set_line_height(float tall);
    /// Where the line for `path` is, in its own units; nothing when none is.
    [[nodiscard]] std::optional<sq::gui::Rectangle> bounds_of(std::string_view path) const;
    /// Where a tap opens or shuts the container at `path`.
    [[nodiscard]] std::optional<sq::gui::Rectangle> mark_of(std::string_view path) const;
    /// The pane it scrolls in: a drag held at its edge scrolls it.
    void set_pane(sq::gui::ScrollPane* pane) noexcept { pane_ = pane; }
    [[nodiscard]] bool dragging() const noexcept { return dragging_; }

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x,
               float y) const override;
    bool pointer_event(const sq::gui::PointerEvent& event) override;
    /// Held: the finger is its own, not the pane's to scroll with.
    [[nodiscard]] bool keeps_drag(float dx, float dy) const noexcept override;
    void act(double delta_seconds) override;

private:
    static constexpr std::size_t none = std::numeric_limits<std::size_t>::max();
    [[nodiscard]] std::size_t at(float y) const noexcept;
    /// Where the words of line `i` begin; a container's mark and icon are before it.
    [[nodiscard]] float words_at(const Item& item) const noexcept;
    /// Where the dragged thing would go with the finger where it is.
    [[nodiscard]] std::optional<DropSpot> spot() const;
    void paint_spot(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x, float y) const;
    void let_go() noexcept;

    Hooks hooks_;
    std::vector<Item> items_;
    /// Each line's words, cut to its room: made in layout, so drawing makes none.
    std::vector<std::string> cut_;
    std::string chosen_;
    float tall_ = 48.0F;
    sq::gui::ScrollPane* pane_ = nullptr;

    std::optional<std::int64_t> finger_;
    std::size_t pressed_ = none;
    float down_x_ = 0.0F;
    float down_y_ = 0.0F;
    float finger_x_ = 0.0F;
    float finger_y_ = 0.0F;
    double held_for_ = 0.0;
    bool held_ = false;
    bool moved_ = false;
    bool dragging_ = false;
    double since_tap_ = 1e9;
    std::string last_tap_;
};

/// A place to go in words, for what is dragged there: "beside it", "in a new row under it".
[[nodiscard]] std::string_view spot_words(sqgui::Where where) noexcept;

}  // namespace sqide
