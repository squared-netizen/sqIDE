// sqterm: the program pane (sqterm.hpp says what it is), on the UI thread.
//
// This file is YOURS (ownership class: seeded, sqterm's own).
//
// Touch for a full-screen program, kept apart from the terminal's own (the
// scrollback, selecting, in terminal_view.cpp), which is as it was: the view
// gives a touch to this pane only while a program is on the alternate screen
// or takes the mouse, and sends on what the pane makes.
//
// Where a program takes the mouse (nvim with mouse=a, htop): a drag up and
// down is its wheel at the finger's cell, a drag across its wheel's left and
// right, a tap its click (the cursor goes where the finger was). Elsewhere on
// the alternate screen (less, man, nvim without the mouse): Up or Down, a
// line at a time, in the program's cursor-key mode (xterm's alternate scroll,
// CSI ? 1007, on unless the program turns it off). A flick keeps scrolling,
// slowing; a finger down stops it.

#include "sqterm.hpp"

namespace sqterm {

namespace {

/// A drag starts past this much movement, in logical units; less is a tap.
constexpr float slop_units = 10.0F;
/// A sideways drag sends one wheel step this many cells across.
constexpr float cells_per_side_step = 3.0F;
/// A flick: lifted moving at least this many lines a second, within this
/// long of the last move; it slows by this much a second (e-folding).
constexpr double fling_least_lines = 8.0;
constexpr double fling_window_seconds = 0.08;
constexpr double fling_slowing = 4.0;

}  // namespace

std::pair<std::uint16_t, std::uint16_t> ProgramPane::cell_at(float x, float y, Grid grid) noexcept {
    if (grid.cell_w <= 0.0F || grid.cell_h <= 0.0F) {
        return {0, 0};
    }
    const auto last_column = static_cast<float>(std::max<std::uint16_t>(grid.columns, 1) - 1);
    const auto last_row = static_cast<float>(std::max<std::uint16_t>(grid.rows, 1) - 1);
    return {static_cast<std::uint16_t>(std::clamp(std::floor(x / grid.cell_w), 0.0F, last_column)),
            static_cast<std::uint16_t>(std::clamp(std::floor(y / grid.cell_h), 0.0F, last_row))};
}

void ProgramPane::lines(std::int64_t n, float x, float y, sq::term::TerminalModes modes, Grid grid,
                        std::string& out) const {
    const std::int64_t count = std::abs(n);
    if (modes.mouse != sq::term::MouseTracking::none) {
        // A finger moving down shows what is above, as the wheel turned up does.
        const auto [column, row] = cell_at(x, y, grid);
        const sq::term::MouseBytes wheel = sq::term::mouse_bytes(
            sq::term::MouseChange::press,
            n > 0 ? sq::term::MouseButton::wheel_up : sq::term::MouseButton::wheel_down, column,
            row, {}, modes);
        for (std::int64_t i = 0; i < count; ++i) {
            out += wheel.view();
        }
        return;
    }
    if (modes.alternate_screen && modes.alternate_scroll) {
        const sq::term::KeyBytes key =
            sq::term::key_bytes(n > 0 ? sq::app::Key::up : sq::app::Key::down, {}, modes);
        for (std::int64_t i = 0; i < count; ++i) {
            out += key.view();
        }
    }
}

void ProgramPane::across(std::int64_t n, float x, float y, sq::term::TerminalModes modes, Grid grid,
                         std::string& out) const {
    // A finger moving right shows what is to the left, as the wheel turned left does.
    const auto [column, row] = cell_at(x, y, grid);
    const sq::term::MouseBytes wheel = sq::term::mouse_bytes(
        sq::term::MouseChange::press,
        n > 0 ? sq::term::MouseButton::wheel_left : sq::term::MouseButton::wheel_right, column, row,
        {}, modes);
    for (std::int64_t i = 0; i < std::abs(n); ++i) {
        out += wheel.view();
    }
}

void ProgramPane::pointer(const sq::gui::PointerEvent& event, sq::term::TerminalModes modes,
                          Grid grid, std::string& out) {
    using sq::gui::PointerAction;
    if (grid.cell_w <= 0.0F || grid.cell_h <= 0.0F) {
        return;
    }
    switch (event.action) {
        case PointerAction::down:
            press_x_ = last_x_ = event.x;
            press_y_ = last_y_ = event.y;
            rest_x_ = rest_y_ = 0.0F;
            axis_ = Axis::none;
            down_ = true;
            moved_ = false;
            velocity_ = 0.0;
            fling_ = 0.0;  // a finger down stops a flick
            last_move_ = std::chrono::steady_clock::now();
            return;
        case PointerAction::move: {
            if (!down_) {
                return;
            }
            const float dy = event.y - last_y_;
            rest_y_ += dy;
            rest_x_ += event.x - last_x_;
            last_x_ = event.x;
            last_y_ = event.y;
            const auto now = std::chrono::steady_clock::now();
            const double dt = std::chrono::duration<double>(now - last_move_).count();
            last_move_ = now;
            if (dt > 0.0) {
                velocity_ =
                    (0.6 * (static_cast<double>(dy / grid.cell_h) / dt)) + (0.4 * velocity_);
            }
            if (axis_ == Axis::none) {
                if (std::abs(event.x - press_x_) <= slop_units &&
                    std::abs(event.y - press_y_) <= slop_units) {
                    return;
                }
                moved_ = true;
                // Sideways only where the program takes the mouse (its wheel's
                // left and right); elsewhere a drag is up and down.
                axis_ = std::abs(rest_x_) > std::abs(rest_y_) &&
                                modes.mouse != sq::term::MouseTracking::none
                            ? Axis::horizontal
                            : Axis::vertical;
            }
            if (axis_ == Axis::horizontal) {
                const float step = grid.cell_w * cells_per_side_step;
                const auto steps = static_cast<std::int64_t>(rest_x_ / step);
                if (steps != 0) {
                    rest_x_ -= static_cast<float>(steps) * step;
                    across(steps, event.x, event.y, modes, grid, out);
                }
                return;
            }
            const auto n = static_cast<std::int64_t>(rest_y_ / grid.cell_h);
            if (n != 0) {
                rest_y_ -= static_cast<float>(n) * grid.cell_h;
                lines(n, event.x, event.y, modes, grid, out);
            }
            return;
        }
        case PointerAction::up:
        case PointerAction::cancel: {
            if (!down_) {
                return;
            }
            down_ = false;
            if (event.action == PointerAction::cancel) {
                return;
            }
            if (!moved_) {
                // A tap: the program's click, where it takes the mouse.
                const auto [column, row] = cell_at(event.x, event.y, grid);
                out += sq::term::mouse_bytes(sq::term::MouseChange::press,
                                             sq::term::MouseButton::left, column, row, {}, modes)
                           .view();
                out += sq::term::mouse_bytes(sq::term::MouseChange::release,
                                             sq::term::MouseButton::left, column, row, {}, modes)
                           .view();
                return;
            }
            // Lifted while moving fast, up or down: a flick keeps scrolling.
            const double since =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - last_move_)
                    .count();
            if (axis_ == Axis::vertical && since < fling_window_seconds &&
                std::abs(velocity_) >= fling_least_lines) {
                fling_ = velocity_;
                fling_rest_ = 0.0;
                fling_x_ = event.x;
                fling_y_ = event.y;
            }
            return;
        }
    }
}

void ProgramPane::act(double delta_seconds, sq::term::TerminalModes modes, Grid grid,
                      std::string& out) {
    if (fling_ == 0.0 || down_) {
        return;
    }
    fling_rest_ += fling_ * delta_seconds;
    const auto n = static_cast<std::int64_t>(fling_rest_);
    if (n != 0) {
        fling_rest_ -= static_cast<double>(n);
        lines(n, fling_x_, fling_y_, modes, grid, out);
    }
    fling_ *= std::exp(-fling_slowing * delta_seconds);
    if (std::abs(fling_) < 1.0) {
        fling_ = 0.0;
    }
}

}  // namespace sqterm
