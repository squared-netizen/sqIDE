// sqIDE: the GUI editor's screen: its parts and where they are, what is
// chosen, the commands and what they do (editor.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import std;
import sqgui.edit;
import sqgui.history;
import sqgui.structure;

namespace sqide {

using sq::gui::Layout;
using sq::gui::layout_parent;
using sq::gui::layout_path;
using sq::gui::LayoutNode;
using sq::gui::LayoutView;
using sq::gui::NodeType;
using sq::gui::Rectangle;
using sqgui::Where;

namespace {

constexpr float bar_height = 48.0F;
constexpr float gap = 6.0F;
/// The left and right edges: the drawers' tags lie over them.
constexpr float margin = 10.0F;
constexpr float button_side = 46.0F;
/// Lines the message keeps room for: a longer one scrolls in them.
constexpr int message_lines = 2;

/// A screen's shorter side in squared's units, as the app is first shown
/// (docs/programmer/stage.md): what a layout is laid out in on a phone. The
/// longer side is in proportion.
constexpr float shorter_side = 720.0F;
/// A phone's window in dp, and the Sizes': a phone (compact), a small tablet
/// (medium), a big one on its side (expanded), as squared's size classes
/// have them.
constexpr sq::gui::Size portrait{360.0F, 780.0F};
constexpr sq::gui::Size landscape{780.0F, 360.0F};
constexpr std::array<sq::gui::Size, 3> class_sizes{
    {{360.0F, 780.0F}, {600.0F, 960.0F}, {1280.0F, 800.0F}}};
constexpr std::array<std::string_view, 3> class_names{"compact", "medium", "expanded"};

/// A preview's screen, `dp` big: laid out in the units that phone or tablet
/// lays it out in, with the size classes it has there, so what is seen (and
/// what the audit measures) is what the app shows.
void show_screen(LayoutView& view, sq::gui::Size dp) {
    const float units = shorter_side / std::min(dp.width, dp.height);
    view.set_design_size({dp.width * units, dp.height * units});
    view.set_layout_class(sq::gui::layout_class_for(dp.width, dp.height));
}

/// The message, always `message_lines` tall, a longer one scrolling inside
/// (Jesse, 2026-12-28: "the widgets move afterwards, instead of staying
/// where my eyes and fingers are").
class SteadyMessage final : public sq::gui::Widget {
public:
    explicit SteadyMessage(std::unique_ptr<sq::gui::SelectableText> text) {
        auto scroll = std::make_unique<sq::gui::ScrollPane>();
        static_cast<void>(scroll->set_content(std::move(text)));
        scroll_ = &static_cast<sq::gui::ScrollPane&>(add_actor(std::move(scroll)));
    }
    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override {
        const float line = std::max(
            1.0F, painter.measure_text("M", skin.label_style("default").font.get()).height);
        return {0.0F, line * static_cast<float>(message_lines)};
    }
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override {
        scroll_->set_bounds(0.0F, 0.0F, width(), height());
        scroll_->validate_layout(painter, skin);
    }

private:
    sq::gui::ScrollPane* scroll_ = nullptr;
};

/// Ids in the menus past the commands': the screens, by their place in the flow.
constexpr std::uint32_t first_file = 1000;

[[nodiscard]] constexpr std::uint32_t id_of(EditorView::Command command) noexcept {
    return static_cast<std::uint32_t>(command);
}

/// A type as a person says it: "check box".
[[nodiscard]] std::string type_words(NodeType type) {
    std::string words(sq::gui::node_type_name(type));
    std::ranges::replace(words, '_', ' ');
    return words;
}

[[nodiscard]] std::string first_line(std::string_view text) {
    return std::string(text.substr(0, text.find('\n')));
}

[[nodiscard]] std::string number_words(double v) {
    return v == std::floor(v) ? std::to_string(static_cast<long long>(v)) : std::format("{}", v);
}

[[nodiscard]] constexpr std::string_view align_word(sq::gui::Alignment a) noexcept {
    return a == sq::gui::Alignment::start ? "start"
           : a == sq::gui::Alignment::end ? "end"
                                          : "center";
}

[[nodiscard]] constexpr std::string_view sizing_word(sqgui::Sizing s) noexcept {
    return s == sqgui::Sizing::hug ? "hug" : s == sqgui::Sizing::fill ? "fill" : "grow";
}

/// A line's items, "One, Two": each trimmed, none empty.
[[nodiscard]] std::vector<std::string> items_of(std::string_view line) {
    std::vector<std::string> items;
    while (!line.empty()) {
        const std::size_t comma = std::min(line.find(','), line.size());
        std::string_view item = line.substr(0, comma);
        while (!item.empty() && item.front() == ' ') {
            item.remove_prefix(1);
        }
        while (!item.empty() && item.back() == ' ') {
            item.remove_suffix(1);
        }
        if (!item.empty()) {
            items.emplace_back(item);
        }
        line.remove_prefix(std::min(comma + 1, line.size()));
    }
    return items;
}

}  // namespace

// ---- where the choice is ------------------------------------------------------------------------

class EditorView::Crumbs final : public sq::gui::Widget {
public:
    using Chosen = void (*)(void* context, const std::string& path);
    Crumbs(Chosen chosen, void* context) noexcept : chosen_(chosen), context_(context) {}

    struct Step {
        std::string path;
        std::string words;
    };
    void set_steps(std::vector<Step> steps) {
        steps_ = std::move(steps);
        invalidate_layout();
    }
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override {
        // The last steps that fit, from the left; the rest behind a "…".
        const sq::gui::FontResource* font = skin.label_style("default").font.get();
        places_.assign(steps_.size(), {0.0F, 0.0F});
        between_ = painter.measure_text(separator, font).width;
        float total = 0.0F;
        std::vector<float> wide(steps_.size());
        for (std::size_t i = 0; i < steps_.size(); ++i) {
            wide[i] = painter.measure_text(steps_[i].words, font).width;
            total += wide[i] + (i > 0 ? between_ : 0.0F);
        }
        first_ = 0;
        while (first_ + 1 < steps_.size() && total > width()) {
            total -= wide[first_] + between_;
            ++first_;
        }
        float x = 0.0F;
        for (std::size_t i = first_; i < steps_.size(); ++i) {
            places_[i] = {x, wide[i]};
            x += wide[i] + between_;
        }
    }
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x,
               float y) const override {
        const sq::gui::LabelStyle& style = skin.label_style("default");
        const float tall = painter.measure_text("M", style.font.get()).height;
        const float top = y + ((height() - tall) * 0.5F);
        painter.push_clip({x, y, width(), height()});
        for (std::size_t i = first_; i < steps_.size() && i < places_.size(); ++i) {
            const bool last = i + 1 == steps_.size();
            painter.draw_text(
                steps_[i].words, x + places_[i].first, top, style.font.get(),
                last ? style.text.value_or(skin.text) : style.muted_text.value_or(skin.muted_text));
            if (!last) {
                painter.draw_text(separator, x + places_[i].first + places_[i].second, top,
                                  style.font.get(), style.muted_text.value_or(skin.muted_text));
            }
        }
        painter.pop_clip();
    }
    bool pointer_event(const sq::gui::PointerEvent& event) override {
        if (event.action != sq::gui::PointerAction::up) {
            return true;
        }
        for (std::size_t i = first_; i < places_.size(); ++i) {
            const auto [at, wide] = places_[i];
            if (event.x >= at - (between_ * 0.5F) && event.x < at + wide + (between_ * 0.5F)) {
                const std::string path = steps_[i].path;
                chosen_(context_, path);
                break;
            }
        }
        return true;
    }

private:
    static constexpr std::string_view separator = "  \u203a  ";
    Chosen chosen_;
    void* context_;
    std::vector<Step> steps_;
    std::vector<std::pair<float, float>> places_;
    std::size_t first_ = 0;
    float between_ = 0.0F;
};

// ---- the parts ----------------------------------------------------------------------------------

EditorView::EditorView(sq::Stage& stage)
    : stage_(stage),
      drawers_(stage),
      workspace_(asked_editor_workspace()),
      desk_(LayoutDesk::on(workspace_)),
      book_(desk_.book()) {
    // Answers from before this screen are no one's; the first after is its own.
    const auto from_now = [&](const sq::messaging::SnapshotKey& key, std::uint64_t& at,
                              bool& have) {
        if (const auto shot = stage_.telegraph().snapshot(key)) {
            at = shot->sequence;
            have = true;
        }
    };
    from_now(addresses::edited, edited_sequence_, have_edited_);
    from_now(addresses::described, described_sequence_, have_described_);
    from_now(addresses::saved, saved_sequence_, have_saved_);

    desk_.keep_undo(undo_kept());
    build_bar();
    auto outline_pane = std::make_unique<sq::gui::ScrollPane>();
    Outline::Hooks hooks;
    hooks.context = this;
    hooks.choose = [](void* self, const std::string& path) {
        static_cast<EditorView*>(self)->choose(path);
    };
    hooks.open = [](void* self, const std::string& path) {
        if (!sqgui::is_row(path)) {
            static_cast<EditorView*>(self)->run(Command::edit_words);
        }
    };
    hooks.menu = [](void* self, const std::string& /*path*/, float x, float y) {
        auto& view = *static_cast<EditorView*>(self);
        view.open_menu(view.choice_menu(), x, y);
    };
    hooks.add = [](void* self, const DropSpot& at) {
        static_cast<EditorView*>(self)->open_add(at);
    };
    hooks.drop = [](void* self, const std::string& path, const DropSpot& to) {
        auto& view = *static_cast<EditorView*>(self);
        static_cast<void>(
            view.apply(sqgui::move_to(view.desk_.text(view.file_), path, to.path, to.where)));
    };
    hooks.missed = [](void* self) {
        static_cast<EditorView*>(self)->say("not moved: let go where a line shows");
    };
    auto outline = std::make_unique<Outline>(hooks);
    outline_ = outline.get();
    static_cast<void>(outline_pane->set_content(std::move(outline)));
    outline_pane_ = &static_cast<sq::gui::ScrollPane&>(add_actor(std::move(outline_pane)));
    outline_->set_pane(outline_pane_);

    // The canvas: the preview, the pads, the file's problems, the three sizes.
    auto canvas = std::make_unique<Canvas>(*this);
    view_ = &static_cast<LayoutView&>(canvas->add_actor(std::make_unique<LayoutView>()));
    camera_ =
        &static_cast<sq::gui::Joystick&>(canvas->add_actor(std::make_unique<sq::gui::Joystick>()));
    pad_ =
        &static_cast<sq::gui::TrackPad&>(canvas->add_actor(std::make_unique<sq::gui::TrackPad>()));
    const auto toggle = [&](std::string_view icon, CameraMode mode) {
        auto button = std::make_unique<sq::gui::ToggleButton>();
        if (sq::gui::DrawablePtr drawn = icon_for(&stage_, icon)) {
            button->set_icon(std::move(drawn));
        } else {
            button->set_text(mode == CameraMode::locked ? "Lock" : "Zoom");
        }
        button->set_on_change([this, mode](bool on) {
            if (on != (camera_mode_ == mode)) {
                set_camera_mode(on ? mode : CameraMode::pan);
            }
        });
        return &static_cast<sq::gui::ToggleButton&>(canvas->add_actor(std::move(button)));
    };
    lock_button_ = toggle("md-lock", CameraMode::locked);
    zoom_button_ = toggle("md-magnify_plus", CameraMode::zoom);
    auto problems = std::make_unique<sq::gui::MarginContainer>();
    problems->set_touchable(false);
    problems_ = &static_cast<sq::gui::MarginContainer&>(canvas->add_actor(std::move(problems)));
    for (std::size_t k = 0; k < size_views_.size(); ++k) {
        auto size = std::make_unique<LayoutView>();
        show_screen(*size, class_sizes[k]);
        size->set_preview(true);
        size->set_visible(false);
        size_views_[k] = &static_cast<LayoutView&>(canvas->add_actor(std::move(size)));
        auto label = std::make_unique<sq::gui::Label>(std::string(class_names[k]));
        label->set_muted(true);
        label->set_touchable(false);
        label->set_visible(false);
        size_labels_[k] = &static_cast<sq::gui::Label&>(canvas->add_actor(std::move(label)));
    }
    canvas_ = &static_cast<Canvas&>(add_actor(std::move(canvas)));
    view_->set_hold_to_grab(true);
    view_->set_on_select(&EditorView::view_selected, this);
    view_->set_on_grab(&EditorView::view_grabbed, this);
    view_->set_on_press(&EditorView::view_pressed, this);
    view_->set_on_open(&EditorView::view_opened, this);
    show_screen(*view_, portrait);
    camera_->set_on_held(&EditorView::held, this);
    camera_->set_dead_zone(pad_dead_zone());
    pad_->set_on_move(&EditorView::moved, this);
    pad_->set_on_tap(&EditorView::tapped, this);

    build_commands();
    Inspector::Hooks changed;
    changed.context = this;
    changed.changed = &EditorView::property_changed;
    changed.pick_icon = &EditorView::icon_asked;
    inspector_ = &static_cast<Inspector&>(add_actor(std::make_unique<Inspector>(changed)));
    auto message = message_text(stage_);
    message_label_ = message.get();
    message_box_ = &static_cast<sq::gui::Widget&>(
        add_actor(std::make_unique<SteadyMessage>(std::move(message))));

    overlay_ = &static_cast<Overlay&>(add_actor(std::make_unique<Overlay>(*this)));
    drawers_.set(screen_items(stage_), make_tabs());
    drawers_.attach(*this);  // over this screen, behind their tags
    if (sq::gui::Drawer* right = drawers_.right()) {
        right->set_on_change(&EditorView::drawer_changed, this);
        right->set_tag_position(0.0F);  // in the bar, over nothing that is touched
    }
    for (std::size_t i = 0; i < child_count(); ++i) {
        if (auto* drawer = sq::gui::actor_cast<sq::gui::Drawer>(child_at(i))) {
            drawer->set_tag_position(0.0F);
        }
    }
    stage_.take_back(&EditorView::took_back, this);

    palette_ = read_palette(workspace_);
    // Where it was left, when it was (another look, a turn, Code and back).
    const std::string chosen = desk_.selected;
    const std::optional<std::size_t> was = book_.index_of(desk_.open_name);
    open(was.value_or(book_.flow().empty() ? 0 : book_.flow().front()));
    if (was) {
        show_again(chosen);
    }
    say_unread();
}

EditorView::~EditorView() {
    stage_.take_back(nullptr, nullptr);
    save_layouts();
}

sq::gui::Button* EditorView::icon_button(std::string_view icon, std::string_view words,
                                         Command command) {
    auto button = std::make_unique<sq::gui::Button>("", [this, command] { run(command); });
    if (sq::gui::DrawablePtr drawn = icon_for(&stage_, icon)) {
        button->set_icon(std::move(drawn));
    } else {
        button->set_text(std::string(words));
        button->set_shrink_text(true);
    }
    button->set_tooltip(std::string(words));
    return button.release();
}

void EditorView::build_bar() {
    const auto put = [this](sq::gui::Button* button) {
        return &static_cast<sq::gui::Button&>(add_actor(std::unique_ptr<sq::gui::Button>(button)));
    };
    auto screen = std::make_unique<sq::gui::Button>("", [this] { ask_screen(); });
    screen->set_shrink_text(true);
    if (sq::gui::DrawablePtr down = icon_for(&stage_, "md-chevron_down")) {
        screen->set_icon(std::move(down));
    }
    screen->set_tooltip("The screens and panes");
    screen_ = &static_cast<sq::gui::Button&>(add_actor(std::move(screen)));
    crumbs_ = &static_cast<Crumbs&>(add_actor(std::make_unique<Crumbs>(
        [](void* self, const std::string& path) { static_cast<EditorView*>(self)->choose(path); },
        this)));
    undo_ = put(icon_button("md-undo", "Undo", Command::undo));
    redo_ = put(icon_button("md-redo", "Redo", Command::redo));
    const auto toggle = [this](std::string_view icon, std::string_view words, auto changed) {
        auto button = std::make_unique<sq::gui::ToggleButton>();
        if (sq::gui::DrawablePtr drawn = icon_for(&stage_, icon)) {
            button->set_icon(std::move(drawn));
        } else {
            button->set_text(std::string(words));
            button->set_shrink_text(true);
        }
        button->set_tooltip(std::string(words));
        button->set_on_change(changed);
        return &static_cast<sq::gui::ToggleButton&>(add_actor(std::move(button)));
    };
    blueprint_button_ = toggle("md-grid", "Show every cell", [this](bool on) {
        if (view_->blueprint() != on) {
            run(Command::blueprint);
        }
    });
    fit_button_ =
        toggle("md-fit_to_page_outline", "The whole screen, or its width", [this](bool on) {
            if (whole_ != on) {
                run(Command::fit);
            }
        });
    preview_button_ = toggle("md-play", "As the app shows it", [this](bool on) {
        if (preview_ != on) {
            run(Command::preview);
        }
    });
    auto more = std::make_unique<sq::gui::Button>("", [this] { ask_more(); });
    if (sq::gui::DrawablePtr dots = icon_for(&stage_, "md-dots_vertical")) {
        more->set_icon(std::move(dots));
    } else {
        more->set_text("...");
    }
    more->set_tooltip("More");
    more_ = &static_cast<sq::gui::Button&>(add_actor(std::move(more)));

    // Upright, the outline and the inspector take turns in one place.
    tabs_group_ = std::make_unique<sq::gui::ButtonGroup>(1, 1);
    const auto tab = [this](std::string words, bool on) {
        auto button = std::make_unique<sq::gui::ToggleButton>(std::move(words), on);
        button->set_on_change([this](bool) { invalidate_layout(); });
        tabs_group_->add(*button);
        return &static_cast<sq::gui::ToggleButton&>(add_actor(std::move(button)));
    };
    rows_tab_ = tab("Rows", true);
    about_tab_ = tab("Properties", false);
}

void EditorView::build_commands() {
    const auto put = [&](std::unique_ptr<sq::gui::Button> button, Command command) {
        command_buttons_.emplace_back(command, button.get());
        add_actor(std::move(button));
    };
    auto add = std::make_unique<sq::gui::Button>("Add", [this] { run(Command::add); });
    if (sq::gui::DrawablePtr plus = icon_for(&stage_, "md-plus")) {
        add->set_icon(std::move(plus));
    }
    put(std::move(add), Command::add);
    struct Entry {
        Command command;
        std::string_view icon;
        std::string_view words;
    };
    constexpr std::array<Entry, 9> entries{{
        {Command::left, "md-arrow_left", "Move left"},
        {Command::right, "md-arrow_right", "Move right"},
        {Command::up, "md-arrow_up", "Move up"},
        {Command::down, "md-arrow_down", "Move down"},
        {Command::duplicate, "md-content_duplicate", "Duplicate"},
        {Command::wrap, "md-group", "Wrap in..."},
        {Command::unwrap, "md-ungroup", "Unwrap"},
        {Command::column, "md-table_column", "Column..."},
        {Command::remove, "md-delete", "Delete"},
    }};
    for (const Entry& e : entries) {
        put(std::unique_ptr<sq::gui::Button>(icon_button(e.icon, e.words, e.command)), e.command);
    }
}

sq::gui::Button* EditorView::button_of(Command command) const noexcept {
    if (command == Command::undo || command == Command::redo) {
        return command == Command::undo ? undo_ : redo_;
    }
    for (const auto& [which, button] : command_buttons_) {
        if (which == command) {
            return button;
        }
    }
    return nullptr;
}

sq::gui::Size EditorView::preferred_size(sq::gui::Painter& /*painter*/,
                                         const sq::gui::Skin& /*skin*/) const {
    return {320.0F, 480.0F};  // it grows to fill the screen
}

namespace {

void put_at(sq::gui::Widget& widget, const Rectangle& at, sq::gui::Painter& painter,
            const sq::gui::Skin& skin) {
    widget.set_bounds(at.x, at.y, std::max(0.0F, at.width), std::max(0.0F, at.height));
    widget.invalidate_layout();
    widget.validate_layout(painter, skin);
}

}  // namespace

void EditorView::place_wide(sq::gui::Painter& painter, const sq::gui::Skin& skin, float room) {
    // Every edge from the window's size alone: nothing said or chosen moves one.
    const float right = std::clamp(room * 0.32F, 240.0F, 380.0F);
    const float left = std::clamp(room * 0.27F, 180.0F, 340.0F);
    const float about = room - margin - right;
    // The bar: the tags of the drawers at its ends.
    const float tag = 40.0F;
    float x = tag;
    const float tall = bar_height - 4.0F;
    put_at(*screen_, {x, 2.0F, 128.0F, tall}, painter, skin);
    x += 128.0F + (gap * 2.0F);
    float end = room - tag;
    for (sq::gui::Button* button :
         {more_, static_cast<sq::gui::Button*>(preview_button_),
          static_cast<sq::gui::Button*>(fit_button_),
          static_cast<sq::gui::Button*>(blueprint_button_), redo_, undo_}) {
        button->set_visible(true);
        end -= button_side + 2.0F;
        put_at(*button, {end, 2.0F, button_side, tall}, painter, skin);
    }
    put_at(*crumbs_, {x, 2.0F, end - gap - x, tall}, painter, skin);
    rows_tab_->set_visible(false);
    about_tab_->set_visible(false);
    outline_pane_->set_visible(true);
    inspector_->set_visible(true);
    const float top = bar_height + 2.0F;
    const float commands = bar_height;
    const float bottom = height() - commands - 2.0F;
    put_at(*outline_pane_, {margin, top, left, bottom - gap - top}, painter, skin);
    put_at(*canvas_,
           {margin + left + gap, top, about - gap - (margin + left + gap), bottom - gap - top},
           painter, skin);
    place_commands(painter, skin, {margin, bottom, about - gap - margin, commands});
    const float says = message_box_->preferred_size(painter, skin).height;
    put_at(*message_box_, {about, height() - says - gap, right, says}, painter, skin);
    put_at(*inspector_, {about, top, right, height() - says - (gap * 2.0F) - top}, painter, skin);
}

void EditorView::place_commands(sq::gui::Painter& painter, const sq::gui::Skin& skin,
                                Rectangle at) {
    commands_at_ = at;
    // All in sight, never scrolled: as wide as a finger likes, less where the
    // room is short. Delete is by itself, at the end.
    constexpr float between = 2.0F;
    constexpr float comfortable = 56.0F;
    sq::gui::Button& add = *command_buttons_.front().second;
    const float word = add.preferred_size(painter, skin).width;
    const auto others = static_cast<float>(command_buttons_.size() - 1);
    const float each =
        std::min(comfortable, (at.width - word - (between * others) - (gap * 2.0F)) / others);
    put_at(add, {at.x, at.y, word, at.height}, painter, skin);
    float x = at.x + word + gap;
    for (std::size_t i = 1; i + 1 < command_buttons_.size(); ++i) {
        put_at(*command_buttons_[i].second, {x, at.y, each, at.height}, painter, skin);
        x += each + between;
    }
    put_at(*command_buttons_.back().second, {at.x + at.width - each, at.y, each, at.height},
           painter, skin);
}

void EditorView::place_upright(sq::gui::Painter& painter, const sq::gui::Skin& skin, float room) {
    const float tag = 40.0F;
    const float tall = bar_height - 4.0F;
    float end = room - tag;
    blueprint_button_->set_visible(false);  // in More, here
    fit_button_->set_visible(false);
    for (sq::gui::Button* button :
         {more_, static_cast<sq::gui::Button*>(preview_button_), redo_, undo_}) {
        end -= button_side + 2.0F;
        put_at(*button, {end, 2.0F, button_side, tall}, painter, skin);
    }
    put_at(*screen_, {tag, 2.0F, end - gap - tag, tall}, painter, skin);
    float y = bar_height;
    const float wide = room - (margin * 2.0F);
    put_at(*crumbs_, {tag, y, room - (tag * 2.0F), 32.0F}, painter, skin);
    y += 32.0F + gap;
    // What is typed in at the top, the preview under it: a phone's keyboard has
    // the bottom, and nothing moves out of its way.
    rows_tab_->set_visible(true);
    about_tab_->set_visible(true);
    const float half = (wide - gap) * 0.5F;
    put_at(*rows_tab_, {margin, y, half, bar_height - 4.0F}, painter, skin);
    put_at(*about_tab_, {margin + half + gap, y, half, bar_height - 4.0F}, painter, skin);
    y += bar_height;
    const float says = message_box_->preferred_size(painter, skin).height;
    const float rest = height() - y - says - bar_height - (gap * 4.0F);
    const Rectangle shared{margin, y, wide, rest * 0.42F};
    outline_pane_->set_visible(rows_tab_->checked());
    inspector_->set_visible(!rows_tab_->checked());
    put_at(*outline_pane_, shared, painter, skin);
    put_at(*inspector_, shared, painter, skin);
    y += shared.height + gap;
    put_at(*message_box_, {margin, y, wide, says}, painter, skin);
    y += says + gap;
    put_at(*canvas_, {margin, y, wide, rest * 0.58F}, painter, skin);
    y += (rest * 0.58F) + gap;
    place_commands(painter, skin, {margin, y, wide, bar_height});
}

void EditorView::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    skin_ = &skin;
    {
        // The screen as the app's own is, whatever look it has, on a ground a
        // little darker; what is chosen in the skin's accent.
        const auto darker = [](sq::graphics::Color c) {
            constexpr float share = 0.82F;
            return sq::graphics::Color{.red = c.red * share,
                                       .green = c.green * share,
                                       .blue = c.blue * share,
                                       .alpha = 1.0F};
        };
        LayoutView::Colors colors;
        colors.screen = stage_.look().screen;
        colors.preview_screen = colors.screen;
        colors.backdrop = darker(colors.screen);
        colors.outline = skin.accent;
        colors.pointer = skin.accent;
        colors.cell = skin.muted_text;
        // An empty cell: seen, and no more than that.
        colors.space = skin.muted_text;
        colors.space.alpha = 0.10F;
        colors.space_alt = skin.muted_text;
        colors.space_alt.alpha = 0.04F;
        for (LayoutView* size : size_views_) {
            size->set_colors(colors);
        }
        view_->set_colors(colors);
    }
    sq::gui::LayoutHooks hooks;
    hooks.icon = &icon_for;  // the layout's icons, as the app draws them
    hooks.context = &stage_;
    if (std::exchange(show_pending_, false)) {
        if (layout_) {
            const LayoutView::Camera camera = view_->camera();
            static_cast<void>(view_->show(*layout_, skin, hooks));
            view_->set_camera(camera);
            view_->select(node_at_path(path_).value_or(LayoutView::none));
        } else {
            view_->clear_layout();
        }
        show_problems();
        audit_pending_ = true;
    }
    if (std::exchange(sizes_pending_, false)) {
        for (LayoutView* size : size_views_) {
            if (layout_) {
                static_cast<void>(size->show(*layout_, skin, hooks));
            } else {
                size->clear_layout();
            }
        }
    }
    drawers_.place(width(), height(), painter, skin);
    float room = width();
    if (sq::gui::Drawer* right = drawers_.right()) {
        // Beside the work on a tablet: where there is room both ways.
        const bool tablet = sq::gui::layout_class_of(*this).height != sq::gui::HeightClass::compact;
        if (right->pin_from().has_value() != tablet) {
            right->set_pin_from(tablet ? std::optional(sq::gui::WidthClass::expanded)
                                       : std::nullopt);
            if (!tablet) {
                right->set_pinned(false);
            }
        }
        if (right->pinned()) {
            room = std::max(0.0F, right->panel_bounds().x);
        }
    }
    if (wide()) {
        place_wide(painter, skin, room);
    } else {
        place_upright(painter, skin, room);
    }
    if (std::exchange(audit_pending_, false)) {
        audit();
    }
    if (std::exchange(reveal_, false)) {
        if (const auto node = node_at_path(path_); node && !preview_) {
            view_->reveal(*node);
        }
        if (const auto r = outline_->bounds_of(path_)) {
            const float seen = outline_pane_->height();
            const float at = outline_pane_->scroll_y();
            if (r->y < at) {
                outline_pane_->set_scroll_y(r->y);
            } else if (r->y + r->height > at + seen) {
                outline_pane_->set_scroll_y(r->y + r->height - seen);
            }
        }
    }
    // Over the canvas alone: a widget over a button is what a held finger finds,
    // and a button's words would never show.
    overlay_->set_bounds(canvas_->x(), canvas_->y(), canvas_->width(), canvas_->height());
    sq::gui::Widget::layout(painter, skin);
}

void EditorView::paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
                       float stage_y) const {
    paint_background(painter, skin, {stage_x, stage_y, width(), height()});
}

void EditorView::act(double delta_seconds) {
    sq::gui::Widget::act(delta_seconds);
    if (const sq::preferences::Preferences* kept = sqterm::preferences();
        settings_seen_ != (kept != nullptr ? kept->generation() : 0)) {
        settings_seen_ = kept != nullptr ? kept->generation() : 0;
        pads_ = pads_wanted();
        desk_.keep_undo(undo_kept());
        pad_->set_speed(pad_pointer_speed());
        show_pads();
        invalidate_layout();
    }
    since_tap_ += delta_seconds;
    if (!keys_taken_) {
        if (sq::gui::Popups* ui = sq::gui::popups_of(*this)) {
            keys_taken_ = ui->focus(*this);
        }
    }
    if (pointer_grab_ && !pad_->touched()) {
        // The pad's finger lifted: what is dragged goes where the pointer is.
        pointer_grab_ = false;
        view_grabbed(this, LayoutView::GrabPhase::drop, view_->selected(), view_->pointer_x(),
                     view_->pointer_y());
    }
    const auto heard = [&](const sq::messaging::SnapshotKey& key, std::uint64_t& at, bool& have,
                           void (EditorView::*told)(std::string_view)) {
        if (const auto shot = stage_.telegraph().snapshot(key);
            shot && (!have || shot->sequence != at)) {
            at = shot->sequence;
            have = true;
            (this->*told)({reinterpret_cast<const char*>(shot->bytes.data()), shot->bytes.size()});
        }
    };
    heard(addresses::edited, edited_sequence_, have_edited_, &EditorView::edited);
    heard(addresses::described, described_sequence_, have_described_, &EditorView::described);
    heard(addresses::saved, saved_sequence_, have_saved_, &EditorView::saved);
    if (std::string address = take_editor_show(); !address.empty()) {
        show_address(address);
    }
    act_pads(delta_seconds);
    keep_camera();
    // What the choice and the edits changed, made again here: never from
    // inside a button's own tap.
    if (std::exchange(outline_dirty_, false)) {
        fill_outline();
    }
    if (std::exchange(inspector_dirty_, false)) {
        const bool typing = inspector_->typing();
        fill_inspector();
        if (typing && !inspector_->typing()) {
            keys_taken_ = false;  // the line with the keys is gone: they are its again
            request_frame();
        }
    }
    if (std::exchange(enabled_dirty_, false)) {
        show_enabled();
    }
    if (drawer_open()) {
        if (std::exchange(model_dirty_, false)) {
            show_model();
        }
        if (std::exchange(screens_dirty_, false)) {
            show_screens();
        }
    }
}

// ---- what is shown ------------------------------------------------------------------------------

void EditorView::say(std::string what, bool bad) {
    message_ = std::move(what);
    message_bad_ = bad;
    set_message(*message_label_, message_);
    message_label_->set_muted(!bad);
}

void EditorView::read_again() {
    inspector_->commit();
    desk_.read();
    palette_ = read_palette(workspace_);
    const std::string chosen = path_;
    const std::string name = desk_.open_name;
    open(book_.index_of(name).value_or(0));
    show_again(chosen);
    say_unread();
}

void EditorView::say_unread() {
    // A file that does not read is in no list: said, or it is only missing.
    const auto& problems = book_.read_problems();
    if (!problems.empty()) {
        std::string words = problems.front().where + ": " + problems.front().what;
        if (problems.size() > 1) {
            words += std::format("\n(and {} more)", problems.size() - 1);
        }
        say(std::move(words), true);
    }
}

void EditorView::open(std::size_t i) {
    file_ = book_.size() == 0 ? 0 : i % book_.size();
    const std::string name = book_.size() == 0 ? std::string() : book_.name(file_);
    refit_ = refit_ || name != desk_.open_name;
    desk_.open_name = name;
    screen_->set_text(name.empty() ? "No screens" : name);
    show_again({});
    outline_pane_->set_scroll_y(0.0F);
}

void EditorView::show_again(std::string choose) {
    layout_ = book_.size() == 0 ? std::nullopt : book_.compile(file_);
    paths_.clear();
    if (layout_) {
        paths_.reserve(layout_->nodes().size());
        for (std::size_t i = 0; i < layout_->nodes().size(); ++i) {
            paths_.push_back(layout_path(*layout_, i));
        }
    }
    // What is left of the way to it, when it is gone.
    const auto there = [&](const std::string& path) {
        return path.empty() || std::ranges::any_of(paths_, [&](const std::string& p) {
                   return p == path || (sqgui::is_row(path) && p.starts_with(path + "["));
               });
    };
    while (!there(choose)) {
        choose = sqgui::holder_of(choose);
    }
    path_ = std::move(choose);
    desk_.selected = path_;
    cell_ = sqgui::row_of(path_).has_value();
    show_pending_ = true;
    sizes_pending_ = sizes_;
    reveal_ = !path_.empty();
    outline_dirty_ = true;
    inspector_dirty_ = true;
    enabled_dirty_ = true;
    screens_dirty_ = true;
    model_dirty_ = true;
    invalidate_layout();
}

void EditorView::show_address(const std::string& address) {
    // The open file first, then the others in turn.
    const std::size_t was = file_;
    for (std::size_t k = 0; k < book_.size(); ++k) {
        const std::size_t i = (was + k) % book_.size();
        if (i != file_ || !layout_) {
            open(i);
        }
        if (const std::vector<std::size_t> users = users_of(address); !users.empty()) {
            choose(paths_[users.front()]);
            say(address + ": " + std::to_string(users.size()) + " widget" +
                (users.size() == 1 ? "" : "s") + " in " + book_.name(file_));
            return;
        }
    }
    if (file_ != was) {
        open(was);  // none binds it: back where it was
    }
    say("no widget binds " + address + " (Model lists the addresses)", true);
}

std::string EditorView::words_of(std::size_t node) const {
    const LayoutNode& n = layout_->nodes()[node];
    if (n.type == NodeType::space) {
        return {};
    }
    const std::string_view text = layout_->text(n.text);
    if (n.type == NodeType::custom) {
        return std::string(text.substr(text.rfind('.') + 1));  // hud.log: log
    }
    // What it shows is the value's, when it has one: its words are only until then.
    const std::string_view bind = layout_->text(n.bind_text);
    if (!bind.empty()) {
        return std::string(bind.substr(bind.rfind('.') + 1));
    }
    if (!text.empty() && n.type != NodeType::choice && n.type != NodeType::tabs) {
        return first_line(text);
    }
    if (const std::string_view icon = layout_->text(n.icon); !icon.empty()) {
        return std::string(icon.substr(icon.find('-') + 1));
    }
    // A container by the first thing in it: which of six tables it is.
    for (std::size_t in = node + 1; in <= node + n.inside; ++in) {
        const NodeType type = layout_->nodes()[in].type;
        if (type != NodeType::space && !sq::gui::holds_nodes(type)) {
            return words_of(in) + "...";
        }
    }
    return type_words(n.type);
}

sq::gui::DrawablePtr EditorView::icon_of(NodeType type) const {
    std::string_view name;
    switch (type) {
        case NodeType::image:
            name = "md-image_outline";
            break;
        case NodeType::list:
            name = "md-format_list_bulleted";
            break;
        case NodeType::custom:
            name = "md-puzzle_outline";
            break;
        case NodeType::stack:
            name = "md-layers_outline";
            break;
        case NodeType::tabs:
            name = "md-tab";
            break;
        case NodeType::drawer:
            name = "md-dock_left";
            break;
        default:
            for (const PaletteEntry& e : palette_.entries) {
                if (!e.hand_made && e.name == sq::gui::node_type_name(type)) {
                    name = e.icon;
                    break;
                }
            }
    }
    return name.empty() ? nullptr : icon_for(&stage_, name);
}

Outline::Item EditorView::tile(std::size_t node, std::uint8_t depth) const {
    const LayoutNode& n = layout_->nodes()[node];
    Outline::Item item;
    item.kind = Outline::Item::Kind::widget;
    item.path = paths_[node];
    item.words = words_of(node);
    item.empty = n.type == NodeType::space;
    item.icon = item.empty ? nullptr : icon_of(n.type);
    item.depth = depth;
    const auto now = view_->layout_class();
    for (const sq::gui::ClassRule& rule : layout_->rules()) {
        if (rule.node == node && now && rule.width == now->width &&
            rule.sets(sq::gui::RuleKey::hidden)) {
            item.hidden = rule.hidden;
        }
    }
    item.marked = std::ranges::any_of(
        findings_, [&](const sq::gui::AuditFinding& f) { return f.node == node; });
    return item;
}

void EditorView::outline_container(std::vector<Outline::Item>& out, std::size_t node,
                                   std::uint8_t depth) const {
    using Kind = Outline::Item::Kind;
    const Layout::Nodes nodes = layout_->nodes();
    const std::size_t first = node + 1;
    const std::size_t last = node + 1 + nodes[node].inside;
    if (nodes[node].type == NodeType::table) {
        outline_rows(out, paths_[node], first, last, depth);
        return;
    }
    out.push_back({Kind::group, paths_[node], {}, icon_of(nodes[node].type), depth});
    for (std::size_t n = first; n < last; n = n + 1 + nodes[n].inside) {
        out.push_back(tile(n, depth));
    }
    if (nodes[node].type == NodeType::flow || nodes[node].type == NodeType::stack) {
        out.push_back({Kind::add, paths_[node], "+", nullptr, depth});
    }
    for (std::size_t n = first; n < last; n = n + 1 + nodes[n].inside) {
        if (sq::gui::holds_nodes(nodes[n].type)) {
            outline_container(out, n, static_cast<std::uint8_t>(depth + 1));
        }
    }
}

void EditorView::outline_rows(std::vector<Outline::Item>& out, std::string_view table,
                              std::size_t first, std::size_t last, std::uint8_t depth) const {
    using Kind = Outline::Item::Kind;
    const Layout::Nodes nodes = layout_->nodes();
    const std::string rows = table.empty() ? "rows" : std::string(table) + ".rows";
    std::size_t row = 0;
    for (std::size_t n = first; n < last; ++row) {
        std::size_t end = n + 1 + nodes[n].inside;
        while (end < last && !nodes[end].new_row) {
            end = end + 1 + nodes[end].inside;
        }
        const std::string path = sqgui::path_of({rows, row});
        out.push_back({Kind::row, path, std::to_string(row + 1), nullptr, depth});
        for (std::size_t k = n; k < end; k = k + 1 + nodes[k].inside) {
            out.push_back(tile(k, depth));
        }
        out.push_back({Kind::add, path, "+", nullptr, depth});
        // What its containers hold, under it.
        for (std::size_t k = n; k < end; k = k + 1 + nodes[k].inside) {
            if (sq::gui::holds_nodes(nodes[k].type)) {
                outline_container(out, k, static_cast<std::uint8_t>(depth + 1));
            }
        }
        n = end;
    }
    const auto in = table.empty() ? std::nullopt : node_at_path(table);
    out.push_back({Kind::add_row, std::string(table),
                   in ? "+ Row in " + words_of(*in) : std::string("+ Row"), nullptr, depth});
}

void EditorView::fill_outline() {
    std::vector<Outline::Item> items;
    if (layout_) {
        outline_rows(items, {}, 0, layout_->nodes().size(), 0);
    }
    outline_->set_items(std::move(items));
    outline_->set_chosen(path_);
    outline_pane_->invalidate_layout();
    invalidate_layout();
}

void EditorView::show_problems() {
    // When the file did not read: why, in the build's words, a line each.
    auto lines = std::make_unique<sq::gui::Table>();
    const auto put = [&](std::string words) {
        auto label = std::make_unique<sq::gui::Label>(std::move(words));
        label->set_overflow(sq::gui::TextOverflow::wrap);
        lines->add(std::move(label)).fill_x().grow_x();
        lines->row();
    };
    if (!layout_) {
        if (book_.size() == 0 && book_.problems().empty()) {
            put("No screens yet. Add makes the first one, in sq/layouts/.");
        }
        for (const sq::gui::FileProblem& p : book_.problems()) {
            put(p.where + ": " + p.what);
        }
    }
    lines->add(std::make_unique<sq::gui::Space>()).grow_y();
    static_cast<void>(problems_->set_content(std::move(lines)));
}

void EditorView::audit() {
    std::vector<sq::gui::AuditFinding> found;
    if (layout_ && !preview_ && !sizes_) {
        std::vector<sq::gui::Widget*> widgets(layout_->nodes().size(), nullptr);
        for (std::size_t i = 0; i < widgets.size(); ++i) {
            widgets[i] = view_->widget_of(i);
        }
        found = sq::gui::audit(*layout_, widgets, *skin_, view_->design_size(),
                               view_->layout_class().value_or(sq::gui::layout_class_of(*view_)));
    } else if (layout_) {
        return;  // as it was: these views are not laid out to be edited
    }
    const auto same = [](const sq::gui::AuditFinding& a, const sq::gui::AuditFinding& b) {
        return a.node == b.node && a.what == b.what;
    };
    if (!std::ranges::equal(found, findings_, same)) {
        findings_ = std::move(found);
        outline_dirty_ = true;
        inspector_dirty_ = true;
        request_frame();
    }
}

// ---- choosing -----------------------------------------------------------------------------------

void EditorView::choose(std::string path) {
    inspector_->commit();  // a line typed belongs to what was chosen
    if (path != path_) {
        desk_.end_run(file_);
        path_ = std::move(path);
        desk_.selected = path_;
        cell_ = sqgui::row_of(path_).has_value();
        inspector_dirty_ = true;
        enabled_dirty_ = true;
        model_dirty_ = true;
    }
    view_->select(node_at_path(path_).value_or(LayoutView::none));
    outline_->set_chosen(path_);
    reveal_ = !path_.empty();
    invalidate_layout();
}

bool EditorView::choose_holder() {
    if (path_.empty()) {
        return false;
    }
    choose(sqgui::holder_of(path_));
    return true;
}

bool EditorView::took_back(void* context) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    if (self.sizes_) {
        self.set_sizes(false);
        return true;
    }
    if (self.preview_) {
        self.set_preview(false);
        return true;
    }
    return self.choose_holder();
}

void EditorView::move_choice(sq::app::Key key) {
    if (!layout_ || paths_.empty()) {
        return;
    }
    if (path_.empty()) {
        choose(paths_.front());
        return;
    }
    // Along its list with left and right, from row to row with up and down.
    const bool back = key == sq::app::Key::left || key == sq::app::Key::up;
    const bool across = key == sq::app::Key::left || key == sq::app::Key::right;
    std::optional<sqgui::Place> at = sqgui::place_of(path_);
    const bool row = sqgui::is_row(path_);
    if (row && across) {
        if (!back) {
            choose(path_ + "[0]");
        }
        return;
    }
    const auto holder = sqgui::row_of(path_);
    const bool rows = holder && !across;
    if (rows) {
        at = holder;
    }
    if (!at || (back && at->index == 0)) {
        return;
    }
    at->index = back ? at->index - 1 : at->index + 1;
    const std::string to = sqgui::path_of(*at) + (rows ? "[0]" : "");
    if (node_at_path(to) || (row && node_at_path(to + "[0]"))) {
        choose(to);
    }
}

// ---- the inspector ------------------------------------------------------------------------------

std::vector<std::string> EditorView::addresses_for(NodeType type) const {
    std::vector<std::string> found;
    // Those it can set first, for a widget that edits its value.
    for (const bool sets : {true, false}) {
        for (const sq::gui::NameEntry& e : book_.schema().names) {
            const bool fits =
                e.verbs.has(sq::messaging::Verb::state) &&
                (type == NodeType::list ? !e.list.empty()
                                        : e.list.empty() && sq::gui::shows_type(type, e.type));
            if (fits && e.verbs.has(sq::messaging::Verb::set) == sets) {
                found.push_back(e.name);
            }
        }
    }
    return found;
}

std::vector<std::string> EditorView::taps() const {
    std::vector<std::string> found;
    for (const sq::gui::NameEntry& e : book_.schema().names) {
        if (e.verbs.has(sq::messaging::Verb::do_)) {
            found.push_back("do " + e.name);
        }
    }
    for (const sq::gui::LayoutTarget& t : book_.targets()) {
        if (book_.size() == 0 || t.name != book_.name(file_)) {
            found.push_back((t.kind == sq::gui::LayoutKind::pane ? "open " : "push ") + t.name);
        }
    }
    for (const std::string& name : book_.schema().screens) {
        found.push_back("push " + name);  // a C++ screen (squared's Settings, or the app's)
    }
    if (!std::ranges::contains(book_.schema().screens, "settings")) {
        found.emplace_back("push settings");  // added when it is chosen (property_changed)
    }
    found.emplace_back("back");
    if (book_.size() > 0 && book_.kind(file_) == sq::gui::LayoutKind::pane) {
        found.emplace_back("close");
    }
    found.emplace_back("quit");
    return found;
}

std::optional<std::size_t> EditorView::help_beside(std::size_t node) const {
    const Layout::Nodes nodes = layout_->nodes();
    const std::size_t next = node + 1 + nodes[node].inside;
    if (next < nodes.size() && nodes[next].type == NodeType::help && !nodes[next].new_row &&
        layout_parent(*layout_, next) == layout_parent(*layout_, node)) {
        return next;
    }
    return std::nullopt;
}

std::string EditorView::placement(std::size_t node) const {
    const auto row = sqgui::row_of(paths_[node]);
    const auto at = sqgui::place_of(paths_[node]);
    if (!row) {
        const auto parent = layout_parent(*layout_, node);
        const std::string in = parent ? type_words(layout_->nodes()[*parent].type) : "screen";
        return at ? std::format("Number {} in its {}", at->index + 1, in) : "All of its " + in;
    }
    const std::string cells = sqgui::path_of(*row);
    std::size_t count = 0;
    for (const std::string& p : paths_) {
        if (const auto other = sqgui::place_of(p); other && other->list == cells) {
            ++count;
        }
    }
    std::string says = std::format("Row {}, ", row->index + 1);
    says += count == 1 ? "alone in it" : std::format("{} of {}", at->index + 1, count);
    const std::string& text = desk_.text(file_);
    const auto x = sqgui::sizing_of(text, paths_[node], sqgui::Axis::x);
    const auto y = sqgui::sizing_of(text, paths_[node], sqgui::Axis::y);
    says += x == sqgui::Sizing::hug    ? ". As wide as it needs"
            : x == sqgui::Sizing::fill ? ". As wide as its column"
                                       : ". Takes the spare width";
    if (y != sqgui::Sizing::hug) {
        says += y == sqgui::Sizing::fill ? ", as tall as its row" : ", and the spare height";
    }
    const Rectangle r = view_->design_bounds_of(node);
    if (r.width > 0.0F) {
        says += std::format(". {} by {}", static_cast<int>(r.width), static_cast<int>(r.height));
    }
    return says + ".";
}

std::vector<Property> EditorView::screen_properties() const {
    std::vector<Property> all;
    const auto note = [&](std::string words, bool warns = false) {
        Property p;
        p.key = "note" + std::to_string(all.size());
        p.kind = Property::Kind::note;
        p.value = std::move(words);
        p.warns = warns;
        all.push_back(std::move(p));
    };
    if (book_.size() == 0) {
        note("Add makes the first one.");
        return all;
    }
    const bool pane = book_.kind(file_) == sq::gui::LayoutKind::pane;
    std::string kind = pane ? "A pane, opened over a screen." : "A screen.";
    if (book_.name(file_) == book_.landing()) {
        kind = "The screen the app starts at.";
    }
    note(kind + " Tap a widget to change it. Hold one, then drag it, to move it.");
    for (const sq::gui::AuditFinding& f : findings_) {
        note(f.what, true);
    }
    if (pane) {
        const sq::data::JsonValue& root = book_.root(file_);
        const auto word = [&](std::string_view key) -> std::string {
            const sq::data::JsonValue* v = root.find(key);
            if (v == nullptr) {
                return {};
            }
            if (const std::string* s = v->string_if()) {
                return *s;
            }
            if (const bool* b = v->boolean_if()) {
                return *b ? "true" : "";
            }
            return {};
        };
        Property place;
        place.key = "place";
        place.label = "Place";
        place.kind = Property::Kind::pick;
        place.options = {"", "left", "right", "top", "bottom"};
        place.shown = {"in the middle", "left", "right", "top", "bottom"};
        place.value = word("place") == "center" ? "" : word("place");
        all.push_back(std::move(place));
        Property title;
        title.key = "title";
        title.label = "Title";
        title.kind = Property::Kind::line;
        title.value = word("title");
        all.push_back(std::move(title));
        for (const auto& [key, label] :
             {std::pair{"modal", "Modal"}, std::pair{"close", "Close"}, std::pair{"fit", "Fit"}}) {
            Property flag;
            flag.key = key;
            flag.label = label;
            flag.kind = Property::Kind::segments;
            flag.options = {"", "true"};
            flag.shown = {"No", "Yes"};
            flag.value = word(key);
            all.push_back(std::move(flag));
        }
    }
    return all;
}

std::vector<Property> EditorView::row_properties() const {
    std::vector<Property> all;
    Property p;
    p.key = "note";
    p.kind = Property::Kind::note;
    std::size_t count = 0;
    for (const std::string& path : paths_) {
        if (const auto at = sqgui::place_of(path); at && at->list == path_) {
            ++count;
        }
    }
    p.value = std::format("{} widget{}. The commands act on all of the row.", count,
                          count == 1 ? "" : "s side by side");
    all.push_back(std::move(p));
    return all;
}

std::vector<Property> EditorView::widget_properties(std::size_t node) const {
    using Kind = Property::Kind;
    std::vector<Property> all;
    const LayoutNode& n = layout_->nodes()[node];
    const auto add = [&](std::string key, std::string label, Kind kind,
                         std::string_view value) -> Property& {
        Property p;
        p.key = std::move(key);
        p.label = std::move(label);
        p.kind = kind;
        p.value = std::string(value);
        all.push_back(std::move(p));
        return all.back();
    };
    const auto note = [&](std::string words, bool warns = false) {
        add("note" + std::to_string(all.size()), {}, Kind::note, words).warns = warns;
    };
    const auto bind = [&] {
        add("bind", "Shows", Kind::line, layout_->text(n.bind_text)).options =
            addresses_for(n.type);
    };
    const auto style = [&](std::vector<std::string> known) {
        const std::string now(layout_->text(n.style));
        known.insert(known.begin(), "");
        if (!std::ranges::contains(known, now)) {
            known.push_back(now);  // the app's own
        }
        Property& p = add("style", "Look", Kind::pick, now);
        p.shown = known;
        p.shown.front() = "plain";
        p.options = std::move(known);
    };
    const auto items = [&](std::string_view label) {
        std::string line(layout_->text(n.text));
        for (std::size_t at = line.find('\n'); at != std::string::npos; at = line.find('\n', at)) {
            line.replace(at, 1, ", ");
        }
        add("items", std::string(label), Kind::line, line);
    };
    switch (n.type) {
        case NodeType::label:
            add("text", "Words", Kind::words, layout_->text(n.text));
            bind();
            style({"warning", "danger"});
            break;
        case NodeType::check_box:
        case NodeType::text_field:
            add("text", "Words", Kind::words, layout_->text(n.text));
            bind();
            break;
        case NodeType::button: {
            add("text", "Words", Kind::words, layout_->text(n.text));
            add("tap", "Tap", Kind::line, layout_->text(n.tap)).options = taps();
            add("icon", "Icon", Kind::icon, layout_->text(n.icon));
            style({"accent", "warning", "danger", "plain"});
            // Its empty one is squared's default, and "plain" is a look of its own.
            all.back().shown.front() = "default";
            break;
        }
        case NodeType::slider:
        case NodeType::progress_bar:
        case NodeType::number_field: {
            bind();
            const std::span<const float> numbers = layout_->numbers();
            const float most = n.type == NodeType::number_field ? 100.0F : 1.0F;
            const auto number = [&](std::size_t which, float otherwise) {
                return number_words(n.has_numbers && std::size_t{n.numbers} + which < numbers.size()
                                        ? numbers[n.numbers + which]
                                        : otherwise);
            };
            const auto range = [&](std::string key, std::string label, std::string value) {
                Property& p = add(std::move(key), std::move(label), Kind::number, value);
                p.low = p.key == "step" ? 0.0 : -1e6;
                p.high = 1e6;
            };
            range("min", "Least", number(0, 0.0F));
            range("max", "Most", number(1, most));
            if (n.type != NodeType::progress_bar) {
                range("step", "Step", number(2, 0.0F));
            }
            break;
        }
        case NodeType::choice:
            items("Items");
            bind();
            break;
        case NodeType::tabs:
            items("Tabs");
            break;
        case NodeType::image:
            add("text", "Image", Kind::line, layout_->text(n.text));
            break;
        case NodeType::help:
            add("text", "Says", Kind::words, layout_->text(n.text));
            break;
        case NodeType::custom:
            add("name", "Name", Kind::line, layout_->text(n.text));
            break;
        case NodeType::list:
            bind();
            break;
        case NodeType::flow:
        case NodeType::separator: {
            Property& p = add("vertical", "Runs", Kind::segments, n.vertical ? "true" : "");
            p.options = {"", "true"};
            p.shown = {"Across", "Down"};
            break;
        }
        default:
            break;
    }
    if (sqgui::row_of(paths_[node])) {
        const std::string& text = desk_.text(file_);
        for (const auto& [key, label, axis] : {std::tuple{"width", "Width", sqgui::Axis::x},
                                               std::tuple{"height", "Height", sqgui::Axis::y}}) {
            Property& p = add(key, label, Kind::segments,
                              sizing_word(sqgui::sizing_of(text, paths_[node], axis)));
            p.options = {"hug", "fill", "grow"};
            p.shown = {"Hug", "Fill", "Grow"};
        }
        Property& across = add("across", "Across", Kind::segments, align_word(n.align_x));
        across.options = {"start", "center", "end"};
        across.shown = {"Left", "Mid", "Right"};
        Property& down = add("down", "Down", Kind::segments, align_word(n.align_y));
        down.options = {"start", "center", "end"};
        down.shown = {"Top", "Mid", "Bottom"};
        Property& pad = add("pad", "Space", Kind::number, number_words(std::max(n.pad, 0.0F)));
        pad.high = 200.0;
        pad.step = 1.0;
        Property& span =
            add("span", "Columns", Kind::number, std::to_string(std::max<int>(n.span, 1)));
        span.low = 1.0;
        span.high = 16.0;
        span.step = 1.0;
    }
    if (n.type != NodeType::space) {
        add("tooltip", "Tooltip", Kind::line, layout_->extra(node, sq::gui::NodeKey::tooltip));
        if (n.type != NodeType::help && sqgui::place_of(paths_[node])) {
            const auto marker = help_beside(node);
            add("help", "Help", Kind::line,
                marker ? layout_->text(layout_->nodes()[*marker].text) : std::string_view());
        }
    }
    // Last, so that no control is lower for them.
    for (const sq::gui::AuditFinding& f : findings_) {
        if (f.node == node) {
            note(f.what, true);
            break;
        }
    }
    note(placement(node));
    return all;
}

void EditorView::fill_inspector() {
    // The way to it, for the bar.
    std::vector<Crumbs::Step> way;
    for (std::string at = path_; !at.empty(); at = sqgui::holder_of(at)) {
        const auto node = node_at_path(at);
        std::string words;
        if (node) {
            const std::string own = words_of(*node);
            words = type_words(layout_->nodes()[*node].type);
            if (layout_->nodes()[*node].type == NodeType::space) {
                words = "empty cell";
            } else if (own != words) {
                words = own;
            }
        } else if (const auto row = sqgui::place_of(at)) {
            words = "Row " + std::to_string(row->index + 1);
        }
        way.insert(way.begin(), {at, std::move(words)});
    }
    way.insert(
        way.begin(),
        {{},
         book_.size() > 0 && book_.kind(file_) == sq::gui::LayoutKind::pane ? "Pane" : "Screen"});
    crumbs_->set_steps(std::move(way));

    const std::string file = book_.size() > 0 ? book_.name(file_) : std::string();
    if (const auto node = node_at_path(path_)) {
        const NodeType type = layout_->nodes()[*node].type;
        const std::string own = words_of(*node);
        std::string title = type == NodeType::space ? "empty cell" : type_words(type);
        if (own != title && !own.empty()) {
            title += " \"" + own + "\"";
        }
        inspector_->show(file + ":" + path_ + ":" + std::string(sq::gui::node_type_name(type)),
                         icon_of(type), std::move(title), widget_properties(*node));
    } else if (!path_.empty()) {
        const auto row = sqgui::place_of(path_);
        inspector_->show(file + ":" + path_, icon_for(&stage_, "md-table_row"),
                         "Row " + std::to_string(row ? row->index + 1 : 0), row_properties());
    } else {
        inspector_->show(file, icon_for(&stage_, "md-cellphone"),
                         file.empty() ? "No screens yet" : file, screen_properties());
    }
}

sqgui::Changed EditorView::property_edit(const std::string& path, const std::string& key,
                                         const std::string& value) const {
    const std::string& text = desk_.text(file_);
    const auto node = node_at_path(path);
    const auto set = [&](std::string_view which, std::string_view json) {
        return sqgui::set_key(text, path, which, json);
    };
    if (key == "width" || key == "height") {
        const auto sizing = value == "hug"    ? sqgui::Sizing::hug
                            : value == "fill" ? sqgui::Sizing::fill
                                              : sqgui::Sizing::grow;
        return sqgui::set_sizing(text, path, key == "width" ? sqgui::Axis::x : sqgui::Axis::y,
                                 sizing);
    }
    if (key == "across" || key == "down") {
        if (!node) {
            return std::unexpected("choose a widget first");
        }
        const LayoutNode& n = layout_->nodes()[*node];
        const std::string x(key == "across" ? std::string_view(value) : align_word(n.align_x));
        const std::string y(key == "down" ? std::string_view(value) : align_word(n.align_y));
        if (x == "center" && y == "center") {
            return set("align", "");
        }
        if (y == "center") {
            return set("align", sqgui::json_string(x));
        }
        return set("align", "[" + sqgui::json_string(x) + ", " + sqgui::json_string(y) + "]");
    }
    if (key == "pad" || key == "step") {
        return set(key, value == "0" ? std::string() : value);
    }
    if (key == "span") {
        return set(key, value == "1" ? std::string() : value);
    }
    if (key == "min" || key == "max") {
        return set(key, value);
    }
    if (key == "vertical" || key == "modal" || key == "close" || key == "fit") {
        return set(key, value);  // true, or nothing
    }
    if (key == "items") {
        const std::vector<std::string> items = items_of(value);
        if (items.empty()) {
            return std::unexpected("one or more, a comma between: Off, On");
        }
        std::string list = "[";
        for (const std::string& item : items) {
            list += (list.size() > 1 ? ", " : "") + sqgui::json_string(item);
        }
        return set(key, list + "]");
    }
    if (key == "help") {
        if (const auto marker = node ? help_beside(*node) : std::nullopt) {
            auto made = value.empty() ? sqgui::remove_at(text, paths_[*marker])
                                      : sqgui::set_key(text, paths_[*marker], "text",
                                                       sqgui::json_string(value));
            if (made) {
                made->select = path;
            }
            return made;
        }
        auto made =
            sqgui::insert_at(text, path, Where::after,
                             R"({"type": "help", "text": )" + sqgui::json_string(value) + "}");
        if (made) {
            made->select = path;
        }
        return made;
    }
    if (key == "text" && value.empty() && node &&
        layout_->nodes()[*node].type != NodeType::text_field) {
        return set(key, R"("")");  // no words yet: they are being typed
    }
    return set(key, value.empty() ? std::string() : sqgui::json_string(value));
}

void EditorView::property_changed(void* context, const std::string& key, const std::string& value,
                                  bool typing) {
    auto& self = *static_cast<EditorView*>(context);
    const std::string path = self.path_;
    if (key == "tap" && value == "push settings" &&
        !std::ranges::contains(self.book_.schema().screens, "settings")) {
        // squared's Settings screen is not in the app yet: added first.
        self.tap_after_ = path;
        self.say("adding squared's Settings screen to the app");
        self.ask_sqgui({"add", "settings"});
        return;
    }
    if (!self.apply(self.property_edit(path, key, value), typing ? path + "." + key : "")) {
        // A control that shows a choice goes back to what the file has; a
        // line keeps what was typed, to be put right.
        self.inspector_dirty_ = self.inspector_dirty_ || !self.inspector_->typing();
    } else if (!typing) {
        self.desk_.end_run(self.file_);
    }
}

// ---- editing ------------------------------------------------------------------------------------

bool EditorView::apply(sqgui::Changed made, std::string_view run) {
    if (book_.size() == 0) {
        return false;
    }
    const auto done = desk_.apply(file_, std::move(made), path_, run);
    if (!done) {
        say(done.error(), true);
        layout_ = book_.compile(file_);  // the refused text's tables, the old one's again
        return false;
    }
    show_again(done->select);
    say(done->did);
    save_layouts();
    return true;
}

void EditorView::turned(const std::optional<sqgui::History::Turn>& turn, bool back) {
    if (!turn) {
        say(back ? "nothing to undo" : "nothing to redo");
        return;
    }
    show_again(turn->select);
    say((back ? "Undone: " : "Again: ") + turn->did);
    save_layouts();
}

void EditorView::save_layouts() {
    if (desk_.save()) {
        static_cast<void>(stage_.telegraph().do_(addresses::save));
    }
}

void EditorView::saved(std::string_view json) {
    const auto parsed = sq::data::parse_json(json);
    if (!parsed.has_value()) {
        return;
    }
    const std::string mark = text_of(parsed->find("mark"));
    std::uint64_t written = 0;
    static_cast<void>(std::from_chars(mark.data(), mark.data() + mark.size(), written));
    std::uint64_t how = 2;
    if (const sq::data::JsonValue* h = parsed->find("how"); h != nullptr) {
        if (const std::uint64_t* n = h->unsigned_integer_if()) {
            how = *n;
        } else if (const std::int64_t* m = h->signed_integer_if()) {
            how = static_cast<std::uint64_t>(*m);
        }
    }
    const LayoutDesk::News news =
        desk_.saved(text_of(parsed->find("path")), static_cast<LayoutSaved::How>(how),
                    text_of(parsed->find("why")), written);
    if (news.said.empty()) {
        return;
    }
    if (news.reread == file_) {
        show_again(path_);
    }
    say(news.said, news.bad);
}

void EditorView::show_enabled() {
    const bool editing = layout_.has_value() && !preview_ && !sizes_;
    const auto node = node_at_path(path_);
    const bool chosen = editing && !path_.empty();
    const bool row = chosen && !node;
    const NodeType type = node ? layout_->nodes()[*node].type : NodeType::space;
    const auto enable = [](sq::gui::Button* button, bool on) {
        if (button != nullptr && button->enabled() != on) {
            button->set_enabled(on);
        }
    };
    for (const auto& [command, button] : command_buttons_) {
        bool on = chosen;
        switch (command) {
            case Command::add:
                on = editing || book_.size() == 0;
                break;
            case Command::left:
            case Command::right:
                on = chosen && !row;
                break;
            case Command::wrap:
                on = chosen && (row || sqgui::place_of(path_).has_value());
                break;
            case Command::unwrap:
                on = node && editing && sq::gui::holds_nodes(type);
                break;
            case Command::column:
                on = editing && cell_;
                break;
            default:
                break;
        }
        enable(button, on);
    }
    const bool any = book_.size() > 0 && editing;
    enable(undo_, any && desk_.history(file_).undoes() > 0);
    enable(redo_, any && desk_.history(file_).redoes() > 0);
}

// ---- adding -------------------------------------------------------------------------------------

void EditorView::open_add(DropSpot at) {
    sq::gui::Popups* popups = sq::gui::popups_of(*this);
    if (popups == nullptr || add_panel_ != nullptr || !layout_) {
        return;
    }
    inspector_->commit();
    using Place = AddPanel::Place;
    static constexpr std::array<Place, 5> beside{{{Where::before, "Before"},
                                                  {Where::after, "After"},
                                                  {Where::above, "Above"},
                                                  {Where::below, "Below"},
                                                  {Where::into, "Inside"}}};
    static constexpr std::array<Place, 3> of_row{
        {{Where::into, "At its end"}, {Where::above, "Above it"}, {Where::below, "Below it"}}};
    std::span<const Place> places;
    std::size_t chosen = 0;
    std::string target;
    const auto node = node_at_path(at.path);
    if (at.path.empty()) {
        target = "Add in a new row at the end";
    } else if (!node) {
        target = "Add to row " + std::to_string(sqgui::place_of(at.path)->index + 1);
        places = of_row;
    } else {
        const NodeType type = layout_->nodes()[*node].type;
        const std::string own = words_of(*node);
        const std::string words =
            type_words(type) + (own.empty() || own == type_words(type) ? "" : " \"" + own + "\"");
        if (type == NodeType::space) {
            target = "Add in the empty cell";
        } else if (at.where == Where::into) {
            target = "Add in a new row of the " + words;
            if (type != NodeType::table) {
                target = "Add at the end of the " + words;
            }
        } else {
            target = "Add beside " + words;
            // In a table's row, five places; in a flow, before and after.
            const bool holds =
                type == NodeType::table || type == NodeType::flow || type == NodeType::stack;
            if (sqgui::row_of(at.path)) {
                places = std::span(beside).first(holds ? 5 : 4);
            } else if (sqgui::place_of(at.path)) {
                places = std::span(beside).first(2);
            } else {
                at.where = Where::into;
            }
            chosen = 1;
        }
    }
    add_at_ = at;
    AddPanel::Hooks hooks;
    hooks.context = this;
    hooks.add = &EditorView::add_chosen;
    hooks.problems = &EditorView::add_problems;
    // Over the preview and the commands: the outline stays in sight, sideways.
    const Rectangle here = sq::gui::root_bounds(*this);
    const float x = wide() ? canvas_->x() : margin;
    const float right = wide() ? canvas_->x() + canvas_->width() : width() - margin;
    const float top = wide() ? canvas_->y() : bar_height;
    const float bottom = wide() ? commands_at_.y + commands_at_.height : height() - margin;
    const sq::gui::Size size{right - x, bottom - top};
    auto panel = std::make_unique<AddPanel>(stage_, palette_, std::move(target), places, chosen,
                                            hooks, size);
    add_panel_ = popups->open(*this, std::move(panel), {here.x + x, here.y + top, size.width, 0.0F},
                              sq::gui::PopupPlace::below, &EditorView::add_closed, this);
    popups_ = popups;
}

void EditorView::add_chosen(void* context, std::size_t entry, Where where) {
    auto& self = *static_cast<EditorView*>(context);
    if (self.add_panel_ != nullptr && self.popups_ != nullptr) {
        self.popups_->close(*self.add_panel_);  // after the tap: the Ui waits
    }
    if (entry < self.palette_.entries.size()) {
        static_cast<void>(
            self.apply(sqgui::insert_at(self.desk_.text(self.file_), self.add_at_.path, where,
                                        self.palette_.entries[entry].json)));
    }
}

void EditorView::add_problems(void* context) {
    auto& self = *static_cast<EditorView*>(context);
    if (self.add_panel_ != nullptr && self.popups_ != nullptr) {
        self.popups_->close(*self.add_panel_);
    }
    std::string words;
    for (const PaletteProblem& p : self.palette_.problems) {
        words += (words.empty() ? "" : "\n") + p.where + ": " + p.what;
    }
    self.say(std::move(words), true);
}

void EditorView::add_closed(void* context) noexcept {
    static_cast<EditorView*>(context)->add_panel_ = nullptr;
}

// ---- menus --------------------------------------------------------------------------------------

void EditorView::open_menu(std::unique_ptr<sq::gui::ContextMenu> menu, float x, float y) {
    if (menu != nullptr && menu->item_count() > 0) {
        menu->set_on_choose(&EditorView::menu_chosen, this);
        static_cast<void>(sq::gui::ContextMenu::open(std::move(menu), *this, x, y));
    }
}

void EditorView::open_menu_under(std::unique_ptr<sq::gui::ContextMenu> menu,
                                 sq::gui::Widget& button) {
    menu->set_on_choose(&EditorView::menu_chosen, this);
    static_cast<void>(sq::gui::ContextMenu::open(
        std::move(menu), *this, sq::gui::root_bounds(button), sq::gui::PopupPlace::below));
}

std::unique_ptr<sq::gui::ContextMenu> EditorView::choice_menu() {
    auto menu = std::make_unique<sq::gui::ContextMenu>();
    if (!layout_ || preview_ || sizes_) {
        return menu;
    }
    const auto node = node_at_path(path_);
    const auto add = [&](Command command, std::string_view words, sq::gui::MenuFlags flags = {}) {
        menu->add(id_of(command), words, {}, flags);
    };
    if (path_.empty()) {
        add(Command::add, "Add...");
        return menu;
    }
    const NodeType type = node ? layout_->nodes()[*node].type : NodeType::space;
    if (node && type != NodeType::space) {
        add(Command::edit_words, "Edit");
    }
    add(Command::add, "Add...");
    add(Command::duplicate, "Duplicate");
    if (!node || sqgui::place_of(path_)) {
        add(Command::wrap, "Wrap in...");
    }
    if (node && sq::gui::holds_nodes(type)) {
        add(Command::unwrap, "Unwrap");
    }
    if (cell_) {
        add(Command::column, "Column...");
        add(Command::choose_row, "Choose its row");
    }
    menu->add_separator();
    add(Command::remove, "Delete", {.danger = true});
    return menu;
}

void EditorView::ask_wrap(sq::gui::Widget* under) {
    auto menu = std::make_unique<sq::gui::ContextMenu>();
    menu->set_title("Wrap in");
    menu->add(id_of(Command::wrap_table), "A table", "rows and columns");
    menu->add(id_of(Command::wrap_flow), "A flow", "in a line that wraps");
    if (node_at_path(path_)) {
        menu->add(id_of(Command::wrap_scroll), "A scroll", "when it is tall");
        menu->add(id_of(Command::wrap_stack), "A stack", "one over another");
    }
    open_menu_under(std::move(menu), under != nullptr ? *under : *more_);
}

void EditorView::ask_column(sq::gui::Widget* under) {
    auto menu = std::make_unique<sq::gui::ContextMenu>();
    menu->set_title("Column");
    menu->add(id_of(Command::add_column), "Add one after it");
    menu->add(id_of(Command::remove_column), "Delete it", "with its widgets", {.danger = true});
    open_menu_under(std::move(menu), under != nullptr ? *under : *more_);
}

void EditorView::ask_screen() {
    inspector_->commit();
    auto menu = std::make_unique<sq::gui::ContextMenu>();
    menu_files_ = book_.flow();
    for (std::size_t k = 0; k < menu_files_.size(); ++k) {
        const std::size_t i = menu_files_[k];
        const std::string_view what = i == file_                                   ? "open"
                                      : book_.name(i) == book_.landing()           ? "the first"
                                      : book_.kind(i) == sq::gui::LayoutKind::pane ? "pane"
                                                                                   : "";
        menu->add(first_file + static_cast<std::uint32_t>(k), book_.name(i), what);
    }
    if (!menu_files_.empty()) {
        menu->add_separator();
    }
    menu->add(id_of(Command::new_layout), "New...");
    if (book_.size() > 0) {
        menu->add(id_of(Command::rename), "Rename...");
        menu->add(id_of(Command::landing), "Start the app here");
    }
    menu->add(id_of(Command::screens), "Screens and panes...");
    open_menu_under(std::move(menu), *screen_);
}

void EditorView::ask_more() {
    inspector_->commit();
    auto menu = std::make_unique<sq::gui::ContextMenu>();
    if (!wide()) {
        menu->add(id_of(Command::blueprint),
                  view_->blueprint() ? "Hide the cells" : "Show every cell");
        menu->add(id_of(Command::fit), whole_ ? "Its width" : "The whole screen");
    }
    menu->add(id_of(Command::turn), landscape_ ? "Upright screen" : "Screen on its side");
    menu->add(id_of(Command::sizes), sizes_ ? "One size" : "Three sizes");
    menu->add(id_of(Command::model), "Model: the addresses...");
    menu->add(id_of(Command::read_again), "Read the files again");
    open_menu_under(std::move(menu), *more_);
}

void EditorView::menu_chosen(void* context, std::uint32_t id) {
    auto& self = *static_cast<EditorView*>(context);
    if (id >= first_file) {
        if (id - first_file < self.menu_files_.size()) {
            self.open(self.menu_files_[id - first_file]);
        }
        return;
    }
    self.run(static_cast<Command>(id));
}

// ---- the commands -------------------------------------------------------------------------------

void EditorView::run(Command command) {
    if (command != Command::edit_words) {
        inspector_->commit();
    }
    desk_.end_run(file_);
    const bool looks = command >= Command::blueprint;
    if (command == Command::add && book_.size() == 0) {
        open_new();  // the first screen is what there is to add
        return;
    }
    if (!looks && book_.size() == 0) {
        say("no screen yet: New makes one", true);
        return;
    }
    if (!looks && (preview_ || sizes_)) {
        set_sizes(false);
        if (preview_) {
            set_preview(false);  // back to editing first
        }
    }
    const auto text = [&]() -> const std::string& { return desk_.text(file_); };
    const auto nudge = [&](sqgui::Direction to) {
        static_cast<void>(apply(sqgui::nudge(text(), path_, to)));
    };
    const auto wrap = [&](sqgui::Wrap in) {
        static_cast<void>(apply(sqgui::wrap(text(), path_, in)));
    };
    switch (command) {
        case Command::add: {
            const auto node = node_at_path(path_);
            const bool empty = node && layout_->nodes()[*node].type == NodeType::space;
            open_add({path_, path_.empty() || !node || empty ? Where::into : Where::after});
            return;
        }
        case Command::left:
            nudge(sqgui::Direction::left);
            return;
        case Command::right:
            nudge(sqgui::Direction::right);
            return;
        case Command::up:
            nudge(sqgui::Direction::up);
            return;
        case Command::down:
            nudge(sqgui::Direction::down);
            return;
        case Command::duplicate:
            static_cast<void>(apply(sqgui::duplicate(text(), path_)));
            return;
        case Command::wrap:
            ask_wrap(button_of(Command::wrap));
            return;
        case Command::wrap_table:
            wrap(sqgui::Wrap::table);
            return;
        case Command::wrap_flow:
            wrap(sqgui::Wrap::flow);
            return;
        case Command::wrap_scroll:
            wrap(sqgui::Wrap::scroll);
            return;
        case Command::wrap_stack:
            wrap(sqgui::Wrap::stack);
            return;
        case Command::unwrap:
            static_cast<void>(apply(sqgui::unwrap(text(), path_)));
            return;
        case Command::column:
            ask_column(button_of(Command::column));
            return;
        case Command::add_column:
            static_cast<void>(apply(sqgui::add_column(text(), path_, true)));
            return;
        case Command::remove_column:
            static_cast<void>(apply(sqgui::remove_column(text(), path_)));
            return;
        case Command::remove:
            static_cast<void>(apply(sqgui::remove_at(text(), path_)));
            return;
        case Command::edit_words:
            if (!wide() && !about_tab_->checked()) {
                about_tab_->set_checked(true);
            }
            if (std::exchange(inspector_dirty_, false)) {
                fill_inspector();  // it is of what was just chosen
            }
            static_cast<void>(inspector_->edit_words());
            return;
        case Command::choose_row:
            if (const auto row = sqgui::row_of(path_)) {
                choose(sqgui::path_of(*row));
            }
            return;
        case Command::undo:
            turned(desk_.undo(file_), true);
            return;
        case Command::redo:
            turned(desk_.redo(file_), false);
            return;
        case Command::blueprint:
            view_->set_blueprint(!view_->blueprint());
            blueprint_button_->set_checked(view_->blueprint());
            return;
        case Command::fit:
            whole_ = !whole_;
            fit_button_->set_checked(whole_);
            fit_view();
            request_frame();
            return;
        case Command::preview:
            set_preview(!preview_);
            return;
        case Command::sizes:
            set_sizes(!sizes_);
            return;
        case Command::turn:
            landscape_ = !landscape_;
            show_screen(*view_, landscape_ ? landscape : portrait);
            refit_ = true;
            audit_pending_ = true;
            outline_dirty_ = true;
            invalidate_layout();
            return;
        case Command::screens:
            open_tab(Tab::screens);
            return;
        case Command::model:
            model_card_.reset();
            if (book_.schema().names.empty()) {
                say("names.json has no addresses: the model has nothing to show", true);
                return;
            }
            open_tab(Tab::model);
            return;
        case Command::read_again:
            say("read again");
            read_again();
            return;
        case Command::new_layout:
            open_new();
            return;
        case Command::rename:
            open_rename();
            return;
        case Command::landing:
            make_landing();
            return;
    }
}

bool EditorView::key_text(std::string_view text, sq::app::KeyModifiers modifiers) {
    if (!modifiers.control || text.size() != 1) {
        return false;
    }
    const char key = static_cast<char>(std::tolower(static_cast<unsigned char>(text.front())));
    switch (key) {
        case 'z':
            run(modifiers.shift ? Command::redo : Command::undo);
            return true;
        case 'y':
            run(Command::redo);
            return true;
        case 'd':
            run(Command::duplicate);
            return true;
        case 'p':
            run(Command::preview);
            return true;
        default:
            return false;
    }
}

bool EditorView::key_down(sq::app::Key key, sq::app::KeyModifiers modifiers) {
    using sq::app::Key;
    switch (key) {
        case Key::f5:
            run(Command::preview);
            return true;
        case Key::left:
        case Key::right:
        case Key::up:
        case Key::down:
            if (modifiers.alt) {
                run(key == Key::left    ? Command::left
                    : key == Key::right ? Command::right
                    : key == Key::up    ? Command::up
                                        : Command::down);
            } else {
                move_choice(key);
            }
            return true;
        case Key::delete_key:
        case Key::backspace:
            if (path_.empty()) {
                return false;
            }
            run(Command::remove);
            return true;
        case Key::enter:
            run(Command::edit_words);
            return true;
        case Key::insert:
            run(Command::add);
            return true;
        // Escape is not here: Android's Back comes as one too, and then as
        // Back (took_back), which would be two steps for a press.
        default:
            return false;
    }
}

void EditorScreen::build(sq::gui::LayoutWriter& root) {
    root.add_custom("editor_view").grow();
}

std::unique_ptr<sq::gui::Widget> make_editor(sq::Stage& stage) {
    if (asked_editor_workspace().empty()) {
        bring_back_workspace(stage);
        set_editor_workspace(workspace_path());
    }
    return std::make_unique<EditorView>(stage);
}

}  // namespace sqide
