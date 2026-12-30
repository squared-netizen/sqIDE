// sqIDE: the GUI editor (docs/design.md, "The GUI editor"; sqgui's
// docs/plans/gui-editor.md and gui-editor-decisions.md): a workspace's
// layouts shown as the app will show them, and edited by touch.
//
// This file is sqIDE's own (sqterm has none of it).
//
//   Held sideways, five places that never move (D1): along the top, the
//   screen's name, where the choice is, Undo and Redo, and how it is looked
//   at; the outline on the left (outline.cppm); the preview in the middle
//   (squared's gui::LayoutView); what is chosen on the right
//   (inspector.cppm), what happened under it; the commands under the outline
//   and the preview. Upright, the same, one over the other.
//   What is chosen is a place in the file (`path_`): a widget
//   (rows[1][0]), a row (rows[1]), or the screen itself (""). The outline,
//   the preview, the inspector and the commands all go by it.
//   An edit is one of sqgui's commands on the file's text, made and shown at
//   once (layout_desk.cppm); the program sqgui makes, renames and lands
//   files.
//   The right drawer has the workspace's screens and panes, and the model's
//   addresses (editor_pages.cpp).

export module sqide:editor;

import sqterm;
import :ui;
import :palette;
import :scroller;
import :new_layout;
import :layout_desk;
import :outline;
import :inspector;
import sq.icons;
import sqgui.structure;
import sqgui.history;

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

/// The workspace asked for (set_editor_workspace), and the address
/// show_in_editor asked for, taken (empty when none).
[[nodiscard]] const std::string& asked_editor_workspace() noexcept;
[[nodiscard]] std::string take_editor_show();
/// The layouts folder made for an app that has none; empty when it could not be.
[[nodiscard]] std::string make_layouts_folder(const std::string& workspace);

/// Whether a workspace has layouts for the editor (sq/layouts/).
[[nodiscard]] bool has_layouts(const std::string& workspace);
/// Whether a workspace is a squared app the GUI editor can work on: it has
/// layouts, or it is built from squared's template (sq/build/template.lua),
/// where New makes the first.
[[nodiscard]] bool is_squared_app(const std::string& workspace);

/// The GUI editor's screen. UI thread only.
class EditorView final : public sq::gui::Widget {
public:
    explicit EditorView(sq::Stage& stage);
    ~EditorView() override;

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void act(double delta_seconds) override;
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
               float stage_y) const override;
    /// Focusable, for the keys: a touch beside a field takes the focus back.
    [[nodiscard]] bool focusable() const noexcept override { return true; }
    /// A tap on the rows or the preview ends a line being typed, and its keyboard.
    [[nodiscard]] bool focus_on_touch() const noexcept override { return true; }
    bool key_text(std::string_view text, sq::app::KeyModifiers modifiers) override;
    bool key_down(sq::app::Key key, sq::app::KeyModifiers modifiers) override;

    /// What a button, a menu, a key and the two views all do.
    enum class Command : std::uint8_t {
        add,
        left,
        right,
        up,
        down,
        duplicate,
        wrap,  ///< asks in what
        wrap_table,
        wrap_flow,
        wrap_scroll,
        wrap_stack,
        unwrap,
        column,  ///< asks which
        add_column,
        remove_column,
        remove,
        edit_words,
        choose_row,
        undo,
        redo,
        blueprint,
        fit,
        preview,
        sizes,
        turn,
        screens,
        model,
        read_again,
        new_layout,
        rename,
        landing,
    };
    void run(Command command);
    /// The place of node `node` of the layout shown, as sqgui has it.
    [[nodiscard]] const std::string& path_of(std::size_t node) const { return paths_.at(node); }
    /// The button that runs it; null for one only a menu has.
    [[nodiscard]] sq::gui::Button* button_of(Command command) const noexcept;

private:
    /// The preview, and the pads when Settings asks for them; it takes every
    /// finger in it and hands each to the part it went down on.
    class Canvas;
    /// Over the whole editor, never touched: what is dragged and where it
    /// would go, the chosen widget's handles.
    class Overlay;
    /// The place chosen, each step of the way a touch.
    class Crumbs;

    // ---- the parts (editor.cpp) ----
    void build_bar();
    void build_commands();
    [[nodiscard]] sq::gui::Button* icon_button(std::string_view icon, std::string_view words,
                                               Command command);
    void place_wide(sq::gui::Painter& painter, const sq::gui::Skin& skin, float room);
    void place_commands(sq::gui::Painter& painter, const sq::gui::Skin& skin,
                        sq::gui::Rectangle at);
    void place_upright(sq::gui::Painter& painter, const sq::gui::Skin& skin, float room);
    /// Sideways: everything beside everything else.
    [[nodiscard]] bool wide() const noexcept { return width() > height(); }

    sq::gui::Button* screen_ = nullptr;  ///< the file's name; its menu, the others
    Crumbs* crumbs_ = nullptr;
    sq::gui::Button* undo_ = nullptr;
    sq::gui::Button* redo_ = nullptr;
    sq::gui::ToggleButton* blueprint_button_ = nullptr;
    sq::gui::ToggleButton* fit_button_ = nullptr;
    sq::gui::ToggleButton* preview_button_ = nullptr;
    sq::gui::Button* more_ = nullptr;
    sq::gui::ScrollPane* outline_pane_ = nullptr;
    Outline* outline_ = nullptr;
    Canvas* canvas_ = nullptr;
    sq::gui::Rectangle commands_at_;  ///< where the commands' buttons are
    /// The commands' buttons, each always there; one that cannot act is dim.
    std::vector<std::pair<Command, sq::gui::Button*>> command_buttons_;
    Inspector* inspector_ = nullptr;
    sq::gui::SelectableText* message_label_ = nullptr;
    sq::gui::Widget* message_box_ = nullptr;
    /// Upright: the outline or the inspector, in one place.
    sq::gui::ToggleButton* rows_tab_ = nullptr;
    sq::gui::ToggleButton* about_tab_ = nullptr;
    std::unique_ptr<sq::gui::ButtonGroup> tabs_group_;
    Overlay* overlay_ = nullptr;

    // ---- what is shown ----
    /// Open file `i` (wrapping round), nothing chosen.
    void open(std::size_t i);
    /// The open file as the desk has it now, `choose` chosen (or what is
    /// left of the way to it).
    void show_again(std::string choose);
    void read_again();
    /// show_in_editor's address, asked for: its widget found and chosen.
    void show_address(const std::string& address);
    void say(std::string what, bool bad = false);
    /// The first file that did not read, if one did not.
    void say_unread();
    /// The outline's lines made again.
    void fill_outline();
    void outline_rows(std::vector<Outline::Item>& out, std::string_view table, std::size_t first,
                      std::size_t last, std::uint8_t depth) const;
    void outline_container(std::vector<Outline::Item>& out, std::size_t node,
                           std::uint8_t depth) const;
    [[nodiscard]] Outline::Item tile(std::size_t node, std::uint8_t depth) const;
    /// A few words for a widget: its own, its address's last, or its type.
    [[nodiscard]] std::string words_of(std::size_t node) const;
    /// A type's icon, the palette's.
    [[nodiscard]] sq::gui::DrawablePtr icon_of(sq::gui::NodeType type) const;
    /// The inspector filled with what is chosen.
    void fill_inspector();
    [[nodiscard]] std::vector<Property> screen_properties() const;
    [[nodiscard]] std::vector<Property> row_properties() const;
    [[nodiscard]] std::vector<Property> widget_properties(std::size_t node) const;
    /// The line that says how the widget sits where it is.
    [[nodiscard]] std::string placement(std::size_t node) const;
    /// The addresses a widget of this type can show, each fitting its type.
    [[nodiscard]] std::vector<std::string> addresses_for(sq::gui::NodeType type) const;
    [[nodiscard]] std::vector<std::string> taps() const;
    /// The help marker beside `node` in its row, if there is one.
    [[nodiscard]] std::optional<std::size_t> help_beside(std::size_t node) const;
    /// Which buttons can act on what is chosen, the counts of Undo and Redo.
    void show_enabled();
    /// squared's accessibility audit of the layout shown, run when it has
    /// been laid out again.
    void audit();
    void show_problems();

    // ---- choosing ----
    void choose(std::string path);
    [[nodiscard]] std::optional<std::size_t> node_at_path(std::string_view path) const noexcept;
    /// Where the thing at `path` is in the preview, in its units.
    [[nodiscard]] sq::gui::Rectangle rect_of(std::string_view path) const noexcept;
    /// One level up; false when nothing is chosen.
    bool choose_holder();
    static bool took_back(void* context) noexcept;
    void move_choice(sq::app::Key key);

    // ---- editing ----
    /// An edit of the open file: shown and saved, or why not said.
    bool apply(sqgui::Changed made, std::string_view run = {});
    void turned(const std::optional<sqgui::History::Turn>& turn, bool back);
    void save_layouts();
    void saved(std::string_view json);
    /// What a sqgui command did (New, Rename, Landing, Add): the files read again.
    void edited(std::string_view json);
    static void property_changed(void* context, const std::string& key, const std::string& value,
                                 bool typing);
    [[nodiscard]] sqgui::Changed property_edit(const std::string& path, const std::string& key,
                                               const std::string& value) const;
    /// The panel of widgets, for a place: closed by the tap that adds one.
    void open_add(DropSpot at);
    static void add_chosen(void* context, std::size_t entry, sqgui::Where where);
    static void add_problems(void* context);
    static void add_closed(void* context) noexcept;
    /// A menu at a point of the stage, or under a button.
    void open_menu(std::unique_ptr<sq::gui::ContextMenu> menu, float x, float y);
    void open_menu_under(std::unique_ptr<sq::gui::ContextMenu> menu, sq::gui::Widget& button);
    [[nodiscard]] std::unique_ptr<sq::gui::ContextMenu> choice_menu();
    void ask_wrap(sq::gui::Widget* under);
    void ask_column(sq::gui::Widget* under);
    void ask_screen();
    void ask_more();
    static void menu_chosen(void* context, std::uint32_t id);

    // ---- the preview (editor_canvas.cpp) ----
    /// The preview, in this widget's coordinates.
    [[nodiscard]] sq::gui::Rectangle view_rect() const noexcept;
    bool canvas_pointer(const sq::gui::PointerEvent& event);
    [[nodiscard]] bool canvas_keeps_fingers(float x, float y) const;
    bool canvas_pinch(const sq::gui::PinchEvent& event);
    void place_canvas(sq::gui::Painter& painter, const sq::gui::Skin& skin);
    void fit_view();
    void paint_overlay(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
                       float stage_y) const;
    void paint_spot(sq::gui::Painter& painter, const sq::gui::Skin& skin, const DropSpot& at,
                    float ox, float oy) const;
    /// Where a widget (or a row) dragged to (x, y) in the preview goes: only
    /// a place that is drawn.
    [[nodiscard]] std::optional<DropSpot> spot_at(float x, float y, std::string_view from) const;
    void set_preview(bool on);
    void set_sizes(bool on);
    static void view_selected(void* context, std::size_t node) noexcept;
    static void view_pressed(void* context, std::size_t node, float x, float y) noexcept;
    static void view_opened(void* context, std::size_t node, float x, float y) noexcept;
    static void view_grabbed(void* context, sq::gui::LayoutView::GrabPhase phase, std::size_t node,
                             float x, float y) noexcept;

    /// The chosen cell's two handles, outside it: its right edge's middle for
    /// how wide it is, its bottom's for how tall. A drag on one goes through
    /// Hug, Fill, Grow (then, across, 2 columns, 3...), each said by it, and
    /// the lift sets it.
    enum class Handle : std::uint8_t { none, width, height };
    [[nodiscard]] sq::gui::Rectangle handle_rect(Handle handle) const noexcept;
    [[nodiscard]] Handle handle_at(float x, float y) const noexcept;
    [[nodiscard]] int handle_now(Handle handle) const;
    [[nodiscard]] int handle_most(Handle handle) const;
    [[nodiscard]] int handle_step() const noexcept;
    void set_handle(Handle handle, int step);
    Handle handle_ = Handle::none;
    std::optional<std::int64_t> handle_finger_;
    float handle_x_ = 0.0F;  ///< where its drag began, and is, in the canvas
    float handle_y_ = 0.0F;
    float handle_to_x_ = 0.0F;
    float handle_to_y_ = 0.0F;
    int handle_from_ = 0;
    int handle_top_ = 0;
    bool handle_moved_ = false;

    // ---- the right drawer, and the sheets over the editor (editor_pages.cpp) ----
    enum class Tab : std::uint8_t { screens, model };
    [[nodiscard]] std::unique_ptr<sq::gui::Widget> make_tabs();
    void open_tab(Tab tab);
    void show_screens();
    void show_model();
    static void drawer_changed(void* context, sq::gui::Drawer& drawer, bool open) noexcept;
    void close_drawer() noexcept;
    [[nodiscard]] bool drawer_open() noexcept;
    [[nodiscard]] std::vector<std::size_t> users_of(std::string_view address) const;
    bool open_address_code(std::string_view address);
    /// Where the C++ under sq_app/src names `address`: the file (from the
    /// workspace) and line; nothing when none does.
    [[nodiscard]] std::optional<std::pair<std::string, std::int64_t>> address_code(
        std::string_view address) const;
    /// Ask clangd (through Code's neovim) what the address's types are.
    void ask_types(const sq::gui::NameEntry& entry);
    void described(std::string_view json);
    /// Code (the workspace's nvim), at a file's line.
    void open_code(std::string_view file, std::int64_t line);
    void open_new();
    static void new_make(void* context, std::string name, std::string_view kind,
                         std::string_view shape);
    static void new_cancel(void* context);
    static void new_closed(void* context) noexcept;
    void open_rename();
    static void rename_done(void* context, std::string name);
    static void rename_cancel(void* context);
    static void rename_closed(void* context) noexcept;
    void make_landing();
    /// One sqgui command, its words as they are: the model's Editor part runs
    /// it, edited() hears.
    void ask_sqgui(const std::vector<std::string>& args);
    void open_picker(const std::string& key);
    static void icon_asked(void* context, const std::string& key);
    static void icon_chosen(void* context, std::string_view name) noexcept;
    static void picker_closed(void* context) noexcept;

    sq::Stage& stage_;
    Drawers drawers_;
    std::string workspace_;
    LayoutDesk& desk_;           ///< the workspace's layouts: their text, undo and redo
    sq::gui::LayoutBook& book_;  ///< the desk's, read as the build reads them
    std::size_t file_ = 0;
    std::optional<sq::gui::Layout> layout_;  ///< the open file's, in book_'s tables
    std::vector<std::string> paths_;         ///< each node's
    std::string path_;                       ///< what is chosen
    bool cell_ = false;                      ///< it is a widget in a table's row
    std::string message_;
    bool message_bad_ = false;
    Palette palette_;
    std::vector<sq::gui::AuditFinding> findings_;
    const sq::gui::Skin* skin_ = nullptr;  ///< the one last laid out in (audit)

    bool show_pending_ = false;  ///< the layout is to be built again (layout)
    bool refit_ = true;          ///< the camera is to be set for it
    bool audit_pending_ = false;
    bool outline_dirty_ = true;
    bool inspector_dirty_ = true;
    bool enabled_dirty_ = true;
    bool screens_dirty_ = true;
    bool model_dirty_ = true;
    bool reveal_ = false;  ///< what is chosen, brought into view at the next layout

    sq::gui::LayoutView* view_ = nullptr;
    sq::gui::Size view_room_{};  ///< the preview's size as last fitted
    bool whole_ = false;         ///< fitted whole, not across
    bool landscape_ = false;     ///< the screen shown on its side
    bool preview_ = false;
    bool sizes_ = false;
    bool sizes_pending_ = false;
    std::array<sq::gui::LayoutView*, 3> size_views_{};
    std::array<sq::gui::Label*, 3> size_labels_{};
    /// Over the preview when the file did not read: why, a line each.
    sq::gui::MarginContainer* problems_ = nullptr;

    /// What is dragged in the preview: its place in the file, and the finger's
    /// (this widget's coordinates).
    std::string dragged_;
    std::string dragged_words_;
    float drag_x_ = 0.0F;
    float drag_y_ = 0.0F;

    /// The place the add panel is open for.
    DropSpot add_at_;
    sq::gui::Widget* add_panel_ = nullptr;
    sq::gui::Popups* popups_ = nullptr;
    std::vector<std::size_t> menu_files_;  ///< the screen menu's, by its ids

    // The model's answers heard since this screen was made.
    std::uint64_t edited_sequence_ = 0;
    bool have_edited_ = false;
    std::uint64_t saved_sequence_ = 0;
    bool have_saved_ = false;
    std::uint64_t described_sequence_ = 0;
    bool have_described_ = false;

    sq::gui::TabbedPane* tabs_ = nullptr;
    Scroller* screens_list_ = nullptr;
    sq::gui::MarginContainer* model_page_ = nullptr;
    std::vector<std::string> types_;         ///< the card's: what clangd said, a line each
    std::string types_for_;                  ///< the address they are of
    std::optional<std::size_t> model_card_;  ///< the address shown in the card
    std::size_t model_next_ = 0;             ///< which of its widgets Widget chooses next
    sq::gui::Widget* picker_ = nullptr;
    std::string picker_key_;
    NewLayoutSheet* new_sheet_ = nullptr;
    NameSheet* rename_sheet_ = nullptr;
    bool keys_taken_ = false;               ///< the keys are its from the start (act)
    std::optional<std::string> tap_after_;  ///< the button a screen being added is for
    std::string open_after_;                ///< the layout to open when the files are read again

    // ---- the pads, when Settings asks for them (editor_pads.cpp) ----
    void place_pads(const sq::gui::Skin& skin, sq::gui::Painter& painter, float side);
    void show_pads();
    [[nodiscard]] sq::gui::Widget* pad_at(float x, float y) const noexcept;
    static void held(void* context, float x, float y, double seconds) noexcept;
    static void moved(void* context, float dx, float dy) noexcept;
    static void tapped(void* context, int taps) noexcept;
    /// The camera pad's modes, each a small toggle beside it: Lock (no
    /// pan, no zoom: a drag and drop is safer) and Zoom (pushed up, in;
    /// down, out). Neither: it pans.
    enum class CameraMode : std::uint8_t { pan, locked, zoom };
    void set_camera_mode(CameraMode mode);
    void watch_pad(const sq::gui::Widget& part, const sq::gui::PointerEvent& local);
    void act_pads(double seconds);
    void keep_camera() noexcept;  ///< a locked camera put back where it was

    bool pads_ = false;
    std::uint64_t settings_seen_ = std::numeric_limits<std::uint64_t>::max();
    sq::gui::Joystick* camera_ = nullptr;
    sq::gui::TrackPad* pad_ = nullptr;
    CameraMode camera_mode_ = CameraMode::pan;
    sq::gui::LayoutView::Camera locked_at_{};  ///< where a locked camera stays
    sq::gui::ToggleButton* lock_button_ = nullptr;
    sq::gui::ToggleButton* zoom_button_ = nullptr;
    /// Which part each finger went down on, until it is lifted.
    std::vector<std::pair<std::int64_t, sq::gui::Widget*>> held_;
    bool pinch_on_view_ = false;
    double since_tap_ = 1e9;
    bool pointer_grab_ = false;
    /// The pointer pad's finger, in its own units: at an edge, the pointer
    /// keeps going that way, once it has moved further than a tap's slop.
    std::optional<std::int64_t> pad_finger_;
    float pad_finger_x_ = 0.0F;
    float pad_finger_y_ = 0.0F;
    float pad_down_x_ = 0.0F;
    float pad_down_y_ = 0.0F;
    bool pad_dragged_ = false;
};

class EditorView::Canvas final : public sq::gui::Widget {
public:
    explicit Canvas(EditorView& owner) noexcept : owner_(owner) {}
    /// Every finger in it is its own: it hands each to a part (both pads at once).
    [[nodiscard]] sq::gui::Actor* hit(float local_x, float local_y,
                                      bool require_touchable) noexcept override {
        return visible() && (!require_touchable || touchable()) && contains(local_x, local_y)
                   ? this
                   : nullptr;
    }
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override {
        owner_.place_canvas(painter, skin);
    }
    bool pointer_event(const sq::gui::PointerEvent& event) override {
        return owner_.canvas_pointer(event);
    }
    [[nodiscard]] bool keeps_fingers(float local_x, float local_y) const override {
        return owner_.canvas_keeps_fingers(local_x, local_y);
    }
    bool pinch(const sq::gui::PinchEvent& event) override { return owner_.canvas_pinch(event); }

private:
    EditorView& owner_;
};

class EditorView::Overlay final : public sq::gui::Widget {
public:
    explicit Overlay(EditorView& owner) noexcept : owner_(owner) { set_touchable(false); }
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
               float stage_y) const override {
        owner_.paint_overlay(painter, skin, stage_x - x(), stage_y - y());
    }

private:
    EditorView& owner_;
};

/// The screen: over Home, from its GUI editor button.
struct EditorScreen {
    static constexpr std::string_view name = "editor";
    static void build(sq::gui::LayoutWriter& root);
};

/// The custom node's maker (Stage::custom).
std::unique_ptr<sq::gui::Widget> make_editor(sq::Stage& stage);

/// The pads' settings: whether they show, their side, the pointer's speed.
[[nodiscard]] bool pads_wanted() noexcept;
/// Whether undo is kept for the next start.
[[nodiscard]] bool undo_kept() noexcept;
[[nodiscard]] float pad_side() noexcept;
[[nodiscard]] float pad_pointer_speed() noexcept;
[[nodiscard]] float pad_dead_zone() noexcept;

/// Settings' GUI editor section (sqterm::add_settings).
[[nodiscard]] sq::SettingSection editor_settings() noexcept;

}  // namespace sqide
