// sqIDE: the GUI editor's outline: a layout's rows and cells as they are in
// the file, a band for each row and a tile for each cell in it, a container's
// own rows under the row it is in (sqgui's docs/plans/gui-editor.md, Sprint 3).
//
// This file is sqIDE's own (sqterm has none of it).
//
//   A tap on a tile chooses the widget, on a row's number the row; twice, its
//   words are edited. Held, it is chosen, and then dragged to a place drawn
//   as the finger goes, or let go where it is for the commands' menu (a
//   right-click opens it too). A row's + adds a widget at its end, + Row one
//   in a new row. A finger that moves before the hold scrolls. The preview
//   answers the same touches the same way.
//
// It draws itself, in one widget: a layout of a hundred cells is one actor,
// and a still frame makes nothing. The editor gives it its lines (`Item`),
// and hears what was touched (`Hooks`) as places in the file.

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
        enum class Kind : std::uint8_t {
            row,      ///< a row's number, at the start of its band
            group,    ///< the same for a container with no rows (a flow, a stack): its icon
            widget,   ///< a cell's tile
            add,      ///< the + at the end of the row or group
            add_row,  ///< + Row, after a table's last
        };
        Kind kind = Kind::widget;
        std::string path;   ///< what it is; an add's: the row or container it adds to
        std::string words;  ///< a widget's; a row's number
        sq::gui::DrawablePtr icon;
        std::uint8_t depth = 0;
        bool empty = false;   ///< a space: drawn as a gap, taken by what is put on it
        bool hidden = false;  ///< not shown at the preview's size (its "when")
        bool marked = false;  ///< the audit found something
    };
    struct Hooks {
        void* context = nullptr;
        void (*choose)(void* context, const std::string& path) = nullptr;
        void (*open)(void* context, const std::string& path) = nullptr;
        /// Held and let go, or a right-click: where, on the stage.
        void (*menu)(void* context, const std::string& path, float x, float y) = nullptr;
        void (*add)(void* context, const DropSpot& where) = nullptr;
        void (*drop)(void* context, const std::string& path, const DropSpot& where) = nullptr;
        /// Dropped where nothing is drawn.
        void (*missed)(void* context) = nullptr;
    };

    explicit Outline(Hooks hooks) noexcept : hooks_(hooks) {}

    void set_items(std::vector<Item> items);
    [[nodiscard]] const std::vector<Item>& items() const noexcept { return items_; }
    /// The place drawn as chosen; nothing is told.
    void set_chosen(std::string path);
    /// Where the item for `path` is, in its own units; nothing when none is.
    [[nodiscard]] std::optional<sq::gui::Rectangle> bounds_of(std::string_view path) const;
    [[nodiscard]] std::optional<sq::gui::Rectangle> bounds_of(std::string_view path,
                                                              Item::Kind kind) const;
    /// The pane it scrolls in: a drag held at its edge scrolls it.
    void set_pane(sq::gui::ScrollPane* pane) noexcept { pane_ = pane; }
    [[nodiscard]] bool dragging() const noexcept { return dragging_; }

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    [[nodiscard]] float height_for_width(sq::gui::Painter& painter, const sq::gui::Skin& skin,
                                         float width) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x,
               float y) const override;
    bool pointer_event(const sq::gui::PointerEvent& event) override;
    /// Held: the finger is its own, not the pane's to scroll with.
    [[nodiscard]] bool keeps_drag(float dx, float dy) const noexcept override;
    void act(double delta_seconds) override;

private:
    static constexpr std::size_t none = std::numeric_limits<std::size_t>::max();
    /// Each item's place at `width`; how tall they all are.
    float place(float width, std::vector<sq::gui::Rectangle>* out) const;
    [[nodiscard]] std::size_t at(float x, float y) const noexcept;
    /// Where the dragged thing would go with the finger where it is.
    [[nodiscard]] std::optional<DropSpot> spot() const;
    void paint_spot(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x, float y) const;
    void let_go() noexcept;

    Hooks hooks_;
    std::vector<Item> items_;
    std::vector<sq::gui::Rectangle> places_;
    /// Each item's words, cut to its tile: made in layout, so drawing makes none.
    std::vector<std::string> cut_;
    std::string chosen_;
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

}  // namespace sqide
