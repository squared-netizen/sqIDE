// sqIDE: the GUI editor's Settings (settings_edit.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;

namespace sqide {

namespace {

namespace fs = std::filesystem;
using sq::data::JsonValue;

constexpr float margin = 16.0F;
constexpr float card_gap = 12.0F;
/// The types an entry in the file may be, in the order a tap steps through.
constexpr std::array<std::string_view, 4> types{"toggle", "number", "choice", "text"};

std::unique_ptr<sq::gui::Label> quiet(std::string text) {
    auto label = std::make_unique<sq::gui::Label>(std::move(text));
    label->set_muted(true);
    label->set_overflow(sq::gui::TextOverflow::wrap);
    return label;
}

std::string text_in(const JsonValue* value) {
    if (value == nullptr) {
        return {};
    }
    if (const std::string* text = value->string_if()) {
        return *text;
    }
    if (const bool* on = value->boolean_if()) {
        return *on ? "true" : "false";
    }
    if (const double* real = value->real_if()) {
        return std::format("{}", *real);
    }
    if (const std::int64_t* whole = value->signed_integer_if()) {
        return std::to_string(*whole);
    }
    if (const std::uint64_t* whole = value->unsigned_integer_if()) {
        return std::to_string(*whole);
    }
    return {};
}

/// A number typed: as the file keeps it (a whole one as an integer).
JsonValue number(std::string_view text) {
    double value = 0.0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return JsonValue(std::string(text));  // not a number: the check says so
    }
    if (value == std::floor(value) && std::abs(value) < 1e15) {
        return JsonValue(static_cast<std::int64_t>(value));
    }
    return JsonValue(value);
}

std::string trimmed(std::string_view text) {
    const std::size_t first = text.find_first_not_of(" \t");
    if (first == std::string_view::npos) {
        return {};
    }
    return std::string(text.substr(first, text.find_last_not_of(" \t") - first + 1));
}

/// A title or a label as a key's word: lower case, letters and digits, an _
/// for each run of the rest ("Tab width" is tab_width); "setting" when none.
std::string slug(std::string_view text) {
    std::string out;
    for (const char c : text) {
        if (c >= 'A' && c <= 'Z') {
            out += static_cast<char>(c - 'A' + 'a');
        } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            out += c;
        } else if (!out.empty() && out.back() != '_') {
            out += '_';
        }
    }
    while (!out.empty() && out.back() == '_') {
        out.pop_back();
    }
    if (out.empty() || (out.front() >= '0' && out.front() <= '9')) {
        out.insert(0, "setting");  // a key's word starts with a letter
    }
    return out;
}

/// "a, b, c" as its words, each trimmed, none empty.
std::vector<std::string> words_of(std::string_view text);

/// The words of a list in the file ("keywords", "choices"), comma-separated.
std::string listed(const JsonValue* value) {
    std::string out;
    if (value != nullptr && value->array_if() != nullptr) {
        for (const JsonValue& one : *value->array_if()) {
            out += (out.empty() ? "" : ", ") + text_in(&one);
        }
    }
    return out;
}

JsonValue list_of(std::string_view text) {
    JsonValue::Array out;
    for (std::string& one : words_of(text)) {
        out.emplace_back(std::move(one));
    }
    return JsonValue(std::move(out));
}

/// A settings file's error for the screen: what is wrong, and where.
[[nodiscard]] std::string settings_message(const sq::SettingsError& error) {
    std::string text = error.what();
    if (error.code == sq::SettingsErrorCode::NotJson) {
        text += " (byte " + std::to_string(error.at) + ")";
    } else if (const sq::SettingsPlace place = sq::settings_place(error); place.section != 0) {
        text += " (section " + std::to_string(place.section);
        if (place.entry != 0) {
            text += ", entry " + std::to_string(place.entry);
        }
        text += ")";
    }
    return text;
}

std::vector<std::string> words_of(std::string_view text) {
    std::vector<std::string> out;
    while (!text.empty()) {
        const std::size_t comma = std::min(text.find(','), text.size());
        if (std::string one = trimmed(text.substr(0, comma)); !one.empty()) {
            out.push_back(std::move(one));
        }
        text.remove_prefix(std::min(comma + 1, text.size()));
    }
    return out;
}

/// What a card's second line says on the real screen: its settings' names.
std::string names_line(const std::vector<std::string>& labels) {
    std::string out;
    for (const std::string& one : labels) {
        out += (out.empty() ? "" : ", ") + one;
    }
    return out;
}

}  // namespace

fs::path SettingsEditView::file_in(const fs::path& workspace) {
    std::error_code error;
    const fs::path older = workspace / "sq_android" / "assets";
    if (!fs::is_directory(workspace / "sq_app" / "assets", error) &&
        fs::is_directory(older, error)) {
        return older / "settings.json";
    }
    return workspace / "sq_app" / "assets" / "settings.json";
}

SettingsEditView::SettingsEditView(sq::Stage& stage) : stage_(stage), drawers_(stage) {
    bring_back_workspace(stage);
    auto body = std::make_unique<sq::gui::Table>();
    auto title = std::make_unique<sq::gui::Label>("Settings");
    title_ = title.get();
    body->add(std::move(title)).fill_x().grow_x().pad(margin);
    body->row();
    auto scroll = std::make_unique<Scroller>(Scroller::Axis::y);
    scroll_ = scroll.get();
    body->add(std::move(scroll)).fill().grow();
    static_cast<void>(add_actor(std::move(body)));
    drawers_.set(screen_items(stage_),
                 {{"Entries",
                   [this] {
                       previewing_ = false;
                       show();
                   }},
                  {"Preview",
                   [this] {
                       previewing_ = true;
                       show();
                   }},
                  {"Read again",
                   [this] {
                       read();
                       show();
                   }}});
    drawers_.attach(*this);
    // No workspace open: nothing to edit, and nothing written beside sqIDE.
    if (!workspace_path().empty()) {
        file_ = file_in(workspace_path());
    }
    read();
    rebuild();
}

void SettingsEditView::read() {
    sections_.clear();
    open_.reset();
    message_.clear();
    message_is_error_ = false;
    if (file_.empty()) {
        message_ = "Open an app's workspace to edit its Settings";
        return;
    }
    std::ifstream in(file_);
    if (!in) {
        message_ = "No " + file_.filename().string() +
                   " yet: add the Settings screen (the GUI editor's Screens), or + Card";
        return;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto parsed = sq::data::parse_json(text);
    // "cards", or "sections" (their name before): saved as cards.
    const JsonValue* list = parsed.has_value() ? parsed->find("cards") : nullptr;
    if (list == nullptr && parsed.has_value()) {
        list = parsed->find("sections");
    }
    if (list == nullptr || list->array_if() == nullptr) {
        message_ = file_.filename().string() + " does not read as settings: fix it in the code editor";
        message_is_error_ = true;
        return;
    }
    for (const JsonValue& s : *list->array_if()) {
        Section section{.title = text_in(s.find("title")),
                        .entries = {},
                        .id = text_in(s.find("id")),
                        .icon = text_in(s.find("icon")),
                        .plugin = text_in(s.find("plugin"))};
        if (const JsonValue* entries = s.find("entries");
            entries != nullptr && entries->array_if() != nullptr) {
            for (const JsonValue& e : *entries->array_if()) {
                const JsonValue* advanced = e.find("advanced");
                section.entries.push_back(
                    {.type = text_in(e.find("type")),
                     .key = text_in(e.find("key")),
                     .label = text_in(e.find("label")),
                     .fallback = text_in(e.find("default")),
                     .least = text_in(e.find("least")),
                     .most = text_in(e.find("most")),
                     .step = text_in(e.find("step")),
                     .choices = listed(e.find("choices")),
                     .describe = text_in(e.find("describe")),
                     .keywords = listed(e.find("keywords")),
                     .shown_when = text_in(e.find("shown_when")),
                     .advanced = advanced != nullptr && advanced->boolean_if() != nullptr &&
                                 *advanced->boolean_if(),
                     .key_suggested = false});
            }
        }
        sections_.push_back(std::move(section));
    }
}

std::string SettingsEditView::json() const {
    JsonValue::Array cards;
    for (const Section& s : sections_) {
        JsonValue::Array entries;
        for (const Entry& e : s.entries) {
            JsonValue::Object o{{"type", JsonValue(e.type)},
                                {"key", JsonValue(e.key)},
                                {"label", JsonValue(e.label)}};
            if (e.type == "toggle") {
                o.emplace("default", JsonValue(e.fallback == "true" || e.fallback == "on"));
            } else if (e.type == "number") {
                o.emplace("least", number(e.least));
                o.emplace("most", number(e.most));
                o.emplace("step", number(e.step.empty() ? "1" : e.step));
                o.emplace("default", number(e.fallback.empty() ? e.least : e.fallback));
            } else {
                o.emplace("default", JsonValue(e.fallback));
            }
            if (e.type == "choice") {
                o.emplace("choices", list_of(e.choices));
            }
            if (!e.describe.empty()) {
                o.emplace("describe", JsonValue(e.describe));
            }
            if (!words_of(e.keywords).empty()) {
                o.emplace("keywords", list_of(e.keywords));
            }
            if (e.advanced) {
                o.emplace("advanced", JsonValue(true));
            }
            if (!e.shown_when.empty()) {
                o.emplace("shown_when", JsonValue(e.shown_when));
            }
            entries.emplace_back(std::move(o));
        }
        JsonValue::Object card{{"title", JsonValue(s.title)},
                               {"entries", JsonValue(std::move(entries))}};
        if (!s.id.empty()) {
            card.emplace("id", JsonValue(s.id));
        }
        if (!s.icon.empty()) {
            card.emplace("icon", JsonValue(s.icon));
        }
        if (!s.plugin.empty()) {
            card.emplace("plugin", JsonValue(s.plugin));
        }
        cards.emplace_back(std::move(card));
    }
    const auto written = sq::data::write_json(
        JsonValue(JsonValue::Object{{"cards", JsonValue(std::move(cards))}}),
        {.pretty = true, .newline_at_end = true});
    return written.has_value() ? *written : std::string();
}

bool SettingsEditView::save() {
    if (file_.empty()) {
        message_ = "Open an app's workspace to edit its Settings";
        message_is_error_ = true;
        return false;
    }
    const std::string text = json();
    if (const auto checked = sq::SettingsFile::parse(text); !checked.has_value()) {
        message_ = settings_message(checked.error()) + ": not saved";
        message_is_error_ = true;
        return false;
    }
    std::error_code error;
    fs::create_directories(file_.parent_path(), error);
    std::ofstream out(file_, std::ios::trunc);
    out << text;
    if (!out) {
        message_ = file_.string() + " could not be written";
        message_is_error_ = true;
        return false;
    }
    message_ = "Saved: the app shows it at its next build";
    message_is_error_ = false;
    return true;
}

std::string SettingsEditView::suggested_key(const Section& section, std::string_view label) const {
    const std::string card = section.id.empty() ? slug(section.title) : section.id;
    const std::string prefix =
        section.plugin.empty() ? card + "." : "plugin." + section.plugin + "." + card + ".";
    return prefix + slug(label);
}

void SettingsEditView::keep_fields() {
    if (sheets_.get() == nullptr || offering_) {
        return;  // its fields went with it, or + Widget's has none
    }
    Section& card = sections_[editing_section_];
    if (editing_entry_) {
        Entry& now = card.entries[*editing_entry_];
        const std::string key_before = now.key;
        std::vector<std::string*> into{&now.key, &now.label, &now.fallback};
        if (now.type == "number") {
            into.insert(into.end(), {&now.least, &now.most, &now.step});
        } else if (now.type == "choice") {
            into.push_back(&now.choices);
        }
        into.insert(into.end(), {&now.describe, &now.keywords, &now.shown_when});
        for (std::size_t i = 0; i < into.size() && i < fields_.size(); ++i) {
            *into[i] = trimmed(fields_[i]->text());
        }
        // A key left as suggested follows the label; one typed in stays.
        if (now.key != key_before) {
            now.key_suggested = false;
        } else if (now.key_suggested) {
            now.key = suggested_key(card, now.label);
        }
    } else if (!fields_.empty()) {
        const std::string title = trimmed(fields_[0]->text());
        const std::string typed_id = fields_.size() > 2 ? trimmed(fields_[2]->text()) : card.id;
        // The id follows the title while it is the one made from it.
        if (typed_id == card.id && (card.id.empty() || card.id == slug(card.title))) {
            card.id = slug(title);
        } else {
            card.id = typed_id;
        }
        card.title = title;
        if (fields_.size() > 1) {
            card.icon = trimmed(fields_[1]->text());
        }
    }
}

void SettingsEditView::edit_entry(std::size_t section, std::size_t entry) {
    if (section >= sections_.size() || entry >= sections_[section].entries.size()) {
        return;
    }
    editing_section_ = section;
    editing_entry_ = entry;
    offering_ = false;
    const Entry& e = sections_[section].entries[entry];
    auto sheet = std::make_unique<sq::gui::Sheet>();
    sheet->set_title(e.label.empty() ? e.key : e.label);
    sq::gui::Table& body = sheet->body();
    std::vector<sq::gui::TextField*> fields;
    const auto row = [&](std::string label, std::string value) {
        body.add(std::make_unique<sq::gui::Label>(std::move(label)))
            .align(sq::gui::Alignment::start)
            .pad(4.0F);
        auto field = std::make_unique<sq::gui::TextField>(std::move(value));
        fields.push_back(field.get());
        body.add(std::move(field)).fill_x().grow_x().pad(4.0F);
        body.row();
    };
    // A tap steps to the next value, what is typed so far kept.
    const auto stepper = [&](std::string label, std::string value, auto step) {
        body.add(std::make_unique<sq::gui::Label>(std::move(label)))
            .align(sq::gui::Alignment::start)
            .pad(4.0F);
        body.add(std::make_unique<sq::gui::Button>(std::move(value),
                                                   [this, section, entry, step] {
                                                       keep_fields();
                                                       step(sections_[section].entries[entry]);
                                                       edit_entry(section, entry);  // this sheet
                                                       // goes once the tap is done
                                                   }))
            .fill_x()
            .grow_x()
            .pad(4.0F);
        body.row();
    };
    stepper("Type", e.type, [](Entry& now) {
        const auto at = std::ranges::find(types, now.type);
        now.type = std::string(
            at == types.end() || std::next(at) == types.end() ? types.front() : *std::next(at));
    });
    row("Key", e.key);
    row("Label", e.label);
    row(e.type == "toggle" ? "Default (true or false)" : "Default", e.fallback);
    if (e.type == "number") {
        row("Least", e.least);
        row("Most", e.most);
        row("Step", e.step);
    } else if (e.type == "choice") {
        row("Choices (a, b, c)", e.choices);
    }
    row("Description (one line)", e.describe);
    row("Search words (a, b)", e.keywords);
    row("Shown while on (a toggle's key)", e.shown_when);
    stepper("Under Advanced", e.advanced ? "Yes" : "No",
            [](Entry& now) { now.advanced = !now.advanced; });
    // Done is the main one: Enter in a field keeps what is typed.
    sheet->add_action(done_action, "Done");
    sheet->add_action(up_action, "Up");
    sheet->add_action(down_action, "Down");
    sheet->add_action(remove_action, "Remove");
    show_sheet(std::move(sheet), std::move(fields));
}

void SettingsEditView::edit_section(std::size_t section) {
    if (section >= sections_.size()) {
        return;
    }
    editing_section_ = section;
    editing_entry_.reset();
    offering_ = false;
    const Section& card = sections_[section];
    auto sheet = std::make_unique<sq::gui::Sheet>();
    sheet->set_title("Card");
    sq::gui::Table& body = sheet->body();
    std::vector<sq::gui::TextField*> fields;
    const auto row = [&](std::string label, std::string value) {
        body.add(std::make_unique<sq::gui::Label>(std::move(label)))
            .align(sq::gui::Alignment::start)
            .pad(4.0F);
        auto field = std::make_unique<sq::gui::TextField>(std::move(value));
        fields.push_back(field.get());
        body.add(std::move(field)).fill_x().grow_x().pad(4.0F);
        body.row();
    };
    row("Title", card.title);
    row("Icon (an icon's name)", card.icon);
    row("Id (made from the title)", card.id);
    sheet->add_action(done_action, "Done");
    sheet->add_action(up_action, "Up");
    sheet->add_action(down_action, "Down");
    sheet->add_action(remove_action, "Remove");
    show_sheet(std::move(sheet), std::move(fields));
}

void SettingsEditView::offer_widgets(std::size_t section) {
    if (section >= sections_.size()) {
        return;
    }
    editing_section_ = section;
    editing_entry_.reset();
    offering_ = true;
    auto sheet = std::make_unique<sq::gui::Sheet>();
    sheet->set_title("Add to " + (sections_[section].title.empty() ? std::string("the card")
                                                                     : sections_[section].title));
    sq::gui::Table& body = sheet->body();
    for (const std::string_view said :
         {"Toggle: on or off", "Number: a value between two ends, in steps",
          "Choice: one of a list", "Text: a line typed"}) {
        body.add(quiet(std::string(said))).fill_x().grow_x().pad(2.0F);
        body.row();
    }
    sheet->add_action(toggle_widget, "Toggle");
    sheet->add_action(number_widget, "Number");
    sheet->add_action(choice_widget, "Choice");
    sheet->add_action(text_widget, "Text");
    sheet->add_close("Cancel");
    show_sheet(std::move(sheet), {});
}

void SettingsEditView::add_widget(std::size_t section, std::string_view type) {
    Section& card = sections_[section];
    std::string label = "New " + std::string(type);
    // A label of its own when another has it, so the key suggested is new.
    for (std::size_t n = 2; std::ranges::any_of(card.entries, [&](const Entry& e) {
             return e.key == suggested_key(card, label);
         });
         ++n) {
        label = "New " + std::string(type) + " " + std::to_string(n);
    }
    Entry made{.type = std::string(type),
               .key = suggested_key(card, label),
               .label = label,
               .fallback = {},
               .least = "0",
               .most = "10",
               .step = "1",
               .choices = {},
               .describe = {},
               .keywords = {},
               .shown_when = {},
               .advanced = false,
               .key_suggested = true};
    if (type == "toggle") {
        made.fallback = "false";
    } else if (type == "number") {
        made.fallback = "0";
    } else if (type == "choice") {
        made.choices = "One, Two";
        made.fallback = "One";
    }
    card.entries.push_back(std::move(made));
}

void SettingsEditView::show_sheet(std::unique_ptr<sq::gui::Sheet> sheet,
                                  std::vector<sq::gui::TextField*> fields) {
    sheet->set_on_run(&SettingsEditView::sheet_ran, this);
    if (sheets_.open(std::move(sheet), *this) != nullptr) {
        fields_ = std::move(fields);
    }
}

void SettingsEditView::sheet_ran(void* context, sq::gui::Sheet& /*sheet*/, std::uint32_t id) {
    // The sheet is there until this returns: its fields are read first.
    auto& self = *static_cast<SettingsEditView*>(context);
    const auto action = static_cast<SheetAction>(id);
    const std::size_t section = self.editing_section_;
    auto& sections = self.sections_;
    if (self.offering_) {
        self.offering_ = false;
        self.fields_.clear();
        if (action < toggle_widget || action > text_widget) {
            return;
        }
        self.add_widget(section, types[action - toggle_widget]);
        self.open_ = section;
        self.save();
        self.show();
        self.edit_entry(section, sections[section].entries.size() - 1);
        return;
    }
    if (action != remove_action) {
        self.keep_fields();
    }
    self.fields_.clear();
    if (const std::optional<std::size_t> at = self.editing_entry_) {
        const std::size_t entry = *at;
        auto& list = sections[section].entries;
        switch (action) {
            case up_action:
                if (entry > 0) {
                    std::swap(list[entry], list[entry - 1]);
                } else if (section > 0) {  // into the card above, last
                    sections[section - 1].entries.push_back(std::move(list[entry]));
                    list.erase(list.begin());
                    self.open_ = section - 1;
                }
                break;
            case down_action:
                if (entry + 1 < list.size()) {
                    std::swap(list[entry], list[entry + 1]);
                } else if (section + 1 < sections.size()) {  // into the card below, first
                    auto& below = sections[section + 1].entries;
                    below.insert(below.begin(), std::move(list[entry]));
                    list.pop_back();
                    self.open_ = section + 1;
                }
                break;
            case remove_action:
                list.erase(list.begin() + static_cast<std::ptrdiff_t>(entry));
                break;
            default:
                break;
        }
    } else {
        switch (action) {
            case up_action:
                if (section > 0) {
                    std::swap(sections[section], sections[section - 1]);
                    self.open_ = section - 1;
                }
                break;
            case down_action:
                if (section + 1 < sections.size()) {
                    std::swap(sections[section], sections[section + 1]);
                    self.open_ = section + 1;
                }
                break;
            case remove_action:
                sections.erase(sections.begin() + static_cast<std::ptrdiff_t>(section));
                self.open_.reset();
                break;
            default:
                break;
        }
    }
    self.save();
    self.show();
}

void SettingsEditView::make_preview() {
    // The file as the app reads it, on a preview Settings over a scratch
    // store: changed there, nothing of the app's or sqIDE's is.
    preview_.reset();
    preview_file_.reset();
    auto parsed = sq::SettingsFile::parse(json());
    if (!parsed.has_value()) {
        message_ = settings_message(parsed.error());
        message_is_error_ = true;
        return;
    }
    if (!scratch_) {
        sq::files::FileSystem* files = stage_.files();
        if (files != nullptr) {
            if (auto opened =
                    sq::preferences::Preferences::open(*files, "dev.squared.sqide.preview");
                opened.has_value()) {
                scratch_.emplace(std::move(*opened));
            }
        }
        if (!scratch_) {
            message_ = "The preview's store did not open";
            message_is_error_ = true;
            return;
        }
    }
    preview_file_.emplace(std::move(*parsed));
    preview_.emplace(sq::Settings::preview, stage_, *scratch_);
    static_cast<void>(preview_file_->add_to(*preview_));
}

void SettingsEditView::rebuild() {
    auto list = std::make_unique<sq::gui::Table>();
    const sq::gui::Insets sides{.left = margin, .right = margin};
    const auto line = [&](std::unique_ptr<sq::gui::Widget> w, sq::gui::Insets pad) {
        list->row();
        list->add(std::move(w)).fill_x().grow_x().pad(pad);
    };
    title_->set_text(previewing_ ? "Settings: preview" : "Settings");
    if (!message_.empty()) {
        auto said = std::make_unique<sq::gui::Label>(message_);
        said->set_muted(!message_is_error_);
        said->set_overflow(sq::gui::TextOverflow::wrap);
        line(std::move(said), sides);
    }
    if (previewing_) {
        make_preview();
        if (preview_) {
            line(preview_->make_view(), sq::gui::Insets{.top = card_gap});
        }
    } else {
        // The cards as the real screen lays them out: a tap opens one in
        // place under it and closes the one open before.
        const sq::gui::Insets under{.left = margin, .top = card_gap, .right = margin};
        const sq::gui::Insets inside{.left = margin * 2.0F, .top = card_gap / 2.0F, .right = margin};
        for (std::size_t s = 0; s < sections_.size(); ++s) {
            const Section& section = sections_[s];
            const bool open = open_ == s;
            std::vector<std::string> labels;
            for (const Entry& e : section.entries) {
                labels.push_back(e.label.empty() ? e.key : e.label);
            }
            auto card = std::make_unique<sq::gui::Card>(
                (section.title.empty() ? std::string("(untitled card)") : section.title) +
                    (open ? "  ▾" : ""),
                [this, s] {
                    open_ = open_ == s ? std::nullopt : std::optional<std::size_t>(s);
                    show();
                });
            std::vector<std::string> lines{labels.empty() ? std::string("Empty: + Widget adds one")
                                                          : names_line(labels)};
            std::string what = section.id.empty() ? std::string() : "id " + section.id;
            if (!section.icon.empty()) {
                what += (what.empty() ? "" : "  ") + std::string("icon ") + section.icon;
            }
            if (!what.empty()) {
                lines.push_back(std::move(what));
            }
            card->set_lines(std::move(lines));
            line(std::move(card), under);
            if (!open) {
                continue;
            }
            for (std::size_t e = 0; e < section.entries.size(); ++e) {
                const Entry& entry = section.entries[e];
                auto row = std::make_unique<sq::gui::Card>(
                    entry.label.empty() ? entry.key : entry.label,
                    [this, s, e] { edit_entry(s, e); });
                std::string what_it_is = entry.type + "  " + entry.key;
                if (!entry.fallback.empty()) {
                    what_it_is += "  default " + entry.fallback;
                }
                if (entry.type == "number") {
                    what_it_is += "  " + entry.least + " to " + entry.most;
                } else if (entry.type == "choice") {
                    what_it_is += "  (" + entry.choices + ")";
                }
                std::vector<std::string> row_lines{what_it_is};
                std::string marks;
                if (entry.advanced) {
                    marks += "under Advanced";
                }
                if (!entry.shown_when.empty()) {
                    marks += (marks.empty() ? "" : ", ") + std::string("shown while ") +
                             entry.shown_when + " is on";
                }
                if (!marks.empty()) {
                    row_lines.push_back(std::move(marks));
                }
                if (!entry.describe.empty()) {
                    row_lines.push_back(entry.describe);
                }
                row->set_lines(std::move(row_lines));
                line(std::move(row), inside);
            }
            auto actions = std::make_unique<sq::gui::LinearLayout>(sq::gui::Direction::horizontal);
            actions->add(std::make_unique<sq::gui::Button>("+ Widget", [this, s] { offer_widgets(s); }));
            actions->add(std::make_unique<sq::gui::Button>("Edit card", [this, s] { edit_section(s); }));
            line(std::move(actions), inside);
        }
        line(std::make_unique<sq::gui::Button>("+ Card",
                                               [this] {
                                                   sections_.push_back({.title = "New card",
                                                                        .entries = {},
                                                                        .id = "new_card",
                                                                        .icon = {},
                                                                        .plugin = {}});
                                                   open_ = sections_.size() - 1;
                                                   save();
                                                   show();
                                                   edit_section(sections_.size() - 1);
                                               }),
             sq::gui::Insets{.left = margin, .top = margin, .right = margin});
        line(quiet("Each setting's key is the app's preference: read it in C++ with "
                   "sq::preferences::current()->get_number(\"code.tab_width\"), or get_bool, "
                   "get_choice, get_text. With app.setting_keys in build.lua, "
                   "settings::code_tab_width names it, and a mistyped key fails to compile."),
             sq::gui::Insets{.left = margin, .top = margin, .right = margin});
    }
    list->row();
    list->add(std::make_unique<sq::gui::Space>()).grow_y();
    static_cast<void>(scroll_->set_content(std::move(list)));
    invalidate_layout();
}

void SettingsEditView::act(double delta_seconds) {
    sq::gui::Widget::act(delta_seconds);
    if (show_soon_) {
        show_soon_ = false;
        rebuild();
    }
}

sq::gui::Size SettingsEditView::preferred_size(sq::gui::Painter& /*painter*/,
                                               const sq::gui::Skin& /*skin*/) const {
    return {320.0F, 480.0F};  // it grows to fill the screen
}

void SettingsEditView::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    if (auto* body = actor_cast<sq::gui::Widget>(child_at(0))) {
        body->set_bounds(0.0F, 0.0F, width(), height());
        body->validate_layout(painter, skin);
    }
    drawers_.place(width(), height(), painter, skin);
    sq::gui::Widget::layout(painter, skin);
}

void SettingsEditView::paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
                             float stage_y) const {
    paint_background(painter, skin, {stage_x, stage_y, width(), height()});
}

void SettingsEditScreen::build(sq::gui::LayoutWriter& root) {
    root.add_custom("settings_edit_view").grow();
}

std::unique_ptr<sq::gui::Widget> make_settings_edit(sq::Stage& stage) {
    return std::make_unique<SettingsEditView>(stage);
}

}  // namespace sqide
