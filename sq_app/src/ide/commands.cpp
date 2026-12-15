// sqIDE: Code's commands (commands.cppm).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import sq.code;
import std;

namespace sqide {

namespace {

constexpr std::string_view pins_key = "code.pins";
/// The most the list is tall before it scrolls, in logical units.
constexpr float most_height = 460.0F;
/// The most matches listed: a short line can complete to hundreds.
constexpr std::size_t most_matches = 100;

[[nodiscard]] std::uint64_t preferences_generation() {
    const sq::preferences::Preferences* kept = sqterm::preferences();
    return kept != nullptr ? kept->generation() : 0;
}

}  // namespace

std::vector<std::string> pinned_lines() {
    const sq::preferences::Preferences* kept = sqterm::preferences();
    const std::string text = kept != nullptr ? kept->get_text(pins_key, "") : std::string();
    std::vector<std::string> out;
    std::string_view rest = text;
    while (!rest.empty()) {
        const std::size_t end = std::min(rest.find('\n'), rest.size());
        if (end > 0) {
            out.emplace_back(rest.substr(0, end));
        }
        rest.remove_prefix(std::min(end + 1, rest.size()));
    }
    return out;
}

void pin_lines(const std::vector<std::string>& lines) {
    sq::preferences::Preferences* kept = sqterm::preferences();
    if (kept == nullptr) {
        return;
    }
    std::string joined;
    for (const std::string& line : lines) {
        joined += (joined.empty() ? "" : "\n") + line;
    }
    static_cast<void>(kept->set(pins_key, sq::data::JsonValue(joined)));
}

CommandList::CommandList(ExLine& ex, sq::gui::TextField& line, std::function<void()> ran)
    : ex_(ex), line_(line), ran_(std::move(ran)) {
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
    // One question at a time: a line typed while one is out is asked once
    // the answer comes, so a fast typist never queues a question a key.
    if (asking_) {
        if (std::optional<std::vector<std::string>> got = ex_.matches()) {
            asking_ = false;
            matches_ = std::move(*got);
            if (matches_.size() > most_matches) {
                matches_.resize(most_matches);
            }
            dirty_ = true;
        }
    }
    if (!asking_ && line_.text() != asked_) {
        asked_ = line_.text();
        matches_.clear();
        dirty_ = true;
        if (!asked_.empty()) {
            ex_.ask(asked_);
            asking_ = true;
        }
    }
    if (asked_.empty() && preferences_generation() != generation_) {
        dirty_ = true;  // the pins changed
    }
    if (dirty_) {
        fill();
    }
    sq::gui::Widget::act(delta_seconds);
}

void CommandList::fill() {
    dirty_ = false;
    generation_ = preferences_generation();
    auto rows = std::make_unique<sq::gui::Table>();
    const sq::gui::Insets gap{.left = 2.0F, .top = 2.0F, .right = 2.0F, .bottom = 2.0F};
    const auto quiet = [&](std::string text) {
        auto label = std::make_unique<sq::gui::Label>(std::move(text));
        label->set_muted(true);
        label->set_overflow(sq::gui::TextOverflow::wrap);
        rows->add(std::move(label)).column_span(4).fill_x().grow_x().pad(gap);
        rows->row();
    };

    if (asked_.empty()) {
        // The pins, in order: a box to unpin, the line to run, arrows to move it.
        const std::vector<std::string> pins = pinned_lines();
        if (pins.empty()) {
            quiet("Nothing pinned. Type a command, then Pin to keep it in the right drawer.");
        }
        for (std::size_t i = 0; i < pins.size(); ++i) {
            auto box = std::make_unique<sq::gui::CheckBox>("", true);
            box->set_on_change([pin = pins[i]](bool /*checked*/) {
                std::vector<std::string> now = pinned_lines();
                std::erase(now, pin);
                pin_lines(now);
            });
            rows->add(std::move(box)).pad(gap);
            rows->add(std::make_unique<sq::gui::Button>(":" + pins[i],
                                                        [&ex = ex_, ran = ran_, pin = pins[i]] {
                                                            // The sheet's close frees this button:
                                                            // what it needs is copied first.
                                                            ExLine& to = ex;
                                                            const std::string line = pin;
                                                            if (const std::function<void()> close =
                                                                    ran) {
                                                                close();
                                                            }
                                                            to.run(line);
                                                        }))
                .fill_x()
                .grow_x()
                .pad(gap);
            const auto mover = [](std::size_t from, std::size_t to) {
                return [from, to] {
                    std::vector<std::string> now = pinned_lines();
                    if (from < now.size() && to < now.size() && from != to) {
                        std::swap(now[from], now[to]);
                        pin_lines(now);
                    }
                };
            };
            rows->add(std::make_unique<sq::gui::Button>("↑", mover(i, i == 0 ? 0 : i - 1)))
                .pad(gap);
            rows->add(std::make_unique<sq::gui::Button>("↓", mover(i, i + 1))).pad(gap);
            rows->row();
        }
    } else if (asking_ && matches_.empty()) {
        // Nothing listed until the answer: no flicker of "no match" while typing.
    } else if (matches_.empty()) {
        quiet("Nothing completes it. Run still runs the line as it is.");
    } else {
        // What the line completes to: a match tapped is put into the line.
        for (const std::string& match : matches_) {
            rows->add(std::make_unique<sq::gui::Button>(match,
                                                        [&line = line_, match] {
                                                            line.set_text(sq::code::completed_line(
                                                                line.text(), match));
                                                        }))
                .column_span(4)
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

PinnedPanel::PinnedPanel(ExLine& ex, std::function<void()> before, std::function<void()> sheet)
    : ex_(ex), before_(std::move(before)), sheet_(std::move(sheet)) {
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
    if (preferences_generation() != generation_) {
        fill();
    }
    sq::gui::Widget::act(delta_seconds);
}

void PinnedPanel::fill() {
    generation_ = preferences_generation();
    std::vector<std::string> pins = pinned_lines();
    if (rows_ != nullptr && pins == shown_) {
        return;
    }
    shown_ = std::move(pins);
    auto rows = std::make_unique<sq::gui::Table>();
    const sq::gui::Insets side{.left = 16.0F, .top = 4.0F, .right = 16.0F, .bottom = 4.0F};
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
    button("Commands…", sheet_);
    for (const std::string& pin : shown_) {
        button(":" + pin, [&ex = ex_, pin] { ex.run(pin); });
    }
    rows_ = rows.get();
    static_cast<void>(scroller_->set_content(std::move(rows)));
    invalidate_layout();
}

}  // namespace sqide
