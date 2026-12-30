// sqIDE: the GUI editor's outline (outline.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import std;
import sqgui.structure;

namespace sqide {

namespace {

using Kind = Outline::Item::Kind;
using sq::gui::Rectangle;
using sqgui::Where;

constexpr float line_height = 48.0F;  // what a finger needs (squared's guidelines)
constexpr float line_gap = 4.0F;
constexpr float tile_gap = 4.0F;
constexpr float gutter = 26.0F;      ///< a row's number
constexpr float indent = 14.0F;      ///< a container's rows, each depth
constexpr float add_width = 40.0F;   ///< a row's +
constexpr float least_tile = 84.0F;  ///< a tile no narrower: the row's rest goes on another line
constexpr float least_gap = 48.0F;   ///< an empty cell's
constexpr float icon_side = 16.0F;
constexpr float inset = 6.0F;
/// How near the pane's edge a drag scrolls it, and how far a second.
constexpr float edge = 28.0F;
constexpr float edge_speed = 320.0F;

[[nodiscard]] bool starts_band(Kind kind) noexcept {
    return kind == Kind::row || kind == Kind::group || kind == Kind::add_row;
}

[[nodiscard]] bool holds(const Rectangle& r, float x, float y) noexcept {
    return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

/// `path` is `of`, or in it.
[[nodiscard]] bool within(std::string_view path, std::string_view of) noexcept {
    return path.starts_with(of) &&
           (path.size() == of.size() || path[of.size()] == '.' || path[of.size()] == '[');
}

}  // namespace

void Outline::set_items(std::vector<Item> items) {
    // A finger stays on what it is on: its touch may have ended the line being
    // typed, and that edit is what comes here before the finger lifts.
    std::size_t still = none;
    if (finger_ && pressed_ < items_.size()) {
        const Item& was = items_[pressed_];
        const auto same = std::ranges::find_if(items, [&](const Item& item) {
            return item.kind == was.kind && item.path == was.path;
        });
        still = same == items.end() ? none : static_cast<std::size_t>(same - items.begin());
    }
    items_ = std::move(items);
    places_.clear();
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

std::optional<Rectangle> Outline::bounds_of(std::string_view path) const {
    for (std::size_t i = 0; i < items_.size() && i < places_.size(); ++i) {
        if (items_[i].path == path && items_[i].kind != Kind::add &&
            items_[i].kind != Kind::add_row) {
            return places_[i];
        }
    }
    return std::nullopt;
}

std::optional<Rectangle> Outline::bounds_of(std::string_view path, Item::Kind kind) const {
    for (std::size_t i = 0; i < items_.size() && i < places_.size(); ++i) {
        if (items_[i].path == path && items_[i].kind == kind) {
            return places_[i];
        }
    }
    return std::nullopt;
}

float Outline::place(float width, std::vector<Rectangle>* out) const {
    if (out != nullptr) {
        out->clear();
        out->reserve(items_.size());
    }
    const auto put = [&](const Rectangle& r) {
        if (out != nullptr) {
            out->push_back(r);
        }
    };
    float y = 0.0F;
    for (std::size_t i = 0; i < items_.size();) {
        const float left = static_cast<float>(items_[i].depth) * indent;
        if (items_[i].kind == Kind::add_row) {
            put({left, y, std::max(0.0F, width - left), line_height});
            y += line_height + line_gap;
            ++i;
            continue;
        }
        // A band: its number, its tiles (as wide as each other), its +.
        std::size_t end = i + 1;
        while (end < items_.size() && !starts_band(items_[end].kind)) {
            ++end;
        }
        const bool adds = end > i + 1 && items_[end - 1].kind == Kind::add;
        const std::size_t tiles = end - i - 1 - (adds ? 1 : 0);
        const float from = left + gutter + tile_gap;
        const float room =
            std::max(least_tile, width - from - (adds ? add_width + tile_gap : 0.0F));
        const auto least = [&](std::size_t tile) {
            return items_[i + 1 + tile].empty ? least_gap : least_tile;
        };
        const float top = y;
        const std::size_t number = out != nullptr ? out->size() : 0;
        put({});  // the number: as tall as its lines, once they are known
        std::size_t k = 0;
        do {
            // A line: as many as fit, an empty cell as narrow as a finger, the
            // others sharing the rest.
            std::size_t next = k;
            float used = 0.0F;
            std::size_t full = 0;
            while (next < tiles && (next == k || used + least(next) <= room)) {
                used += least(next) + tile_gap;
                full += items_[i + 1 + next].empty ? 0 : 1;
                ++next;
            }
            const std::size_t share = full > 0 ? full : next - k;
            const float extra =
                share > 0 ? std::max(0.0F, room - (used - tile_gap)) / static_cast<float>(share)
                          : 0.0F;
            float x = from;
            for (; k < next; ++k) {
                const bool grows = full == 0 || !items_[i + 1 + k].empty;
                const float wide = std::min(room, least(k) + (grows ? extra : 0.0F));
                put({x, y, wide, line_height});
                x += wide + tile_gap;
            }
            y += line_height + line_gap;
        } while (k < tiles);
        const float tall = y - line_gap - top;
        if (out != nullptr) {
            (*out)[number] = {left, top, gutter, tall};
        }
        if (adds) {
            put({width - add_width, top, add_width, tall});
        }
        i = end;
    }
    return y;
}

sq::gui::Size Outline::preferred_size(sq::gui::Painter& /*painter*/,
                                      const sq::gui::Skin& /*skin*/) const {
    return {200.0F, place(width() > 0.0F ? width() : 200.0F, nullptr)};
}

float Outline::height_for_width(sq::gui::Painter& /*painter*/, const sq::gui::Skin& /*skin*/,
                                float width) const {
    return place(width, nullptr);
}

void Outline::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    static_cast<void>(place(width(), &places_));
    cut_.assign(items_.size(), {});
    const sq::gui::FontResource* font = skin.label_style("default").font.get();
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const Item& item = items_[i];
        const float room = places_[i].width - (item.kind == Kind::row ? 2.0F : inset * 2.0F) -
                           (item.icon ? icon_side + 4.0F : 0.0F);
        const std::size_t fits = sq::gui::ellipsis_fit(painter, item.words, room, font);
        if (fits >= item.words.size()) {
            cut_[i] = item.words;
        } else if (fits > 0) {
            cut_[i] = item.words.substr(0, fits) + "\u2026";
        }
    }
}

void Outline::paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x, float y) const {
    const sq::gui::LabelStyle& label = skin.label_style("default");
    const sq::gui::ButtonStyle& button = skin.button_style("default");
    const sq::gui::ButtonStyle& accent = skin.button_style("accent");
    const float text_height = painter.measure_text("M", label.font.get()).height;
    for (std::size_t i = 0; i < items_.size() && i < places_.size(); ++i) {
        const Item& item = items_[i];
        const Rectangle r{x + places_[i].x, y + places_[i].y, places_[i].width, places_[i].height};
        const bool chosen = !chosen_.empty() && item.path == chosen_ && item.kind != Kind::add &&
                            item.kind != Kind::add_row;
        const bool down = pressed_ == i && !moved_ && finger_.has_value();
        sq::graphics::Color ink = label.text.value_or(skin.text);
        if (chosen) {
            if (accent.normal) {
                accent.normal->draw(painter, r);
            } else {
                painter.fill_rectangle(r, skin.accent);
            }
            ink = accent.text;
        } else if (item.kind == Kind::widget && !item.empty) {
            const sq::gui::DrawablePtr& back = down ? button.pressed : button.normal;
            if (back) {
                back->draw(painter, r);
            } else {
                painter.fill_rectangle(r, skin.control);
            }
            ink = button.text;
        } else if (item.kind == Kind::widget) {
            painter.stroke_rectangle(r, skin.border, 1.0F);
        } else if (down) {
            painter.fill_rectangle(r, skin.control_hover);
        }
        if (!chosen && (item.empty || item.hidden || item.kind != Kind::widget)) {
            ink = label.muted_text.value_or(skin.muted_text);
        }
        // The icon and the words, from the left; a number or a + in the middle.
        const std::string& words = cut_[i];
        const float wide =
            words.empty() ? 0.0F : painter.measure_text(words, label.font.get()).width;
        const float all =
            wide + (item.icon ? icon_side : 0.0F) + (item.icon && !words.empty() ? 4.0F : 0.0F);
        const bool middle = item.kind != Kind::widget || words.empty();
        float at = middle ? r.x + ((r.width - all) * 0.5F) : r.x + inset;
        const float mid =
            item.kind == Kind::row || item.kind == Kind::group || item.kind == Kind::add
                ? r.y + (line_height * 0.5F)
                : r.y + (r.height * 0.5F);
        if (item.icon) {
            item.icon->draw(painter, {at, mid - (icon_side * 0.5F), icon_side, icon_side}, ink);
            at += icon_side + 4.0F;
        }
        if (!words.empty()) {
            painter.draw_text(words, at, mid - (text_height * 0.5F), label.font.get(), ink);
        }
        if (item.marked && !chosen) {
            const float dot = 6.0F;
            painter.fill_rectangle({r.x + r.width - dot - 3.0F, r.y + 3.0F, dot, dot},
                                   skin.label_style("warning").text.value_or(skin.accent));
        }
    }
    if (dragging_) {
        paint_spot(painter, skin, x, y);
    }
}

void Outline::paint_spot(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x,
                         float y) const {
    if (const auto to = spot()) {
        const bool row = sqgui::is_row(to->path);
        std::optional<Rectangle> r = bounds_of(to->path, row ? Kind::row : Kind::widget);
        if (!r) {
            r = bounds_of(to->path);
        }
        if (r) {
            const float thick = 4.0F;
            Rectangle bar{x + r->x, y + r->y, r->width, r->height};
            const float left = row ? r->x : r->x - gutter;
            switch (to->where) {
                case Where::before:
                    if (row) {
                        bar = {x + left, y + r->y - thick, width() - left, thick};
                    } else {
                        bar = {x + r->x - thick, y + r->y, thick, r->height};
                    }
                    break;
                case Where::after:
                    if (row) {
                        bar = {x + left, y + r->y + r->height, width() - left, thick};
                    } else {
                        bar = {x + r->x + r->width, y + r->y, thick, r->height};
                    }
                    break;
                case Where::above:
                    bar = {x + left, y + r->y - thick, width() - left, thick};
                    break;
                case Where::below:
                    bar = {x + left, y + r->y + r->height, width() - left, thick};
                    break;
                case Where::into:
                    if (row) {  // the row's end: beside its +
                        if (const auto end = bounds_of(to->path, Kind::add)) {
                            bar = {x + end->x - thick, y + end->y, thick, end->height};
                        }
                    } else {
                        painter.stroke_rectangle(bar, skin.accent, 3.0F);
                        bar.width = 0.0F;
                    }
                    break;
            }
            if (bar.width > 0.0F) {
                painter.fill_rectangle(bar, skin.accent);
            }
        }
    }
    // What is dragged, above the finger, so the finger hides neither.
    if (pressed_ < items_.size()) {
        const std::string& words = cut_[pressed_].empty() ? items_[pressed_].path : cut_[pressed_];
        const sq::gui::LabelStyle& label = skin.label_style("default");
        const sq::gui::Size size = painter.measure_text(words, label.font.get());
        const Rectangle chip{x + finger_x_ - (size.width * 0.5F) - inset,
                             y + finger_y_ - size.height - 36.0F, size.width + (inset * 2.0F),
                             size.height + inset};
        painter.fill_rectangle(chip, skin.accent);
        painter.draw_text(words, chip.x + inset, chip.y + (inset * 0.5F), label.font.get(),
                          skin.button_style("accent").text);
    }
}

std::size_t Outline::at(float x, float y) const noexcept {
    for (std::size_t i = 0; i < places_.size(); ++i) {
        // The gap after it is its own: no touch falls between two.
        Rectangle r = places_[i];
        r.width += tile_gap;
        r.height += line_gap;
        if (holds(r, x, y)) {
            return i;
        }
    }
    return none;
}

std::optional<DropSpot> Outline::spot() const {
    const std::size_t i = at(finger_x_, finger_y_);
    if (i == none || pressed_ >= items_.size()) {
        return std::nullopt;
    }
    const Item& item = items_[i];
    const Item& from = items_[pressed_];
    const Rectangle& r = places_[i];
    const float down = (finger_y_ - r.y) / r.height;
    const bool right = finger_x_ > r.x + (r.width * 0.5F);
    std::optional<DropSpot> to;
    const bool row = from.kind == Kind::row;
    switch (item.kind) {
        case Kind::row:
            to = DropSpot{item.path, down < 0.5F ? Where::above : Where::below};
            break;
        case Kind::add_row: {
            // After the table's last row: the one before it here at its depth.
            for (std::size_t k = i; k-- > 0;) {
                if (items_[k].kind == Kind::row && items_[k].depth == item.depth) {
                    to = DropSpot{items_[k].path, Where::below};
                    break;
                }
            }
            break;
        }
        case Kind::add:
            to = DropSpot{item.path, Where::into};
            break;
        case Kind::group:
            to = DropSpot{item.path, Where::into};
            break;
        case Kind::widget: {
            const auto holder = sqgui::row_of(item.path);
            if (row) {
                if (holder) {
                    to = DropSpot{sqgui::path_of(*holder),
                                  down < 0.5F ? Where::above : Where::below};
                }
            } else if (item.empty) {
                to = DropSpot{item.path, Where::into};
            } else if (holder && (down < 0.25F || down > 0.8F)) {
                to = DropSpot{item.path, down < 0.5F ? Where::above : Where::below};
            } else {
                to = DropSpot{item.path, right ? Where::after : Where::before};
            }
            break;
        }
    }
    if (!to || within(to->path, from.path)) {
        return std::nullopt;  // onto itself, or into itself: it stays
    }
    if (row && !sqgui::is_row(to->path)) {
        return std::nullopt;
    }
    return to;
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
            const Kind kind = items_[pressed_].kind;
            if (kind == Kind::widget || kind == Kind::row || kind == Kind::group) {
                held_ = true;
                const std::string path = items_[pressed_].path;
                if (hooks_.choose != nullptr) {
                    hooks_.choose(hooks_.context, path);
                }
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
        const std::size_t i = at(event.x, event.y);
        if (event.button != 0) {
            // A right-click: chosen, and its menu.
            if (i != none && items_[i].kind != Kind::add && items_[i].kind != Kind::add_row) {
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
    if (!up || i >= items_.size()) {
        return true;
    }
    const Item::Kind kind = items_[i].kind;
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
    if (kind == Kind::add || kind == Kind::add_row) {
        if (hooks_.add != nullptr) {
            // A table's "+ Row" has the table's place: a new row at its end.
            hooks_.add(hooks_.context, {path, Where::into});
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
