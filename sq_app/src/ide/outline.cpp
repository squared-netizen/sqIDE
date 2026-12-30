// sqIDE: the GUI editor's outline (outline.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import std;
import sqgui.structure;

namespace sqide {

namespace {

using sq::gui::Rectangle;
using sqgui::Where;

constexpr float inset = 6.0F;
constexpr float indent = 16.0F;     ///< each depth
constexpr float gutter = 22.0F;     ///< a row's number
constexpr float mark_side = 16.0F;  ///< a container's > or v
constexpr float icon_side = 18.0F;
constexpr float between = 6.0F;
/// How near the pane's edge a drag scrolls it, and how far a second.
constexpr float edge = 28.0F;
constexpr float edge_speed = 320.0F;

/// `path` is `of`, or in it.
[[nodiscard]] bool within(std::string_view path, std::string_view of) noexcept {
    return !of.empty() && path.starts_with(of) &&
           (path.size() == of.size() || path[of.size()] == '.' || path[of.size()] == '[');
}

}  // namespace

std::string_view spot_words(Where where) noexcept {
    switch (where) {
        case Where::before:
            return "before it";
        case Where::after:
            return "after it";
        case Where::above:
            return "a new row over it";
        case Where::below:
            return "a new row under it";
        case Where::into:
            return "in it";
    }
    return {};
}

void Outline::set_items(std::vector<Item> items) {
    // A finger stays on what it is on: its touch may have ended the line being
    // typed, and that edit is what comes here before the finger lifts.
    std::size_t still = none;
    if (finger_ && pressed_ < items_.size()) {
        const auto same = std::ranges::find(items, items_[pressed_].path, &Item::path);
        still = same == items.end() ? none : static_cast<std::size_t>(same - items.begin());
    }
    items_ = std::move(items);
    cut_.clear();
    if (still == none) {
        let_go();
    } else {
        pressed_ = still;
    }
    invalidate_layout();
}

void Outline::set_chosen(std::string path) {
    if (chosen_ != path) {
        chosen_ = std::move(path);
        repaint();
    }
}

void Outline::set_line_height(float tall) {
    if (tall_ != tall) {
        tall_ = tall;
        invalidate_layout();
    }
}

float Outline::words_at(const Item& item) const noexcept {
    return inset + (static_cast<float>(item.depth) * indent) + gutter + mark_side + between +
           icon_side + between;
}

std::optional<Rectangle> Outline::bounds_of(std::string_view path) const {
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].path == path) {
            return Rectangle{0.0F, static_cast<float>(i) * tall_, width(), tall_};
        }
    }
    return std::nullopt;
}

std::optional<Rectangle> Outline::mark_of(std::string_view path) const {
    const auto line = bounds_of(path);
    const auto item = std::ranges::find(items_, path, &Item::path);
    if (!line || item == items_.end() || !item->branch) {
        return std::nullopt;
    }
    return Rectangle{0.0F, line->y, words_at(*item), tall_};
}

sq::gui::Size Outline::preferred_size(sq::gui::Painter& /*painter*/,
                                      const sq::gui::Skin& /*skin*/) const {
    return {200.0F, tall_ * static_cast<float>(items_.size())};
}

void Outline::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    cut_.assign(items_.size(), {});
    const sq::gui::FontResource* font = skin.label_style("default").font.get();
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const Item& item = items_[i];
        const float room = width() - words_at(item) - inset;
        const std::size_t fits = sq::gui::ellipsis_fit(painter, item.words, room, font);
        cut_[i] = fits >= item.words.size() ? item.words
                  : fits > 0                ? item.words.substr(0, fits) + "\u2026"
                                            : std::string();
    }
}

void Outline::paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x, float y) const {
    const sq::gui::LabelStyle& label = skin.label_style("default");
    const sq::gui::ButtonStyle& accent = skin.button_style("accent");
    const sq::gui::FontResource* font = label.font.get();
    const float text_height = painter.measure_text("M", font).height;
    const sq::graphics::Color quiet = label.muted_text.value_or(skin.muted_text);
    sq::graphics::Color guide = quiet;
    guide.alpha *= 0.25F;
    // Only the lines in sight: a big layout draws no more than a small one.
    std::size_t first = 0;
    std::size_t last = items_.size();
    if (pane_ != nullptr && tall_ > 0.0F) {
        first = static_cast<std::size_t>(std::max(0.0F, std::floor(pane_->scroll_y() / tall_)));
        last = std::min(last, first + static_cast<std::size_t>(
                                          std::ceil(pane_->height() / tall_)) + 2);
    }
    const bool row = sqgui::is_row(chosen_);
    for (std::size_t i = first; i < last && i < cut_.size(); ++i) {
        const Item& item = items_[i];
        const Rectangle r{x, y + (static_cast<float>(i) * tall_), width(), tall_};
        const bool chosen = !chosen_.empty() && item.path == chosen_;
        const bool down = pressed_ == i && !moved_ && finger_.has_value();
        sq::graphics::Color ink = label.text.value_or(skin.text);
        sq::graphics::Color beside = quiet;
        if (chosen) {
            if (accent.normal) {
                accent.normal->draw(painter, r);
            } else {
                painter.fill_rectangle(r, skin.accent);
            }
            ink = beside = accent.text;
        } else if (row && within(item.path, chosen_)) {
            sq::graphics::Color band = skin.accent;  // all of a chosen row
            band.alpha *= 0.28F;
            painter.fill_rectangle(r, band);
        } else if (down) {
            painter.fill_rectangle(r, skin.control_hover);
        } else if (item.holds_choice) {
            painter.fill_rectangle({r.x, r.y, 4.0F, r.height}, skin.accent);
        }
        if (!chosen && (item.empty || item.hidden)) {
            ink = quiet;
        }
        for (std::uint8_t d = 0; d < item.depth; ++d) {
            // Under its container's mark, all the way down what it holds.
            const float at = x + inset + (static_cast<float>(d) * indent) + gutter +
                             (mark_side * 0.5F);
            painter.fill_rectangle({at, r.y, 1.0F, r.height}, guide);
        }
        const float mid = r.y + (r.height * 0.5F);
        const float text_y = mid - (text_height * 0.5F);
        float at = x + inset + (static_cast<float>(item.depth) * indent);
        if (!item.number.empty()) {
            painter.draw_text(item.number, at, text_y, font, beside);
        }
        at += gutter;
        if (item.branch) {
            const std::string_view mark = item.open ? "\u25be" : "\u25b8";
            const float wide = painter.measure_text(mark, font).width;
            painter.draw_text(mark, at + ((mark_side - wide) * 0.5F), text_y, font, beside);
        }
        at += mark_side + between;
        if (item.icon) {
            item.icon->draw(painter, {at, mid - (icon_side * 0.5F), icon_side, icon_side},
                            chosen ? ink : beside);
        }
        at += icon_side + between;
        const std::string& words = cut_[i];
        if (!words.empty()) {
            painter.draw_text(words, at, text_y, font, ink);
        }
        if (!item.detail.empty()) {
            const float from = at + (words.empty() ? 0.0F
                                                   : painter.measure_text(words, font).width) +
                               (between * 2.0F);
            if (from + painter.measure_text(item.detail, font).width <= r.x + r.width - inset) {
                painter.draw_text(item.detail, from, text_y, font, beside);
            }
        }
        if (item.marked && !chosen) {
            constexpr float dot = 6.0F;
            painter.fill_rectangle({r.x + r.width - dot - 3.0F, r.y + 6.0F, dot, dot},
                                   skin.label_style("warning").text.value_or(skin.accent));
        }
    }
    if (dragging_) {
        paint_spot(painter, skin, x, y);
    }
}

void Outline::paint_spot(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x,
                         float y) const {
    std::string_view words = "not here";
    if (const auto to = spot()) {
        words = spot_words(to->where);
        if (const auto r = bounds_of(to->path)) {
            const auto item = std::ranges::find(items_, to->path, &Item::path);
            constexpr float thick = 4.0F;
            // A new row's line is as wide as the tree; one beside it, from
            // the widget's own indent.
            const bool new_row = to->where == Where::above || to->where == Where::below;
            const float left = new_row ? 0.0F : words_at(*item) - icon_side - between;
            const bool over = to->where == Where::above || to->where == Where::before;
            if (to->where == Where::into) {
                painter.stroke_rectangle({x + r->x, y + r->y, r->width, r->height}, skin.accent,
                                         3.0F);
            } else {
                painter.fill_rectangle(
                    {x + left, y + r->y + (over ? 0.0F : r->height) - (thick * 0.5F),
                     width() - left, thick},
                    skin.accent);
            }
        }
    }
    // What is dragged and where it would go, above the finger, which hides neither.
    if (pressed_ < items_.size() && pressed_ < cut_.size()) {
        const std::string& what = cut_[pressed_];
        const sq::gui::FontResource* font = skin.label_style("default").font.get();
        const sq::gui::Size a = painter.measure_text(what, font);
        const sq::gui::Size b = painter.measure_text(words, font);
        const float wide = a.width + between + b.width + (inset * 2.0F);
        const Rectangle chip{std::max(x, x + finger_x_ - (wide * 0.5F)),
                             y + finger_y_ - a.height - 48.0F, wide, a.height + inset};
        const sq::graphics::Color ink = skin.button_style("accent").text;
        painter.fill_rectangle(chip, skin.accent);
        painter.draw_text(what, chip.x + inset, chip.y + (inset * 0.5F), font, ink);
        painter.draw_text(words, chip.x + inset + a.width + between, chip.y + (inset * 0.5F), font,
                          ink);
    }
}

std::size_t Outline::at(float y) const noexcept {
    if (y < 0.0F || tall_ <= 0.0F) {
        return none;
    }
    const auto i = static_cast<std::size_t>(y / tall_);
    return i < items_.size() ? i : none;
}

std::optional<DropSpot> Outline::spot() const {
    const std::size_t i = at(finger_y_);
    if (i == none || pressed_ >= items_.size()) {
        return std::nullopt;
    }
    const Item& item = items_[i];
    const Item& from = items_[pressed_];
    if (within(item.path, from.path)) {
        return std::nullopt;  // onto itself, or into itself: it stays
    }
    if (item.empty) {
        return DropSpot{item.path, Where::into};
    }
    const float down = (finger_y_ / tall_) - static_cast<float>(i);
    // The line's top and bottom are between it and the next; its middle is
    // it: in a container, beside anything else.
    if (down < 0.3F) {
        const bool new_row = item.in_row && !item.number.empty();
        return DropSpot{item.path, new_row ? Where::above : Where::before};
    }
    if (down > 0.7F && !(item.branch && item.open)) {
        const bool new_row = item.in_row && item.ends_row;
        return DropSpot{item.path, new_row ? Where::below : Where::after};
    }
    return DropSpot{item.path, item.branch ? Where::into : Where::after};
}

void Outline::let_go() noexcept {
    finger_.reset();
    pressed_ = none;
    held_ = false;
    moved_ = false;
    dragging_ = false;
    held_for_ = 0.0;
}

bool Outline::keeps_drag(float /*dx*/, float /*dy*/) const noexcept {
    return held_ || dragging_;
}

void Outline::act(double delta_seconds) {
    sq::gui::Widget::act(delta_seconds);
    since_tap_ += delta_seconds;
    if (finger_ && !held_ && !moved_ && pressed_ != none) {
        held_for_ += delta_seconds;
        if (held_for_ < sq::gui::LayoutView::hold_seconds) {
            request_frame_in(sq::gui::LayoutView::hold_seconds - held_for_);
        } else {
            held_ = true;
            const std::string path = items_[pressed_].path;
            if (hooks_.choose != nullptr) {
                hooks_.choose(hooks_.context, path);
            }
        }
    }
    if (dragging_ && pane_ != nullptr) {
        // Held at the pane's edge: it goes on that way, the finger with it.
        const float seen = finger_y_ - pane_->scroll_y();
        float step = 0.0F;
        if (seen < edge) {
            step = -edge_speed * static_cast<float>(delta_seconds);
        } else if (seen > pane_->height() - edge) {
            step = edge_speed * static_cast<float>(delta_seconds);
        }
        if (step != 0.0F) {
            const float was = pane_->scroll_y();
            pane_->set_scroll_y(was + step);
            finger_y_ += pane_->scroll_y() - was;
            request_frame();
        }
    }
}

bool Outline::pointer_event(const sq::gui::PointerEvent& event) {
    using sq::gui::PointerAction;
    if (event.action == PointerAction::down) {
        if (finger_) {
            return true;
        }
        const std::size_t i = at(event.y);
        if (event.button != 0) {
            // A right-click: chosen, and its menu.
            if (i != none) {
                const std::string path = items_[i].path;
                const Rectangle here = sq::gui::root_bounds(*this);
                if (hooks_.choose != nullptr) {
                    hooks_.choose(hooks_.context, path);
                }
                if (hooks_.menu != nullptr) {
                    hooks_.menu(hooks_.context, path, here.x + event.x, here.y + event.y);
                }
            }
            return true;
        }
        let_go();
        finger_ = event.pointer_id;
        pressed_ = i;
        down_x_ = finger_x_ = event.x;
        down_y_ = finger_y_ = event.y;
        repaint();
        request_frame_in(sq::gui::LayoutView::hold_seconds);
        return true;
    }
    if (!finger_ || *finger_ != event.pointer_id) {
        return false;
    }
    finger_x_ = event.x;
    finger_y_ = event.y;
    if (event.action == PointerAction::move) {
        moved_ = moved_ || std::hypot(event.x - down_x_, event.y - down_y_) > touch_slop;
        dragging_ = dragging_ || (held_ && moved_);
        request_frame();
        return true;
    }
    const bool up = event.action == PointerAction::up;
    const std::size_t i = pressed_;
    const bool held = held_;
    const bool dragged = dragging_;
    const bool moved = moved_;
    const std::optional<DropSpot> to = dragged && up ? spot() : std::nullopt;
    let_go();
    repaint();
    if (!up || i >= items_.size()) {
        return true;
    }
    const std::string path = items_[i].path;  // the hooks may give new items
    if (dragged) {
        if (to && hooks_.drop != nullptr) {
            hooks_.drop(hooks_.context, path, *to);
        } else if (!to && hooks_.missed != nullptr) {
            hooks_.missed(hooks_.context);
        }
        return true;
    }
    if (moved) {
        return true;
    }
    if (held) {
        last_tap_.clear();
        const Rectangle here = sq::gui::root_bounds(*this);
        if (hooks_.menu != nullptr) {
            hooks_.menu(hooks_.context, path, here.x + event.x, here.y + event.y);
        }
        return true;
    }
    if (items_[i].branch && event.x < words_at(items_[i])) {
        last_tap_.clear();
        if (hooks_.toggle != nullptr) {
            hooks_.toggle(hooks_.context, path);
        }
        return true;
    }
    const bool twice = path == last_tap_ && since_tap_ <= sq::gui::LayoutView::double_tap_seconds;
    last_tap_ = twice ? std::string() : path;
    since_tap_ = 0.0;
    if (hooks_.choose != nullptr) {
        hooks_.choose(hooks_.context, path);
    }
    if (twice && hooks_.open != nullptr) {
        hooks_.open(hooks_.context, path);
    }
    return true;
}

}  // namespace sqide
