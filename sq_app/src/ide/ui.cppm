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
void go_home(sq::Stage& stage);  ///< the open workspace's Home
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

/// The two drawers of a screen, squared's `Drawer`s, each behind a small tag
/// on its edge: the left one the screens (Workspaces, Home, Terminal,
/// Settings) with Keyboard and Exit along its foot, in a thumb's reach; the
/// right one this screen's own items. Nothing opens by an edge swipe, so
/// Android's back gesture is left alone.
///
/// A screen's widget makes them its last children (`attach`, in its
/// constructor), places them over its whole size in its layout (`place`),
/// and is quiet otherwise: they draw and take their own touches. A pinch
/// zooms the UI, as on any screen; two fingers tapped bring the keyboard up
/// or away (the Stage's two-finger tap, set in squared_main); the widget
/// says it takes text (wants_text_input), or the keyboard is not shown for it.
/// A sheet's margin around its table.
inline constexpr float sheet_margin = 16.0F;

/// A small popup's sheet: the skin's panel behind a table.
class Sheet final : public sq::gui::Widget {
public:
    explicit Sheet(std::unique_ptr<sq::gui::Table> body)
        : body_(&static_cast<sq::gui::Table&>(add_actor(std::move(body)))) {}

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override {
        const sq::gui::Size size = body_->preferred_size(painter, skin);
        return {size.width + (2.0F * sheet_margin), size.height + (2.0F * sheet_margin)};
    }
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override {
        body_->set_bounds(sheet_margin, sheet_margin,
                          std::max(0.0F, width() - (2.0F * sheet_margin)),
                          std::max(0.0F, height() - (2.0F * sheet_margin)));
        body_->invalidate_layout();
        body_->validate_layout(painter, skin);
    }
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x,
               float y) const override {
        if (const sq::gui::DrawablePtr& panel = skin.panel_style("default").background) {
            panel->draw(painter, {x, y, width(), height()});
        }
    }
    /// A tap between its buttons stays on it.
    bool pointer_event(const sq::gui::PointerEvent& /*event*/) override { return true; }

private:
    sq::gui::Table* body_;
};

class Drawers {
public:
    explicit Drawers(sq::Stage& stage) noexcept : stage_(stage) {}

    /// The left drawer's items (the screens), and the right's (this screen's).
    void set(std::vector<Item> left, std::vector<Item> right);
    /// The left drawer's items, and the right drawer's own content: for a
    /// screen with more there than a list of buttons (the GUI editor's tabs).
    void set(std::vector<Item> left, std::unique_ptr<sq::gui::Widget> right);
    /// What the left drawer shows after the open workspace's card (Code's
    /// file tree): made each time the drawer's content is, given the drawer.
    using LeftExtra = std::function<std::unique_ptr<sq::gui::Widget>(sq::gui::Drawer& drawer)>;
    void set_left_extra(LeftExtra extra) { left_extra_ = std::move(extra); }
    /// The right drawer, once attached; nullptr before, or with none.
    [[nodiscard]] sq::gui::Drawer* right() noexcept { return right_drawer_; }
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
    /// What a drawer shows: on the left, the open workspace's card first.
    [[nodiscard]] std::unique_ptr<sq::gui::Table> make_content(Side side, sq::gui::Drawer* made);
    /// The left drawer made again if the open workspace changed since.
    void refresh();
    /// A small popup: what to do with the open workspace `name`.
    void ask_workspace(const std::string& name);
    /// The kits sqpg has, a button each: a tap adds it to the open workspace.
    void ask_kit();

    sq::Stage& stage_;
    LeftExtra left_extra_;
    std::vector<Item> left_;
    std::vector<Item> right_;
    std::unique_ptr<sq::gui::Widget> right_content_;
    sq::gui::Drawer* left_drawer_ = nullptr;
    sq::gui::Drawer* right_drawer_ = nullptr;
    sq::gui::Button* keyboard_ = nullptr;
    sq::gui::Widget* close_sheet_ = nullptr;  ///< the open workspace's popup, while open
    std::string shown_path_;                  ///< the workspace the left drawer's card shows
    sq::gui::Widget* owner_ = nullptr;        ///< the screen's widget (attach)
    static void changed(void* context, sq::gui::Drawer& drawer, bool open) noexcept;
};

}  // namespace sqide
