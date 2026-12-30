// sqIDE: the GUI editor (docs/design.md, "The GUI editor"), read-only for
// now: a workspace's layouts shown as the app will show them, steered by two
// pads, the selected widget's place in its file and what it is.
//
// This file is sqIDE's own (sqterm has none of it).
//
// Squared's widgets since the rebuild's Sprint 3 (the design doc "sqIDE
// rebuild: real widgets, adaptive layout, CodeEditor"): labels, the palette's
// buttons in a Scroller, the tools' in a Flow, the preview and the pads in
// a canvas of their own.
//
//   The files: sq/names.json and sq/layouts/*.json, read as the
//   build reads them (squared's layout_file, as sqgui.reading does), so a
//   problem here is the build's, in its words. Read on the UI thread: they
//   are small, and nothing is written yet (the Editor part comes with edits).
//   The screen, top to bottom: the file and the selected widget's path
//   (rows[1][0].nodes[2], as the build names it); the preview (squared's
//   gui::LayoutView: a drag pans, a pinch zooms, a tap selects); what the
//   selected widget is; then two pads, the camera's joystick on the left,
//   the pointer's track pad on the right (a tap selects what the pointer
//   is on, a double tap the widget holding it).
//   The right drawer, quiet tabs along its foot: File (the next and the
//   previous file, Fit, Portrait or Landscape, Read again), Tree (every
//   node, a button each, indented by depth) and Model (names.json's
//   addresses, a card for the one tapped); pinned beside the work on a
//   tablet.

export module sqide:editor;

import sqterm;
import :ui;
import :palette;
import :properties;
import :scroller;
import :new_layout;
import :layout_desk;
import sq.icons;

export namespace sqide {

namespace addresses {
/// One edit, by sqgui (its command line: checked as the build checks, the
/// file's other bytes kept, a step kept for undo): {"app": DIR, "args":
/// ["move", LAYOUT, FROM, TO]}, DIR the workspace's sq_app.
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::do_> edit{"ed.edit"};
/// What became of the last: {"status": N, "output": sqgui's JSON, or why not}.
inline constexpr sq::messaging::SnapshotKey edited{"ed.edited"};
/// Write the layout files waiting in layout_saves() (layout_desk.cppm).
inline constexpr sq::messaging::Key<void, sq::messaging::do_> save{"ed.save"};
/// How the last went: {"path", "how": 0 written, 1 changed, 2 failed, "why",
/// "mark": the text's, in decimal}.
inline constexpr sq::messaging::SnapshotKey saved{"ed.saved"};
/// Open a file at a line in the workspace's own neovim (Code), through its
/// socket: {"workspace": DIR, "file": PATH, "line": N}. Nothing when that
/// neovim is not running (Home starts it at the line instead).
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::do_> go_to{"ed.goto"};
/// What clangd knows of a model's address, asked of the workspace's own
/// neovim (nvim-sqide's describe): {"workspace", "file", "line", "address",
/// "element"?}.
inline constexpr sq::messaging::Key<std::string_view, sq::messaging::do_> describe{"ed.describe"};
/// Its answer: {"address", "answer": describe's JSON, or "error"}.
inline constexpr sq::messaging::SnapshotKey described{"ed.described"};

}  // namespace addresses

/// Where the workspace's neovim listens (Code starts it with --listen).
[[nodiscard]] inline std::string nvim_socket(std::string_view workspace) {
    return std::string(workspace) + "/build/.nvim.sock";
}

/// The model's part that edits layout files: it runs sqgui, the prefix's,
/// as Workspaces runs square (the model's thread, never the UI's).
class Editor final {
public:
    static constexpr std::array takes{addresses::edit.name(), addresses::save.name(),
                                      addresses::go_to.name(), addresses::describe.name()};

    explicit Editor(sqterm::Places places) : places_(std::move(places)) {}

    void start(sq::messaging::Telegraph& /*t*/) {}
    void receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received);

private:
    /// Every waiting file written, each answered.
    void save(sq::messaging::Telegraph& t);
    void go_to(std::string_view request);
    void describe(sq::messaging::Telegraph& t, std::string_view request);
    sqterm::Places places_;
    /// What was last written to each file, by its mark.
    std::map<std::string, std::uint64_t, std::less<>> written_;
};

/// The app's icons: the APK's fonts/SymbolsNerdFontMono-Regular.ttf (Nerd
/// Fonts 3.4.0, the names sq.icons has), opened the first time one is
/// asked for. UI thread.
sq::icons::IconFont& app_icons(sq::Stage& stage);
/// Stage::set_icons' source (a layout's "icon"): `stage` is the Stage.
sq::gui::DrawablePtr icon_for(void* stage, std::string_view name);
/// The drawing surface made again: the terminal's glyphs and the icons.
void surface(void* stage, sq::graphics::Context& graphics) noexcept;

/// The workspace the editor opens (Home's path). UI thread.
void set_editor_workspace(std::string path);
/// Show the GUI editor on the open workspace, over Home.
void go_editor(sq::Stage& stage);
/// Show the GUI editor on `workspace`, at the first widget (of any layout)
/// that binds or taps `address`. UI thread.
void show_in_editor(sq::Stage& stage, std::string workspace, std::string address);
/// What a program in a session sent the app (sqterm's Drawer::message): a
/// Code session's neovim (`code:PATH`) saying `show ADDRESS` (:SqShow).
void app_message(sq::Stage& stage, std::string_view session, std::string_view text);

/// Whether a workspace has layouts for the editor (sq/layouts/).
[[nodiscard]] bool has_layouts(const std::string& workspace);
/// Whether a workspace is a squared app the GUI editor can work on: it has
/// layouts, or it is built from squared's template (sq/build/template.lua),
/// where New makes the first.
[[nodiscard]] bool is_squared_app(const std::string& workspace);

/// The GUI editor's screen: a Table of squared's widgets (the file and
/// path; the palette; the canvas; what is selected; the tools), the canvas
/// in its slot, an overlay over all of it (what is dragged, where it would
/// go), the drawers last. UI thread only.
class EditorView final : public sq::gui::Widget {
public:
    explicit EditorView(sq::Stage& stage);
    ~EditorView() override;

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    /// squared's accessibility audit of the layout shown, at its size and
    /// classes: a widget under a touch's size, an exit out of a thumb's reach.
    /// The count is in the title; a selected widget's finding, in its lines.
    /// Kept while what it is made of stays (the layout shown, its widgets'
    /// places, the skin): the title and the lines read it at every frame.
    [[nodiscard]] const std::vector<sq::gui::AuditFinding>& findings() const;
    void act(double delta_seconds) override;
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
               float stage_y) const override;
    /// Focusable, for the keys; the properties sheet's fields (a popup of
    /// their own) take what is typed.
    [[nodiscard]] bool focusable() const noexcept override { return true; }

private:
    /// The preview and the two pads, its children; it takes every finger in
    /// it and hands each to the part it went down on (both pads at once).
    class Canvas;
    /// Over the whole editor, never touched: what is dragged and where it
    /// would go, the camera pad's mode.
    class Overlay;

    /// The widgets: the Table (made again when the orientation turns, or
    /// the palette is read again), and what in it shows the editor's state.
    void build_body(bool wide);
    /// The labels: the file, the path, what is selected, the message.
    void show_texts();
    /// The preview, in this widget's coordinates.
    [[nodiscard]] sq::gui::Rectangle view_rect() const noexcept;
    /// A finger in the canvas (its coordinates): to the part it went down on.
    bool canvas_pointer(const sq::gui::PointerEvent& event);
    [[nodiscard]] bool canvas_keeps_fingers(float x, float y) const;
    bool canvas_pinch(const sq::gui::PinchEvent& event);
    void paint_overlay(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
                       float stage_y) const;
    /// A palette entry's finger, handed on by the strip toward the canvas.
    static void palette_dragged(void* context, sq::gui::Widget& pressed, float stage_x,
                                float stage_y, Scroller::DragPhase phase) noexcept;
    /// What a palette entry does on a tap: put in, or (the problems') say why.
    void palette_tapped(std::size_t i);

    sq::gui::MarginContainer* holder_ = nullptr;  ///< holds the Table
    sq::gui::Label* title_ = nullptr;
    sq::gui::Label* where_ = nullptr;
    Scroller* palette_strip_ = nullptr;
    std::vector<sq::gui::Button*> palette_buttons_;  ///< by entry; the problems' last
    std::vector<sq::gui::Button*> tool_buttons_;     ///< by Tool
    std::vector<sq::gui::Label*> detail_labels_;
    sq::gui::SelectableText* message_label_ = nullptr;
    sq::gui::Widget* canvas_slot_ = nullptr;  ///< the Table's cell the canvas covers
    Canvas* canvas_ = nullptr;
    Overlay* overlay_ = nullptr;
    std::optional<bool> built_wide_;  ///< the orientation the Table was made for
    std::vector<std::string> shown_;  ///< what the labels say, to set only what changed
    /// What the title, the lines and the audit are made of, read with no
    /// text made: when it is as it was, show_texts makes nothing and the
    /// audit is not run again (Jesse's log, 2026-12-29: every frame made the
    /// texts and ran the audit twice).
    struct Inputs final {
        std::uint64_t shown = 0;   ///< shown_generation_
        std::uint64_t places = 0;  ///< the widgets' places in the design, mixed
        const sq::gui::Skin* skin = nullptr;
        std::size_t selected = 0;
        std::size_t file = 0;
        std::size_t files = 0;
        std::uint8_t camera = 0;
        bool layout = false;
        bool preview = false;
        bool sizes = false;
        bool bad = false;
        bool operator==(const Inputs&) const = default;
    };
    [[nodiscard]] Inputs inputs() const noexcept;
    std::optional<Inputs> texts_inputs_;  ///< what the texts were last made of
    std::string texts_path_;              ///< path_ then
    std::string texts_message_;           ///< message_ then
    mutable std::optional<Inputs> findings_inputs_;
    mutable std::vector<sq::gui::AuditFinding> findings_;
    /// One more each time the preview is shown again (a file read, an edit).
    std::uint64_t shown_generation_ = 0;

    /// One of the properties (properties.cppm): its key in the file, what it
    /// was, what it is now. A cell's (pad, span, grow, fill, align) is read
    /// and written as its own words: "8", "2", "x", "end start".
    using Field = PropertyField;
    /// The selected node's object in its file, as read; nullptr: none.
    [[nodiscard]] const sq::data::JsonValue* node_json(std::string_view path) const;
    /// The edits a changed cell field of the widget at `path` makes, or why it cannot.
    [[nodiscard]] std::expected<std::vector<std::vector<std::string>>, std::string> cell_edits(
        const Field& f, const std::string& path) const;
    /// The properties sheet, over the preview: the selected widget's fields.
    void open_properties();
    void close_properties();
    /// The sheet over the preview with fields_, titled; `path` is whose keys
    /// they are (a widget's path, or "" for the file's own: a pane's shape).
    void open_sheet(std::string title, std::string path);
    /// The help marker beside `node` in its row (the next in its list), if
    /// there is one: its help card, the Properties' "help".
    [[nodiscard]] std::optional<std::size_t> help_beside(std::size_t node) const;
    void save_properties();
    /// What a key might be: names.json's addresses, the layouts, ...
    [[nodiscard]] std::vector<std::string> suggestions(std::string_view key) const;
    // The sheet's hooks (PropertiesSheet::Hooks), and its popup's.
    static void sheet_save(void* context, const std::vector<PropertyField>& fields);
    static void sheet_cancel(void* context);
    static std::vector<std::string> sheet_suggest(void* context, std::string_view key);
    static void sheet_pick_icon(void* context, std::size_t field);
    static void sheet_closed(void* context) noexcept;
    static void picker_closed(void* context) noexcept;
    /// The right drawer's tabs: Screens (the workspace's screens and panes;
    /// Fit, ...), Tree, Model.
    enum class Tab : std::uint8_t { screens, tree, model };
    [[nodiscard]] std::unique_ptr<sq::gui::Widget> make_tabs();
    /// The right drawer, opened at `tab`.
    void open_tab(Tab tab);
    /// The Tree's rows made again: every node of the file, a button each,
    /// indented by depth. In act, never from a button's own tap.
    void show_tree();
    /// The Screens' cards made again: every layout file, a card each, its
    /// kind and the open one said; then names.json's C++ screens (in act).
    void show_screens();
    /// The Model's rows and its card made again (in act, as the Tree's).
    void show_model();
    static void drawer_changed(void* context, sq::gui::Drawer& drawer, bool open) noexcept;
    void close_drawer() noexcept;
    sq::gui::TabbedPane* tabs_ = nullptr;
    Scroller* tree_list_ = nullptr;
    Scroller* screens_list_ = nullptr;
    bool screens_dirty_ = true;
    sq::gui::MarginContainer* model_page_ = nullptr;
    bool tree_dirty_ = true;
    bool model_dirty_ = true;

    /// Open file `i` (wrapping round): compiled, and shown at the next layout.
    void open(std::size_t i);
    /// show_in_editor's address, asked for: its widget found and selected.
    void show_address(const std::string& address);
    void read_again();
    /// Landscape: tools down the left, the palette down the right.
    [[nodiscard]] bool wide() const noexcept { return width() > height(); }
    /// The part at (x, y), or nullptr.
    [[nodiscard]] sq::gui::Widget* part_at(float x, float y) const noexcept;
    /// What the selected node is, a line each.
    [[nodiscard]] std::vector<std::string> describe() const;

    /// A palette entry: what it says, and the widget it puts in (JSON).
    struct Kind {
        std::string_view label;
        std::string_view json;
    };
    /// Where a palette entry or a grabbed widget dropped at (x, y) goes: onto
    /// an empty cell (a space, which it takes the place of), before or after
    /// a widget (the half it is dropped on), or at the end (dropped on nothing).
    struct Drop {
        /// At the end; on a space, in its place; before or after a widget in
        /// its list; or in a new row of its own above or below the widget's row.
        enum class Where : std::uint8_t { end, onto, before, after, above, below };
        Where where = Where::end;
        std::size_t node = sq::gui::LayoutView::none;
    };
    /// A tool: what it says, and what a tap does.
    enum class Tool : std::uint8_t {
        edit,
        remove,
        grow,
        fill,
        undo,
        redo,
        // The grid's: the selected cell's table.
        add_row,
        add_column,
        remove_row,
        remove_column,
        model,    ///< the model's addresses (names.json), and what binds each
        preview,  ///< the layout as the app shows it, and back
        sizes,    ///< the layout at three sizes (compact, medium, expanded), and back
    };
    /// The selected widget, dragged on the canvas (LayoutView's grab):
    /// where it is, then moved where it is let go.
    static void grabbed(void* context, sq::gui::LayoutView::GrabPhase phase, std::size_t node,
                        float x, float y) noexcept;
    /// Move node `node` to `at` (beside a widget, or in a space's place).
    void move_to(std::size_t node, Drop at);
    /// The widget at `from` into a new row of its own, above or below the row of `target`.
    void move_to_row(const std::string& from, const std::string& target, bool below);
    /// Preview: on, or back to editing.
    void set_preview(bool on);
    /// Sizes: the layout as the app shows it on a phone (compact), a small
    /// tablet (medium) and a big one (expanded), side by side; or back.
    void set_sizes(bool on);

    /// One edit of the open file, made now (LayoutDesk::apply): sqgui's
    /// arguments without the layout's name; `then` is the path to select.
    void request(std::vector<std::string> args, std::string then);
    /// Several edits as one (checked once, one Undo).
    void request_all(std::vector<std::vector<std::string>> edits, std::string then);
    /// The table the selected node is a cell of: its rows' path (`rows`,
    /// `rows[3][0].rows`), the cell's row and column, and each row's cells
    /// (node indexes). Nothing when nothing is selected.
    struct Grid {
        std::string rows;
        std::size_t row = 0;
        std::size_t column = 0;
        std::vector<std::vector<std::size_t>> cells;
    };
    [[nodiscard]] std::optional<Grid> grid() const;
    void use_grid(Tool tool);
    /// Put a widget in after the node at `after` (a path), in its list; with
    /// none, at the end of the last row.
    void insert(const Kind& kind, std::string_view after);
    [[nodiscard]] Drop drop_at(float x, float y) const;
    /// Where a drop can land among the widget's neighbours, and where `at` would.
    void paint_gaps(sq::gui::Painter& painter, const sq::gui::Skin& skin, Drop at, float ox,
                    float oy) const;
    void drop(const Kind& kind, Drop at);
    void use(Tool tool);
    /// An edit made, or why not: shown, `then` selected.
    void made(const std::expected<sqgui::Change, std::string>& change, std::string then);
    /// Undo's or Redo's step, shown.
    void turned(const std::optional<sqgui::History::Turn>& turn, bool back);
    /// Edits given to the model to write; its answers heard (act).
    void save_layouts();
    void saved(std::string_view json);
    std::uint64_t saved_sequence_ = 0;
    bool have_saved_ = false;
    /// What a sqgui command did (New, Rename, Landing, Add): the files read again.
    void edited(std::string_view json);

    static void selected(void* context, std::size_t node) noexcept;
    static void held(void* context, float x, float y, double seconds) noexcept;
    static void moved(void* context, float dx, float dy) noexcept;
    static void tapped(void* context, int taps) noexcept;

    sq::Stage& stage_;
    Drawers drawers_;
    std::string workspace_;
    LayoutDesk& desk_;            ///< the workspace's layouts: their text, undo and redo
    sq::gui::LayoutBook& book_;  ///< the desk's, read as the build reads them
    std::size_t file_ = 0;
    /// The file the preview shows, by name, so the same one shown again keeps its camera.
    std::string shown_name_;
    std::optional<sq::gui::Layout> layout_;  ///< the open file's, in book_'s tables
    const sq::gui::Skin* skin_ = nullptr;    ///< the skin it was laid out in (findings)
    bool show_pending_ = false;
    bool landscape_ = false;
    std::string path_;  ///< the selected node's

    // The canvas's children.
    sq::gui::LayoutView* view_ = nullptr;
    sq::gui::Size view_room_{};  ///< the preview's size as last fitted
    float covered_ = 0.0F;  ///< what an open drawer covered at the last layout (Drawers::covering)
    sq::gui::Joystick* camera_ = nullptr;
    sq::gui::TrackPad* pad_ = nullptr;
    sq::gui::Label* camera_name_ = nullptr;   ///< over the camera pad: its mode
    sq::gui::Label* pointer_name_ = nullptr;  ///< over the pointer pad
    /// Over the preview when the file did not read: why, a line each.
    sq::gui::MarginContainer* problems_ = nullptr;
    void show_problems();
    /// What the palette offers: squared's widgets and the workspace's
    /// hand-made ones (widgets/*.json), and the descriptors that are wrong.
    Palette palette_;
    /// A widget grabbed on the canvas: which, while it is.
    std::optional<std::size_t> grabbed_;
    /// The selected table cell's handles, on its widget: its span (the right
    /// edge's middle), its grow (the bottom's middle) and its fill (the
    /// bottom right corner). A grab that starts on one drags it instead of
    /// the widget; it snaps to a value, shown while it is dragged, and the
    /// lift sets it (or unsets it: span 1, grow or fill none).
    enum class Handle : std::uint8_t { none, span, grow, fill };
    Handle handle_ = Handle::none;
    float handle_x_ = 0.0F;  ///< where the handle's drag began, in view units
    float handle_y_ = 0.0F;
    /// The handles' places on node `node`, in view units; all zero when it has none.
    [[nodiscard]] std::array<sq::gui::Rectangle, 3> handles_of(std::size_t node) const;
    /// The handle at (`x`, `y`) in view units on the selected widget, or none.
    [[nodiscard]] Handle handle_at(float x, float y) const;
    /// What the dragged handle says with the finger at (`x`, `y`): "3", "x", "both", "".
    [[nodiscard]] std::string handle_value(float x, float y) const;
    /// The cells after `node` in its row, in order.
    [[nodiscard]] std::vector<std::size_t> after_in_row(std::size_t node) const;
    void paint_handles(sq::gui::Painter& painter, const sq::gui::Skin& skin, float ox,
                       float oy) const;
    /// The pointer pad's drag, as a laptop's: a tap, then a touch that
    /// slides within `regrab` of it on the selected widget, grabs it; the
    /// finger lifted drops it where the pointer is.
    double since_tap_ = 1e9;
    /// The preferences' generation Settings' GUI editor was read at (none yet).
    std::uint64_t settings_seen_ = std::numeric_limits<std::uint64_t>::max();
    bool pointer_grab_ = false;
    bool preview_ = false;
    bool sizes_ = false;
    bool sizes_pending_ = false;  ///< the three views to be shown again (layout)
    std::array<sq::gui::LayoutView*, 3> size_views_{};  ///< the canvas's, while sizes_
    std::array<sq::gui::Label*, 3> size_labels_{};
    /// Ctrl+P (and F5): preview.
    bool key_text(std::string_view text, sq::app::KeyModifiers modifiers) override;
    bool key_down(sq::app::Key key, sq::app::KeyModifiers modifiers) override;
    /// A palette entry dragged into the preview: which, and where (this
    /// widget's coordinates).
    std::optional<std::size_t> dragged_;
    float drag_x_ = 0.0F;
    float drag_y_ = 0.0F;
    std::string message_;  ///< what the last edit did, or why it was not saved
    bool message_bad_ = false;
    std::string reselect_;  ///< the path to select when the file is shown again
    std::uint64_t edited_sequence_ = 0;
    bool have_edited_ = false;

    /// The Model tab: every address names.json has, its type and verbs,
    /// how many widgets here bind it; a card for the one tapped.
    /// The nodes of this file that bind or tap `address`.
    [[nodiscard]] std::vector<std::size_t> users_of(std::string_view address) const;
    /// The C++ under sq_app/src that names `address` ("settings.sound"),
    /// opened in Code at that line; false when none does.
    bool open_address_code(std::string_view address);
    /// Where the C++ under sq_app/src names `address`: the file (from the
    /// workspace) and line; nothing when none does.
    [[nodiscard]] std::optional<std::pair<std::string, std::int64_t>> address_code(
        std::string_view address) const;
    /// Ask clangd (through Code's neovim) what the address's types are.
    void ask_types(const sq::gui::NameEntry& entry);
    void described(std::string_view json);
    std::vector<std::string> types_;  ///< the card's: what clangd said, a line each
    std::string types_for_;           ///< the address they are of
    std::uint64_t described_sequence_ = 0;
    bool have_described_ = false;
    /// Code (the workspace's nvim), at a file's line: through its socket
    /// when it runs, else started there.
    void open_code(std::string_view file, std::int64_t line);
    std::optional<std::size_t> model_card_;  ///< the address shown in the card
    std::size_t model_next_ = 0;             ///< which of its widgets Widget selects next

    /// The icon picker, a popup over the sheet while an `icon` is chosen.
    sq::gui::Widget* picker_ = nullptr;
    std::size_t picker_field_ = 0;  ///< the sheet's field it chooses for
    static void icon_chosen(void* context, std::string_view name) noexcept;
    void open_picker(std::size_t field);
    /// The properties sheet: a popup (the Ui's), while it is open.
    PropertiesSheet* sheet_ = nullptr;
    sq::gui::Popups* popups_ = nullptr;
    bool sheet_open_ = false;
    std::vector<Field> fields_;
    std::string sheet_path_;  ///< the widget the sheet is for

    /// The New sheet (a popup at the top, as the properties'): a new layout
    /// file, made by `sqgui new` and opened once it is read.
    void open_new();
    static void new_make(void* context, std::string name, std::string_view kind,
                         std::string_view shape);
    static void new_cancel(void* context);
    static void new_closed(void* context) noexcept;
    NewLayoutSheet* new_sheet_ = nullptr;
    /// One sqgui command, its words as they are (not one of the open file's
    /// edits): the model's Editor part runs it, edited() hears.
    void ask_sqgui(const std::vector<std::string>& args);
    /// The open screen made the landing: `sqgui landing NAME`.
    void make_landing();
    /// The Rename sheet for the open layout; done, `sqgui rename OLD NEW`
    /// (its taps and the landing with it), then the file opened by its new name.
    void open_rename();
    static void rename_done(void* context, std::string name);
    static void rename_cancel(void* context);
    static void rename_closed(void* context) noexcept;
    NameSheet* rename_sheet_ = nullptr;
    std::string open_after_;  ///< the layout to open when the files are read again

    /// Which part each finger went down on, until it is lifted.
    std::vector<std::pair<std::int64_t, sq::gui::Widget*>> held_;
    bool pinch_on_view_ = false;

    /// The camera pad's modes, each a small toggle beside it: Lock (no
    /// pan, no zoom: a drag and drop is safer; a pinch zooms the editor's
    /// own UI) and Zoom (pushed up, in; down, out). Neither: it pans.
    enum class CameraMode : std::uint8_t { pan, locked, zoom };
    CameraMode camera_mode_ = CameraMode::pan;
    sq::gui::LayoutView::Camera locked_at_{};  ///< where a locked camera stays
    sq::gui::ToggleButton* lock_button_ = nullptr;
    sq::gui::ToggleButton* zoom_button_ = nullptr;
    /// The camera in `mode`, its toggles saying so, the message what it does.
    void set_camera_mode(CameraMode mode);
    /// The pointer pad's finger, in its own units: at an edge, the pointer
    /// keeps going that way.
    std::optional<std::int64_t> pad_finger_;
    float pad_finger_x_ = 0.0F;
    float pad_finger_y_ = 0.0F;
    /// Where the pad's finger went down, and whether it has moved further
    /// than a tap's slop since: only a finger that moved pushes at the edge.
    float pad_down_x_ = 0.0F;
    float pad_down_y_ = 0.0F;
    bool pad_dragged_ = false;
    /// What a finger on a pad does to the editor beside the pad's own work.
    void watch_pad(const sq::gui::Widget& part, const sq::gui::PointerEvent& local);
    void act_pads(double seconds);
    void keep_camera() noexcept;  ///< a locked camera put back where it was
};

/// The screen: over Home, from its GUI editor button.
struct EditorScreen {
    static constexpr std::string_view name = "editor";
    static void build(sq::gui::LayoutWriter& root);
};

/// The custom node's maker (Stage::custom).
std::unique_ptr<sq::gui::Widget> make_editor(sq::Stage& stage);

/// Settings' GUI editor section (sqterm::add_settings).
[[nodiscard]] sq::SettingSection editor_settings() noexcept;

}  // namespace sqide
