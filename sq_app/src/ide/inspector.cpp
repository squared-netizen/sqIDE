// sqIDE: the GUI editor's inspector (inspector.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import std;

namespace sqide {

namespace {

constexpr float header = 40.0F;
constexpr float label_width = 108.0F;
constexpr float control_height = 48.0F;  ///< what a finger needs (squared's guidelines)
constexpr float side = 6.0F;

/// How far down the screen a keyboard may start.
constexpr float keyboard_from = 0.4F;

/// A number as a layout file has it: 8, not 8.000000; 0.25 as it is.
[[nodiscard]] std::string number_text(double v) {
    if (v == std::floor(v) && std::abs(v) < 1e15) {
        return std::to_string(static_cast<long long>(v));
    }
    return std::format("{}", v);
}

/// Room under the rows: as tall as it is told to be.
class Room final : public sq::gui::Widget {
public:
    void set_tall(float tall) {
        if (tall_ != tall) {
            tall_ = tall;
            invalidate_layout();
        }
    }
    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& /*painter*/,
                                               const sq::gui::Skin& /*skin*/) const override {
        return {0.0F, tall_};
    }

private:
    float tall_ = 0.0F;
};

/// A property: its name, always as wide, then its control in what is left. So
/// the controls line up, and are where they were from one widget to the next.
class Line final : public sq::gui::Widget {
public:
    Line(std::string name, std::unique_ptr<sq::gui::Widget> control) {
        auto label = std::make_unique<sq::gui::Label>(std::move(name));
        label->set_muted(true);
        label->set_overflow(sq::gui::TextOverflow::ellipsis);
        label->set_touchable(false);
        label_ = &static_cast<sq::gui::Label&>(add_actor(std::move(label)));
        control_ = &static_cast<sq::gui::Widget&>(add_actor(std::move(control)));
    }
    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& /*painter*/,
                                               const sq::gui::Skin& /*skin*/) const override {
        return {0.0F, control_height};
    }
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override {
        const float tall = label_->preferred_size(painter, skin).height;
        label_->set_bounds(0.0F, (height() - tall) * 0.5F, label_width, tall);
        label_->validate_layout(painter, skin);
        const float x = label_width + 4.0F;
        control_->set_bounds(x, 0.0F, std::max(0.0F, width() - x), height());
        control_->validate_layout(painter, skin);
    }

private:
    sq::gui::Label* label_ = nullptr;
    sq::gui::Widget* control_ = nullptr;
};

/// Controls side by side in one place, sharing it by what each needs, the last
/// `last` wide where that is given.
class Beside final : public sq::gui::Widget {
public:
    explicit Beside(float last = 0.0F) noexcept : last_(last) {}
    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& /*painter*/,
                                               const sq::gui::Skin& /*skin*/) const override {
        return {0.0F, control_height};
    }
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override {
        constexpr float gap = 2.0F;
        const std::size_t count = child_count();
        const std::size_t sharing = last_ > 0.0F ? count - 1 : count;
        const float room = std::max(0.0F, width() - (gap * static_cast<float>(count - 1)) - last_);
        const auto needs = [&](std::size_t i) {
            return std::max(
                1.0F,
                static_cast<sq::gui::Widget&>(*child_at(i)).preferred_size(painter, skin).width);
        };
        float all = 0.0F;
        for (std::size_t i = 0; i < sharing; ++i) {
            all += needs(i);
        }
        float x = 0.0F;
        for (std::size_t i = 0; i < count; ++i) {
            const float wide = i < sharing ? room * needs(i) / all : last_;
            auto& child = static_cast<sq::gui::Widget&>(*child_at(i));  // all it is given are
            child.set_bounds(x, 0.0F, wide, height());
            child.validate_layout(painter, skin);
            x += wide + gap;
        }
    }

private:
    float last_;
};

[[nodiscard]] const std::string& word_of(const Property& p, std::size_t option) noexcept {
    return option < p.shown.size() ? p.shown[option] : p.options[option];
}

[[nodiscard]] std::size_t option_of(const Property& p) noexcept {
    const auto found = std::ranges::find(p.options, p.value);
    return found == p.options.end() ? sq::gui::Choice::none
                                    : static_cast<std::size_t>(found - p.options.begin());
}

}  // namespace

bool Property::same_control(const Property& other) const noexcept {
    return key == other.key && kind == other.kind && label == other.label &&
           options == other.options && shown == other.shown && low == other.low &&
           high == other.high && step == other.step && warns == other.warns;
}

Inspector::Inspector(Hooks hooks) : hooks_(hooks) {
    auto title = std::make_unique<sq::gui::Button>();
    title->set_style("plain");
    title->set_touchable(false);
    title->set_shrink_text(true);
    title_ = &static_cast<sq::gui::Button&>(add_actor(std::move(title)));
    pane_ = &static_cast<sq::gui::ScrollPane&>(add_actor(std::make_unique<sq::gui::ScrollPane>()));
    build();
}

void Inspector::show(std::string subject, sq::gui::DrawablePtr icon, std::string title,
                     std::vector<Property> properties) {
    if (title_->text() != title) {
        title_->set_text(std::move(title));
        invalidate_layout();
    }
    if (icon) {
        title_->set_icon(std::move(icon));
    } else {
        title_->clear_icon();
    }
    const bool same =
        subject == subject_ &&
        std::ranges::equal(properties, properties_,
                           [](const Property& a, const Property& b) { return a.same_control(b); });
    const bool other = subject != subject_;
    subject_ = std::move(subject);
    properties_ = std::move(properties);
    if (same) {
        fill();
        return;
    }
    const float scrolled = pane_->scroll_y();
    build();
    fill();
    pane_->set_scroll_y(other ? 0.0F : scrolled);
}

void Inspector::build() {
    filling_ = true;  // a group checks its first as it is added
    focused_.reset();
    controls_.clear();
    controls_.resize(properties_.size());
    auto rows = std::make_unique<sq::gui::Table>();
    rows_ = rows.get();
    const auto gap = sq::gui::Insets{.left = side, .top = 2.0F, .right = 0.0F, .bottom = 2.0F};
    for (std::size_t i = 0; i < properties_.size(); ++i) {
        const Property& p = properties_[i];
        Control& c = controls_[i];
        std::unique_ptr<sq::gui::Widget> control;
        switch (p.kind) {
            case Property::Kind::note: {
                auto note = std::make_unique<sq::gui::Label>();
                note->set_overflow(sq::gui::TextOverflow::wrap);
                if (p.warns) {
                    note->set_style("warning");
                } else {
                    note->set_muted(true);
                }
                c.note = note.get();
                rows_->add(std::move(note))
                    .fill_x()
                    .grow_x()
                    .pad(sq::gui::Insets{.left = side, .top = 4.0F, .right = 0.0F, .bottom = 4.0F});
                rows_->row();
                continue;
            }
            case Property::Kind::words:
            case Property::Kind::line: {
                auto text = std::make_unique<sq::gui::TextField>();
                text->set_select_on_focus(true);  // typing replaces what was there
                text->set_on_commit(&Inspector::field_done, this);
                c.text = text.get();
                if (p.options.empty()) {
                    control = std::move(text);
                    break;
                }
                auto both = std::make_unique<Beside>(36.0F);
                both->add_actor(std::move(text));
                auto menu = std::make_unique<sq::gui::Choice>(p.shown.empty() ? p.options : p.shown,
                                                              sq::gui::Choice::none);
                menu->set_on_change(&Inspector::suggested, this);
                c.suggestions = menu.get();
                both->add_actor(std::move(menu));
                control = std::move(both);
                break;
            }
            case Property::Kind::number: {
                auto number = std::make_unique<sq::gui::NumberField>(p.low, p.high, p.low);
                if (p.step > 0.0) {
                    number->set_step(p.step);
                }
                number->set_drag_step(p.step > 0.0 ? p.step : 1.0);
                number->set_on_change(&Inspector::stepped, this);
                c.number = number.get();
                control = std::move(number);
                break;
            }
            case Property::Kind::pick: {
                auto pick = std::make_unique<sq::gui::Choice>(p.shown.empty() ? p.options : p.shown,
                                                              sq::gui::Choice::none);
                pick->set_on_change(&Inspector::picked, this);
                c.pick = pick.get();
                control = std::move(pick);
                break;
            }
            case Property::Kind::segments: {
                auto line = std::make_unique<Beside>();
                c.group = std::make_unique<sq::gui::ButtonGroup>(1, 1);
                for (std::size_t k = 0; k < p.options.size(); ++k) {
                    auto button = std::make_unique<sq::gui::ToggleButton>(word_of(p, k));
                    button->set_shrink_text(true);
                    button->set_on_change([this, i, k](bool on) {
                        if (on && !filling_ && i < properties_.size()) {
                            tell(i, properties_[i].options[k], false);
                        }
                    });
                    c.group->add(*button);
                    c.segments.push_back(button.get());
                    line->add_actor(std::move(button));
                }
                control = std::move(line);
                break;
            }
            case Property::Kind::icon: {
                auto button = std::make_unique<sq::gui::Button>("", [this, i] {
                    if (hooks_.pick_icon != nullptr && i < properties_.size()) {
                        hooks_.pick_icon(hooks_.context, properties_[i].key);
                    }
                });
                button->set_shrink_text(true);
                c.icon = button.get();
                control = std::move(button);
                break;
            }
        }
        rows_->add(std::make_unique<Line>(p.label, std::move(control))).fill_x().grow_x().pad(gap);
        rows_->row();
    }
    auto room = std::make_unique<Room>();
    room_ = room.get();
    rows_->add(std::move(room)).fill_x().grow_x();
    rows_->row();
    rows_->add(std::make_unique<sq::gui::Space>()).grow_y();
    static_cast<void>(pane_->set_content(std::move(rows)));
    pane_->set_scroll_y(0.0F);
    invalidate_layout();
    filling_ = false;
}

void Inspector::fill() {
    filling_ = true;
    for (std::size_t i = 0; i < properties_.size(); ++i) {
        const Property& p = properties_[i];
        Control& c = controls_[i];
        if (c.text != nullptr) {
            // What is being typed stays: the edit it made comes back here.
            if (!c.text->focused() && c.text->text() != p.value) {
                c.text->set_text(p.value);
            }
        }
        if (c.number != nullptr) {
            double v = p.low;
            static_cast<void>(std::from_chars(p.value.data(), p.value.data() + p.value.size(), v));
            // As many digits as the file has: 100, not 100.00.
            const std::size_t point = p.value.find('.');
            c.number->set_decimals(
                point == std::string::npos ? 0 : static_cast<int>(p.value.size() - point - 1));
            if (c.number->value() != v && !c.number->dragging()) {
                c.number->set_value(v);
            }
        }
        if (c.pick != nullptr && c.pick->selected() != option_of(p)) {
            c.pick->set_selected(option_of(p));
        }
        for (std::size_t k = 0; k < c.segments.size(); ++k) {
            if (p.options[k] == p.value && !c.segments[k]->checked()) {
                c.segments[k]->set_checked(true);
            }
        }
        if (c.icon != nullptr) {
            const std::string words = p.value.empty() ? "none" : p.value;
            if (c.icon->text() != words) {
                c.icon->set_text(words);
            }
        }
        if (c.note != nullptr && c.note->text() != p.value) {
            c.note->set_text(p.value);
            rows_->invalidate_layout();
        }
    }
    filling_ = false;
}

void Inspector::tell(std::size_t i, std::string value, bool typing) {
    if (filling_ || i >= properties_.size() || (value == properties_[i].value)) {
        return;
    }
    const std::string key = properties_[i].key;  // the hook may show another subject
    properties_[i].value = value;
    if (hooks_.changed != nullptr) {
        hooks_.changed(hooks_.context, key, value, typing);
    }
}

void Inspector::commit() {
    for (std::size_t i = 0; i < controls_.size(); ++i) {
        if (controls_[i].text != nullptr && controls_[i].text->text() != properties_[i].value) {
            tell(i, controls_[i].text->text(), false);
            return;  // one has the focus, and the hook may have made others
        }
    }
}

bool Inspector::typing() const noexcept {
    return std::ranges::any_of(controls_, [](const Control& c) {
        return (c.text != nullptr && c.text->focused()) ||
               (c.number != nullptr && c.number->editing());
    });
}

bool Inspector::edit_words() {
    sq::gui::Popups* ui = sq::gui::popups_of(*this);
    for (std::size_t i = 0; i < controls_.size(); ++i) {
        if (controls_[i].text != nullptr && ui != nullptr) {
            if (ui->focus(*controls_[i].text)) {
                controls_[i].text->select_all();
                return true;
            }
            return false;
        }
    }
    return false;
}

void Inspector::set_value(const std::string& key, const std::string& value) {
    for (std::size_t i = 0; i < properties_.size(); ++i) {
        if (properties_[i].key == key) {
            tell(i, value, false);
            fill();
            return;
        }
    }
}

void Inspector::field_done(void* context, sq::gui::TextField& field) {
    auto& self = *static_cast<Inspector*>(context);
    for (std::size_t i = 0; i < self.controls_.size(); ++i) {
        if (self.controls_[i].text == &field) {
            self.tell(i, field.text(), false);
            return;
        }
    }
}

void Inspector::suggested(void* context, sq::gui::Choice& choice, std::size_t index) {
    auto& self = *static_cast<Inspector*>(context);
    if (self.filling_ || index == sq::gui::Choice::none) {
        return;
    }
    for (std::size_t i = 0; i < self.controls_.size(); ++i) {
        if (self.controls_[i].suggestions == &choice) {
            self.filling_ = true;
            choice.set_selected(sq::gui::Choice::none);  // a menu: nothing stays chosen
            self.filling_ = false;
            const std::string value = self.properties_[i].options[index];
            self.controls_[i].text->set_text(value);
            self.tell(i, value, false);
            return;
        }
    }
}

void Inspector::picked(void* context, sq::gui::Choice& choice, std::size_t index) {
    auto& self = *static_cast<Inspector*>(context);
    for (std::size_t i = 0; i < self.controls_.size(); ++i) {
        if (self.controls_[i].pick == &choice && index < self.properties_[i].options.size()) {
            self.tell(i, self.properties_[i].options[index], false);
            return;
        }
    }
}

void Inspector::stepped(void* context, sq::gui::NumberField& field, double value) {
    auto& self = *static_cast<Inspector*>(context);
    for (std::size_t i = 0; i < self.controls_.size(); ++i) {
        if (self.controls_[i].number == &field) {
            self.tell(i, number_text(value), true);
            return;
        }
    }
}

sq::gui::Size Inspector::preferred_size(sq::gui::Painter& /*painter*/,
                                        const sq::gui::Skin& /*skin*/) const {
    return {260.0F, 300.0F};
}

void Inspector::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    const float wide = std::min(width(), title_->preferred_size(painter, skin).width);
    title_->set_bounds(0.0F, 0.0F, wide, header);
    title_->invalidate_layout();
    title_->validate_layout(painter, skin);
    pane_->set_bounds(0.0F, header, width(), std::max(0.0F, height() - header));
    pane_->invalidate_layout();
    pane_->validate_layout(painter, skin);
}

void Inspector::act(double delta_seconds) {
    sq::gui::Widget::act(delta_seconds);
    std::optional<std::size_t> now;
    for (std::size_t i = 0; i < controls_.size(); ++i) {
        const Control& c = controls_[i];
        if (c.text != nullptr && c.text->focused()) {
            now = i;
            if (properties_[i].kind == Property::Kind::words &&
                c.text->text() != properties_[i].value) {
                tell(i, c.text->text(), true);
                return;  // the hook may have made other controls
            }
        }
    }
    if (now != focused_) {
        focused_ = now;
        if (now) {
            // To the top, when it is where a phone's keyboard comes up.
            const sq::gui::Actor* root = this;
            while (root->parent() != nullptr) {
                root = root->parent();
            }
            const sq::gui::Rectangle field = sq::gui::root_bounds(*controls_[*now].text);
            if (field.y + field.height < root->height() * keyboard_from) {
                return;
            }
            static_cast<Room*>(room_)->set_tall(pane_->height());
            pending_scroll_ = field.y - sq::gui::root_bounds(*rows_).y - 2.0F;
            rows_->invalidate_layout();
            invalidate_layout();
        }
    }
    if (pending_scroll_ && rows_->layout_valid()) {
        pane_->set_scroll_y(*pending_scroll_);
        pending_scroll_.reset();
    } else if (pending_scroll_) {
        request_frame();
    }
}

}  // namespace sqide
