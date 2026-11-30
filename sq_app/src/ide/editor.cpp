// sqIDE: the GUI editor (editor.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module;

#include "../sqterm.hpp"

module sqide;

namespace sqide {

namespace fs = std::filesystem;
using sq::gui::Layout;
using sq::gui::LayoutNode;
using sq::gui::NodeType;

namespace {

constexpr float margin = 12.0F;
constexpr float line = 24.0F;
/// The file and the path, above the preview.
constexpr float top_bar = (line * 2.0F) + margin;
/// What the selected widget is, below the preview: this many lines.
constexpr std::size_t detail_lines = 3;
/// How fast the camera's joystick pans, pushed all the way: view units a second.
constexpr float pan_speed = 700.0F;
/// The pads' side, at most.
constexpr float pad_most = 190.0F;

/// The screen a layout is laid out on: a phone's, in logical units.
constexpr sq::gui::Size portrait{360.0F, 760.0F};
constexpr sq::gui::Size landscape{760.0F, 360.0F};

std::string editor_workspace;

std::optional<std::string> read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void add_problem(sq::gui::FileProblems& problems, std::string where, std::string what) {
    sq::gui::FileProblem problem;
    problem.where = std::move(where);
    problem.what = std::move(what);
    problems.push_back(std::move(problem));
}

/// The node after `at` and everything inside it.
[[nodiscard]] std::size_t after(Layout::Nodes nodes, std::size_t at) noexcept {
    return at + 1 + nodes[at].inside;
}

/// `text`, cut to fit `width` with an ellipsis.
std::string fit(sq::gui::Painter& painter, std::string text, float width) {
    if (painter.measure_text(text).width <= width) {
        return text;
    }
    while (!text.empty() && painter.measure_text(text + "…").width > width) {
        text.pop_back();
        while (!text.empty() && (static_cast<unsigned char>(text.back()) & 0xC0U) == 0x80U) {
            text.pop_back();
        }
    }
    return text + "…";
}

std::string_view alignment_name(sq::gui::Alignment a) noexcept {
    switch (a) {
        case sq::gui::Alignment::start:
            return "start";
        case sq::gui::Alignment::end:
            return "end";
        default:
            return "center";
    }
}

/// A finger's event, moved into a part's own units.
sq::gui::PointerEvent inside_of(const sq::gui::Widget& part, sq::gui::PointerEvent event) {
    event.x -= part.x();
    event.y -= part.y();
    return event;
}

}  // namespace

// ---- navigation ---------------------------------------------------------------------------------

void set_editor_workspace(std::string path) {
    editor_workspace = std::move(path);
}

void go_editor(sq::Stage& stage) {
    if (stage.showing<EditorScreen>()) {
        return;
    }
    if (stage.depth() > 2) {
        stage.replace<EditorScreen>();  // one tool at a time, over Home
    } else {
        static_cast<void>(stage.push<EditorScreen>());
    }
}

bool has_layouts(const std::string& workspace) {
    std::error_code error;
    return !workspace.empty() && fs::is_directory(fs::path(workspace) / "sq_app/layouts", error);
}

// ---- paths in a layout ------------------------------------------------------------------------

std::string path_of(const Layout& layout, std::size_t node) {
    const Layout::Nodes nodes = layout.nodes();
    if (node >= nodes.size()) {
        return {};
    }
    std::string path;
    std::size_t first = 0;
    std::size_t end = nodes.size();
    NodeType holder = NodeType::table;  // the file's own rows: a table's
    for (;;) {
        std::size_t row = 0;
        std::size_t column = 0;
        std::size_t index = 0;
        for (std::size_t at = first; at < end; at = after(nodes, at), ++index) {
            if (nodes[at].new_row && at != first) {
                ++row;
                column = 0;
            }
            if (node >= at && node < after(nodes, at)) {
                std::string step;
                switch (holder) {
                    case NodeType::scroll:
                        step = "node";
                        break;
                    case NodeType::stack:
                        step = "nodes[" + std::to_string(index) + "]";
                        break;
                    case NodeType::list:
                        step = "row";
                        break;
                    default:
                        step = "rows[" + std::to_string(row) + "][" + std::to_string(column) + "]";
                        break;
                }
                path += (path.empty() ? "" : ".") + step;
                if (at == node) {
                    return path;
                }
                holder = nodes[at].type;
                first = at + 1;
                end = after(nodes, at);
                break;
            }
            ++column;
        }
    }
}

std::optional<std::size_t> parent_of(const Layout& layout, std::size_t node) {
    const Layout::Nodes nodes = layout.nodes();
    if (node >= nodes.size()) {
        return std::nullopt;
    }
    // The nearest node before it whose range holds it.
    for (std::size_t at = node; at-- > 0;) {
        if (node < after(nodes, at)) {
            return at;
        }
    }
    return std::nullopt;
}

// ---- reading ------------------------------------------------------------------------------------

void LayoutBook::read(const std::string& workspace) {
    files_.clear();
    schema_ = {};
    targets_.clear();
    read_problems_.clear();
    problems_.clear();
    const fs::path app = fs::path(workspace) / "sq_app";

    // names.json: none is no problem (a layout that binds nothing needs none).
    if (const std::optional<std::string> text = read_file(app / "names.json")) {
        sq::data::JsonValue root;
        if (sq::gui::read_json("names.json", *text, root, read_problems_)) {
            static_cast<void>(sq::gui::read_names("names.json", root, schema_, read_problems_));
        }
    }

    // Every layout, as far as its kind, so each knows the others it may go to.
    std::vector<fs::path> paths;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(app / "layouts", error)) {
        if (entry.is_regular_file(error) && entry.path().extension() == ".json") {
            paths.push_back(entry.path());
        }
    }
    std::ranges::sort(paths);
    for (const fs::path& path : paths) {
        const std::string file = path.filename().string();
        const std::optional<std::string> text = read_file(path);
        if (!text) {
            add_problem(read_problems_, file, "could not be read");
            continue;
        }
        File one;
        one.name = path.stem().string();
        if (!sq::gui::read_json(file, *text, one.root, read_problems_)) {
            continue;
        }
        const std::size_t before = read_problems_.size();
        one.kind = sq::gui::read_layout_kind(file, one.root, read_problems_);
        if (read_problems_.size() != before) {
            continue;
        }
        targets_.push_back({one.name, one.kind});
        files_.push_back(std::move(one));
    }
}

std::optional<Layout> LayoutBook::compile(std::size_t i) {
    problems_ = read_problems_;
    if (i >= files_.size()) {
        return std::nullopt;
    }
    // As large as a layout can be (its offsets are 16 bits); made once.
    if (nodes_.empty()) {
        nodes_.resize(65535 - 2);
        text_.resize(65535);
        numbers_.resize(65535);
    }
    const File& file = files_[i];
    sq::gui::LayoutWriter writer(nodes_, text_, numbers_, file.name, file.kind);
    if (!sq::gui::read_layout(file.name + ".json", file.root, schema_, targets_, writer,
                              problems_)) {
        return std::nullopt;
    }
    const Layout written = writer.layout();
    if (const sq::gui::LayoutCheck checked = sq::gui::check(written); !checked.ok()) {
        add_problem(problems_, file.name + ".json",
                    "its table does not check (a bug): " +
                        std::string(sq::gui::problem_text(checked.problem)));
        return std::nullopt;
    }
    return written;
}

// ---- the screen
// -----------------------------------------------------------------------------------

EditorView::EditorView(sq::Stage& stage)
    : stage_(stage),
      drawers_(stage),
      workspace_(editor_workspace),
      view_(std::make_unique<sq::gui::LayoutView>()),
      camera_(std::make_unique<sq::gui::Joystick>()),
      pad_(std::make_unique<sq::gui::TrackPad>()) {
    view_->set_on_select(&EditorView::selected, this);
    view_->set_design_size(portrait);
    sq::gui::LayoutView::Colors colors;
    colors.backdrop = colour::background;
    colors.screen = colour::card;
    colors.outline = colour::magenta;
    colors.pointer = colour::cyan;
    view_->set_colors(colors);
    camera_->set_on_held(&EditorView::held, this);
    pad_->set_on_move(&EditorView::moved, this);
    pad_->set_on_tap(&EditorView::tapped, this);
    drawers_.set(screen_items(stage_),
                 {{"Next file", [this] { open(file_ + 1); }},
                  {"Previous file", [this] { open(file_ + book_.size() - 1); }},
                  {"Fit", [this] { view_->fit(); }},
                  {"Portrait / landscape",
                   [this] {
                       landscape_ = !landscape_;
                       view_->set_design_size(landscape_ ? landscape : portrait);
                       view_->fit();
                       invalidate_layout();
                   }},
                  {"Read again", [this] { read_again(); }}});
    read_again();
}

EditorView::~EditorView() = default;

void EditorView::read_again() {
    book_.read(workspace_);
    open(file_);
}

void EditorView::open(std::size_t i) {
    file_ = book_.size() == 0 ? 0 : i % book_.size();
    layout_ = book_.compile(file_);
    path_.clear();
    show_pending_ = true;
    invalidate_layout();
}

sq::gui::Size EditorView::preferred_size(sq::gui::Painter& /*painter*/,
                                         const sq::gui::Skin& /*skin*/) const {
    return {320.0F, 480.0F};  // it grows to fill the screen
}

void EditorView::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    if (show_pending_) {
        show_pending_ = false;
        if (layout_) {
            static_cast<void>(view_->show(*layout_, skin));
        } else {
            view_->clear_layout();
        }
        view_->set_pointer_shown(true);
    }
    // The pads along the bottom, as large as fit; what is selected above them.
    const float side = std::min(pad_most, (width() - (margin * 3.0F)) * 0.5F);
    const float pads_top = height() - margin - side;
    camera_->set_bounds(margin, pads_top, side, side);
    pad_->set_bounds(width() - margin - side, pads_top, side, side);
    const float details_height = static_cast<float>(detail_lines) * line;
    details_ = {0.0F, pads_top - margin - details_height, width(), details_height};
    view_->set_bounds(0.0F, top_bar, width(), std::max(0.0F, details_.y - top_bar));
    for (sq::gui::Widget* part :
         {static_cast<sq::gui::Widget*>(view_.get()), static_cast<sq::gui::Widget*>(camera_.get()),
          static_cast<sq::gui::Widget*>(pad_.get())}) {
        part->invalidate_layout();
        part->validate_layout(painter, skin);
    }
}

void EditorView::act(double delta_seconds) {
    sq::gui::Widget::act(delta_seconds);
    view_->act(delta_seconds);
    camera_->act(delta_seconds);
    pad_->act(delta_seconds);
}

std::vector<std::string> EditorView::describe() const {
    const std::size_t node = view_->selected();
    if (!layout_ || node == sq::gui::LayoutView::none) {
        return {"Tap a widget, or point at one and tap the pad."};
    }
    const LayoutNode& n = layout_->nodes()[node];
    std::vector<std::string> lines;
    std::string what(sq::gui::node_type_name(n.type));
    if (const std::string_view text = layout_->text(n.text); !text.empty()) {
        what +=
            n.type == NodeType::image ? " " + std::string(text) : "  \"" + std::string(text) + "\"";
    }
    if (const std::string_view style = layout_->text(n.style); !style.empty()) {
        what += "  style " + std::string(style);
    }
    lines.push_back(std::move(what));

    std::string talks;
    if (const std::string_view bind = layout_->text(n.bind_text); !bind.empty()) {
        talks += "bind " + std::string(bind);
    }
    if (const std::string_view tap = layout_->text(n.tap); !tap.empty()) {
        talks += (talks.empty() ? "" : "   ") + std::string("tap ") + std::string(tap);
    }
    lines.push_back(talks.empty() ? "binds nothing, sends nothing" : talks);

    std::string cell;
    const auto add = [&cell](std::string_view word) {
        cell += (cell.empty() ? "" : " · ") + std::string(word);
    };
    if (n.grow_x || n.grow_y) {
        add(n.grow_x && n.grow_y ? "grow" : (n.grow_x ? "grow x" : "grow y"));
    }
    if (n.fill_x || n.fill_y) {
        add(n.fill_x && n.fill_y ? "fill" : (n.fill_x ? "fill x" : "fill y"));
    }
    if (n.pad >= 0.0F) {
        add("pad " + std::to_string(static_cast<int>(n.pad)));
    }
    if (n.span > 1) {
        add("span " + std::to_string(n.span));
    }
    add("align " + std::string(alignment_name(n.align_x)) + "," +
        std::string(alignment_name(n.align_y)));
    const sq::gui::Rectangle at = view_->design_bounds_of(node);
    add(std::to_string(static_cast<int>(at.width)) + "×" +
        std::to_string(static_cast<int>(at.height)) + " at " +
        std::to_string(static_cast<int>(at.x)) + "," + std::to_string(static_cast<int>(at.y)));
    lines.push_back(std::move(cell));
    return lines;
}

void EditorView::paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
                       float stage_y) const {
    painter.fill_rectangle({stage_x, stage_y, width(), height()}, colour::background);
    const float x = stage_x + margin;
    const float text_width = width() - (margin * 2.0F);

    // The file, and where the selected widget is in it.
    std::string title = "GUI editor";
    if (book_.size() > 0) {
        title += "  ·  " + book_.name(file_) + ".json  (" + std::to_string(file_ + 1) + "/" +
                 std::to_string(book_.size()) + ")";
    }
    painter.draw_text(fit(painter, title, text_width), x, stage_y + (margin * 0.5F), colour::cyan);
    std::string where = path_.empty() ? "nothing selected" : path_;
    painter.draw_text(fit(painter, where, text_width), x, stage_y + (margin * 0.5F) + line,
                      colour::dim);

    // The preview; or, when the file did not read, why, in the build's words.
    sq::gui::paint_tree(*view_, painter, skin, stage_x, stage_y);
    if (!layout_) {
        float y = stage_y + view_->y() + margin;
        const auto& problems = book_.problems();
        if (book_.size() == 0 && problems.empty()) {
            painter.draw_text(fit(painter, "No layouts in sq_app/layouts/", text_width), x, y,
                              colour::magenta);
        }
        for (const sq::gui::FileProblem& p : problems) {
            painter.draw_text(fit(painter, p.where + ": " + p.what, text_width), x, y,
                              colour::magenta);
            y += line;
        }
    }

    // What the selected widget is.
    painter.fill_rectangle({stage_x, stage_y + details_.y, width(), details_.height}, colour::card);
    float y = stage_y + details_.y + 2.0F;
    for (const std::string& l : describe()) {
        painter.draw_text(fit(painter, l, text_width), x, y, colour::text);
        y += line;
    }

    // The pads, each named.
    sq::gui::paint_tree(*camera_, painter, skin, stage_x, stage_y);
    sq::gui::paint_tree(*pad_, painter, skin, stage_x, stage_y);
    painter.draw_text("camera", stage_x + camera_->x() + 6.0F, stage_y + camera_->y() + 4.0F,
                      colour::dim);
    painter.draw_text("pointer", stage_x + pad_->x() + 6.0F, stage_y + pad_->y() + 4.0F,
                      colour::dim);

    drawers_.paint(painter, stage_x, stage_y, width(), height());
}

// ---- the pads and the preview
// ---------------------------------------------------------------------

void EditorView::selected(void* context, std::size_t node) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    try {
        self.path_ = self.layout_ ? path_of(*self.layout_, node) : std::string();
    } catch (...) {
        self.path_.clear();  // no room for the words: the path goes unsaid
    }
}

void EditorView::held(void* context, float x, float y, double seconds) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    // Pushed right, the camera goes right: what it shows moves left.
    const float step = pan_speed * static_cast<float>(seconds);
    self.view_->pan(-x * step, -y * step);
}

void EditorView::moved(void* context, float dx, float dy) noexcept {
    static_cast<EditorView*>(context)->view_->move_pointer(dx, dy);
}

void EditorView::tapped(void* context, int taps) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    if (taps == 1 || !self.layout_) {
        static_cast<void>(self.view_->select_at_pointer());
        return;
    }
    // A double tap: the widget holding the one selected.
    const std::size_t node = self.view_->selected();
    if (node == sq::gui::LayoutView::none) {
        return;
    }
    if (const std::optional<std::size_t> up = parent_of(*self.layout_, node)) {
        self.view_->select(*up);
        selected(context, *up);
    }
}

sq::gui::Widget* EditorView::part_at(float x, float y) const noexcept {
    for (sq::gui::Widget* part :
         {static_cast<sq::gui::Widget*>(view_.get()), static_cast<sq::gui::Widget*>(camera_.get()),
          static_cast<sq::gui::Widget*>(pad_.get())}) {
        if (inside({part->x(), part->y(), part->width(), part->height()}, x, y)) {
            return part;
        }
    }
    return nullptr;
}

bool EditorView::pointer_event(const sq::gui::PointerEvent& event) {
    using sq::gui::PointerAction;
    if (drawers_.pointer(event, width(), height())) {
        // The drawers took it: a part holding this finger lets it go.
        for (auto& [id, part] : held_) {
            if (id == event.pointer_id) {
                sq::gui::PointerEvent cancel = inside_of(*part, event);
                cancel.action = PointerAction::cancel;
                static_cast<void>(part->pointer_event(cancel));
            }
        }
        std::erase_if(held_, [&](const auto& h) { return h.first == event.pointer_id; });
        return true;
    }
    if (event.action == PointerAction::down) {
        if (sq::gui::Widget* part = part_at(event.x, event.y)) {
            held_.emplace_back(event.pointer_id, part);
            static_cast<void>(part->pointer_event(inside_of(*part, event)));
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
    static_cast<void>(part->pointer_event(inside_of(*part, event)));
    return true;
}

bool EditorView::pinch(const sq::gui::PinchEvent& event) {
    // On the preview, it zooms; anywhere else, two fingers tapped bring the
    // keyboard, as on every screen. Taken either way: the screen never zooms.
    if (event.phase == sq::gui::PinchPhase::begin) {
        pinch_on_view_ =
            inside({view_->x(), view_->y(), view_->width(), view_->height()}, event.x, event.y);
    }
    if (pinch_on_view_) {
        sq::gui::PinchEvent local = event;
        local.x -= view_->x();
        local.y -= view_->y();
        static_cast<void>(view_->pinch(local));
        return true;
    }
    static_cast<void>(drawers_.pinch(event));
    return true;
}

void EditorScreen::build(sq::gui::LayoutWriter& root) {
    root.add_custom("editor_view").grow();
}

std::unique_ptr<sq::gui::Widget> make_editor(sq::Stage& stage) {
    return std::make_unique<EditorView>(stage);
}

}  // namespace sqide
