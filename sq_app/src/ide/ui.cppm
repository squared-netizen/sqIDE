// sqIDE: what every screen of its own shares (docs/design.md, "The two
// drawers"): the navigation, the drawers, and a screen's background (the skin's: no colours of
// sqIDE's own).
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

export module sqide:ui;

import sqterm;

export namespace sqide {

/// A screen's background, as the skin has it: its panel, or its surface.
inline void paint_background(sq::gui::Painter& painter, const sq::gui::Skin& skin,
                             const sq::gui::Rectangle& at) {
    if (const sq::gui::DrawablePtr& panel = skin.panel_style("default").background) {
        panel->draw(painter, at);
    } else {
        painter.fill_rectangle(at, skin.surface);
    }
}

[[nodiscard]] inline bool inside(const sq::gui::Rectangle& r, float x, float y) noexcept {
    return r.width > 0.0F && x >= r.x && y >= r.y && x < r.x + r.width && y < r.y + r.height;
}

/// The frames a client on pipes needs (nvim, a language server). Its threads
/// read what it sends, but nothing they read wakes the app, which sleeps
/// while nothing changes (squared 1.65.0): what came is taken in act(), so a
/// frame has to come for it. A touch or a key asks the client something,
/// and its answer comes within a moment: every frame for `awake_seconds`
/// after one. Otherwise, while it runs, a frame every `poll_seconds`, for
/// what it says unasked (a diagnostic, a message). A hidden screen asks for
/// none (squared's request_frame).
class PipeFrames {
public:
    static constexpr double awake_seconds = 0.5;
    static constexpr double poll_seconds = 0.25;

    /// A touch or a key went to the client's widget.
    void poked() noexcept { awake_ = awake_seconds; }

    /// From the widget's act(): the frame it needs next.
    void act(sq::gui::Widget& widget, double delta_seconds, bool running) noexcept {
        if (!running) {
            awake_ = 0.0;
            return;
        }
        if (awake_ > 0.0) {
            awake_ -= delta_seconds;
            widget.request_frame();
            return;
        }
        widget.request_frame_in(poll_seconds);
    }

private:
    double awake_ = 0.0;
};

/// A line that says what happened (an error, a note, what ran): whole,
/// wrapped to its width, and held to select and copy, as every text that is
/// not a fixed name (docs/plans/system-messages.md). `muted`: a secondary
/// line's colour.
[[nodiscard]] std::unique_ptr<sq::gui::SelectableText> message_text(sq::Stage& stage,
                                                                    std::string text = {},
                                                                    bool muted = false);

/// `line`'s text set to `text` only when it differs, so a selection being
/// made in it is not cleared by the same message shown again.
inline void set_message(sq::gui::SelectableText& line, std::string_view text) {
    if (line.text() != text) {
        line.set_text(std::string(text));
    }
}

// ---- navigation: Workspaces (the root), then Home, then a tool over it -------------------------

/// Whether a workspace is open (Home is under the tool shown, or shown). UI thread.
[[nodiscard]] bool workspace_open() noexcept;
void set_workspace_open(bool open) noexcept;
/// The open workspace's folder (Home's, once it has read it); empty before.
[[nodiscard]] const std::string& workspace_path() noexcept;
/// Kept in the preferences too, until close_workspace, for bring_back_workspace.
void set_workspace_path(std::string path);
/// A screen of a workspace made while none is open: Android ended the app
/// in the background and has brought its screens back. The workspace that
/// was open is opened again; nothing when one is open, or its folder is gone.
void bring_back_workspace(sq::Stage& stage);
/// The app's home folder (where workspaces are), for short_path.
void set_home_path(std::string path);
/// A path as a person reads it: under the home folder, "~/sqgame/player"
/// rather than the whole /data/user/0/... path; elsewhere, as it is.
[[nodiscard]] std::string short_path(std::string_view path);

void go_workspaces(sq::Stage& stage);  ///< back to the root
/// The open workspace closed: none open, the terminal's new sessions in
/// home again, and the Workspaces screen (its cards) shown.
void close_workspace(sq::Stage& stage);
void go_home(sq::Stage& stage);  ///< the open workspace's Home
/// Shown in Home's message as it next acts (why a Home button's line did
/// not run). UI thread.
void say_on_home(std::string said);
/// What say_on_home left, taken (empty when nothing). UI thread.
[[nodiscard]] std::string take_home_said();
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
/// nvim-sqide's actions the drawers offer, each its label and its path
/// (`Group/name`; empty: all of them, :SqActions): Code's right drawer and
/// the terminal's.
[[nodiscard]] std::vector<std::pair<std::string, std::string>> code_action_paths();
/// The same from the paths nvim-sqide gives (`require('sqide').paths()`, the
/// user's ~/.config/sqide/actions.lua merged in), in its order: the labels
/// above where a path is one of those, else `Group: name`; "All actions..."
/// last.
[[nodiscard]] std::vector<std::pair<std::string, std::string>> code_action_paths(
    const std::vector<std::string>& paths);

// ---- the drawers --------------------------------------------------------------------------------

/// One drawer's button: what it says, and what a tap does (UI thread).
struct Item {
    std::string label;
    std::function<void()> tap;
};

/// The left drawer of sqIDE's own screens: Workspaces, Home, Terminal.
[[nodiscard]] std::vector<Item> screen_items(sq::Stage& stage);

/// The look sqIDE is drawn in before the person chooses one in Settings'
/// Look (squared's section, `ui.look`): Motif light, with its bevels.
inline constexpr std::string_view default_look = "look.motif-light";

/// What every left drawer holds after the screens: the Commands panel (the
/// pins, only once there are some, then Commands), made for `drawer` on
/// `stage`; nullptr while no workspace is open, as Code runs them. Set once,
/// before any screen is made (start_drawers, in squared_main).
using CommandsPanel = std::unique_ptr<sq::gui::Widget> (*)(sq::Stage& stage,
                                                           sq::gui::Drawer& drawer);
void set_commands_panel(CommandsPanel make) noexcept;

/// The two drawers of a screen, squared's `Drawer`s, each behind a small tag
/// on its edge (docs/plans/left-pane.md). The left one: a card titled sqIDE
/// at the top, folded until tapped, which opens the workspace's details
/// (and Code's files); the screens (Workspaces, Home, Terminal, Settings);
/// the Commands panel; Keyboard and Exit along its foot, in a thumb's
/// reach. The right one: the open workspace's card at its top, on every
/// screen, then this screen's own items (none on Code). Nothing opens by an
/// edge swipe, so Android's back gesture is left alone.
///
/// A screen's widget makes them its last children (`attach`, in its
/// constructor), places them over its whole size in its layout (`place`),
/// and is quiet otherwise: they draw and take their own touches. A pinch
/// zooms the UI, as on any screen; two fingers tapped bring the keyboard up
/// or away (the Stage's two-finger tap, set in squared_main); the widget
/// says it takes text (wants_text_input), or the keyboard is not shown for it.
class Drawers {
public:
    explicit Drawers(sq::Stage& stage) noexcept : stage_(stage) {}

    /// The left drawer's items (the screens), and the right's (this screen's).
    void set(std::vector<Item> left, std::vector<Item> right);
    /// The left drawer's items, and the right drawer's own content: for a
    /// screen with more there than a list of buttons (the GUI editor's tabs).
    void set(std::vector<Item> left, std::unique_ptr<sq::gui::Widget> right);
    /// What the sqIDE card shows once unfolded, after the workspace's folder
    /// (Code's file tree): made each time the drawer's content is, given
    /// the drawer.
    using LeftExtra = std::function<std::unique_ptr<sq::gui::Widget>(sq::gui::Drawer& drawer)>;
    void set_left_extra(LeftExtra extra) { left_extra_ = std::move(extra); }
    /// The right drawer, once attached; nullptr before, or with none.
    [[nodiscard]] sq::gui::Drawer* right() noexcept { return right_drawer_; }
    /// Both closed, where open (a command run from the Commands panel).
    void close() noexcept;
    /// The two drawers, made from the items, as `owner`'s last children.
    void attach(sq::gui::Widget& owner);
    /// Over the whole of the owner, `width` by `height`.
    void place(float width, float height, sq::gui::Painter& painter, const sq::gui::Skin& skin);
    [[nodiscard]] bool open() const noexcept;
    /// How much of the owner's width an open drawer's panel covers now, as it
    /// slides: from the left, positive; from the right, negative; 0 when
    /// closed (a pinned one's room is the owner's to leave beside it).
    [[nodiscard]] float covering() const noexcept;

private:
    enum class Side : std::uint8_t { left, right };
    [[nodiscard]] std::unique_ptr<sq::gui::Drawer> make(Side side);
    /// What a drawer shows: on the left, the sqIDE card first; on the right,
    /// the open workspace's card.
    [[nodiscard]] std::unique_ptr<sq::gui::Table> make_content(Side side, sq::gui::Drawer* made);
    /// The drawers made again if the open workspace changed since (or
    /// `always`: the sqIDE card folded or unfolded).
    void refresh(bool always = false);
    /// A small popup: what to do with the open workspace `name`.
    void ask_workspace(const std::string& name);
    /// The kits sqpg has, a button each: a tap adds it to the open workspace.
    void ask_kit();
    /// The workspace sheet's actions (Sheet::Ran).
    enum SheetAction : std::uint32_t { home_action = 1, kit_action, close_workspace_action };
    static void sheet_ran(void* context, sq::gui::Sheet& sheet, std::uint32_t id);

    sq::Stage& stage_;
    LeftExtra left_extra_;
    std::vector<Item> left_;
    std::vector<Item> right_;
    std::unique_ptr<sq::gui::Widget> right_content_;
    sq::gui::Drawer* left_drawer_ = nullptr;
    sq::gui::Drawer* right_drawer_ = nullptr;
    sq::gui::Button* keyboard_ = nullptr;
    sq::gui::SheetSlot sheets_;                 ///< the open workspace's sheet, or a kit's
    std::string shown_path_;                    ///< the workspace the drawers' cards show
    sq::gui::Widget* owner_ = nullptr;          ///< the screen's widget (attach)
    bool custom_right_ = false;                 ///< the right drawer holds a screen's own widget
    std::unique_ptr<sq::gui::Widget> retired_;  ///< the left drawer's last content (refresh)
    static void changed(void* context, sq::gui::Drawer& drawer, bool open) noexcept;
};

}  // namespace sqide
