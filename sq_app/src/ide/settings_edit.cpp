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
    file_ = file_in(workspace_path());
    read();
    rebuild();
}

void SettingsEditView::read() {
    sections_.clear();
    message_.clear();
    message_is_error_ = false;
    std::ifstream in(file_);
    if (!in) {
        message_ = "No " + file_.filename().string() +
                   " yet: add the Settings screen (the GUI editor's Screens), or + Section";
        return;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto parsed = sq::data::parse_json(text);
    const JsonValue* list = parsed.has_value() ? parsed->find("sections") : nullptr;
    if (list == nullptr || list->array_if() == nullptr) {
        message_ = file_.filename().string() + " does not read as settings: fix it in the code editor";
        message_is_error_ = true;
        return;
    }
    for (const JsonValue& s : *list->array_if()) {
        Section section{.title = text_in(s.find("title")), .entries = {}};
        if (const JsonValue* entries = s.find("entries");
            entries != nullptr && entries->array_if() != nullptr) {
            for (const JsonValue& e : *entries->array_if()) {
                Entry entry{.type = text_in(e.find("type")),
                            .key = text_in(e.find("key")),
                            .label = text_in(e.find("label")),
                            .fallback = text_in(e.find("default")),
                            .least = text_in(e.find("least")),
                            .most = text_in(e.find("most")),
                            .step = text_in(e.find("step")),
                            .choices = {}};
                if (const JsonValue* choices = e.find("choices");
                    choices != nullptr && choices->array_if() != nullptr) {
                    for (const JsonValue& c : *choices->array_if()) {
                        entry.choices += (entry.choices.empty() ? "" : ", ") + text_in(&c);
                    }
                }
                section.entries.push_back(std::move(entry));
            }
        }
        sections_.push_back(std::move(section));
    }
}

std::string SettingsEditView::json() const {
    JsonValue::Array sections;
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
                JsonValue::Array choices;
                std::string_view rest = e.choices;
                while (!rest.empty()) {
                    const std::size_t comma = std::min(rest.find(','), rest.size());
                    if (std::string one = trimmed(rest.substr(0, comma)); !one.empty()) {
                        choices.emplace_back(std::move(one));
                    }
                    rest.remove_prefix(std::min(comma + 1, rest.size()));
                }
                o.emplace("choices", JsonValue(std::move(choices)));
            }
            entries.emplace_back(std::move(o));
        }
        sections.emplace_back(JsonValue::Object{{"title", JsonValue(s.title)},
                                                {"entries", JsonValue(std::move(entries))}});
    }
    const auto written = sq::data::write_json(
        JsonValue(JsonValue::Object{{"sections", JsonValue(std::move(sections))}}),
        {.pretty = true, .newline_at_end = true});
    return written.has_value() ? *written : std::string();
}

bool SettingsEditView::save() {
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

void SettingsEditView::close_sheet() {
    if (sheet_ != nullptr) {
        if (sq::gui::Popups* popups = sq::gui::popups_of(*this)) {
            popups->close(*sheet_);
        }
    }
    fields_.clear();
}

void SettingsEditView::edit_entry(std::size_t section, std::size_t entry) {
    sq::gui::Popups* popups = sq::gui::popups_of(*this);
    if (popups == nullptr || section >= sections_.size() ||
        entry >= sections_[section].entries.size()) {
        return;
    }
    const Entry& e = sections_[section].entries[entry];
    auto body = std::make_unique<sq::gui::Table>();
    fields_.clear();
    const auto row = [&](std::string label, std::string value) {
        body->add(std::make_unique<sq::gui::Label>(std::move(label)))
            .align(sq::gui::Alignment::start)
            .pad(4.0F);
        auto field = std::make_unique<sq::gui::TextField>(std::move(value));
        fields_.push_back(field.get());
        body->add(std::move(field)).fill_x().grow_x().pad(4.0F);
        body->row();
    };
    // Its type: a tap steps to the next, what is typed so far kept.
    body->add(std::make_unique<sq::gui::Label>("Type")).align(sq::gui::Alignment::start).pad(4.0F);
    body->add(std::make_unique<sq::gui::Button>(
                  e.type,
                  [this, section, entry] {
                      Entry& now = sections_[section].entries[entry];
                      const auto at = std::ranges::find(types, now.type);
                      now.type = std::string(
                          at == types.end() || std::next(at) == types.end() ? types.front()
                                                                            : *std::next(at));
                      close_sheet();
                      edit_entry(section, entry);
                  }))
        .fill_x()
        .grow_x()
        .pad(4.0F);
    body->row();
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
    // Up, Down, Remove, Done: each closes the sheet, then acts (the sheet
    // and its buttons are freed by the close: only copies are used after).
    auto buttons = std::make_unique<sq::gui::Table>();
    const auto act = [&](std::string label, std::function<void(SettingsEditView&)> then) {
        buttons
            ->add(std::make_unique<sq::gui::Button>(
                std::move(label),
                [self = this, then = std::move(then)] {
                    const auto run = then;
                    SettingsEditView* view = self;
                    run(*view);  // reads the fields first, then closes
                }))
            .fill_x()
            .grow_x()
            .pad(4.0F);
    };
    const auto keep = [section, entry](SettingsEditView& v) {
        Entry& now = v.sections_[section].entries[entry];
        std::vector<std::string*> into{&now.key, &now.label, &now.fallback};
        if (now.type == "number") {
            into.insert(into.end(), {&now.least, &now.most, &now.step});
        } else if (now.type == "choice") {
            into.push_back(&now.choices);
        }
        for (std::size_t i = 0; i < into.size() && i < v.fields_.size(); ++i) {
            *into[i] = trimmed(v.fields_[i]->text());
        }
    };
    act("Up", [keep, section, entry](SettingsEditView& v) {
        keep(v);
        v.close_sheet();
        auto& list = v.sections_[section].entries;
        if (entry > 0) {
            std::swap(list[entry], list[entry - 1]);
        } else if (section > 0) {  // into the section above, last
            v.sections_[section - 1].entries.push_back(std::move(list[entry]));
            list.erase(list.begin());
        }
        v.save();
        v.show();
    });
    act("Down", [keep, section, entry](SettingsEditView& v) {
        keep(v);
        v.close_sheet();
        auto& list = v.sections_[section].entries;
        if (entry + 1 < list.size()) {
            std::swap(list[entry], list[entry + 1]);
        } else if (section + 1 < v.sections_.size()) {  // into the section below, first
            auto& below = v.sections_[section + 1].entries;
            below.insert(below.begin(), std::move(list[entry]));
            list.pop_back();
        }
        v.save();
        v.show();
    });
    act("Remove", [section, entry](SettingsEditView& v) {
        v.close_sheet();
        auto& list = v.sections_[section].entries;
        list.erase(list.begin() + static_cast<std::ptrdiff_t>(entry));
        v.save();
        v.show();
    });
    act("Done", [keep](SettingsEditView& v) {
        keep(v);
        v.close_sheet();
        v.save();
        v.show();
    });
    body->add(std::move(buttons)).column_span(2).fill_x().grow_x();
    sheet_ = popups->open(
        *this, std::make_unique<Sheet>(std::move(body)), sq::gui::root_bounds(*this),
        sq::gui::PopupPlace::sheet,
        [](void* context) noexcept { static_cast<SettingsEditView*>(context)->sheet_ = nullptr; },
        this);
}

void SettingsEditView::edit_section(std::size_t section) {
    sq::gui::Popups* popups = sq::gui::popups_of(*this);
    if (popups == nullptr || section >= sections_.size()) {
        return;
    }
    auto body = std::make_unique<sq::gui::Table>();
    fields_.clear();
    body->add(std::make_unique<sq::gui::Label>("Title")).align(sq::gui::Alignment::start).pad(4.0F);
    auto field = std::make_unique<sq::gui::TextField>(sections_[section].title);
    fields_.push_back(field.get());
    body->add(std::move(field)).fill_x().grow_x().pad(4.0F);
    body->row();
    auto buttons = std::make_unique<sq::gui::Table>();
    const auto act = [&](std::string label, std::function<void()> then) {
        buttons->add(std::make_unique<sq::gui::Button>(std::move(label), [then = std::move(then)] {
                    const auto run = then;
                    run();
                }))
            .fill_x()
            .grow_x()
            .pad(4.0F);
    };
    act("Up", [this, section] {
        sections_[section].title = trimmed(fields_.front()->text());
        close_sheet();
        if (section > 0) {
            std::swap(sections_[section], sections_[section - 1]);
        }
        save();
        show();
    });
    act("Remove", [this, section] {
        close_sheet();
        sections_.erase(sections_.begin() + static_cast<std::ptrdiff_t>(section));
        save();
        show();
    });
    act("Done", [this, section] {
        sections_[section].title = trimmed(fields_.front()->text());
        close_sheet();
        save();
        show();
    });
    body->add(std::move(buttons)).column_span(2).fill_x().grow_x();
    sheet_ = popups->open(
        *this, std::make_unique<Sheet>(std::move(body)), sq::gui::root_bounds(*this),
        sq::gui::PopupPlace::sheet,
        [](void* context) noexcept { static_cast<SettingsEditView*>(context)->sheet_ = nullptr; },
        this);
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
        for (std::size_t s = 0; s < sections_.size(); ++s) {
            const Section& section = sections_[s];
            auto heading = std::make_unique<sq::gui::Button>(
                section.title.empty() ? "(untitled section)" : section.title,
                [this, s] { edit_section(s); });
            line(std::move(heading), sq::gui::Insets{.left = margin, .top = margin, .right = margin});
            for (std::size_t e = 0; e < section.entries.size(); ++e) {
                const Entry& entry = section.entries[e];
                auto card = std::make_unique<sq::gui::Card>(
                    entry.label.empty() ? entry.key : entry.label,
                    [this, s, e] { edit_entry(s, e); });
                std::string what = entry.type + "  " + entry.key;
                if (!entry.fallback.empty()) {
                    what += "  default " + entry.fallback;
                }
                if (entry.type == "number") {
                    what += "  " + entry.least + " to " + entry.most;
                } else if (entry.type == "choice") {
                    what += "  (" + entry.choices + ")";
                }
                card->set_lines({what});
                line(std::move(card), sq::gui::Insets{.left = margin, .top = card_gap, .right = margin});
            }
            line(std::make_unique<sq::gui::Button>(
                     "+ Entry",
                     [this, s] {
                         auto& entries = sections_[s].entries;
                         const std::string key = std::format("setting{}", entries.size() + 1);
                         entries.push_back({.type = "toggle",
                                            .key = key,
                                            .label = "New setting",
                                            .fallback = "false"});
                         save();
                         show();
                         edit_entry(s, entries.size() - 1);
                     }),
                 sq::gui::Insets{.left = margin, .top = card_gap, .right = margin});
        }
        line(std::make_unique<sq::gui::Button>("+ Section",
                                               [this] {
                                                   sections_.push_back({.title = "New section",
                                                                        .entries = {}});
                                                   save();
                                                   show();
                                                   edit_section(sections_.size() - 1);
                                               }),
             sq::gui::Insets{.left = margin, .top = margin, .right = margin});
        line(quiet("Each key is the app's preference (game.sound); read it in C++ with "
                   "the preferences' get_bool, get_number or get_text."),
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
