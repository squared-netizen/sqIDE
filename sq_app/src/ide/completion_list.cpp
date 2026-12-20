// sqIDE: CompletionList (completion_list.cppm says what it is).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;

namespace sqide {

using sq::gui::PointerAction;

void CompletionList::set_shape(Shape shape) noexcept {
    if (shape == shape_) {
        return;
    }
    shape_ = shape;
    scroll_ = 0.0F;
    measured_ = false;
    invalidate_layout();
}

void CompletionList::set_items(std::vector<Item> items) {
    items_ = std::move(items);
    chosen_.reset();
    scroll_ = 0.0F;
    pointer_.reset();
    pressed_.reset();
    dragging_ = false;
    measured_ = false;
    invalidate_layout();
    request_frame();
}

void CompletionList::measure(sq::gui::Painter& painter, const sq::gui::Skin& skin) const {
    if (measured_) {
        return;
    }
    measured_ = true;
    const sq::gui::FontResource* font = skin.label_style("default").font.get();
    const float text_h = painter.measure_text("M", font).height;
    row_h_ = shape_ == Shape::strip ? std::max(strip_least, text_h + 2.0F * pad) : text_h + pad;
    starts_.clear();
    starts_.reserve(items_.size() + 1);
    float at = 0.0F;
    for (const Item& item : items_) {
        starts_.push_back(at);
        const float mark = item.form ? painter.measure_text(form_mark, font).width : 0.0F;
        at += shape_ == Shape::strip
                  ? mark + painter.measure_text(item.label, font).width + 2.0F * pad
                  : row_h_;
    }
    starts_.push_back(at);
}

void CompletionList::set_chosen(std::optional<std::size_t> chosen) noexcept {
    chosen_ = chosen;
    reveal_chosen_ = chosen.has_value();
    invalidate_layout();
    request_frame();
}

sq::gui::Size CompletionList::preferred_size(sq::gui::Painter& painter,
                                             const sq::gui::Skin& skin) const {
    measure(painter, skin);
    if (shape_ == Shape::strip) {
        return {length(), row_h_};
    }
    // A column: as wide as its widest row, label and detail; a few rows high.
    const sq::gui::FontResource* font = skin.label_style("default").font.get();
    float wide = 0.0F;
    for (const Item& item : items_) {
        std::string shown = item.detail.empty() ? item.label : item.label + "  " + item.detail;
        if (item.form) {
            shown.insert(0, form_mark);
        }
        wide = std::max(wide, painter.measure_text(shown, font).width);
    }
    const auto rows = static_cast<float>(std::min(items_.size(), most_rows));
    return {wide + 2.0F * pad, rows * row_h_};
}

void CompletionList::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    measure(painter, skin);
    if (reveal_chosen_ && chosen_ && *chosen_ + 1 < starts_.size()) {
        reveal_chosen_ = false;
        const float start = starts_[*chosen_];
        const float end = starts_[*chosen_ + 1];
        if (start < scroll_) {
            scroll_ = start;
        } else if (end > scroll_ + room()) {
            scroll_ = end - room();
        }
    }
    scroll_ = std::clamp(scroll_, 0.0F, most_scroll());
    sq::gui::Widget::layout(painter, skin);
}

void CompletionList::paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
                           float stage_y) const {
    if (items_.empty() || width() <= 0.0F || height() <= 0.0F) {
        return;
    }
    measure(painter, skin);
    const sq::gui::Rectangle at{stage_x, stage_y, width(), height()};
    sq::graphics::Color ground = skin.surface;
    ground.alpha = ground_alpha;
    painter.push_clip(at);
    painter.fill_rectangle(at, ground);
    const sq::gui::LabelStyle& style = skin.label_style("default");
    const sq::gui::FontResource* font = style.font.get();
    const sq::graphics::Color text = style.text.value_or(skin.text);
    const sq::graphics::Color muted = style.muted_text.value_or(skin.muted_text);
    const float text_h = painter.measure_text("M", font).height;
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const float start = starts_[i] - scroll_;
        const float end = starts_[i + 1] - scroll_;
        if (end < 0.0F || start > room()) {
            continue;
        }
        const Item& item = items_[i];
        if (shape_ == Shape::strip) {
            const sq::gui::Rectangle cell{stage_x + start, stage_y, end - start, height()};
            if (pressed_ == i || chosen_ == i) {
                painter.fill_rectangle(cell, pressed_ == i ? skin.control_hover : skin.control);
            }
            const float y = stage_y + (height() - text_h) * 0.5F;
            float x = cell.x + pad;
            if (item.form) {
                painter.draw_text(form_mark, x, y, font, skin.accent);
                x += painter.measure_text(form_mark, font).width;
            }
            painter.draw_text(item.label, x, y, font, text);
            if (i + 1 < items_.size()) {
                // A hairline between names: where one ends and the next starts.
                painter.fill_rectangle(
                    {cell.x + cell.width - 0.5F, stage_y + pad * 0.5F, 1.0F, height() - pad},
                    skin.border);
            }
        } else {
            const sq::gui::Rectangle cell{stage_x, stage_y + start, width(), end - start};
            if (pressed_ == i || chosen_ == i) {
                painter.fill_rectangle(cell, pressed_ == i ? skin.control_hover : skin.control);
            }
            const float y = cell.y + (cell.height - text_h) * 0.5F;
            float x = cell.x + pad;
            if (item.form) {
                painter.draw_text(form_mark, x, y, font, skin.accent);
                x += painter.measure_text(form_mark, font).width;
            }
            painter.draw_text(item.label, x, y, font, text);
            if (!item.detail.empty()) {
                const float after = painter.measure_text(item.label + "  ", font).width;
                painter.draw_text(item.detail, x + after, y, font, muted);
            }
        }
    }
    painter.pop_clip();
}

std::optional<std::size_t> CompletionList::item_at(float along) const noexcept {
    const float at = along + scroll_;
    if (starts_.size() < 2 || at < 0.0F || at >= length()) {
        return std::nullopt;
    }
    const auto past = std::ranges::upper_bound(starts_, at);
    return static_cast<std::size_t>(std::distance(starts_.begin(), past)) - 1;
}

bool CompletionList::pointer_event(const sq::gui::PointerEvent& event) {
    const float along = shape_ == Shape::strip ? event.x : event.y;
    switch (event.action) {
        case PointerAction::down:
            if (pointer_) {
                return true;  // one finger at a time
            }
            pointer_ = event.pointer_id;
            down_along_ = last_along_ = along;
            dragging_ = false;
            pressed_ = item_at(along);
            request_frame();
            return true;
        case PointerAction::move:
            if (!pointer_ || *pointer_ != event.pointer_id) {
                return false;
            }
            if (!dragging_ && std::abs(along - down_along_) > touch_slop) {
                dragging_ = true;  // a drag, not a tap: nothing picked
                pressed_.reset();
            }
            if (dragging_) {
                scroll_ = std::clamp(scroll_ + (last_along_ - along), 0.0F, most_scroll());
                last_along_ = along;
            }
            request_frame();
            return true;
        case PointerAction::up:
        case PointerAction::cancel: {
            if (!pointer_ || *pointer_ != event.pointer_id) {
                return false;
            }
            const std::optional<std::size_t> picked =
                event.action == PointerAction::up && !dragging_ ? pressed_ : std::nullopt;
            pointer_.reset();
            pressed_.reset();
            dragging_ = false;
            request_frame();
            if (picked && *picked < items_.size() && picked_ != nullptr) {
                picked_(picked_context_, *picked);  // last: it may change the items
            }
            return true;
        }
    }
    return false;
}

}  // namespace sqide
