// sqIDE: the GUI editor's preview: what a finger does in it, where a dragged
// widget would go, and the chosen cell's handles (editor.cppm says what is
// here).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import std;
import sqgui.edit;
import sqgui.structure;

namespace sqide {

using sq::gui::Layout;
using sq::gui::LayoutView;
using sq::gui::NodeType;
using sq::gui::Rectangle;
using sqgui::Where;

namespace {

constexpr float gap = 6.0F;
/// A handle: how far its middle is from the widget's edge, its length along
/// the edge and its thickness, and how far around it a touch is on it.
constexpr float handle_away = 15.0F;
constexpr float handle_long = 28.0F;
constexpr float handle_thick = 10.0F;
constexpr float handle_reach = 24.0F;
/// How far a handle is dragged from one step to the next.
constexpr float handle_stride = 36.0F;

/// How a widget takes its cell, in sqgui::Sizing's order.
constexpr std::array<std::string_view, 3> sizing_words{"Hug", "Fill", "Grow"};

/// A finger's event, moved into a part's own units.
[[nodiscard]] sq::gui::PointerEvent inside_of(const sq::gui::Widget& part,
                                              sq::gui::PointerEvent event) noexcept {
    event.x -= part.x();
    event.y -= part.y();
    return event;
}

/// `path` is `of`, or in it.
[[nodiscard]] bool within(std::string_view path, std::string_view of) noexcept {
    return path.starts_with(of) &&
           (path.size() == of.size() || path[of.size()] == '.' || path[of.size()] == '[');
}

/// A handle's words at `step`: how wide (or tall) that is.
[[nodiscard]] std::string step_words(int step) {
    return step <= 2 ? std::string(sizing_words[static_cast<std::size_t>(std::max(step, 0))])
                     : std::to_string(step - 1) + " columns";
}

}  // namespace

// ---- where things are ---------------------------------------------------------------------------

Rectangle EditorView::view_rect() const noexcept {
    return {canvas_->x() + view_->x(), canvas_->y() + view_->y(), view_->width(), view_->height()};
}

std::optional<std::size_t> EditorView::node_at_path(std::string_view path) const noexcept {
    if (path.empty() || !layout_) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < paths_.size(); ++i) {
        if (paths_[i] == path) {
            return i;
        }
    }
    return std::nullopt;
}

Rectangle EditorView::rect_of(std::string_view path) const noexcept {
    if (const auto node = node_at_path(path)) {
        return view_->bounds_of(*node);
    }
    // A row: as wide as its table, as tall as its cells.
    float top = std::numeric_limits<float>::max();
    float bottom = std::numeric_limits<float>::lowest();
    std::size_t first = LayoutView::none;
    for (std::size_t i = 0; i < paths_.size(); ++i) {
        const std::string_view cell = paths_[i];
        if (cell.size() > path.size() + 1 && cell.starts_with(path) && cell[path.size()] == '[' &&
            cell.find(']', path.size()) == cell.size() - 1) {
            const Rectangle r = view_->bounds_of(i);
            if (r.width <= 0.0F && r.height <= 0.0F) {
                continue;  // hidden at this size
            }
            top = std::min(top, r.y);
            bottom = std::max(bottom, r.y + r.height);
            first = i;
        }
    }
    if (first == LayoutView::none || !layout_) {
        return {};
    }
    const auto table = sq::gui::layout_parent(*layout_, first);
    const LayoutView::Camera camera = view_->camera();
    const Rectangle across = table ? view_->bounds_of(*table)
                                   : Rectangle{-camera.x * camera.zoom, 0.0F,
                                               view_->design_size().width * camera.zoom, 0.0F};
    return {across.x, top, across.width, bottom - top};
}

std::optional<DropSpot> EditorView::spot_at(float x, float y, std::string_view from) const {
    const Rectangle preview = view_rect();
    if (!layout_ || !inside(preview, x, y)) {
        return std::nullopt;
    }
    const float vx = x - preview.x;
    const float vy = y - preview.y;
    const bool row = sqgui::is_row(from);
    const std::size_t node = view_->node_at(vx, vy);
    std::optional<DropSpot> to;
    if (node == LayoutView::none || node >= paths_.size()) {
        // Under the last row, on the screen: a new row there.
        const LayoutView::Camera camera = view_->camera();
        const float left = -camera.x * camera.zoom;
        const float width = view_->design_size().width * camera.zoom;
        std::size_t rows = 0;
        for (const std::string& path : paths_) {
            if (const auto at = sqgui::row_of(path); at && at->list == "rows") {
                rows = std::max(rows, at->index + 1);
            }
        }
        if (rows == 0 || vx < left || vx > left + width) {
            return std::nullopt;
        }
        const std::string last = sqgui::path_of({"rows", rows - 1});
        const Rectangle r = rect_of(last);
        if (vy > r.y + r.height) {
            to = DropSpot{last, Where::below};
        }
    } else {
        const std::string& path = paths_[node];
        const Rectangle r = view_->bounds_of(node);
        const float down = r.height > 0.0F ? (vy - r.y) / r.height : 0.5F;
        const float right = r.width > 0.0F ? (vx - r.x) / r.width : 0.5F;
        const auto holder = sqgui::row_of(path);
        const auto parent = sq::gui::layout_parent(*layout_, node);
        const bool runs_down = parent && layout_->nodes()[*parent].type == NodeType::flow &&
                               layout_->nodes()[*parent].vertical;
        if (row) {
            if (holder) {
                to = DropSpot{sqgui::path_of(*holder), down < 0.5F ? Where::above : Where::below};
            }
        } else if (layout_->nodes()[node].type == NodeType::space) {
            to = DropSpot{path, Where::into};
        } else if (holder && (down < 0.25F || down > 0.75F)) {
            to = DropSpot{path, down < 0.5F ? Where::above : Where::below};
        } else if (runs_down) {
            to = DropSpot{path, down < 0.5F ? Where::before : Where::after};
        } else {
            to = DropSpot{path, right < 0.5F ? Where::before : Where::after};
        }
    }
    if (!to || within(to->path, from) || (row && !sqgui::is_row(to->path))) {
        return std::nullopt;
    }
    return to;
}

// ---- drawn over it ------------------------------------------------------------------------------

void EditorView::paint_spot(sq::gui::Painter& painter, const sq::gui::Skin& skin,
                            const DropSpot& at, float ox, float oy) const {
    const Rectangle r = rect_of(at.path);
    constexpr float thick = 4.0F;
    if (at.where == Where::into) {
        painter.stroke_rectangle({ox + r.x, oy + r.y, r.width, r.height}, skin.accent, 3.0F);
        return;
    }
    // Above and below: across the whole row, which is what it will be.
    Rectangle row = r;
    if (const auto holder = sqgui::row_of(at.path)) {
        row = rect_of(sqgui::path_of(*holder));
    }
    const auto parent = node_at_path(at.path);
    const auto held = parent ? sq::gui::layout_parent(*layout_, *parent) : std::nullopt;
    const bool down =
        held && layout_->nodes()[*held].type == NodeType::flow && layout_->nodes()[*held].vertical;
    Rectangle bar;
    switch (at.where) {
        case Where::above:
            bar = {row.x, row.y - (thick * 0.5F), row.width, thick};
            break;
        case Where::below:
            bar = {row.x, row.y + row.height - (thick * 0.5F), row.width, thick};
            break;
        case Where::before:
            bar = down ? Rectangle{r.x, r.y - (thick * 0.5F), r.width, thick}
                       : Rectangle{r.x - (thick * 0.5F), r.y, thick, r.height};
            break;
        case Where::after:
            bar = down ? Rectangle{r.x, r.y + r.height - (thick * 0.5F), r.width, thick}
                       : Rectangle{r.x + r.width - (thick * 0.5F), r.y, thick, r.height};
            break;
        case Where::into:
            return;
    }
    painter.fill_rectangle({ox + bar.x, oy + bar.y, bar.width, bar.height}, skin.accent);
}

void EditorView::paint_overlay(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
                               float stage_y) const {
    if (sizes_ || preview_ || !layout_) {
        return;
    }
    const Rectangle preview = view_rect();
    const float ox = stage_x + preview.x;
    const float oy = stage_y + preview.y;
    const sq::gui::FontResource* font = skin.label_style("default").font.get();
    const sq::graphics::Color on_accent = skin.button_style("accent").text;
    const auto chip = [&](std::string_view words, float x, float y) {
        const sq::gui::Size size = painter.measure_text(words, font);
        const Rectangle at{
            std::clamp(x - (size.width * 0.5F) - gap, stage_x,
                       std::max(stage_x, stage_x + width() - size.width - (gap * 2.0F))),
            std::max(stage_y, y - size.height - 36.0F), size.width + (gap * 2.0F),
            size.height + gap};
        painter.fill_rectangle(at, skin.accent);
        painter.draw_text(words, at.x + gap, at.y + (gap * 0.5F), font, on_accent);
    };
    painter.push_clip({ox, oy, preview.width, preview.height});
    if (dragged_.empty()) {
        if (!path_.empty() && !node_at_path(path_)) {
            // A row: the view outlines widgets alone.
            const Rectangle r = rect_of(path_);
            painter.stroke_rectangle({ox + r.x, oy + r.y, r.width, r.height}, skin.accent, 2.0F);
        }
        for (const Handle h : {Handle::width, Handle::height}) {
            const Rectangle r = handle_rect(h);
            if (r.width > 0.0F) {
                painter.fill_rectangle({ox + r.x, oy + r.y, r.width, r.height},
                                       handle_ == h ? skin.text : skin.accent);
                painter.stroke_rectangle({ox + r.x, oy + r.y, r.width, r.height}, on_accent, 1.0F);
            }
        }
    } else if (const auto at = spot_at(drag_x_, drag_y_, dragged_)) {
        paint_spot(painter, skin, *at, ox, oy);
    }
    painter.pop_clip();
    if (!dragged_.empty()) {
        chip(dragged_words_, stage_x + drag_x_, stage_y + drag_y_);
    } else if (handle_ != Handle::none && handle_moved_) {
        chip((handle_ == Handle::width ? "Width: " : "Height: ") + step_words(handle_step()),
             ox + handle_to_x_, oy + handle_to_y_);
    }
}

// ---- the handles --------------------------------------------------------------------------------

Rectangle EditorView::handle_rect(Handle handle) const noexcept {
    if (!cell_ || preview_ || sizes_ || handle == Handle::none) {
        return {};
    }
    const Rectangle r = rect_of(path_);
    if (r.width <= 0.0F || r.height <= 0.0F) {
        return {};
    }
    // Outside its edge, or as near as the view lets it be seen.
    if (handle == Handle::width) {
        const float x = std::clamp(r.x + r.width + handle_away, handle_thick,
                                   std::max(handle_thick, view_->width() - handle_thick));
        return {x - (handle_thick * 0.5F), r.y + ((r.height - handle_long) * 0.5F), handle_thick,
                handle_long};
    }
    return {r.x + ((r.width - handle_long) * 0.5F),
            r.y + r.height + handle_away - (handle_thick * 0.5F), handle_long, handle_thick};
}

EditorView::Handle EditorView::handle_at(float x, float y) const noexcept {
    Handle best = Handle::none;
    float nearest = handle_reach;
    for (const Handle h : {Handle::width, Handle::height}) {
        const Rectangle r = handle_rect(h);
        if (r.width <= 0.0F) {
            continue;
        }
        const float away = std::max(std::abs(x - (r.x + (r.width * 0.5F))),
                                    std::abs(y - (r.y + (r.height * 0.5F))));
        if (away < nearest) {
            nearest = away;
            best = h;
        }
    }
    return best;
}

int EditorView::handle_now(Handle handle) const {
    const std::string& text = desk_.text(file_);
    if (handle == Handle::height) {
        return static_cast<int>(sqgui::sizing_of(text, path_, sqgui::Axis::y));
    }
    if (const auto node = node_at_path(path_); node && layout_->nodes()[*node].span > 1) {
        return layout_->nodes()[*node].span + 1;
    }
    return static_cast<int>(sqgui::sizing_of(text, path_, sqgui::Axis::x));
}

int EditorView::handle_most(Handle handle) const {
    if (handle == Handle::height) {
        return 2;
    }
    // As many columns as its table has from its own on.
    const auto here = sqgui::row_of(path_);
    if (!here) {
        return 2;
    }
    std::map<std::size_t, int> across;
    int before = 0;
    for (std::size_t i = 0; i < paths_.size(); ++i) {
        const auto row = sqgui::row_of(paths_[i]);
        if (!row || row->list != here->list) {
            continue;
        }
        if (row->index == here->index && paths_[i] == path_) {
            before = across[row->index];
        }
        across[row->index] += std::max<int>(layout_->nodes()[i].span, 1);
    }
    int columns = 1;
    for (const auto& [row, count] : across) {
        columns = std::max(columns, count);
    }
    const int most = columns - before;
    return most > 1 ? most + 1 : 2;
}

int EditorView::handle_step() const noexcept {
    const float moved =
        handle_ == Handle::width ? handle_to_x_ - handle_x_ : handle_to_y_ - handle_y_;
    return std::clamp(handle_from_ + static_cast<int>(std::lround(moved / handle_stride)), 0,
                      handle_top_);
}

void EditorView::set_handle(Handle handle, int step) {
    const std::string& text = desk_.text(file_);
    if (step == handle_now(handle)) {
        return;
    }
    const sqgui::Axis axis = handle == Handle::width ? sqgui::Axis::x : sqgui::Axis::y;
    if (handle == Handle::height || step <= 2) {
        sqgui::Changed made =
            sqgui::set_sizing(text, path_, axis, static_cast<sqgui::Sizing>(step));
        if (made && handle == Handle::width) {
            // One column again, when it had more.
            if (auto one = sqgui::set_key(made->text, path_, "span", "")) {
                made->text = std::move(one->text);
            }
        }
        static_cast<void>(apply(std::move(made)));
        return;
    }
    sqgui::Changed made = sqgui::set_key(text, path_, "span", std::to_string(step - 1));
    if (made && sqgui::sizing_of(text, path_, axis) == sqgui::Sizing::hug) {
        if (auto filled = sqgui::set_sizing(made->text, path_, axis, sqgui::Sizing::fill)) {
            made->text = std::move(filled->text);  // over the columns, or it would show nothing
        }
    }
    static_cast<void>(apply(std::move(made)));
}

// ---- fingers ------------------------------------------------------------------------------------

bool EditorView::canvas_pointer(const sq::gui::PointerEvent& event) {
    using sq::gui::PointerAction;
    if (sizes_) {
        return true;  // looked at, not edited
    }
    if (event.action == PointerAction::down) {
        sq::gui::Widget* part = pad_at(event.x, event.y);
        if (part == nullptr &&
            inside({0.0F, 0.0F, view_->width(), view_->height()}, event.x, event.y)) {
            if (event.button != 0) {
                // A right-click: what is under it chosen, and its menu.
                const std::size_t node = view_->node_at(event.x, event.y);
                view_pressed(this, node, event.x, event.y);
                return true;
            }
            if (!handle_finger_ && held_.empty()) {
                handle_ = handle_at(event.x, event.y);
                if (handle_ != Handle::none) {
                    handle_finger_ = event.pointer_id;
                    handle_x_ = handle_to_x_ = event.x;
                    handle_y_ = handle_to_y_ = event.y;
                    handle_from_ = handle_now(handle_);
                    handle_top_ = handle_most(handle_);
                    handle_moved_ = false;
                    return true;
                }
            }
            part = view_;
        }
        if (part != nullptr) {
            held_.emplace_back(event.pointer_id, part);
            watch_pad(*part, inside_of(*part, event));
            static_cast<void>(part->pointer_event(inside_of(*part, event)));
            keep_camera();
        }
        return true;
    }
    if (handle_finger_ == event.pointer_id) {
        handle_to_x_ = event.x;
        handle_to_y_ = event.y;
        if (event.action == PointerAction::move) {
            handle_moved_ = handle_moved_ || std::hypot(event.x - handle_x_, event.y - handle_y_) >
                                                 LayoutView::tap_slop;
            request_frame();
            return true;
        }
        const Handle handle = handle_;
        const int step = handle_step();
        const bool moved = handle_moved_;
        handle_finger_.reset();
        handle_ = Handle::none;
        handle_moved_ = false;
        if (event.action != PointerAction::up) {
            return true;
        }
        if (moved) {
            set_handle(handle, step);
        } else {
            // A tap where a handle is, is a tap: on what is under it.
            sq::gui::PointerEvent tap = event;
            tap.action = PointerAction::down;
            static_cast<void>(view_->pointer_event(tap));
            tap.action = PointerAction::up;
            static_cast<void>(view_->pointer_event(tap));
        }
        return true;
    }
    const auto found = std::ranges::find(held_, event.pointer_id,
                                         &std::pair<std::int64_t, sq::gui::Widget*>::first);
    if (found == held_.end()) {
        return true;
    }
    sq::gui::Widget* part = found->second;
    if (event.action != PointerAction::move) {
        held_.erase(found);
    }
    watch_pad(*part, inside_of(*part, event));
    static_cast<void>(part->pointer_event(inside_of(*part, event)));
    keep_camera();
    return true;
}

bool EditorView::canvas_keeps_fingers(float x, float y) const {
    // On a pad a second finger is the other pad's; on the preview, two zoom.
    const sq::gui::Widget* part = pad_at(x, y);
    return part != nullptr && (part == camera_ || part == pad_);
}

bool EditorView::canvas_pinch(const sq::gui::PinchEvent& event) {
    if (sizes_) {
        return true;  // the three sizes keep their fit
    }
    if (event.phase == sq::gui::PinchPhase::begin) {
        pinch_on_view_ =
            inside({view_->x(), view_->y(), view_->width(), view_->height()}, event.x, event.y);
    }
    if (!pinch_on_view_ || camera_mode_ == CameraMode::locked) {
        return false;
    }
    handle_ = Handle::none;
    handle_finger_.reset();
    sq::gui::PinchEvent local = event;
    local.x -= view_->x();
    local.y -= view_->y();
    static_cast<void>(view_->pinch(local));
    return true;
}

void EditorView::view_selected(void* context, std::size_t node) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    self.choose(node < self.paths_.size() ? self.paths_[node] : std::string());
}

void EditorView::view_pressed(void* context, std::size_t node, float x, float y) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    self.choose(node < self.paths_.size() ? self.paths_[node] : std::string());
    const Rectangle here = sq::gui::root_bounds(self);
    const Rectangle preview = self.view_rect();
    self.open_menu(self.choice_menu(), here.x + preview.x + x, here.y + preview.y + y);
}

void EditorView::view_opened(void* context, std::size_t node, float /*x*/, float /*y*/) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    if (node < self.paths_.size()) {
        self.run(Command::edit_words);
    }
}

void EditorView::view_grabbed(void* context, LayoutView::GrabPhase phase, std::size_t node, float x,
                              float y) noexcept {
    using Phase = LayoutView::GrabPhase;
    auto& self = *static_cast<EditorView*>(context);
    const Rectangle preview = self.view_rect();
    self.drag_x_ = preview.x + x;
    self.drag_y_ = preview.y + y;
    switch (phase) {
        case Phase::begin:
            if (node < self.paths_.size()) {
                self.dragged_ = self.paths_[node];
                self.dragged_words_ = self.words_of(node);
            }
            break;
        case Phase::move:
            break;
        case Phase::drop: {
            const std::string from = std::exchange(self.dragged_, {});
            if (from.empty()) {
                break;
            }
            if (const auto to = self.spot_at(self.drag_x_, self.drag_y_, from)) {
                static_cast<void>(self.apply(
                    sqgui::move_to(self.desk_.text(self.file_), from, to->path, to->where)));
            } else {
                self.say("not moved: let go where a line shows");
            }
            break;
        }
        case Phase::cancel:
            self.dragged_.clear();
            break;
    }
    self.request_frame();
}

// ---- how it is looked at ------------------------------------------------------------------------

void EditorView::fit_view() {
    if (whole_) {
        view_->fit();
    } else {
        view_->fit_width();
    }
}

void EditorView::place_canvas(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    const float w = canvas_->width();
    const float h = canvas_->height();
    if (sizes_) {
        // Sizes: three columns, each a name over its preview.
        const float each = w / static_cast<float>(size_views_.size());
        for (std::size_t k = 0; k < size_views_.size(); ++k) {
            const float x = each * static_cast<float>(k);
            const float name = size_labels_[k]->preferred_size(painter, skin).height;
            const float across = std::max(0.0F, each - (2.0F * gap));
            size_labels_[k]->set_bounds(x + gap, 0.0F, across, name);
            size_views_[k]->set_bounds(x + gap, name, across, std::max(0.0F, h - name));
            size_labels_[k]->validate_layout(painter, skin);
            size_views_[k]->invalidate_layout();
            size_views_[k]->validate_layout(painter, skin);
        }
        return;
    }
    const float side = pads_ ? std::min(pad_side(), h * 0.4F) : 0.0F;
    const sq::gui::Size room{w, std::max(0.0F, h - (pads_ ? side + (2.0F * gap) : 0.0F))};
    view_->set_bounds(0.0F, 0.0F, room.width, room.height);
    view_->invalidate_layout();
    view_->validate_layout(painter, skin);
    // Another room (a turn, the UI's zoom), or another file: fitted. An edit
    // leaves the camera alone, so what is looked at stays put.
    if (refit_ || room.width != view_room_.width || room.height != view_room_.height) {
        refit_ = false;
        view_room_ = room;
        fit_view();
    }
    if (pads_) {
        place_pads(skin, painter, side);
    }
    problems_->set_bounds(gap * 2.0F, gap * 2.0F, std::max(0.0F, w - (gap * 4.0F)),
                          std::max(0.0F, h - (gap * 4.0F)));
    problems_->invalidate_layout();
    problems_->validate_layout(painter, skin);
}

void EditorView::set_preview(bool on) {
    if (on) {
        set_sizes(false);
    }
    preview_ = on;
    view_->set_preview(on);
    dragged_.clear();
    show_pending_ = true;  // built again: an empty cell's room is the build's
    enabled_dirty_ = true;
    if (preview_button_->checked() != on) {
        preview_button_->set_checked(on);
    }
    invalidate_layout();
    say(on ? "As the app shows it. Back to edit." : "");
}

void EditorView::set_sizes(bool on) {
    if (sizes_ == on) {
        return;
    }
    sizes_ = on;
    sizes_pending_ = on;
    dragged_.clear();
    view_->set_visible(!on);
    problems_->set_visible(!on);
    show_pads();
    for (std::size_t k = 0; k < size_views_.size(); ++k) {
        size_views_[k]->set_visible(on);
        size_labels_[k]->set_visible(on);
    }
    enabled_dirty_ = true;
    canvas_->invalidate_layout();
    invalidate_layout();
    say(on ? "A phone, a small tablet, a big one. Back to edit." : "");
}

}  // namespace sqide
