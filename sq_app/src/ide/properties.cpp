// sqIDE: the GUI editor's properties sheet (properties.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module;

#include "../sqterm.hpp"

module sqide;

import std;

namespace sqide {

namespace {

constexpr float inset = 12.0F;

/// The words a grow or fill can be; "" is none.
constexpr std::array<std::string_view, 4> axes{"", "x", "y", "both"};
/// An alignment's words: across, then down; "" is centred both ways.
constexpr std::array<std::string_view, 9> alignments{
    "", "start", "end", "start start", "start end", "center start", "center end", "end start", "end end",
};

/// A pane's place; "" is the middle.
constexpr std::array<std::string_view, 5> places{"", "left", "right", "top", "bottom"};
/// A pane's modal, fit and close: "" is false, as the file leaves it.
constexpr std::array<std::string_view, 2> flags{"", "true"};

/// The words a key with a Choice can be, and what "" is shown as; none for
/// a key typed or stepped.
[[nodiscard]] std::optional<std::pair<std::span<const std::string_view>, std::string_view>>
choices(std::string_view key) noexcept {
    using Words = std::span<const std::string_view>;
    if (key == "align") {
        return std::pair{Words(alignments), std::string_view("center")};
    }
    if (key == "grow" || key == "fill") {
        return std::pair{Words(axes), std::string_view("none")};
    }
    if (key == "place") {
        return std::pair{Words(places), std::string_view("center")};
    }
    if (key == "modal" || key == "fit" || key == "close") {
        return std::pair{Words(flags), std::string_view("false")};
    }
    return std::nullopt;
}

[[nodiscard]] bool numeric(std::string_view key) noexcept {
    return key == "pad" || key == "span" || key == "min" || key == "max" || key == "step";
}

/// A number as a layout file has it: 8, not 8.000000; 0.25 as it is.
[[nodiscard]] std::string number_words(double v) {
    if (v == std::floor(v) && std::abs(v) < 1e15) {
        return std::to_string(static_cast<long long>(v));
    }
    return std::format("{}", v);
}

[[nodiscard]] std::string shown(std::string_view words, std::string_view none) {
    return words.empty() ? std::string(none) : std::string(words);
}

}  // namespace

PropertiesSheet::PropertiesSheet(std::string title, std::vector<PropertyField> fields, Hooks hooks,
                                 sq::gui::Size size)
    : fields_(std::move(fields)), hooks_(hooks), size_(size) {
    auto root = std::make_unique<sq::gui::Table>();
    root_ = root.get();
    static_cast<void>(add_actor(std::move(root)));

    root_->add(std::make_unique<sq::gui::Label>(std::move(title))).align(sq::gui::Alignment::start);
    root_->row();

    auto rows = std::make_unique<sq::gui::Table>();
    controls_.resize(fields_.size());
    for (std::size_t i = 0; i < fields_.size(); ++i) {
        const PropertyField& f = fields_[i];
        Control& c = controls_[i];
        auto key = std::make_unique<sq::gui::Label>(f.key);
        c.label = key.get();
        rows->add(std::move(key)).align(sq::gui::Alignment::start).pad(4.0F);

        std::unique_ptr<sq::gui::Widget> control;
        if (numeric(f.key)) {
            const bool whole = f.key == "pad" || f.key == "span";
            const double low = f.key == "span" ? 1.0 : f.key == "pad" || f.key == "step" ? 0.0 : -1e6;
            const double high = f.key == "span" ? 16.0 : f.key == "pad" ? 200.0 : 1e6;
            char* end = nullptr;
            const double now = f.value.empty() ? (f.key == "span" ? 1.0 : 0.0)
                                               : std::strtod(f.value.c_str(), &end);
            auto n = std::make_unique<sq::gui::NumberField>(low, high, now);
            if (whole) {
                n->set_step(1.0);
            }
            c.number = n.get();
            control = std::move(n);
        } else if (const auto words = choices(f.key)) {
            std::vector<std::string> items;
            std::size_t chosen = 0;
            for (const std::string_view w : words->first) {
                if (w == f.value) {
                    chosen = items.size();
                }
                items.push_back(shown(w, words->second));
            }
            auto choice = std::make_unique<sq::gui::Choice>(std::move(items), chosen);
            c.choice = choice.get();
            control = std::move(choice);
        } else if (f.key == "icon") {
            auto button = std::make_unique<sq::gui::Button>(
                shown(f.value, "(none)"), [this, i] {
                    if (hooks_.pick_icon != nullptr) {
                        hooks_.pick_icon(hooks_.context, i);
                    }
                });
            c.button = button.get();
            control = std::move(button);
        } else {
            auto line = std::make_unique<sq::gui::Table>();
            auto text = std::make_unique<sq::gui::TextField>(f.value);
            c.text = text.get();
            line->add(std::move(text)).fill_x().grow_x();
            const std::vector<std::string> offered =
                hooks_.suggest != nullptr ? hooks_.suggest(hooks_.context, f.key)
                                          : std::vector<std::string>{};
            if (!offered.empty()) {
                // A menu of what it may be: choosing one puts it in the field.
                auto menu = std::make_unique<sq::gui::Choice>(offered, sq::gui::Choice::none);
                menu->set_placeholder("...");
                menu->set_on_change(&PropertiesSheet::suggestion_chosen, this);
                suggesters_.emplace_back(menu.get(), i);
                line->add(std::move(menu)).pad(4.0F);
            }
            control = std::move(line);
        }
        rows->add(std::move(control)).fill_x().grow_x().pad(4.0F);
        rows->row();
    }
    auto scroll = std::make_unique<sq::gui::ScrollPane>();
    static_cast<void>(scroll->set_content(std::move(rows)));
    root_->add(std::move(scroll)).fill().grow();
    root_->row();

    auto status = std::make_unique<sq::gui::Label>("");
    status_ = status.get();
    root_->add(std::move(status)).align(sq::gui::Alignment::start);
    root_->row();

    auto buttons = std::make_unique<sq::gui::Table>();
    buttons->add(std::make_unique<sq::gui::Button>("Cancel", [this] {
               if (hooks_.cancel != nullptr) {
                   hooks_.cancel(hooks_.context);
               }
           }))
        .fill_x()
        .grow_x()
        .pad(4.0F);
    auto save = std::make_unique<sq::gui::Button>("Save", [this] {
        if (hooks_.save != nullptr) {
            hooks_.save(hooks_.context, values());
        }
    });
    save->set_style("accent");
    buttons->add(std::move(save)).fill_x().grow_x().pad(4.0F);
    root_->add(std::move(buttons)).fill_x();
}

void PropertiesSheet::suggestion_chosen(void* context, sq::gui::Choice& choice,
                                        std::size_t index) noexcept {
    if (index == sq::gui::Choice::none) {
        return;
    }
    auto& self = *static_cast<PropertiesSheet*>(context);
    for (const auto& [menu, field] : self.suggesters_) {
        if (menu == &choice && self.controls_[field].text != nullptr) {
            self.controls_[field].text->set_text(choice.items()[index]);
        }
    }
    choice.set_selected(sq::gui::Choice::none);  // a menu: nothing stays chosen
}

std::string PropertiesSheet::value_of(std::size_t i) const {
    const PropertyField& f = fields_[i];
    const Control& c = controls_[i];
    if (c.number != nullptr) {
        // Left as it was shown for an empty one: still empty.
        const double was = f.key == "span" ? 1.0 : 0.0;
        if (f.was.empty() && c.number->value() == was) {
            return {};
        }
        return number_words(c.number->value());
    }
    if (c.choice != nullptr) {
        const std::size_t at = c.choice->selected();
        const auto words = choices(f.key);
        return words && at < words->first.size() ? std::string(words->first[at]) : std::string{};
    }
    if (c.text != nullptr) {
        return c.text->text();
    }
    return f.value;  // the icon's, set by the picker
}

std::vector<PropertyField> PropertiesSheet::values() const {
    std::vector<PropertyField> out = fields_;
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i].value = value_of(i);
    }
    return out;
}

void PropertiesSheet::set_value(std::size_t i, std::string value) {
    if (i >= fields_.size()) {
        return;
    }
    fields_[i].value = std::move(value);
    if (controls_[i].button != nullptr) {
        controls_[i].button->set_text(shown(fields_[i].value, "(none)"));
    } else if (controls_[i].text != nullptr) {
        controls_[i].text->set_text(fields_[i].value);
    }
    invalidate_layout();
}

void PropertiesSheet::say(std::string_view message, bool bad) {
    status_->set_text(bad ? std::string("! ") + std::string(message) : std::string(message));
    invalidate_layout();
}

sq::gui::Size PropertiesSheet::preferred_size(sq::gui::Painter&, const sq::gui::Skin&) const {
    return size_;
}

void PropertiesSheet::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    root_->set_bounds(inset, inset, std::max(0.0F, width() - (inset * 2.0F)),
                      std::max(0.0F, height() - (inset * 2.0F)));
    root_->invalidate_layout();
    root_->validate_layout(painter, skin);
}

void PropertiesSheet::paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x,
                            float y) const {
    if (const sq::gui::DrawablePtr& back = skin.panel_style("default").background) {
        back->draw(painter, {x, y, width(), height()});
    } else {
        painter.fill_rectangle({x, y, width(), height()}, skin.surface);
    }
}

bool PropertiesSheet::pointer_event(const sq::gui::PointerEvent& event) {
    return contains(event.x, event.y);
}

}  // namespace sqide
