// sqIDE: the navigation and the drawers (ui.cppm says what they are).
//
// This file is sqIDE's own (sqterm has none of it).

module;

#include "../sqterm.hpp"

module sqide;

namespace sqide {

namespace {

constexpr float drawer_width = 280.0F;
constexpr float margin = 16.0F;
constexpr float item_height = 52.0F;
/// A press this near an edge may swipe that edge's drawer in, this far.
constexpr float edge = 32.0F;
constexpr float swipe = 40.0F;

bool open_workspace = false;

}  // namespace

bool workspace_open() noexcept {
    return open_workspace;
}

void set_workspace_open(bool open) noexcept {
    open_workspace = open;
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

void go_terminal(sq::Stage& stage) {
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
            {"Terminal", [&stage] { go_terminal(stage); }},
            {"Settings", [&stage] { sqterm::show_settings(stage); }}};
}

// ---- the drawers --------------------------------------------------------------------------------

void Drawers::set(std::vector<Item> left, std::vector<Item> right) {
    left_ = std::move(left);
    right_ = std::move(right);
}

const std::vector<Item>& Drawers::items(Side side) const noexcept {
    return side == Side::right ? right_ : left_;
}

sq::gui::Rectangle Drawers::pane(Side side, float width, float height) const noexcept {
    const float w = std::min(width * 0.75F, drawer_width);
    return {side == Side::right ? width - w : 0.0F, 0.0F, w, height};
}

sq::gui::Rectangle Drawers::item(Side side, std::size_t i, float width,
                                 float height) const noexcept {
    const sq::gui::Rectangle p = pane(side, width, height);
    return {p.x + margin, (margin * 4.0F) + (static_cast<float>(i) * (item_height + margin)),
            p.width - (margin * 2.0F), item_height};
}

sq::gui::Rectangle Drawers::keyboard(float width, float height) const noexcept {
    const sq::gui::Rectangle p = pane(Side::left, width, height);
    return {p.x + margin, p.height - margin - item_height, (p.width - (margin * 3.0F)) * 0.5F,
            item_height};
}

sq::gui::Rectangle Drawers::exit(float width, float height) const noexcept {
    const sq::gui::Rectangle k = keyboard(width, height);
    return {k.x + k.width + margin, k.y, k.width, k.height};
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

bool Drawers::pointer(const sq::gui::PointerEvent& event, float width, float height) {
    using sq::gui::PointerAction;
    const auto item_at = [&](float x, float y) -> std::optional<std::size_t> {
        for (std::size_t i = 0; i < items(side_).size(); ++i) {
            if (inside(item(side_, i, width, height), x, y)) {
                return i;
            }
        }
        return std::nullopt;
    };
    if (side_ != Side::none) {
        switch (event.action) {
            case PointerAction::down:
                press_x_ = event.x;
                held_ = item_at(event.x, event.y);
                held_keyboard_ =
                    side_ == Side::left && inside(keyboard(width, height), event.x, event.y);
                held_exit_ = side_ == Side::left && inside(exit(width, height), event.x, event.y);
                break;
            case PointerAction::move:
                // Swiped back out, the way it came in.
                if ((side_ == Side::left && event.x - press_x_ < -swipe) ||
                    (side_ == Side::right && event.x - press_x_ > swipe)) {
                    side_ = Side::none;
                    held_.reset();
                } else if (held_ && item_at(event.x, event.y) != held_) {
                    held_.reset();
                }
                break;
            case PointerAction::up:
                if (held_keyboard_ && inside(keyboard(width, height), event.x, event.y)) {
                    side_ = Side::none;
                    held_keyboard_ = false;
                    stage_.toggle_keyboard();
                } else if (held_exit_ && inside(exit(width, height), event.x, event.y)) {
                    side_ = Side::none;
                    held_exit_ = false;
                    sqterm::quit_app();  // the model saves and stops; the app closes
                } else if (held_ && item_at(event.x, event.y) == held_) {
                    const std::function<void()> tap = items(side_)[*held_].tap;
                    side_ = Side::none;
                    held_.reset();
                    if (tap) {
                        tap();
                    }
                } else if (!inside(pane(side_, width, height), event.x, event.y)) {
                    side_ = Side::none;  // a tap beside it puts it away
                }
                held_.reset();
                held_exit_ = false;
                break;
            case PointerAction::cancel:
                held_.reset();
                held_keyboard_ = false;
                held_exit_ = false;
                break;
        }
        return true;
    }
    switch (event.action) {
        case PointerAction::down:
            press_x_ = event.x;
            edge_ = event.x < edge ? Side::left : event.x > width - edge ? Side::right : Side::none;
            return false;
        case PointerAction::move:
            if (edge_ == Side::left && event.x - press_x_ > swipe && !left_.empty()) {
                side_ = Side::left;
            } else if (edge_ == Side::right && press_x_ - event.x > swipe && !right_.empty()) {
                side_ = Side::right;
            }
            if (side_ != Side::none) {
                edge_ = Side::none;
                return true;
            }
            return edge_ != Side::none;  // a swipe in from an edge is the drawers'
        case PointerAction::up:
        case PointerAction::cancel:
            edge_ = Side::none;
            return false;
    }
    return false;
}

void Drawers::paint(sq::gui::Painter& painter, float x0, float y0, float width,
                    float height) const {
    if (side_ == Side::none) {
        return;
    }
    painter.fill_rectangle({x0, y0, width, height}, colour::shade);
    const sq::gui::Rectangle p = pane(side_, width, height);
    painter.fill_rectangle({x0 + p.x, y0 + p.y, p.width, p.height}, colour::card);
    painter.draw_text(side_ == Side::left ? "sqIDE" : "Here", x0 + p.x + margin, y0 + margin,
                      colour::cyan);
    const std::vector<Item>& list = items(side_);
    for (std::size_t i = 0; i < list.size(); ++i) {
        const sq::gui::Rectangle r = item(side_, i, width, height);
        painter.fill_rectangle({x0 + r.x, y0 + r.y, r.width, r.height},
                               held_ == i ? colour::pressed : colour::background);
        const sq::gui::Size size = painter.measure_text(list[i].label);
        painter.draw_text(list[i].label, x0 + r.x + 14.0F,
                          y0 + r.y + ((r.height - size.height) * 0.5F), colour::text);
    }
    if (side_ == Side::left) {
        const sq::gui::Rectangle k = keyboard(width, height);
        painter.fill_rectangle({x0 + k.x, y0 + k.y, k.width, k.height},
                               held_keyboard_ ? colour::pressed : colour::background);
        const std::string_view label = stage_.keyboard_shown() ? "Hide keyboard" : "Keyboard";
        const sq::gui::Size size = painter.measure_text(label);
        painter.draw_text(label, x0 + k.x + ((k.width - size.width) * 0.5F),
                          y0 + k.y + ((k.height - size.height) * 0.5F), colour::cyan);
        const sq::gui::Rectangle e = exit(width, height);
        painter.fill_rectangle({x0 + e.x, y0 + e.y, e.width, e.height},
                               held_exit_ ? colour::pressed : colour::background);
        const sq::gui::Size exit_size = painter.measure_text("Exit");
        painter.draw_text("Exit", x0 + e.x + ((e.width - exit_size.width) * 0.5F),
                          y0 + e.y + ((e.height - exit_size.height) * 0.5F), colour::cyan);
    }
}

}  // namespace sqide
