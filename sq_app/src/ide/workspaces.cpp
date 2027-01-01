// sqIDE: the Workspaces screen (workspaces.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sq.function;
import sqterm;

namespace sqide {

namespace {

constexpr float margin = 16.0F;
constexpr float card_gap = 10.0F;
/// A held workspace's card: indented one step under its holder's, its line
/// this far in, the card the rest of the step past it.
constexpr float held_line_in = 8.0F;
constexpr float held_indent = 24.0F;

}  // namespace

std::string text_of(const sq::data::JsonValue* value) {
    const std::string* s = value != nullptr ? value->string_if() : nullptr;
    return s != nullptr ? *s : std::string();
}

std::string json_string(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            out += std::format("\\u{:04x}", static_cast<unsigned>(c));
        } else {
            out += c;
        }
    }
    return out + "\"";
}

std::string shell_quoted(std::string_view s) {
    std::string out = "'";
    for (const char c : s) {
        out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    }
    return out + "'";
}

// ---- the widget ---------------------------------------------------------------------------------

WorkspacesView::WorkspacesView(sq::Stage& stage) noexcept : stage_(stage), drawers_(stage) {
    // The title, then the cards in a list that scrolls under it.
    auto body = std::make_unique<sq::gui::Table>();
    body->add(std::make_unique<sq::gui::Label>("Workspaces")).fill_x().grow_x().pad(margin);
    body->row();
    auto scroll = std::make_unique<Scroller>(Scroller::Axis::y);
    scroll_ = scroll.get();
    body->add(std::move(scroll)).fill_x().fill_y().grow_x().grow_y();
    body_ = &static_cast<sq::gui::Table&>(add_actor(std::move(body)));
    show_cards();

    drawers_.set(
        screen_items(stage_),
        {{"New workspace", [this] { static_cast<void>(stage_.push<NewScreen>()); }},
         {"Clone", [this] { ask_clone(); }},
         {"Refresh", [this] { static_cast<void>(stage_.telegraph().do_(addresses::refresh)); }}});
    drawers_.attach(*this);  // over this screen, behind their tags
    // Shown again (back from Home): the cards as they are now.
    static_cast<void>(stage_.telegraph().do_(addresses::refresh));
}

void WorkspacesView::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    body_->set_bounds(0.0F, 0.0F, width(), height());
    body_->invalidate_layout();
    body_->validate_layout(painter, skin);
    drawers_.place(width(), height(), painter, skin);
    sq::gui::Widget::layout(painter, skin);
}

sq::gui::Size WorkspacesView::preferred_size(sq::gui::Painter& /*painter*/,
                                             const sq::gui::Skin& /*skin*/) const {
    return {320.0F, 480.0F};  // it grows to fill the screen
}

void WorkspacesView::act(double delta_seconds) {
    sq::gui::Widget::act(delta_seconds);
    if (const auto shot = stage_.telegraph().snapshot(addresses::cards);
        shot && (!have_cards_ || shot->sequence != sequence_)) {
        sequence_ = shot->sequence;
        have_cards_ = true;
        read_cards({reinterpret_cast<const char*>(shot->bytes.data()), shot->bytes.size()});
        show_cards();
    }
}

void WorkspacesView::read_cards(std::string_view json) {
    cards_.clear();
    message_.clear();
    const auto parsed = sq::data::parse_json(json);
    if (!parsed.has_value()) {
        message_ = "square's answer is not JSON";
        return;
    }
    if (const std::string error = text_of(parsed->find("error")); !error.empty()) {
        message_ = error;
        return;
    }
    said_ = text_of(parsed->find("said"));
    const sq::data::JsonValue* list = parsed->find("workspaces");
    if (list != nullptr && list->array_if() != nullptr) {
        for (const auto& w : *list->array_if()) {
            cards_.push_back({.path = text_of(w.find("path")),
                              .form = text_of(w.find("form")),
                              .id = text_of(w.find("id")),
                              .title = text_of(w.find("title")),
                              .version = text_of(w.find("version")),
                              .template_id = text_of(w.find("template")),
                              .inside = text_of(w.find("inside"))});
        }
    }
    if (cards_.empty()) {
        message_ = "No workspaces yet. The right drawer's tag: New workspace.";
    }
}

void WorkspacesView::show_cards() {
    // Each card: its title as a button that opens it, then what it is, quiet.
    auto list = std::make_unique<sq::gui::Table>();
    if (!have_cards_) {
        list->add(std::make_unique<sq::gui::Label>("Looking for workspaces...")).pad(margin);
    } else if (!message_.empty()) {
        list->add(message_text(stage_, message_)).fill_x().grow_x().pad(margin);
    }
    if (!said_.empty()) {
        auto said = message_text(stage_, said_, true);
        list->row();
        list->add(std::move(said)).fill_x().grow_x().pad(margin);
    }
    for (const Card& c : cards_) {
        list->row();
        const std::string path = c.path;
        std::string what = c.id + "  " + c.version;
        if (!c.template_id.empty()) {
            what += "  ·  " + c.template_id;
        }
        if (c.form == "compressed") {
            what += "  ·  .sq";
        }
        // A card: its title, then what it is and where, quieter.
        auto card = std::make_unique<sq::gui::Card>(c.title.empty() ? c.id : c.title,
                                                    [this, c] { ask(c); });
        card->set_lines({std::move(what), short_path(c.path)});
        if (c.inside.empty()) {
            list->add(std::move(card))
                .fill_x()
                .grow_x()
                .pad(sq::gui::Insets{.left = margin, .top = card_gap, .right = margin});
            continue;
        }
        // Held by the card above (square lists it there): indented one
        // step, a thin line down its left joining it to its holder's.
        auto held = std::make_unique<sq::gui::Table>();
        held->add(std::make_unique<sq::gui::Separator>(sq::gui::Direction::vertical))
            .fill_y()
            .pad(sq::gui::Insets{.left = margin + held_line_in});
        held->add(std::move(card))
            .fill_x()
            .grow_x()
            .pad(sq::gui::Insets{.left = held_indent - held_line_in, .top = card_gap});
        list->add(std::move(held)).fill_x().grow_x().pad(sq::gui::Insets{.right = margin});
    }
    list->row();
    list->add(std::make_unique<sq::gui::Space>()).grow_y();
    static_cast<void>(scroll_->set_content(std::move(list)));
    invalidate_layout();
}

void WorkspacesView::open(const std::string& path) {
    // The model opens it (exploding a .sq first); Home shows it.
    static_cast<void>(stage_.telegraph().do_(addresses::open, std::string_view(path)));
    set_workspace_open(true);
    static_cast<void>(stage_.push<HomeScreen>());
}

std::unique_ptr<sq::gui::Sheet> WorkspacesView::new_sheet(std::string_view title) {
    auto sheet = std::make_unique<sq::gui::Sheet>();
    sheet->set_title(title);
    sheet->set_on_run(sq::bind_front<&WorkspacesView::sheet_ran>(this));
    return sheet;
}

void WorkspacesView::ask(const Card& card) {
    asked_ = card;
    // What it is: its name, id and version, template, where.
    const bool packed = card.form == "compressed";
    const bool is_open = workspace_open() && workspace_path() == card.path;
    auto sheet = new_sheet(card.title.empty() ? card.id : card.title);
    sq::gui::Table& body = sheet->body();
    const auto line = [&body](std::string text) {
        auto label = std::make_unique<sq::gui::Label>(std::move(text));
        label->set_muted(true);
        label->set_overflow(sq::gui::TextOverflow::wrap);
        body.add(std::move(label)).fill_x().grow_x().align(sq::gui::Alignment::start);
        body.row();
    };
    line(card.id + "  " + card.version + (is_open ? "  ·  open" : ""));
    if (!card.template_id.empty()) {
        line("made from " + card.template_id);
    }
    line(card.path + (packed ? "  (a .sq: opened, it is unpacked beside it)" : ""));
    // The rest of what can be done with it, over the actions. Each asks the
    // sheet to close (it goes once the tap is done), then acts; a step that
    // changes the screen uses only what it copied.
    WorkspacesView* self = this;
    sq::Stage* stage = &stage_;
    const std::string path = card.path;
    auto more = std::make_unique<sq::gui::Table>();
    const auto button = [&more, self](std::string label, sq::Callback<void()> then) {
        more->add(std::make_unique<sq::gui::Button>(std::move(label),
                                                    [self, then = std::move(then)] {
                                                        self->sheets_.close();
                                                        then();
                                                    }))
            .fill_x()
            .grow_x()
            .pad(4.0F);
    };
    if (!packed) {
        button("Terminal here", [stage, path] {
            const std::string cd = "cd " + shell_quoted(path) + "\r";
            static_cast<void>(
                stage->telegraph().do_(sqterm::addresses::input, std::string_view(cd)));
            go_terminal(*stage);
        });
        button("Export (.sq)", [stage, path] {
            static_cast<void>(stage->telegraph().do_(addresses::export_, std::string_view(path)));
        });
    }
    if (is_open) {
        button("Close", [stage] { close_workspace(*stage); });
    }
    button("Delete", [self] { self->ask_remove(self->asked_); });
    body.add(std::move(more)).fill_x().grow_x().pad(sq::gui::Insets{.top = margin});
    sheet->add_action(open_action, "Open");
    sheet->add_close("Cancel");
    static_cast<void>(sheets_.open(std::move(sheet), *this));
}

void WorkspacesView::ask_clone() {
    auto sheet = new_sheet("Clone a git repository");
    sq::gui::Table& body = sheet->body();
    body.add(std::make_unique<sq::gui::TextField>()).fill_x().grow_x();
    body.row();
    auto hint = std::make_unique<sq::gui::Label>(
        "Its URL (https://host/owner/name.git). It goes in a folder named after it, beside "
        "the other workspaces, then opens. A private one needs git's credentials set up in "
        "the terminal: nothing asks for a password here.");
    hint->set_muted(true);
    hint->set_overflow(sq::gui::TextOverflow::wrap);
    body.add(std::move(hint))
        .fill_x()
        .grow_x()
        .align(sq::gui::Alignment::start)
        .pad(sq::gui::Insets{.top = margin});
    // It stays open until a URL is there to clone (Enter in the field runs it).
    sheet->add_action(clone_action, "Clone", {.stays = true});
    sheet->add_close("Cancel");
    static_cast<void>(sheets_.open(std::move(sheet), *this));
}

void WorkspacesView::ask_remove(const Card& card) {
    asked_ = card;
    auto sheet = new_sheet("Delete " + (card.title.empty() ? card.id : card.title) + "?");
    std::string what =
        card.path +
        (card.form == "compressed" ? " goes." : " and everything in it go. It cannot be undone.");
    if (!card.inside.empty()) {
        // Its holder still lists it: square says so until the list drops it.
        what += " " + std::filesystem::path(card.inside).filename().string() +
                "'s manifest still lists it under holds.";
    }
    auto said = message_text(stage_, std::move(what));
    sheet->body().add(std::move(said)).fill_x().grow_x();
    // Cancel first: the main one (Ctrl+Enter) only closes.
    sheet->add_close("Cancel");
    sheet->add_action(remove_action, "Delete");
    static_cast<void>(sheets_.open(std::move(sheet), *this));
}

void WorkspacesView::sheet_ran(sq::gui::Sheet& sheet, std::uint32_t id) {
    sq::Stage& stage = stage_;
    switch (static_cast<SheetAction>(id)) {
        case open_action:
            open(asked_.path);
            break;
        case clone_action: {
            const sq::gui::TextField* field = sheet.field();
            const std::string url = field != nullptr ? field->text() : std::string();
            if (url.find_first_not_of(" \t") == std::string::npos) {
                break;  // nothing to clone yet: it stays
            }
            sheet.close();
            // The model clones it, then opens it; Home shows both.
            static_cast<void>(stage.telegraph().do_(addresses::clone, std::string_view(url)));
            set_workspace_open(true);
            static_cast<void>(stage.push<HomeScreen>());
            break;
        }
        case remove_action: {
            const std::string path = asked_.path;
            if (workspace_open() && workspace_path() == path) {
                close_workspace(stage);  // not open while it goes
            }
            static_cast<void>(stage.telegraph().do_(addresses::remove, std::string_view(path)));
            break;
        }
    }
}

void WorkspacesView::paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
                           float stage_y) const {
    paint_background(painter, skin, {stage_x, stage_y, width(), height()});
}

// ---- the screen ---------------------------------------------------------------------------------

void WorkspacesScreen::build(sq::gui::LayoutWriter& root) {
    root.add_custom("workspaces_view").grow();
}

std::unique_ptr<sq::gui::Widget> make_workspaces(sq::Stage& stage) {
    return std::make_unique<WorkspacesView>(stage);
}

}  // namespace sqide
