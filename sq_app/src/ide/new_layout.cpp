// sqIDE: the GUI editor's New sheet (new_layout.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module;

#include "../sqterm.hpp"

module sqide;

import std;

namespace sqide {

namespace {

constexpr float inset = 12.0F;

constexpr std::array<std::string_view, 2> kinds{"screen", "pane"};
constexpr std::array<std::string_view, 5> shapes{"empty", "list", "form", "sheet", "confirm"};
constexpr std::array<std::string_view, 2> kind_labels{"Screen", "Pane"};
constexpr std::array<std::string_view, 5> shape_labels{"Empty", "List", "Form", "Sheet",
                                                       "Confirm"};

}  // namespace

NewLayoutSheet::NewLayoutSheet(Hooks hooks, sq::gui::Size size)
    : hooks_(hooks),
      size_(size),
      kinds_(std::make_unique<sq::gui::ButtonGroup>(1, 1)),
      shapes_(std::make_unique<sq::gui::ButtonGroup>(1, 1)) {
    auto body = std::make_unique<sq::gui::Table>();
    body->add(std::make_unique<sq::gui::Label>("New screen or pane"))
        .align(sq::gui::Alignment::start)
        .pad(sq::gui::Insets{.bottom = 8.0F});
    body->row();
    auto name = std::make_unique<sq::gui::TextField>();
    name_ = name.get();
    body->add(std::move(name)).fill_x().grow_x().pad(sq::gui::Insets{.bottom = 8.0F});
    body->row();
    // One of each, always: a ButtonGroup of one to one.
    const auto toggles = [](auto labels, sq::gui::ButtonGroup& group,
                            std::vector<sq::gui::ToggleButton*>& made) {
        auto row = std::make_unique<sq::gui::Table>();
        for (std::size_t i = 0; i < labels.size(); ++i) {
            auto button = std::make_unique<sq::gui::ToggleButton>(std::string(labels[i]), i == 0);
            made.push_back(button.get());
            group.add(*button);
            row->add(std::move(button)).fill_x().grow_x().pad(2.0F);
        }
        return row;
    };
    body->add(toggles(kind_labels, *kinds_, kind_buttons_)).fill_x().grow_x();
    body->row();
    body->add(toggles(shape_labels, *shapes_, shape_buttons_)).fill_x().grow_x();
    body->row();
    body->add(std::make_unique<sq::gui::Space>()).grow_y();
    body->row();
    // Cancel and Make side by side, at its foot.
    auto buttons = std::make_unique<sq::gui::Table>();
    buttons
        ->add(std::make_unique<sq::gui::Button>("Cancel",
                                                [this] {
                                                    if (hooks_.cancel != nullptr) {
                                                        hooks_.cancel(hooks_.context);
                                                    }
                                                }))
        .fill_x()
        .grow_x()
        .pad(4.0F);
    buttons->add(std::make_unique<sq::gui::Button>("Make", [this] { make(); }))
        .fill_x()
        .grow_x()
        .pad(4.0F);
    body->add(std::move(buttons)).fill_x().grow_x();
    body_ = &static_cast<sq::gui::Table&>(add_actor(std::move(body)));
}

NewLayoutSheet::~NewLayoutSheet() = default;

sq::gui::Size NewLayoutSheet::preferred_size(sq::gui::Painter& painter,
                                             const sq::gui::Skin& skin) const {
    const sq::gui::Size body = body_->preferred_size(painter, skin);
    return {std::max(size_.width, body.width + (2.0F * inset)),
            std::min(size_.height, body.height + (2.0F * inset))};
}

void NewLayoutSheet::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    body_->set_bounds(inset, inset, std::max(0.0F, width() - (2.0F * inset)),
                      std::max(0.0F, height() - (2.0F * inset)));
    body_->invalidate_layout();
    body_->validate_layout(painter, skin);
}

void NewLayoutSheet::paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x,
                           float y) const {
    if (const sq::gui::DrawablePtr& panel = skin.panel_style("default").background) {
        panel->draw(painter, {x, y, width(), height()});
    }
}

void NewLayoutSheet::make() {
    if (hooks_.make == nullptr) {
        return;
    }
    const auto chosen = [](const std::vector<sq::gui::ToggleButton*>& buttons, auto words) {
        for (std::size_t i = 0; i < buttons.size(); ++i) {
            if (buttons[i]->checked()) {
                return words[i];
            }
        }
        return words[0];
    };
    hooks_.make(hooks_.context, name_->text(), chosen(kind_buttons_, kinds),
                chosen(shape_buttons_, shapes));
}

// ---- NameSheet ----------------------------------------------------------------------------------

NameSheet::NameSheet(std::string title, std::string now, std::string action, Hooks hooks,
                     sq::gui::Size size)
    : hooks_(hooks), size_(size) {
    auto body = std::make_unique<sq::gui::Table>();
    body->add(std::make_unique<sq::gui::Label>(std::move(title)))
        .align(sq::gui::Alignment::start)
        .pad(sq::gui::Insets{.bottom = 8.0F});
    body->row();
    auto name = std::make_unique<sq::gui::TextField>(std::move(now));
    name_ = name.get();
    body->add(std::move(name)).fill_x().grow_x().pad(sq::gui::Insets{.bottom = 8.0F});
    body->row();
    auto buttons = std::make_unique<sq::gui::Table>();
    buttons
        ->add(std::make_unique<sq::gui::Button>("Cancel",
                                                [this] {
                                                    if (hooks_.cancel != nullptr) {
                                                        hooks_.cancel(hooks_.context);
                                                    }
                                                }))
        .fill_x()
        .grow_x()
        .pad(4.0F);
    buttons
        ->add(std::make_unique<sq::gui::Button>(std::move(action),
                                                [this] {
                                                    if (hooks_.done != nullptr) {
                                                        hooks_.done(hooks_.context, name_->text());
                                                    }
                                                }))
        .fill_x()
        .grow_x()
        .pad(4.0F);
    body->add(std::move(buttons)).fill_x().grow_x();
    body_ = &static_cast<sq::gui::Table&>(add_actor(std::move(body)));
}

sq::gui::Size NameSheet::preferred_size(sq::gui::Painter& painter,
                                        const sq::gui::Skin& skin) const {
    const sq::gui::Size body = body_->preferred_size(painter, skin);
    return {std::max(size_.width, body.width + (2.0F * inset)),
            std::min(size_.height, body.height + (2.0F * inset))};
}

void NameSheet::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    body_->set_bounds(inset, inset, std::max(0.0F, width() - (2.0F * inset)),
                      std::max(0.0F, height() - (2.0F * inset)));
    body_->invalidate_layout();
    body_->validate_layout(painter, skin);
}

void NameSheet::paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x,
                      float y) const {
    if (const sq::gui::DrawablePtr& panel = skin.panel_style("default").background) {
        panel->draw(painter, {x, y, width(), height()});
    }
}

}  // namespace sqide
