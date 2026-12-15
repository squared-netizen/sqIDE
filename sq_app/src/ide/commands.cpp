// sqIDE: Code's commands (commands.cppm).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import std;

namespace sqide {

namespace {

constexpr std::string_view pinned_key = "code.pinned";
/// The most the list is tall before it scrolls, in logical units.
constexpr float most_height = 460.0F;

[[nodiscard]] std::string lowered(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

[[nodiscard]] std::vector<std::string> split(std::string_view text) {
    std::vector<std::string> out;
    while (!text.empty()) {
        const std::size_t comma = text.find(',');
        if (const std::string_view part = text.substr(0, comma); !part.empty()) {
            out.emplace_back(part);
        }
        if (comma == std::string_view::npos) {
            break;
        }
        text.remove_prefix(comma + 1);
    }
    return out;
}

}  // namespace

std::vector<std::string> pinned_commands(std::string_view fallback) {
    const sq::preferences::Preferences* kept = sqterm::preferences();
    return split(kept != nullptr ? kept->get_text(pinned_key, fallback) : std::string(fallback));
}

void pin_commands(const std::vector<std::string>& ids) {
    sq::preferences::Preferences* kept = sqterm::preferences();
    if (kept == nullptr) {
        return;
    }
    std::string joined;
    for (const std::string& id : ids) {
        joined += (joined.empty() ? "" : ",") + id;
    }
    static_cast<void>(kept->set(pinned_key, sq::data::JsonValue(joined)));
}

std::vector<const Command*> pinned_of(const std::vector<Command>& commands,
                                      std::string_view fallback) {
    std::vector<const Command*> out;
    for (const std::string& id : pinned_commands(fallback)) {
        const auto at = std::ranges::find(commands, id, &Command::id);
        if (at != commands.end()) {
            out.push_back(&*at);
        }
    }
    return out;
}

CommandList::CommandList(const std::vector<Command>& commands, std::string fallback,
                         const sq::gui::TextField& search, std::function<void()> ran)
    : commands_(commands), fallback_(std::move(fallback)), search_(search), ran_(std::move(ran)) {
    scroller_ = &static_cast<Scroller&>(add_actor(std::make_unique<Scroller>(Scroller::Axis::y)));
    fill();
}

sq::gui::Size CommandList::preferred_size(sq::gui::Painter& painter,
                                          const sq::gui::Skin& skin) const {
    // The rows' own height, not the scroller's: a scroller asks for none
    // along its axis, and a sheet then gave the list none at all.
    const sq::gui::Size rows =
        rows_ != nullptr ? rows_->preferred_size(painter, skin) : sq::gui::Size{};
    return {rows.width, std::min(rows.height, most_height)};
}

void CommandList::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    scroller_->set_bounds(0.0F, 0.0F, width(), height());
    scroller_->invalidate_layout();
    scroller_->validate_layout(painter, skin);
}

void CommandList::act(double delta_seconds) {
    if (search_.text() != searched_) {
        dirty_ = true;
    }
    if (dirty_) {
        fill();
    }
    sq::gui::Widget::act(delta_seconds);
}

void CommandList::fill() {
    dirty_ = false;
    searched_ = search_.text();
    const std::string wanted = lowered(searched_);
    const auto matches = [&](const Command& c) {
        return wanted.empty() || lowered(c.name).find(wanted) != std::string::npos ||
               lowered(c.section).find(wanted) != std::string::npos;
    };
    auto rows = std::make_unique<sq::gui::Table>();
    const sq::gui::Insets gap{.left = 2.0F, .top = 2.0F, .right = 2.0F, .bottom = 2.0F};
    const auto heading = [&](std::string text) {
        auto label = std::make_unique<sq::gui::Label>(std::move(text));
        label->set_muted(true);
        rows->add(std::move(label))
            .column_span(4)
            .align(sq::gui::Alignment::start)
            .pad(sq::gui::Insets{.left = 2.0F, .top = 10.0F, .right = 2.0F, .bottom = 2.0F});
        rows->row();
    };
    const auto runner = [this](const Command& c) {
        return [ran = ran_, run = c.run] {
            const std::function<void()> then = run;  // the sheet's close frees this button
            if (ran) {
                ran();
            }
            if (then) {
                then();
            }
        };
    };
    const auto name_of = [](const Command& c) {
        return c.shortcut.empty() ? c.name : c.name + "    " + c.shortcut;
    };

    // Pinned, in order: a box to unpin, the command, arrows to move it.
    std::vector<std::string> pins = pinned_commands(fallback_);
    heading("Pinned to the drawer");
    for (std::size_t i = 0; i < pins.size(); ++i) {
        const auto at = std::ranges::find(commands_, pins[i], &Command::id);
        if (at == commands_.end() || !matches(*at)) {
            continue;
        }
        auto box = std::make_unique<sq::gui::CheckBox>("", true);
        box->set_on_change([this, id = pins[i]](bool /*checked*/) {
            std::vector<std::string> now = pinned_commands(fallback_);
            std::erase(now, id);
            pin_commands(now);
            dirty_ = true;
        });
        rows->add(std::move(box)).pad(gap);
        rows->add(std::make_unique<sq::gui::Button>(name_of(*at), runner(*at)))
            .fill_x()
            .grow_x()
            .pad(gap);
        const auto mover = [this](std::size_t from, std::size_t to) {
            return [this, from, to] {
                std::vector<std::string> now = pinned_commands(fallback_);
                if (from < now.size() && to < now.size()) {
                    std::swap(now[from], now[to]);
                    pin_commands(now);
                }
                dirty_ = true;
            };
        };
        rows->add(std::make_unique<sq::gui::Button>("↑", mover(i, i == 0 ? 0 : i - 1))).pad(gap);
        rows->add(std::make_unique<sq::gui::Button>("↓", mover(i, i + 1))).pad(gap);
        rows->row();
    }

    // The sections, in the order the commands name them: folded, with their
    // counts, unless a search is shown or the section is opened.
    std::vector<std::string> sections;
    for (const Command& c : commands_) {
        if (std::ranges::find(sections, c.section) == sections.end()) {
            sections.push_back(c.section);
        }
    }
    for (const std::string& section : sections) {
        std::vector<const Command*> in;
        for (const Command& c : commands_) {
            if (c.section == section && matches(c)) {
                in.push_back(&c);
            }
        }
        if (in.empty()) {
            continue;
        }
        const bool open = !wanted.empty() || open_sections_.contains(section);
        rows->add(std::make_unique<sq::gui::Button>(
                      (open ? "▾ " : "▸ ") + section + "  " + std::to_string(in.size()),
                      [this, section] {
                          if (!open_sections_.erase(section)) {
                              open_sections_.insert(section);
                          }
                          dirty_ = true;
                      }))
            .column_span(4)
            .align(sq::gui::Alignment::start)
            .pad(sq::gui::Insets{.left = 2.0F, .top = 8.0F, .right = 2.0F, .bottom = 2.0F});
        rows->row();
        if (!open) {
            continue;
        }
        for (const Command* c : in) {
            const bool pinned = std::ranges::find(pins, c->id) != pins.end();
            auto box = std::make_unique<sq::gui::CheckBox>("", pinned);
            box->set_on_change([this, id = c->id](bool checked) {
                std::vector<std::string> now = pinned_commands(fallback_);
                std::erase(now, id);
                if (checked) {
                    now.push_back(id);
                }
                pin_commands(now);
                dirty_ = true;
            });
            rows->add(std::move(box)).pad(gap);
            rows->add(std::make_unique<sq::gui::Button>(name_of(*c), runner(*c)))
                .column_span(3)
                .fill_x()
                .grow_x()
                .pad(gap);
            rows->row();
        }
    }
    rows_ = rows.get();
    static_cast<void>(scroller_->set_content(std::move(rows)));
    invalidate_layout();
}

PinnedPanel::PinnedPanel(const std::vector<Command>& commands, std::string fallback,
                         std::function<void()> before, std::function<void()> sheet)
    : commands_(commands),
      fallback_(std::move(fallback)),
      before_(std::move(before)),
      sheet_(std::move(sheet)) {
    scroller_ = &static_cast<Scroller&>(add_actor(std::make_unique<Scroller>(Scroller::Axis::y)));
    fill();
}

sq::gui::Size PinnedPanel::preferred_size(sq::gui::Painter& painter,
                                          const sq::gui::Skin& skin) const {
    return rows_ != nullptr ? rows_->preferred_size(painter, skin) : sq::gui::Size{};
}

void PinnedPanel::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    scroller_->set_bounds(0.0F, 0.0F, width(), height());
    scroller_->invalidate_layout();
    scroller_->validate_layout(painter, skin);
}

void PinnedPanel::act(double delta_seconds) {
    const sq::preferences::Preferences* kept = sqterm::preferences();
    if ((kept != nullptr && kept->generation() != generation_) || commands_.size() != made_of_) {
        fill();
    }
    sq::gui::Widget::act(delta_seconds);
}

void PinnedPanel::fill() {
    const sq::preferences::Preferences* kept = sqterm::preferences();
    generation_ = kept != nullptr ? kept->generation() : 0;
    made_of_ = commands_.size();
    std::string now;
    for (const std::string& id : pinned_commands(fallback_)) {
        now += id + ",";
    }
    now += ";";
    for (const Command& c : commands_) {
        now += c.id + ",";
    }
    if (rows_ != nullptr && now == shown_) {
        return;
    }
    shown_ = std::move(now);
    auto rows = std::make_unique<sq::gui::Table>();
    const sq::gui::Insets side{.left = 16.0F, .top = 4.0F, .right = 16.0F, .bottom = 4.0F};
    const auto heading = [&](std::string text, bool quiet) {
        auto label = std::make_unique<sq::gui::Label>(std::move(text));
        label->set_muted(quiet);
        rows->add(std::move(label))
            .align(sq::gui::Alignment::start)
            .pad(sq::gui::Insets{
                .left = 16.0F, .top = quiet ? 12.0F : 16.0F, .right = 16.0F, .bottom = 4.0F});
        rows->row();
    };
    const auto button = [&](std::string label, std::function<void()> then) {
        rows->add(std::make_unique<sq::gui::Button>(
                      std::move(label),
                      [before = before_, then = std::move(then)] {
                          const std::function<void()> act = then;
                          if (before) {
                              before();  // the drawer closes, then it runs
                          }
                          if (act) {
                              act();
                          }
                      }))
            .fill_x()
            .grow_x()
            .pad(side);
        rows->row();
    };
    heading("Here", false);
    button("Commands…", sheet_);  // search, and choose the pins
    if (const std::vector<const Command*> pinned = pinned_of(commands_, fallback_);
        !pinned.empty()) {
        heading("Pinned", true);
        for (const Command* c : pinned) {
            button(c->name, c->run);
        }
    }
    // Every command, under its section, in the order the commands name them:
    // what Code can do is in sight, not only behind a search.
    std::vector<std::string_view> sections;
    for (const Command& c : commands_) {
        if (std::ranges::find(sections, c.section) == sections.end()) {
            sections.push_back(c.section);
        }
    }
    for (const std::string_view section : sections) {
        heading(std::string(section), true);
        for (const Command& c : commands_) {
            if (c.section == section) {
                button(c.name, c.run);
            }
        }
    }
    rows_ = rows.get();
    static_cast<void>(scroller_->set_content(std::move(rows)));
    invalidate_layout();
}

}  // namespace sqide
