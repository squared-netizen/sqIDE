// sqIDE: what every screen of its own shares (docs/design.md, "The two
// drawers"): the colours, the navigation, and the drawers.
//
// This file is sqIDE's own (sqterm has none of it).
//
// The drawers are squared's Drawer widgets since the rebuild's Sprint 2 (the
// design doc "sqIDE rebuild: real widgets, adaptive layout, CodeEditor").
//
//   The left drawer, on every screen, moves between screens: Workspaces,
//   Home (once a workspace is open), Terminal. A tap or a pull on its tag.
//   The right drawer holds what the screen itself does (New, Refresh;
//   Terminal here, Build, Run). A swipe in from the right edge.
//
// sqterm's terminal keeps its own drawer, from the left (set_drawer gives it
// the same screens); its keyboard button is the terminal's own.

module;

#include "../sqterm.hpp"

export module sqide:ui;

export namespace sqide {

/// The colours: the theme's (cyberpunk dream), as the terminal draws them.
namespace colour {
inline constexpr sq::graphics::Color background{
    .red = 0.043F, .green = 0.027F, .blue = 0.098F, .alpha = 1.0F};
inline constexpr sq::graphics::Color card{
    .red = 0.106F, .green = 0.063F, .blue = 0.208F, .alpha = 1.0F};
inline constexpr sq::graphics::Color pressed{
    .red = 0.18F, .green = 0.11F, .blue = 0.33F, .alpha = 1.0F};
inline constexpr sq::graphics::Color text{
    .red = 0.90F, .green = 0.88F, .blue = 1.0F, .alpha = 1.0F};
inline constexpr sq::graphics::Color dim{
    .red = 0.62F, .green = 0.58F, .blue = 0.78F, .alpha = 1.0F};
inline constexpr sq::graphics::Color cyan{
    .red = 0.02F, .green = 0.85F, .blue = 0.91F, .alpha = 1.0F};
inline constexpr sq::graphics::Color magenta{
    .red = 1.0F, .green = 0.16F, .blue = 0.43F, .alpha = 1.0F};
inline constexpr sq::graphics::Color shade{
    .red = 0.0F, .green = 0.0F, .blue = 0.0F, .alpha = 0.45F};
}  // namespace colour

[[nodiscard]] inline bool inside(const sq::gui::Rectangle& r, float x, float y) noexcept {
    return r.width > 0.0F && x >= r.x && y >= r.y && x < r.x + r.width && y < r.y + r.height;
}

// ---- navigation: Workspaces (the root), then Home, then a tool over it -------------------------

/// Whether a workspace is open (Home is under the tool shown, or shown). UI thread.
[[nodiscard]] bool workspace_open() noexcept;
void set_workspace_open(bool open) noexcept;
/// The open workspace's folder (Home's, once it has read it); empty before.
[[nodiscard]] const std::string& workspace_path() noexcept;
void set_workspace_path(std::string path);

void go_workspaces(sq::Stage& stage);  ///< back to the root
/// The open workspace closed: none open, the terminal's new sessions in
/// home again, and the Workspaces screen (its cards) shown.
void close_workspace(sq::Stage& stage);
void go_home(sq::Stage& stage);        ///< the open workspace's Home
/// Where the terminal's shell goes as it is shown, a workspace being open.
enum class InWorkspace : std::uint8_t {
    as_left,     ///< where it is (a session just opened, Code's, is shown)
    first_time,  ///< to the workspace's root the first time, then as left
    root,        ///< to the workspace's root, every time (Home's Terminal here)
};
/// The terminal, over Home (or the root).
void go_terminal(sq::Stage& stage, InWorkspace in = InWorkspace::as_left);

/// The left drawer's screens, for sqterm's drawer too (set_drawer).
[[nodiscard]] std::vector<sqterm::DrawerButton> screens();
/// The Code session's right drawer (set_drawer's actions, for sessions named
/// "code:..."): nvim-sqide's actions, each typed as `:SqAction Group/name`.
[[nodiscard]] std::vector<sqterm::SessionAction> code_actions();

// ---- the drawers --------------------------------------------------------------------------------

/// One drawer's button: what it says, and what a tap does (UI thread).
struct Item {
    std::string label;
    std::function<void()> tap;
};

/// The left drawer of sqIDE's own screens: Workspaces, Home, Terminal.
[[nodiscard]] std::vector<Item> screen_items(sq::Stage& stage);

/// The two drawers of a screen, squared's `Drawer`s, each behind a small tag
/// on its edge: the left one the screens (Workspaces, Home, Terminal,
/// Settings) with Keyboard and Exit along its foot, in a thumb's reach; the
/// right one this screen's own items. Nothing opens by an edge swipe, so
/// Android's back gesture is left alone.
///
/// A screen's widget makes them its last children (`attach`, in its
/// constructor), places them over its whole size in its layout (`place`),
/// and is quiet otherwise: they draw and take their own touches. Two
/// fingers tapped anywhere bring the keyboard up or away, as on the terminal
/// (`pinch`); the widget says it takes text (wants_text_input), or the
/// keyboard is not shown for it.
class Drawers {
public:
    explicit Drawers(sq::Stage& stage) noexcept : stage_(stage) {}

    /// The left drawer's items (the screens), and the right's (this screen's).
    void set(std::vector<Item> left, std::vector<Item> right);
    /// The left drawer's items, and the right drawer's own content: for a
    /// screen with more there than a list of buttons (the GUI editor's tabs).
    void set(std::vector<Item> left, std::unique_ptr<sq::gui::Widget> right);
    /// The right drawer, once attached; nullptr before, or with none.
    [[nodiscard]] sq::gui::Drawer* right() noexcept { return right_drawer_; }
    /// The two drawers, made from the items, as `owner`'s last children.
    void attach(sq::gui::Widget& owner);
    /// Over the whole of the owner, `width` by `height`.
    void place(float width, float height, sq::gui::Painter& painter, const sq::gui::Skin& skin);
    /// Two fingers: tapped, the keyboard up or away. True when it was a tap.
    bool pinch(const sq::gui::PinchEvent& event);
    [[nodiscard]] bool open() const noexcept;

private:
    enum class Side : std::uint8_t { left, right };
    [[nodiscard]] std::unique_ptr<sq::gui::Drawer> make(Side side);
    /// A small popup: close the open workspace `name`, or not.
    void ask_close(const std::string& name);

    sq::Stage& stage_;
    std::vector<Item> left_;
    std::vector<Item> right_;
    std::unique_ptr<sq::gui::Widget> right_content_;
    sq::gui::Drawer* left_drawer_ = nullptr;
    sq::gui::Drawer* right_drawer_ = nullptr;
    sq::gui::Button* keyboard_ = nullptr;
    sq::gui::Widget* close_sheet_ = nullptr;  ///< the close-workspace popup, while open
    sq::gui::Widget* owner_ = nullptr;        ///< the screen's widget (attach)
    static void changed(void* context, sq::gui::Drawer& drawer, bool open) noexcept;
    std::chrono::steady_clock::time_point pinch_began_{};
    bool pinch_moved_ = false;
};

}  // namespace sqide
