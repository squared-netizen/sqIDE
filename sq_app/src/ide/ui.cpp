// sqIDE: the navigation and the drawers (ui.cppm says what they are).
//
// This file is sqIDE's own (sqterm has none of it).

module;

#include "../sqterm.hpp"

module sqide;

namespace sqide {

namespace {

constexpr float margin = 16.0F;

bool open_workspace = false;
std::string open_path;    ///< the open workspace's folder
std::string terminal_in;  ///< where the terminal's shell was last sent (a cd)

}  // namespace

bool workspace_open() noexcept {
    return open_workspace;
}

void set_workspace_open(bool open) noexcept {
    open_workspace = open;
}

const std::string& workspace_path() noexcept {
    return open_path;
}

void set_workspace_path(std::string path) {
    open_path = std::move(path);
}

// The stack: Workspaces at 1, Home at 2, a tool (the terminal) at 3. A
// change waits for the frame, and depth() counts what waits.
void go_workspaces(sq::Stage& stage) {
    while (stage.depth() > 1) {
        if (!stage.back()) {
            break;
        }
    }
}

void go_home(sq::Stage& stage) {
    if (!open_workspace) {
        go_workspaces(stage);  // no Home yet: the cards, to open one
        return;
    }
    if (stage.depth() == 1) {
        static_cast<void>(stage.push<HomeScreen>());  // back to it from the cards
        return;
    }
    if (stage.depth() == 2 && stage.showing<HomeScreen>()) {
        return;
    }
    // Whatever is over the cards (the terminal opened from them, New, or
    // a tool over Home) gives way to Home.
    while (stage.depth() > 2) {
        if (!stage.back()) {
            break;
        }
    }
    stage.replace<HomeScreen>();
}

void go_terminal(sq::Stage& stage, InWorkspace in) {
    // With a workspace open, its shell in the workspace: a cd typed for it
    // (the shell runs from the app's start, in home, before any workspace).
    const bool cd = in == InWorkspace::root ||
                    (in == InWorkspace::first_time && terminal_in != open_path);
    if (cd && open_workspace && !open_path.empty()) {
        terminal_in = open_path;
        const std::string cd = "cd " + shell_quoted(open_path) + "\r";
        static_cast<void>(stage.telegraph().do_(sqterm::addresses::input, std::string_view(cd)));
    }
    if (stage.showing<sqterm::Screen>()) {
        return;
    }
    if (stage.depth() > 2) {
        stage.replace<sqterm::Screen>();  // one tool at a time, over Home
    } else {
        static_cast<void>(stage.push<sqterm::Screen>());
    }
}

std::vector<sqterm::DrawerButton> screens() {
    return {{.label = "Workspaces", .tap = &go_workspaces},
            {.label = "Home", .tap = &go_home},
            {.label = "Settings", .tap = &sqterm::show_settings}};
}

std::vector<sqterm::SessionAction> code_actions() {
    // Ctrl-\ Ctrl-N first: normal mode from wherever nvim is (insert mode, a
    // terminal tab), so the command line is there to type into.
    const auto action = [](std::string label, std::string_view path) {
        return sqterm::SessionAction{.label = std::move(label),
                                     .input = "\x1c\x0e:SqAction " + std::string(path) + "\r"};
    };
    return {action("Build", "Build/build"),
            action("Run", "Build/run"),
            action("Test", "Build/test"),
            action("Problems", "Build/problems"),
            action("Next problem", "Build/next problem"),
            action("Go to definition", "Code/definition"),
            action("Save all", "Files/save all"),
            action("File tree", "Files/tree"),
            action("Git status", "Git/status"),
            {.label = "All actions...", .input = "\x1c\x0e:SqActions\r"}};
}

std::vector<Item> screen_items(sq::Stage& stage) {
    // Home is there always; with no workspace open it shows the cards.
    return {{"Workspaces", [&stage] { go_workspaces(stage); }},
            {"Home", [&stage] { go_home(stage); }},
            {"Terminal", [&stage] { go_terminal(stage, InWorkspace::first_time); }},
            {"Settings", [&stage] { sqterm::show_settings(stage); }}};
}

// ---- the drawers --------------------------------------------------------------------------------

std::unique_ptr<sq::gui::Drawer> Drawers::make(Side side) {
    const bool left = side == Side::left;
    auto drawer = std::make_unique<sq::gui::Drawer>(left ? sq::gui::Drawer::Edge::left
                                                         : sq::gui::Drawer::Edge::right);
    sq::gui::Drawer* made = drawer.get();
    auto table = std::make_unique<sq::gui::Table>();
    table->add(std::make_unique<sq::gui::Label>(left ? "sqIDE" : "Here"))
        .align(sq::gui::Alignment::start)
        .pad(margin);
    table->row();
    for (const Item& item : left ? left_ : right_) {
        // The drawer closes, then the item runs: it may leave this screen.
        const std::function<void()> tap = item.tap;
        table
            ->add(std::make_unique<sq::gui::Button>(item.label,
                                                    [made, tap] {
                                                        made->close();
                                                        if (tap) {
                                                            tap();
                                                        }
                                                    }))
            .fill_x()
            .grow_x()
            .pad(4.0F);
        table->row();
    }
    table->add(std::make_unique<sq::gui::Space>()).grow_y();  // the rest above the foot
    table->row();
    if (left) {
        // Along the foot, in a thumb's reach: Keyboard and Exit.
        auto foot = std::make_unique<sq::gui::Table>();
        auto keyboard = std::make_unique<sq::gui::Button>("Keyboard", [this, made] {
            made->close();
            stage_.toggle_keyboard();
        });
        keyboard_ = keyboard.get();
        foot->add(std::move(keyboard)).fill_x().grow_x().pad(4.0F);
        foot->add(std::make_unique<sq::gui::Button>(
                      "Exit",
                      [made] {
                          made->close();
                          sqterm::quit_app();  // the model saves and stops; the app closes
                      }))
            .fill_x()
            .grow_x()
            .pad(4.0F);
        table->add(std::move(foot)).fill_x().grow_x();
        // Opened: Keyboard says what a tap on it will do.
        made->set_on_change(
            [](void* context, sq::gui::Drawer&, bool open) noexcept {
                auto& self = *static_cast<Drawers*>(context);
                if (open && self.keyboard_ != nullptr) {
                    self.keyboard_->set_text(self.stage_.keyboard_shown() ? "Hide keyboard"
                                                                          : "Keyboard");
                }
            },
            this);
    }
    static_cast<void>(drawer->set_content(std::move(table)));
    return drawer;
}

void Drawers::set(std::vector<Item> left, std::vector<Item> right) {
    left_ = std::move(left);
    right_ = std::move(right);
}

void Drawers::set(std::vector<Item> left, std::unique_ptr<sq::gui::Widget> right) {
    left_ = std::move(left);
    right_.clear();
    right_content_ = std::move(right);
}

void Drawers::attach(sq::gui::Widget& owner) {
    // Its last children, so over everything else it draws and first to be touched.
    if (!left_.empty()) {
        left_drawer_ = &static_cast<sq::gui::Drawer&>(owner.add_actor(make(Side::left)));
    }
    if (right_content_) {
        auto drawer = std::make_unique<sq::gui::Drawer>(sq::gui::Drawer::Edge::right);
        static_cast<void>(drawer->set_content(std::move(right_content_)));
        right_drawer_ = &static_cast<sq::gui::Drawer&>(owner.add_actor(std::move(drawer)));
    } else if (!right_.empty()) {
        right_drawer_ = &static_cast<sq::gui::Drawer&>(owner.add_actor(make(Side::right)));
    }
}

void Drawers::place(float width, float height, sq::gui::Painter& painter,
                    const sq::gui::Skin& skin) {
    for (sq::gui::Drawer* drawer : {left_drawer_, right_drawer_}) {
        if (drawer != nullptr) {
            drawer->set_bounds(0.0F, 0.0F, width, height);
            drawer->invalidate_layout();
            drawer->validate_layout(painter, skin);
        }
    }
}

bool Drawers::open() const noexcept {
    return (left_drawer_ != nullptr && left_drawer_->is_open()) ||
           (right_drawer_ != nullptr && right_drawer_->is_open());
}

bool Drawers::pinch(const sq::gui::PinchEvent& event) {
    using sq::gui::PinchPhase;
    if (event.phase == PinchPhase::begin) {
        pinch_began_ = std::chrono::steady_clock::now();
        pinch_moved_ = false;
        return true;
    }
    if (event.phase == PinchPhase::change) {
        pinch_moved_ = true;  // spread: not a tap
        return true;
    }
    // Two fingers down and up again, not spread: the soft keyboard up or away.
    constexpr auto tap_time = std::chrono::milliseconds(400);
    if (event.phase == PinchPhase::end && !pinch_moved_ &&
        std::chrono::steady_clock::now() - pinch_began_ < tap_time) {
        stage_.toggle_keyboard();
    }
    return true;
}

}  // namespace sqide
