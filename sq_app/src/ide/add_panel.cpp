// sqIDE: what the GUI editor's Add opens (add_panel.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import std;
import sqgui.structure;

namespace sqide {

namespace {

constexpr float inset = 8.0F;
constexpr float least_button = 136.0F;

}  // namespace

AddPanel::AddPanel(sq::Stage& stage, const Palette& palette, std::string target,
                   std::span<const Place> places, std::size_t chosen, Hooks hooks,
                   sq::gui::Size size)
    : hooks_(hooks),
      size_(size),
      where_(chosen < places.size() ? places[chosen].where : sqgui::Where::into) {
    auto body = std::make_unique<sq::gui::Table>();
    body_ = body.get();
    auto says = std::make_unique<sq::gui::Label>(std::move(target));
    says->set_overflow(sq::gui::TextOverflow::ellipsis);
    body->add(std::move(says)).fill_x().grow_x().pad(4.0F);
    body->row();
    if (places.size() > 1) {
        auto line = std::make_unique<sq::gui::Table>();
        group_ = std::make_unique<sq::gui::ButtonGroup>(1, 1);
        for (std::size_t i = 0; i < places.size(); ++i) {
            auto button = std::make_unique<sq::gui::ToggleButton>(std::string(places[i].word));
            button->set_shrink_text(true);
            group_->add(*button);  // the first is checked by it: before anyone listens
            if (i == chosen) {
                button->set_checked(true);
            }
            const sqgui::Where where = places[i].where;
            button->set_on_change([this, where](bool on) {
                if (on) {
                    where_ = where;
                }
            });
            line->add(std::move(button)).fill_x().grow_x();
        }
        body->add(std::move(line)).fill_x().grow_x().pad(sq::gui::Insets{.bottom = inset});
        body->row();
    }
    auto grid = std::make_unique<sq::gui::Table>();
    const auto across = static_cast<std::size_t>(
        std::max(2.0F, std::floor((size.width - (inset * 2.0F)) / least_button)));
    const std::size_t count = palette.entries.size() + (palette.problems.empty() ? 0 : 1);
    for (std::size_t i = 0; i < count; ++i) {
        const bool problems = i == palette.entries.size();
        std::string words =
            problems ? std::format("! {}", palette.problems.size())
                     : palette.entries[i].label + (palette.entries[i].hand_made ? " *" : "");
        auto button = std::make_unique<sq::gui::Button>(std::move(words), [this, i, problems] {
            if (problems) {
                if (hooks_.problems != nullptr) {
                    hooks_.problems(hooks_.context);
                }
            } else if (hooks_.add != nullptr) {
                hooks_.add(hooks_.context, i, where_);
            }
        });
        button->set_shrink_text(true);
        if (!problems && !palette.entries[i].icon.empty()) {
            if (sq::gui::DrawablePtr icon = icon_for(&stage, palette.entries[i].icon)) {
                button->set_icon(std::move(icon));
            }
        }
        if (!problems && !palette.entries[i].note.empty()) {
            button->set_tooltip(palette.entries[i].note);
        }
        grid->add(std::move(button)).fill_x().grow_x().pad(2.0F);
        if ((i + 1) % across == 0) {
            grid->row();
        }
    }
    for (std::size_t i = count; i % across != 0; ++i) {
        grid->add(std::make_unique<sq::gui::Space>()).grow_x();
    }
    grid->row();
    grid->add(std::make_unique<sq::gui::Space>()).column_span(across).grow_y();
    auto pane = std::make_unique<sq::gui::ScrollPane>();
    static_cast<void>(pane->set_content(std::move(grid)));
    body->add(std::move(pane)).fill().grow();
    static_cast<void>(add_actor(std::move(body)));
}

AddPanel::~AddPanel() = default;

sq::gui::Size AddPanel::preferred_size(sq::gui::Painter& /*painter*/,
                                       const sq::gui::Skin& /*skin*/) const {
    return size_;
}

void AddPanel::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    body_->set_bounds(inset, inset, std::max(0.0F, width() - (inset * 2.0F)),
                      std::max(0.0F, height() - (inset * 2.0F)));
    body_->invalidate_layout();
    body_->validate_layout(painter, skin);
}

void AddPanel::paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x, float y) const {
    const sq::gui::Rectangle all{x, y, width(), height()};
    paint_background(painter, skin, all);
    painter.stroke_rectangle(all, skin.border, 1.0F);
}

}  // namespace sqide
