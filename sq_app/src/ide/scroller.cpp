// sqIDE: Scroller (scroller.cppm says what it is).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;

namespace sqide {

using sq::gui::InputType;

Scroller::Scroller(Axis axis) : axis_(axis) {
    static_cast<void>(
        add_input_listener([this](sq::gui::InputEvent& event) { watch(event); }, true));
}

sq::gui::Widget& Scroller::set_content(std::unique_ptr<sq::gui::Widget> content) {
    clear();
    content_ = &static_cast<sq::gui::Widget&>(add_actor(std::move(content)));
    scroll_ = 0.0F;
    pointer_.reset();
    state_ = State::none;
    pressed_ = nullptr;
    invalidate_layout();
    return *content_;
}

void Scroller::set_on_drag_out(DragOut out, void* context, float direction) noexcept {
    out_ = out;
    out_context_ = context;
    out_direction_ = direction < 0.0F ? -1.0F : 1.0F;
}

void Scroller::set_scroll(float offset) noexcept {
    scroll_ = std::clamp(std::isfinite(offset) ? offset : 0.0F, 0.0F, most_scroll());
    if (content_ != nullptr) {
        if (axis_ == Axis::x) {
            content_->set_position(-scroll_, 0.0F);
        } else {
            content_->set_position(0.0F, -scroll_);
        }
    }
}

void Scroller::scroll_by(float delta) noexcept {
    set_scroll(scroll_ + delta);
}

float Scroller::most_scroll() const noexcept {
    if (content_ == nullptr) {
        return 0.0F;
    }
    return axis_ == Axis::x ? std::max(0.0F, content_->width() - width())
                            : std::max(0.0F, content_->height() - height());
}

sq::gui::Size Scroller::preferred_size(sq::gui::Painter& painter, const sq::gui::Skin& skin) const {
    if (content_ == nullptr) {
        return {};
    }
    const sq::gui::Size size = content_->preferred_size(painter, skin);
    return axis_ == Axis::x ? sq::gui::Size{0.0F, size.height} : sq::gui::Size{size.width, 0.0F};
}

sq::gui::Size Scroller::minimum_size(sq::gui::Painter& painter, const sq::gui::Skin& skin) const {
    if (content_ == nullptr) {
        return {};
    }
    // Across: as narrow (or short) as the content can be, not its preferred:
    // what wraps, wraps. Along: nothing, it scrolls.
    const sq::gui::Size least = content_->minimum_size(painter, skin);
    return axis_ == Axis::x ? sq::gui::Size{0.0F, least.height} : sq::gui::Size{least.width, 0.0F};
}

void Scroller::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    if (content_ == nullptr) {
        return;
    }
    if (axis_ == Axis::x) {
        const sq::gui::Size size = content_->preferred_size(painter, skin);
        content_->set_bounds(-scroll_, 0.0F, std::max(width(), size.width), height());
    } else {
        // Its width, and as tall as the content is at it (cards wrap).
        const float wide = std::max(width(), content_->minimum_size(painter, skin).width);
        content_->set_bounds(0.0F, -scroll_, wide,
                             std::max(height(), content_->height_for_width(painter, skin, wide)));
    }
    content_->invalidate_layout();
    content_->validate_layout(painter, skin);
    set_scroll(scroll_);  // kept inside what it now holds
}

sq::gui::Widget* Scroller::child_of(sq::gui::Actor* actor) noexcept {
    // The content's own widget the actor is, or is in.
    for (sq::gui::Actor* at = actor; at != nullptr && at != this; at = at->parent()) {
        if (at->parent() == content_) {
            return sq::gui::actor_cast<sq::gui::Widget>(at);
        }
    }
    return nullptr;
}

void Scroller::watch(sq::gui::InputEvent& event) {
    if (event.target() == this) {
        return;  // its own: pointer_event
    }
    const float along = axis_ == Axis::x ? event.stage_x : event.stage_y;
    const float across = axis_ == Axis::x ? event.stage_y : event.stage_x;
    switch (event.type) {
        case InputType::pointer_down:
            if (pointer_) {
                return;  // one finger at a time
            }
            pointer_ = event.pointer_id;
            state_ = State::pressing;
            start_along_ = last_ = along;
            start_across_ = across;
            pressed_ = child_of(event.target());
            return;
        case InputType::pointer_move: {
            if (!pointer_ || *pointer_ != event.pointer_id) {
                return;
            }
            if (state_ == State::pressing) {
                const float moved_along = along - start_along_;
                const float moved_across = across - start_across_;
                if (out_ != nullptr && pressed_ != nullptr &&
                    moved_across * out_direction_ > slop &&
                    std::abs(moved_across) > std::abs(moved_along)) {
                    // Out of it, toward its owner: the button lets go, the owner drags.
                    state_ = State::out;
                    event.type = InputType::pointer_cancel;
                    out_(out_context_, *pressed_, event.stage_x, event.stage_y, DragPhase::begin);
                    return;
                }
                if (std::abs(moved_along) < slop || most_scroll() <= 0.0F) {
                    return;  // still a tap, maybe
                }
                // A drag along it: the widget under the finger lets go, it scrolls.
                state_ = State::scrolling;
                event.type = InputType::pointer_cancel;
                scroll_by(last_ - along);
                last_ = along;
                return;
            }
            if (state_ == State::scrolling) {
                scroll_by(last_ - along);
                last_ = along;
            } else if (state_ == State::out && pressed_ != nullptr) {
                out_(out_context_, *pressed_, event.stage_x, event.stage_y, DragPhase::move);
            }
            event.handle();
            event.stop();
            return;
        }
        case InputType::pointer_up:
        case InputType::pointer_cancel:
            if (pointer_ && *pointer_ == event.pointer_id) {
                if (state_ == State::out && pressed_ != nullptr) {
                    out_(out_context_, *pressed_, event.stage_x, event.stage_y,
                         event.type == InputType::pointer_up ? DragPhase::drop : DragPhase::cancel);
                }
                if (state_ == State::scrolling || state_ == State::out) {
                    event.handle();
                    event.stop();  // the widget let go already
                }
                pointer_.reset();
                state_ = State::none;
                pressed_ = nullptr;
            }
            return;
        default:
            return;
    }
}

bool Scroller::pointer_event(const sq::gui::PointerEvent& event) {
    using sq::gui::PointerAction;
    const float along = axis_ == Axis::x ? event.x : event.y;
    if (event.action == PointerAction::down) {
        own_pointer_ = event.pointer_id;
        own_last_ = along;
        return true;
    }
    if (!own_pointer_ || *own_pointer_ != event.pointer_id) {
        return false;
    }
    if (event.action == PointerAction::move) {
        scroll_by(own_last_ - along);
        own_last_ = along;
        return true;
    }
    own_pointer_.reset();
    return true;
}

}  // namespace sqide
