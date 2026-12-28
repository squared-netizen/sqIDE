// sqIDE: New, the wizard (wizard.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;

namespace sqide {

namespace {

constexpr float margin = 16.0F;
constexpr float card_gap = 12.0F;

std::unique_ptr<sq::gui::Label> quiet(std::string text) {
    auto label = std::make_unique<sq::gui::Label>(std::move(text));
    label->set_muted(true);
    return label;
}

}  // namespace

NewView::NewView(sq::Stage& stage) noexcept : stage_(stage), drawers_(stage) {
    // The title, then the step's widgets in a list that scrolls under it.
    auto body = std::make_unique<sq::gui::Table>();
    auto title = std::make_unique<sq::gui::Label>("New workspace");
    title_ = title.get();
    body->add(std::move(title)).fill_x().grow_x().pad(margin);
    body->row();
    auto scroll = std::make_unique<Scroller>(Scroller::Axis::y);
    scroll_ = scroll.get();
    body->add(std::move(scroll)).fill().grow();
    body_ = &static_cast<sq::gui::Table&>(add_actor(std::move(body)));

    drawers_.set(
        screen_items(stage_),
        {{"Templates", [this] { to(Step::pick); }},
         {"Refresh", [this] { static_cast<void>(stage_.telegraph().do_(addresses::templates)); }}});
    drawers_.attach(*this);  // over this screen, behind their tags
    // An answer from before this wizard opened is not this one's.
    if (const auto shot = stage_.telegraph().snapshot(addresses::created)) {
        created_sequence_ = shot->sequence;
        have_created_ = true;
    }
    static_cast<void>(stage_.telegraph().do_(addresses::templates));
    message_ = "Asking sqpg for the templates ...";
    rebuild();
}

void NewView::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    body_->set_bounds(0.0F, 0.0F, width(), height());
    body_->invalidate_layout();
    body_->validate_layout(painter, skin);
    drawers_.place(width(), height(), painter, skin);
    sq::gui::Widget::layout(painter, skin);
}

sq::gui::Size NewView::preferred_size(sq::gui::Painter& /*painter*/,
                                      const sq::gui::Skin& /*skin*/) const {
    return {320.0F, 480.0F};  // it grows to fill the screen
}

void NewView::act(double delta_seconds) {
    sq::gui::Widget::act(delta_seconds);
    if (next_soon_) {
        next_soon_ = false;  // not from inside the field's own event
        next();
    }
    if (focus_soon_) {
        const std::size_t next = *focus_soon_;
        focus_soon_.reset();
        if (next < boxes_.size()) {
            static_cast<void>(stage_.focus(*boxes_[next]));
        }
    }
    auto& t = stage_.telegraph();
    if (const auto shot = t.snapshot(addresses::template_list);
        shot && (!have_list_ || shot->sequence != list_sequence_)) {
        list_sequence_ = shot->sequence;
        have_list_ = true;
        read_templates({reinterpret_cast<const char*>(shot->bytes.data()), shot->bytes.size()});
    }
    if (const auto shot = t.snapshot(addresses::created);
        shot && (!have_created_ || shot->sequence != created_sequence_)) {
        created_sequence_ = shot->sequence;
        have_created_ = true;
        if (step_ == Step::creating) {
            read_created({reinterpret_cast<const char*>(shot->bytes.data()), shot->bytes.size()});
        }
    }
    if (show_soon_) {
        show_soon_ = false;
        rebuild();
    }
}

void NewView::read_templates(std::string_view json) {
    templates_.clear();
    const auto parsed = sq::data::parse_json(json);
    if (!parsed.has_value()) {
        message_ = "sqpg's answer is not JSON";
        message_is_error_ = true;
        return;
    }
    if (const std::string error = text_of(parsed->find("error")); !error.empty()) {
        message_ = error;
        message_is_error_ = true;
        return;
    }
    const sq::data::JsonValue* list = parsed->find("templates");
    if (list != nullptr && list->array_if() != nullptr) {
        for (const auto& item : *list->array_if()) {
            Template t{.id = text_of(item.find("id")),
                       .title = text_of(item.find("title")),
                       .version = text_of(item.find("version")),
                       .description = text_of(item.find("description")),
                       .parameters = {}};
            if (const sq::data::JsonValue* ps = item.find("parameters");
                ps != nullptr && ps->array_if() != nullptr) {
                for (const auto& p : *ps->array_if()) {
                    Field f{.name = text_of(p.find("name")),
                            .label = text_of(p.find("name")),
                            .hint = text_of(p.find("description")),
                            .required = false,
                            .value = {}};
                    if (const sq::data::JsonValue* r = p.find("required")) {
                        f.required = r->boolean_if() != nullptr && *r->boolean_if();
                    }
                    // The workspace's name is project_name: asked for first.
                    if (f.name != "project_name" && !f.name.empty()) {
                        t.parameters.push_back(std::move(f));
                    }
                }
            }
            templates_.push_back(std::move(t));
        }
    }
    // The kits and packages, each list as sqpg list gives it.
    extras_.clear();
    for (const auto& [list, kit] : {std::pair{"kits", true}, std::pair{"packages", false}}) {
        const sq::data::JsonValue* items = parsed->find(list);
        if (items == nullptr || items->array_if() == nullptr) {
            continue;
        }
        for (const auto& item : *items->array_if()) {
            if (std::string id = text_of(item.find("id")); !id.empty()) {
                extras_.push_back({.id = std::move(id),
                                   .title = text_of(item.find("title")),
                                   .version = text_of(item.find("version")),
                                   .description = text_of(item.find("description")),
                                   .kit = kit,
                                   .chosen = false});
            }
        }
    }
    message_ = templates_.empty() ? "sqpg knows no templates" : std::string();
    message_is_error_ = templates_.empty();
    if (step_ == Step::pick) {
        show();
    }
}

void NewView::read_created(std::string_view json) {
    const auto parsed = sq::data::parse_json(json);
    if (!parsed.has_value()) {
        return;
    }
    if (const std::string name = text_of(parsed->find("creating")); !name.empty()) {
        message_ = "Making " + name + " ...";
        show();
        return;
    }
    ran_.clear();
    if (const sq::data::JsonValue* ran = parsed->find("ran");
        ran != nullptr && ran->array_if() != nullptr) {
        for (const auto& command : *ran->array_if()) {
            ran_.push_back("ran: " + text_of(&command));
        }
    }
    if (const std::string error = text_of(parsed->find("error")); !error.empty()) {
        to(Step::extras);  // the choices kept: one changed, Create again
        message_ = error;
        message_is_error_ = true;
        show();
        return;
    }
    // Made, and being opened: Home, in New's place.
    set_workspace_open(true);
    stage_.replace<HomeScreen>();
}

void NewView::to(Step step) {
    if (step_ == Step::form) {
        keep_typed();
    }
    step_ = step;
    stage_.show_keyboard(false);
    if (step == Step::pick) {
        message_ = templates_.empty() ? message_ : std::string();
        message_is_error_ = templates_.empty() && message_is_error_;
        ran_.clear();
    }
    show();
}

void NewView::choose(std::size_t i) {
    chosen_ = i;
    fields_.clear();
    fields_.push_back({.name = "",
                       .label = "Name",
                       .hint = "a C identifier: its folder, and its program's name",
                       .required = true,
                       .value = {}});
    for (const Field& f : templates_[i].parameters) {
        fields_.push_back(f);
    }
    for (Extra& e : extras_) {
        e.chosen = false;
    }
    message_.clear();
    message_is_error_ = false;
    step_ = Step::pick;  // nothing typed yet to keep
    to(Step::form);
}

void NewView::next() {
    if (!chosen_ || fields_.empty()) {
        return;
    }
    keep_typed();
    for (const Field& f : fields_) {
        if (f.required && f.value.empty()) {
            message_ = f.label + " is needed";
            message_is_error_ = true;
            show();
            return;
        }
    }
    message_.clear();
    message_is_error_ = false;
    if (extras_.empty()) {
        create();  // nothing else to offer
        return;
    }
    to(Step::extras);
}

void NewView::create() {
    if (!chosen_ || fields_.empty()) {
        return;
    }
    std::string request = "{\"template\": " + json_string(templates_[*chosen_].id) +
                          ", \"name\": " + json_string(fields_.front().value) + ", \"params\": {";
    bool first = true;
    for (std::size_t i = 1; i < fields_.size(); ++i) {
        if (fields_[i].value.empty()) {
            continue;  // the template's default
        }
        request += (first ? "" : ", ") + json_string(fields_[i].name) + ": " +
                   json_string(fields_[i].value);
        first = false;
    }
    request += "}";
    for (const auto& [list, kit] : {std::pair{"kits", true}, std::pair{"packages", false}}) {
        request += std::string(", \"") + list + "\": [";
        bool none = true;
        for (const Extra& e : extras_) {
            if (e.kit == kit && e.chosen) {
                request += (none ? "" : ", ") + json_string(e.id);
                none = false;
            }
        }
        request += "]";
    }
    request += "}";
    to(Step::creating);
    message_ = "Making " + fields_.front().value + " ...";
    message_is_error_ = false;
    static_cast<void>(stage_.telegraph().do_(addresses::create, std::string_view(request)));
}

// ---- the widgets ------------------------------------------------------------------------------

void NewView::keep_typed() {
    for (std::size_t i = 0; i < boxes_.size() && i < fields_.size(); ++i) {
        fields_[i].value = boxes_[i]->text();
    }
}

void NewView::committed(void* context, sq::gui::TextField& field) noexcept {
    auto* self = static_cast<NewView*>(context);
    // Enter (the field still focused; not a focus that moved away): in the
    // last field it makes it, in another it goes on to the next.
    if (self->step_ != Step::form || !field.focused()) {
        return;
    }
    const auto at = std::ranges::find(self->boxes_, &field);
    if (at == self->boxes_.end()) {
        return;
    }
    if (std::next(at) == self->boxes_.end()) {
        self->next_soon_ = true;
    } else {
        self->focus_soon_ = static_cast<std::size_t>(std::distance(self->boxes_.begin(), at)) + 1;
    }
}

void NewView::rebuild() {
    boxes_.clear();
    auto list = std::make_unique<sq::gui::Table>();
    const sq::gui::Insets sides{.left = margin, .right = margin};
    const auto line = [&](std::unique_ptr<sq::gui::Widget> w, sq::gui::Insets pad) {
        list->row();
        list->add(std::move(w)).fill_x().grow_x().pad(pad);
    };
    const auto say = [&] {
        if (!message_.empty()) {
            auto m = message_text(stage_, message_, !message_is_error_);
            line(std::move(m), sq::gui::Insets{.left = margin, .top = 8.0F, .right = margin});
        }
        for (const std::string& r : ran_) {
            line(message_text(stage_, r, true), sides);
        }
    };

    if (step_ == Step::pick) {
        title_->set_text("New workspace");
        say();
        for (std::size_t i = 0; i < templates_.size(); ++i) {
            // A card: its title, then its id and version and what it makes, quieter.
            const Template& t = templates_[i];
            auto card = std::make_unique<sq::gui::Card>(t.title.empty() ? t.id : t.title,
                                                        [this, i] { choose(i); });
            std::vector<std::string> lines{t.id + "  " + t.version};
            if (!t.description.empty()) {
                lines.push_back(t.description);
            }
            card->set_lines(std::move(lines));
            line(std::move(card),
                 sq::gui::Insets{.left = margin, .top = card_gap, .right = margin});
        }
        // Never a screen with no way out but Android's Back: Cancel, to the cards.
        line(std::make_unique<sq::gui::Button>("Cancel",
                                               [this] { static_cast<void>(stage_.back()); }),
             sq::gui::Insets{.left = margin, .top = margin, .right = margin});
    } else if (step_ == Step::form) {
        const Template& t = templates_[*chosen_];
        title_->set_text("New " + (t.title.empty() ? t.id : t.title));
        // Each field: its label, what it wants (quiet), its box.
        for (const Field& f : fields_) {
            line(std::make_unique<sq::gui::Label>(f.label + (f.required ? "" : "  (optional)")),
                 sq::gui::Insets{.left = margin, .top = margin, .right = margin});
            if (!f.hint.empty()) {
                auto hint = quiet(f.hint);
                hint->set_overflow(sq::gui::TextOverflow::wrap);
                line(std::move(hint), sides);
            }
            auto box = std::make_unique<sq::gui::TextField>(f.value);
            box->set_on_commit(&NewView::committed, this);
            boxes_.push_back(box.get());
            line(std::move(box), sides);
        }
        // Back to the templates, or on: side by side, at the foot.
        auto buttons = std::make_unique<sq::gui::Table>();
        buttons->add(std::make_unique<sq::gui::Button>("Back", [this] { to(Step::pick); }))
            .fill_x()
            .grow_x()
            .pad(4.0F);
        buttons
            ->add(std::make_unique<sq::gui::Button>(extras_.empty() ? "Create" : "Next",
                                                    [this] { next(); }))
            .fill_x()
            .grow_x()
            .pad(4.0F);
        line(std::move(buttons), sq::gui::Insets{.left = margin, .top = margin, .right = margin});
        say();
    } else {
        // The kits and packages: each a check box, what it is under it.
        title_->set_text("Kits for " + fields_.front().value);
        const bool waiting = step_ == Step::creating;
        for (const bool kit : {true, false}) {
            if (std::ranges::none_of(extras_, [kit](const Extra& e) { return e.kit == kit; })) {
                continue;
            }
            line(
                std::make_unique<sq::gui::Label>(kit ? "Kits  (optional)" : "Packages  (optional)"),
                sq::gui::Insets{.left = margin, .top = margin, .right = margin});
            for (std::size_t i = 0; i < extras_.size(); ++i) {
                const Extra& e = extras_[i];
                if (e.kit != kit) {
                    continue;
                }
                auto box =
                    std::make_unique<sq::gui::CheckBox>(e.title.empty() ? e.id : e.title, e.chosen);
                box->set_on_change([this, i](bool on) { extras_[i].chosen = on; });
                box->set_enabled(!waiting);
                line(std::move(box), sq::gui::Insets{.left = margin, .top = 8.0F, .right = margin});
                auto what = quiet(e.id + "  " + e.version +
                                  (e.description.empty() ? "" : "  " + e.description));
                what->set_overflow(sq::gui::TextOverflow::wrap);
                line(std::move(what), sides);
            }
        }
        // Back to the fields, or make it: side by side, at the foot.
        auto buttons = std::make_unique<sq::gui::Table>();
        auto back = std::make_unique<sq::gui::Button>("Back", [this] { to(Step::form); });
        back->set_enabled(!waiting);
        buttons->add(std::move(back)).fill_x().grow_x().pad(4.0F);
        auto make = std::make_unique<sq::gui::Button>("Create", [this] { create(); });
        make->set_enabled(!waiting);
        buttons->add(std::move(make)).fill_x().grow_x().pad(4.0F);
        line(std::move(buttons), sq::gui::Insets{.left = margin, .top = margin, .right = margin});
        say();
    }
    list->row();
    list->add(std::make_unique<sq::gui::Space>()).grow_y();
    static_cast<void>(scroll_->set_content(std::move(list)));
    invalidate_layout();
}

void NewView::paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
                    float stage_y) const {
    paint_background(painter, skin, {stage_x, stage_y, width(), height()});
}

void NewScreen::build(sq::gui::LayoutWriter& root) {
    root.add_custom("new_view").grow();
}

std::unique_ptr<sq::gui::Widget> make_new(sq::Stage& stage) {
    return std::make_unique<NewView>(stage);
}

}  // namespace sqide
