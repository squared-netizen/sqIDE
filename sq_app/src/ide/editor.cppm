// sqIDE: the GUI editor (docs/design.md, "The GUI editor"), read-only for
// now: a workspace's layouts shown as the app will show them, steered by two
// pads, the selected widget's place in its file and what it is.
//
// This file is sqIDE's own (sqterm has none of it).
//
//   The files: sq_app/names.json and sq_app/layouts/*.json, read as the
//   build reads them (squared's layout_file, as sqgui.reading does), so a
//   problem here is the build's, in its words. Read on the UI thread: they
//   are small, and nothing is written yet (the Editor part comes with edits).
//   The screen, top to bottom: the file and the selected widget's path
//   (rows[1][0].nodes[2], as the build names it); the preview (squared's
//   gui::LayoutView: a drag pans, a pinch zooms, a tap selects); what the
//   selected widget is; then two pads, the camera's joystick on the left,
//   the pointer's track pad on the right (a tap selects what the pointer
//   is on, a double tap the widget holding it).
//   The right drawer: the next and the previous file, Fit, Portrait or
//   Landscape, Read again.

module;

#include "../sqterm.hpp"

export module sqide:editor;

import :ui;

export namespace sqide {

/// The workspace the editor opens (Home's path). UI thread.
void set_editor_workspace(std::string path);
/// Show the GUI editor on the open workspace, over Home.
void go_editor(sq::Stage& stage);

/// Whether a workspace has layouts for the editor (sq_app/layouts/).
[[nodiscard]] bool has_layouts(const std::string& workspace);

/// A widget's place in its layout file, as the build names it:
/// `rows[1][0]`, then `.rows[r][c]` in a table, `.node` in a scroll,
/// `.nodes[i]` in a stack, `.row` in a list. Empty for no such node.
[[nodiscard]] std::string path_of(const sq::gui::Layout& layout, std::size_t node);

/// The node holding `node` (a table, scroll, stack or list), or none (the
/// file's own rows hold it, or there is no such node).
[[nodiscard]] std::optional<std::size_t> parent_of(const sq::gui::Layout& layout, std::size_t node);

/// The workspace's layouts, read as the build reads them. UI thread.
class LayoutBook final {
public:
    /// Read sq_app/names.json and every sq_app/layouts/*.json under `workspace`.
    void read(const std::string& workspace);

    [[nodiscard]] std::size_t size() const noexcept { return files_.size(); }
    [[nodiscard]] const std::string& name(std::size_t i) const { return files_[i].name; }

    /// Layout `i` written into this book's tables: the layout, or nothing
    /// with the reasons in problems(). Valid until the next compile or read.
    [[nodiscard]] std::optional<sq::gui::Layout> compile(std::size_t i);

    /// What is wrong, in the build's words (`file: where: what`).
    [[nodiscard]] const sq::gui::FileProblems& problems() const noexcept { return problems_; }

private:
    struct File {
        std::string name;  ///< the file's stem: the layout's name
        sq::gui::LayoutKind kind = sq::gui::LayoutKind::screen;
        sq::data::JsonValue root;
    };

    std::vector<File> files_;
    sq::gui::NameSchema schema_;
    std::vector<sq::gui::LayoutTarget> targets_;
    sq::gui::FileProblems read_problems_;  ///< names.json's, and files that did not read
    sq::gui::FileProblems problems_;
    std::vector<sq::gui::LayoutNode> nodes_;
    std::vector<char> text_;
    std::vector<float> numbers_;
};

/// The GUI editor's screen. Its parts (the preview and the pads) are kept
/// outside the widget tree, as Home's buttons are drawn: the drawers paint
/// over them and take touches first. UI thread only.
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
    bool pointer_event(const sq::gui::PointerEvent& event) override;
    bool pinch(const sq::gui::PinchEvent& event) override;

private:
    /// Open file `i` (wrapping round): compiled, and shown at the next layout.
    void open(std::size_t i);
    void read_again();
    /// The part at (x, y), or nullptr.
    [[nodiscard]] sq::gui::Widget* part_at(float x, float y) const noexcept;
    /// What the selected node is, a line each.
    [[nodiscard]] std::vector<std::string> describe() const;

    static void selected(void* context, std::size_t node) noexcept;
    static void held(void* context, float x, float y, double seconds) noexcept;
    static void moved(void* context, float dx, float dy) noexcept;
    static void tapped(void* context, int taps) noexcept;

    sq::Stage& stage_;
    Drawers drawers_;
    std::string workspace_;
    LayoutBook book_;
    std::size_t file_ = 0;
    std::optional<sq::gui::Layout> layout_;  ///< the open file's, in book_'s tables
    bool show_pending_ = false;
    bool landscape_ = false;
    std::string path_;  ///< the selected node's

    std::unique_ptr<sq::gui::LayoutView> view_;
    std::unique_ptr<sq::gui::Joystick> camera_;
    std::unique_ptr<sq::gui::TrackPad> pad_;
    sq::gui::Rectangle details_{};  ///< the selected node's lines

    /// Which part each finger went down on, until it is lifted.
    std::vector<std::pair<std::int64_t, sq::gui::Widget*>> held_;
    bool pinch_on_view_ = false;
};

/// The screen: over Home, from its GUI editor button.
struct EditorScreen {
    static constexpr std::string_view name = "editor";
    static void build(sq::gui::LayoutWriter& root);
};

/// The custom node's maker (Stage::custom).
std::unique_ptr<sq::gui::Widget> make_editor(sq::Stage& stage);

}  // namespace sqide
