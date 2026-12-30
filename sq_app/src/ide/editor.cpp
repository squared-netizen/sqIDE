// sqIDE: the GUI editor (editor.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module;

#include <stdio.h>  // popen, pclose
#include <sys/wait.h>

module sqide;

import sqterm;
import sqgui.edit;
import sqgui.history;
import sqgui.structure;

namespace sqide {

namespace fs = std::filesystem;
using sq::gui::Layout;
using sq::gui::layout_parent;
using sq::gui::layout_path;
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
/// The pads' side, in the UI's units: in their strip under the preview
/// (Settings' GUI editor: Pad size).
constexpr float pad_small = 120.0F;
/// How fast the camera zooms in its zoom mode, pushed all the way: e-folds a second.
constexpr float zoom_speed = 1.6F;
/// The share of the pointer pad, from each edge, where a finger keeps the
/// pointer going, at one speed (view units a second): steady, so it can be
/// aimed (Settings' GUI editor: Edge speed; the pad's own is Pointer speed).
constexpr float edge_band = 0.1F;
constexpr float edge_speed = 360.0F;
/// The pointer pad's own speed: the pointer moves this many times the finger.
constexpr float pointer_speed = 1.5F;

/// Settings' GUI editor: the pads' side in the UI's units, the pointer pad's
/// speed (times the finger), and the pointer's speed at the pad's edges.
constexpr auto pad_size_setting =
    sq::SettingEntry::number("editor.pad_size", "Pad size", 80.0, 220.0, 10.0, pad_small);
constexpr auto pointer_speed_setting =
    sq::SettingEntry::number("editor.pointer_speed", "Pointer speed", 0.5, 4.0, 0.1, pointer_speed);
constexpr auto edge_speed_setting =
    sq::SettingEntry::number("editor.edge_speed", "Edge speed", 100.0, 1200.0, 20.0, edge_speed);
constexpr std::array editor_entries{
    pad_size_setting.described("The side of the camera and pointer pads"),
    pointer_speed_setting.described("How far the pointer moves for a finger's move"),
    edge_speed_setting.described("The pointer's speed while held at a pad's edge"),
};

/// A number of Settings', read through its entry (its default without
/// preferences, and never outside its range).
[[nodiscard]] float setting(const sq::SettingEntry& entry) noexcept {
    return static_cast<float>(entry.get_number(sqterm::preferences()));
}
/// The camera pad's dead zone, a share of its radius: a press held still to
/// lock it does not pan first.
constexpr float camera_dead_zone = 0.35F;
/// A cell handle's side, view units, at most (smaller on a small widget).
constexpr float handle_side = 14.0F;
/// How far past a handle a grab still takes it: a grab starts past the touch's slop.
constexpr float handle_reach = 12.0F;
/// The palette's and the tools' buttons: their height, and the gap between.
constexpr float button_height = 40.0F;
constexpr float gap = 6.0F;

/// A palette entry's width: its icon over its words, the same for each.
constexpr float palette_width = 76.0F;

/// An alignment as a layout file says it.
std::string_view align_name(sq::gui::Alignment a) {
    return a == sq::gui::Alignment::start ? "start"
           : a == sq::gui::Alignment::end ? "end"
                                          : "center";
}

/// A widget's JSON with the cell keys of the space it takes the place of
/// (pad, span, grow, fill, align): the cell stays as it was laid out.
std::string with_cell(std::string_view json, const sq::gui::LayoutNode& space) {
    std::string keys;
    const auto key = [&](std::string_view k, std::string_view v) {
        keys += ", \"" + std::string(k) + "\": " + std::string(v);
    };
    if (space.grow_x && space.grow_y) {
        key("grow", "true");
    } else if (space.grow_x) {
        key("grow_x", "true");
    } else if (space.grow_y) {
        key("grow_y", "true");
    }
    if (space.fill_x && space.fill_y) {
        key("fill", "true");
    } else if (space.fill_x) {
        key("fill_x", "true");
    } else if (space.fill_y) {
        key("fill_y", "true");
    }
    if (space.pad >= 0.0F) {
        key("pad", std::format("{}", space.pad));
    }
    if (space.span > 1) {
        key("span", std::to_string(space.span));
    }
    if (space.align_x != sq::gui::Alignment::center ||
        space.align_y != sq::gui::Alignment::center) {
        key("align", "[\"" + std::string(align_name(space.align_x)) + "\", \"" +
                         std::string(align_name(space.align_y)) + "\"]");
    }
    const std::size_t close = json.rfind('}');
    if (keys.empty() || close == std::string_view::npos) {
        return std::string(json);
    }
    return std::string(json.substr(0, close)) + keys + std::string(json.substr(close));
}
/// The tools, as Tool is in order: each its words and its icon. Moving a
/// widget is dragging it on the canvas.
struct ToolEntry {
    std::string_view label;
    std::string_view icon;
};
constexpr std::array<ToolEntry, 13> tool_entries{{
    {"Edit", "md-pencil"},
    {"Delete", "md-delete"},
    {"Grow", "md-arrow_expand_all"},
    {"Fill", "md-arrow_expand_horizontal"},
    {"Undo", "md-undo"},
    {"Redo", "md-redo"},
    {"+Row", "md-table_row_plus_after"},
    {"+Col", "md-table_column_plus_after"},
    {"-Row", "md-table_row_remove"},
    {"-Col", "md-table_column_remove"},
    {"Model", "md-database"},
    {"Preview", "md-play"},
    {"Sizes", "md-devices"},
}};

/// A value type's word, as names.json says it.
std::string_view type_word(sq::messaging::ValueType t) {
    using sq::messaging::ValueType;
    switch (t) {
        case ValueType::boolean:
            return "bool";
        case ValueType::integer:
            return "int";
        case ValueType::number:
            return "number";
        case ValueType::vec2:
            return "vec2";
        case ValueType::vec3:
            return "vec3";
        case ValueType::vec4:
            return "vec4";
        case ValueType::text:
            return "text";
        case ValueType::uids:
            return "uids";
        case ValueType::none:
            break;
    }
    return "";
}

/// An address's type and verbs, in a line: "bool · state set", "list of item".
std::string address_line(const sq::gui::NameEntry& e) {
    using sq::messaging::Verb;
    std::string out = !e.list.empty() ? "list of " + e.list : std::string(type_word(e.type));
    std::string verbs;
    for (const auto& [v, word] : {std::pair{Verb::state, "state"}, std::pair{Verb::event, "event"},
                                  std::pair{Verb::set, "set"}, std::pair{Verb::do_, "do"}}) {
        if (e.verbs.has(v)) {
            verbs += (verbs.empty() ? "" : " ") + std::string(word);
        }
    }
    if (!verbs.empty()) {
        out += (out.empty() ? "" : " | ") + verbs;
    }
    if (e.uid) {
        out += " | per row";
    }
    return out;
}

/// The address a tap line names: `do file.open "a.txt"`, `set settings.sound
/// false`; none for a navigation (push, back, ...).
std::string_view tap_address(std::string_view line) {
    for (const std::string_view verb : {"do ", "set "}) {
        if (line.starts_with(verb)) {
            const std::string_view rest = line.substr(verb.size());
            return rest.substr(0, rest.find(' '));
        }
    }
    return {};
}

/// "rows[1][0].nodes[2]" as "rows[1][0].nodes" and 2: the list it is in,
/// and where; nothing when it is not in a list (a scroll's node, a list's row).
std::optional<std::pair<std::string, std::size_t>> split_index(std::string_view path) {
    if (path.empty() || path.back() != ']') {
        return std::nullopt;
    }
    const std::size_t open = path.rfind('[');
    std::size_t index = 0;
    const auto [end, error] =
        std::from_chars(path.data() + open + 1, path.data() + path.size() - 1, index);
    if (open == std::string_view::npos || error != std::errc() ||
        end != path.data() + path.size() - 1) {
        return std::nullopt;
    }
    return std::pair{std::string(path.substr(0, open)), index};
}

std::string indexed(std::string_view list, std::size_t index) {
    return std::string(list) + "[" + std::to_string(index) + "]";
}

/// A table cell's row: "rows[1][0]" as "rows" and 1; nothing for a widget that
/// is not in a table's row (a stack's, a scroll's, a flow's).
std::optional<std::pair<std::string, std::size_t>> row_of(std::string_view path) {
    const auto cell = split_index(path);
    if (!cell) {
        return std::nullopt;
    }
    auto row = split_index(cell->first);
    if (!row || !row->first.ends_with("rows")) {
        return std::nullopt;
    }
    return row;
}

/// `path` as it reads once `gone` (a place in a list) is taken out: an index
/// in that list after it is one less.
std::string removed(std::string_view path, std::string_view gone) {
    const auto at = split_index(gone);
    if (!at) {
        return std::string(path);
    }
    const std::string open = at->first + "[";
    if (!path.starts_with(open)) {
        return std::string(path);
    }
    const char* const last = path.data() + path.size();
    std::size_t n = 0;
    const auto [end, error] = std::from_chars(path.data() + open.size(), last, n);
    if (error != std::errc() || end == last || *end != ']' || n <= at->second) {
        return std::string(path);
    }
    return indexed(at->first, n - 1) + std::string(end + 1, last);
}

/// `path` as it reads once a row goes in at `list`[`at`]: an index in that
/// list from `at` on is one more.
std::string shifted(std::string_view path, std::string_view list, std::size_t at) {
    const std::string open = std::string(list) + "[";
    if (!path.starts_with(open)) {
        return std::string(path);
    }
    const char* const last = path.data() + path.size();
    std::size_t n = 0;
    const auto [end, error] = std::from_chars(path.data() + open.size(), last, n);
    if (error != std::errc() || end == last || *end != ']' || n < at) {
        return std::string(path);
    }
    return indexed(list, n + 1) + std::string(end + 1, last);
}

void publish_text(sq::messaging::Telegraph& t, const sq::messaging::SnapshotKey& key,
                  std::string_view text) {
    const std::span<std::byte> room = t.snapshot(key, text.size());
    if (room.size() < text.size()) {
        return;
    }
    std::memcpy(room.data(), text.data(), text.size());
    static_cast<void>(t.publish(key, text.size()));
}

/// The screen a layout is laid out on: a phone's, in logical units.
constexpr sq::gui::Size portrait{360.0F, 760.0F};
constexpr sq::gui::Size landscape{760.0F, 360.0F};
/// Sizes: a phone (compact), a small tablet (medium), a big one on its side
/// (expanded), as squared's size classes have them.
constexpr std::array<sq::gui::Size, 3> class_sizes{
    {{360.0F, 760.0F}, {600.0F, 960.0F}, {1280.0F, 800.0F}}};

/// A preview's screen: its size (in dp, as a phone's or a tablet's window) and
/// the size classes that size has, so a layout's "when" shows as it would there.
void show_screen(sq::gui::LayoutView& view, sq::gui::Size size) {
    view.set_design_size(size);
    view.set_layout_class(sq::gui::layout_class_for(size.width, size.height));
}
constexpr std::array<std::string_view, 3> class_names{"compact", "medium", "expanded"};

std::string editor_workspace;
/// An address to show when the editor next acts (show_in_editor).
std::string editor_show;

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

/// Lines the message keeps room for: a longer one scrolls in them.
constexpr int message_lines = 2;

/// The message, always `message_lines` tall, a longer one scrolling inside
/// (Jesse, 2026-12-28: "the widgets move afterwards, instead of staying
/// where my eyes and fingers are"): a message that wrapped to another line
/// made the preview shorter, which fitted it again and moved the pads.
class SteadyMessage final : public sq::gui::Widget {
public:
    explicit SteadyMessage(std::unique_ptr<sq::gui::SelectableText> text) {
        auto scroll = std::make_unique<sq::gui::ScrollPane>();
        static_cast<void>(scroll->set_content(std::move(text)));
        scroll_ = &static_cast<sq::gui::ScrollPane&>(add_actor(std::move(scroll)));
    }
    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override {
        // As SelectableText measures its lines.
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

void show_in_editor(sq::Stage& stage, std::string workspace, std::string address) {
    const bool other = workspace != editor_workspace;
    editor_workspace = std::move(workspace);
    editor_show = std::move(address);
    if (other && stage.showing<EditorScreen>()) {
        stage.replace<EditorScreen>();  // made again, on that workspace
        return;
    }
    go_editor(stage);
}

void app_message(sq::Stage& stage, std::string_view session, std::string_view text) {
    constexpr std::string_view code = "code:";
    constexpr std::string_view show = "show ";
    if (!session.starts_with(code) || !text.starts_with(show)) {
        return;
    }
    show_in_editor(stage, std::string(session.substr(code.size())),
                   std::string(text.substr(show.size())));
}

sq::icons::IconFont& app_icons(sq::Stage& stage) {
    static sq::icons::IconFont icons;
    static bool tried = false;
    if (!tried) {
        tried = true;
        constexpr std::string_view path = "fonts/SymbolsNerdFontMono-Regular.ttf";
        if (sq::files::FileSystem* files = stage.files()) {
            const sq::files::MapResult font = files->map(sq::files::FileType::Internal, path);
            if (!font.has_value() || !icons.open(font->bytes()).has_value()) {
                std::fprintf(stderr, "sqide: %.*s does not open: no icons\n",
                             static_cast<int>(path.size()), path.data());
            }
        }
    }
    return icons;
}

sq::gui::DrawablePtr icon_for(void* stage, std::string_view name) {
    return app_icons(*static_cast<sq::Stage*>(stage)).icon(name);
}

void surface(void* stage, sq::graphics::Context& graphics) noexcept {
    sqterm::Glyphs::restore(&sqterm::glyphs(), graphics);
    static_cast<void>(app_icons(*static_cast<sq::Stage*>(stage)).restore(graphics));
}

bool has_layouts(const std::string& workspace) {
    std::error_code error;
    return !workspace.empty() &&
           fs::is_directory(sq::gui::layouts_home(workspace) / "layouts", error);
}

bool is_squared_app(const std::string& workspace) {
    std::error_code error;
    return !workspace.empty() &&
           (has_layouts(workspace) ||
            fs::is_regular_file(fs::path(workspace) / "sq" / "build" / "template.lua", error));
}

namespace {

/// The layouts folder made for an app that has none, so New can make its
/// first: sq/layouts in a template's app (sq/build is there, and the
/// template reads sq/layouts), else sq_app/layouts (the older shape).
/// Empty when it could not be made.
std::string make_layouts_folder(const std::string& workspace) {
    std::error_code error;
    const fs::path root(workspace);
    const fs::path folder = fs::is_directory(root / "sq" / "build", error)
                                ? root / "sq" / "layouts"
                                : root / "sq_app" / "layouts";
    fs::create_directories(folder, error);
    return error ? std::string() : folder.string();
}

}  // namespace

// ---- the model's part: sqgui's edits ------------------------------------------------------------

void Editor::save(sq::messaging::Telegraph& t) {
    while (const std::optional<LayoutSave> one = layout_saves().take()) {
        const auto last = written_.find(one->path);
        const LayoutSaved how =
            write_layout(*one, last != written_.end() ? std::optional(last->second) : std::nullopt);
        const std::uint64_t mark = text_mark(one->text);
        if (how.how == LayoutSaved::How::written) {
            written_[one->path] = mark;
        }
        publish_text(t, addresses::saved,
                     std::format(R"({{"path": {}, "how": {}, "why": {}, "mark": "{}"}})",
                                 json_string(one->path), static_cast<int>(how.how),
                                 json_string(how.why), mark));
    }
}

void Editor::go_to(std::string_view request) {
    const auto parsed = sq::data::parse_json(request);
    if (!parsed.has_value()) {
        return;
    }
    const std::string workspace = text_of(parsed->find("workspace"));
    const std::string file = text_of(parsed->find("file"));
    std::int64_t line = 1;
    if (const sq::data::JsonValue* n = parsed->find("line")) {
        if (const std::int64_t* v = n->signed_integer_if()) {
            line = *v;
        } else if (const std::uint64_t* u = n->unsigned_integer_if()) {
            line = static_cast<std::int64_t>(*u);
        }
    }
    const std::string socket = nvim_socket(workspace);
    std::error_code error;
    if (workspace.empty() || file.empty() || !fs::exists(socket, error)) {
        return;
    }
    // Normal mode from wherever it is, then :edit at the line; a space in the
    // name escaped for the command line.
    std::string escaped;
    for (const char c : file) {
        if (c == ' ' || c == '\\' || c == '|' || c == '"') {
            escaped += '\\';
        }
        escaped += c;
    }
    const std::string keys = "<C-\\><C-N>:edit +" +
                             std::to_string(std::max<std::int64_t>(1, line)) + " " + escaped +
                             "<CR>";
    std::string command;
    for (const std::string& e : environment(places_)) {
        const std::size_t eq = e.find('=');
        command += e.substr(0, eq + 1) + shell_quoted(e.substr(eq + 1)) + " ";
    }
    command += shell_quoted(places_.prefix + "/bin/nvim") + " --server " + shell_quoted(socket) +
               " --remote-send " + shell_quoted(keys) + " >/dev/null 2>&1";
    if (FILE* pipe = ::popen(command.c_str(), "r")) {
        static_cast<void>(::pclose(pipe));
    }
}

void Editor::describe(sq::messaging::Telegraph& t, std::string_view request) {
    const auto parsed = sq::data::parse_json(request);
    const std::string workspace = parsed.has_value() ? text_of(parsed->find("workspace")) : "";
    const std::string address = parsed.has_value() ? text_of(parsed->find("address")) : "";
    const auto answer = [&](std::string body) {
        publish_text(t, addresses::described,
                     "{\"address\": " + json_string(address) + ", " + body + "}");
    };
    const std::string socket = nvim_socket(workspace);
    std::error_code error;
    if (workspace.empty() || !fs::exists(socket, error)) {
        answer(R"("error": "Code is not running: open Code, then ask again")");
        return;
    }
    // luaeval's string: the request, in a Vim string ('' for ').
    std::string quoted;
    for (const char c : request) {
        quoted += c == '\'' ? std::string("''") : std::string(1, c);
    }
    const std::string expr = "luaeval('require(\"sqide\").describe_json(_A)', '" + quoted + "')";
    std::string command = "cd " + shell_quoted(workspace) + " && ";
    for (const std::string& e : environment(places_)) {
        const std::size_t eq = e.find('=');
        command += e.substr(0, eq + 1) + shell_quoted(e.substr(eq + 1)) + " ";
    }
    command += shell_quoted(places_.prefix + "/bin/nvim") + " --server " + shell_quoted(socket) +
               " --remote-expr " + shell_quoted(expr) + " 2>&1";
    std::string out;
    int status = -1;
    if (FILE* pipe = ::popen(command.c_str(), "r")) {
        std::array<char, 4096> buffer{};
        while (const std::size_t n = std::fread(buffer.data(), 1, buffer.size(), pipe)) {
            out.append(buffer.data(), n);
        }
        const int raw = ::pclose(pipe);
        status = WIFEXITED(raw) ? WEXITSTATUS(raw) : -1;
    }
    if (status != 0 || !sq::data::parse_json(out).has_value()) {
        answer("\"error\": " +
               json_string(out.empty() ? "Code's neovim did not answer" : out.substr(0, 400)));
        return;
    }
    answer("\"answer\": " + out);
}

void Editor::receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received) {
    if (received.telegram.address().name == addresses::go_to.name()) {
        go_to({reinterpret_cast<const char*>(received.data.data()), received.data.size()});
        return;
    }
    if (received.telegram.address().name == addresses::describe.name()) {
        describe(t, {reinterpret_cast<const char*>(received.data.data()), received.data.size()});
        return;
    }
    if (received.telegram.address().name == addresses::save.name()) {
        save(t);
        return;
    }
    if (received.telegram.address().name != addresses::edit.name()) {
        return;
    }
    const auto parsed = sq::data::parse_json(
        {reinterpret_cast<const char*>(received.data.data()), received.data.size()});
    const sq::data::JsonValue* args = parsed.has_value() ? parsed->find("args") : nullptr;
    if (!parsed.has_value() || args == nullptr || args->array_if() == nullptr) {
        publish_text(t, addresses::edited, R"({"status": 2, "output": "not an edit"})");
        return;
    }
    // As the terminal's commands run: its environment (PATH, HOME), as words.
    std::string prefix;
    for (const std::string& e : environment(places_)) {
        const std::size_t eq = e.find('=');
        prefix += e.substr(0, eq + 1) + shell_quoted(e.substr(eq + 1)) + " ";
    }
    prefix += shell_quoted(places_.prefix + "/bin/sqgui") + " --json --app " +
              shell_quoted(text_of(parsed->find("app")));
    // One edit (["set", ...]) or several in turn ([["set", ...], ["unset", ...]]),
    // stopping at the first refused: the properties' fields, saved together.
    std::vector<const sq::data::JsonValue::Array*> edits;
    const auto& list = *args->array_if();
    if (!list.empty() && list.front().array_if() != nullptr) {
        for (const auto& one : list) {
            if (one.array_if() != nullptr) {
                edits.push_back(one.array_if());
            }
        }
    } else {
        edits.push_back(&list);
    }
    std::string out;
    int status = 0;
    const auto run = [&](const std::string& command) {
        out.clear();
        status = -1;
        if (FILE* pipe = ::popen(command.c_str(), "r")) {
            std::array<char, 4096> buffer{};
            while (const std::size_t n = std::fread(buffer.data(), 1, buffer.size(), pipe)) {
                out.append(buffer.data(), n);
            }
            const int raw = ::pclose(pipe);
            status = WIFEXITED(raw) ? WEXITSTATUS(raw) : -1;
        }
    };
    // Several: one sqgui batch (checked once, one step for Undo), each edit
    // its words without the layout; an older sqgui has none, and they run
    // in turn.
    if (edits.size() > 1 && edits.front()->size() > 1) {
        const std::string layout = text_of(&(*edits.front())[1]);
        std::string words = "[";
        bool one_layout = true;
        for (const auto* edit : edits) {
            one_layout = one_layout && edit->size() > 1 && text_of(&(*edit)[1]) == layout;
            std::string one = "[" + json_string(text_of(&(*edit)[0]));
            for (std::size_t i = 2; i < edit->size(); ++i) {
                one += ", " + json_string(text_of(&(*edit)[i]));
            }
            words += (words.size() > 1 ? ", " : "") + one + "]";
        }
        words += "]";
        if (one_layout) {
            run(prefix + " batch " + shell_quoted(layout) + " " + shell_quoted(words) + " 2>&1");
            if (status != 2 || out.find("no command batch") == std::string::npos) {
                if (status == 127) {
                    out = "sqgui is not installed: pkg install sqgui";
                }
                publish_text(t, addresses::edited,
                             "{\"status\": " + std::to_string(status) +
                                 ", \"output\": " + json_string(out) + "}");
                return;
            }
        }
    }
    for (const auto* edit : edits) {
        std::string command = prefix;
        for (const auto& arg : *edit) {
            command += " " + shell_quoted(text_of(&arg));
        }
        command += " 2>&1";
        run(command);
        if (status == 127) {
            out = "sqgui is not installed: pkg install sqgui";
        }
        if (status != 0) {
            break;
        }
    }
    publish_text(
        t, addresses::edited,
        "{\"status\": " + std::to_string(status) + ", \"output\": " + json_string(out) + "}");
}

// ---- the screen's widgets ----------------------------------------------------------------------

class EditorView::Canvas final : public sq::gui::Widget {
public:
    explicit Canvas(EditorView& owner) noexcept : owner_(owner) {}

    /// Every finger in it is its own: it hands each to a part (both pads at once).
    [[nodiscard]] sq::gui::Actor* hit(float local_x, float local_y,
                                      bool require_touchable) noexcept override {
        if (!visible() || (require_touchable && !touchable()) || !contains(local_x, local_y)) {
            return nullptr;
        }
        return this;
    }
    /// The preview over all of it; the pads, small, in its bottom corners.
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override {
        EditorView& o = owner_;
        if (o.sizes_) {
            // Sizes: three columns, each a name over its preview.
            const float w = width() / static_cast<float>(o.size_views_.size());
            for (std::size_t k = 0; k < o.size_views_.size(); ++k) {
                const float x = w * static_cast<float>(k);
                const float name = o.size_labels_[k]->preferred_size(painter, skin).height;
                o.size_labels_[k]->set_bounds(x + gap, 0.0F, std::max(0.0F, w - (2.0F * gap)),
                                              name);
                o.size_views_[k]->set_bounds(x + gap, name, std::max(0.0F, w - (2.0F * gap)),
                                             std::max(0.0F, height() - name));
                o.size_labels_[k]->validate_layout(painter, skin);
                o.size_views_[k]->invalidate_layout();
                o.size_views_[k]->validate_layout(painter, skin);
            }
            return;
        }
        // The preview on top; under it, a strip of its own for the pads (as
        // Pixel Studio's): the camera's on the left, Lock and Zoom beside
        // it, the pointer's on the right. Nothing over the preview. The pads
        // are the same in the UI's units at any zoom: the preview has the rest.
        const float side = std::min(setting(pad_size_setting), height() * 0.4F);
        const float strip = side + (2.0F * gap);
        const sq::gui::Size room{width(), std::max(0.0F, height() - strip)};
        o.view_->set_bounds(0.0F, 0.0F, room.width, room.height);
        // Another width (a turn, the UI's zoom): the screen fitted again. Only
        // another height (a line of the tools or the texts above it): the
        // camera stays, so nothing under your eyes or fingers moves.
        if (room.width != o.view_room_.width || o.view_room_.height <= 0.0F) {
            o.view_->fit();
        }
        o.view_room_ = room;
        const float top = std::max(0.0F, height() - side - gap);
        o.camera_->set_bounds(gap, top, side, side);
        o.pad_->set_bounds(std::max(0.0F, width() - side - gap), top, side, side);
        // Lock over Zoom, a column beside the camera pad, as tall as it.
        const float toggle = std::max(skin.minimum_touch_size, side * 0.5F);
        o.lock_button_->set_bounds(o.camera_->x() + side + gap, top + side - (2.0F * toggle),
                                   toggle, toggle);
        o.zoom_button_->set_bounds(o.camera_->x() + side + gap, top + side - toggle, toggle,
                                   toggle);
        // Each pad named at its top left; the problems over the preview.
        for (const auto& [label, pad] :
             {std::pair{o.camera_name_, static_cast<sq::gui::Widget*>(o.camera_)},
              std::pair{o.pointer_name_, static_cast<sq::gui::Widget*>(o.pad_)}}) {
            const sq::gui::Size size = label->preferred_size(painter, skin);
            label->set_bounds(pad->x() + 6.0F, pad->y() + 4.0F, size.width, size.height);
        }
        o.problems_->set_bounds(margin, margin, std::max(0.0F, width() - (2.0F * margin)),
                                std::max(0.0F, height() - (2.0F * margin)));
        for (sq::gui::Widget* part :
             {static_cast<sq::gui::Widget*>(o.view_), static_cast<sq::gui::Widget*>(o.camera_),
              static_cast<sq::gui::Widget*>(o.pad_), static_cast<sq::gui::Widget*>(o.camera_name_),
              static_cast<sq::gui::Widget*>(o.pointer_name_),
              static_cast<sq::gui::Widget*>(o.lock_button_),
              static_cast<sq::gui::Widget*>(o.zoom_button_),
              static_cast<sq::gui::Widget*>(o.problems_)}) {
            part->invalidate_layout();
            part->validate_layout(painter, skin);
        }
    }
    bool pointer_event(const sq::gui::PointerEvent& event) override {
        return owner_.canvas_pointer(event);
    }
    [[nodiscard]] bool keeps_fingers(float local_x, float local_y) const override {
        return owner_.canvas_keeps_fingers(local_x, local_y);
    }
    bool pinch(const sq::gui::PinchEvent& event) override { return owner_.canvas_pinch(event); }

private:
    EditorView& owner_;
};

class EditorView::Overlay final : public sq::gui::Widget {
public:
    explicit Overlay(EditorView& owner) noexcept : owner_(owner) { set_touchable(false); }

    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
               float stage_y) const override {
        owner_.paint_overlay(painter, skin, stage_x, stage_y);
    }

private:
    EditorView& owner_;
};

void EditorView::build_body(bool wide) {
    built_wide_ = wide;
    palette_buttons_.clear();
    tool_buttons_.clear();
    detail_labels_.clear();
    shown_.clear();
    texts_inputs_.reset();  // new labels: their texts set again
    auto body = std::make_unique<sq::gui::Table>();

    auto title = std::make_unique<sq::gui::Label>();
    title_ = title.get();
    auto where = std::make_unique<sq::gui::Label>();
    where->set_muted(true);
    where_ = where.get();

    // The palette: a button an entry, scrolled along; one dragged toward the
    // canvas is put in where it is dropped.
    auto strip = std::make_unique<Scroller>(wide ? Scroller::Axis::y : Scroller::Axis::x);
    strip->set_on_drag_out(&EditorView::palette_dragged, this, wide ? -1.0F : 1.0F);
    auto entries = std::make_unique<sq::gui::Table>();
    const std::size_t count = palette_.entries.size() + (palette_.problems.empty() ? 0 : 1);
    for (std::size_t i = 0; i < count; ++i) {
        const bool problems = i == palette_.entries.size();
        const std::string label =
            problems ? std::format("! {}", palette_.problems.size())
                     : palette_.entries[i].label + (palette_.entries[i].hand_made ? " *" : "");
        auto b = std::make_unique<sq::gui::Button>(label, [this, i] { palette_tapped(i); });
        if (!problems && !palette_.entries[i].icon.empty()) {
            if (sq::gui::DrawablePtr icon = icon_for(&stage_, palette_.entries[i].icon)) {
                b->set_icon(std::move(icon));
            }
        }
        palette_buttons_.push_back(b.get());
        if (wide) {
            entries->add(std::move(b)).fill_x().grow_x().pad(sq::gui::Insets{.bottom = gap});
            entries->row();
        } else {
            entries->add(std::move(b)).fill().grow_x().pad(sq::gui::Insets{.right = gap});
        }
    }
    static_cast<void>(strip->set_content(std::move(entries)));
    palette_strip_ = strip.get();

    auto slot = std::make_unique<sq::gui::Space>();
    canvas_slot_ = slot.get();

    // What is selected, a line each (one in landscape), then the message.
    auto details = std::make_unique<sq::gui::Table>();
    for (std::size_t k = 0; k < (wide ? 1 : detail_lines); ++k) {
        auto l = std::make_unique<sq::gui::Label>();
        detail_labels_.push_back(l.get());
        details->add(std::move(l)).fill_x().grow_x();
        details->row();
    }
    auto message = message_text(stage_);
    message_label_ = message.get();
    details->add(std::make_unique<SteadyMessage>(std::move(message))).fill_x().grow_x();

    // The tools: a button each, in lines that wrap (columns in landscape).
    auto tools = std::make_unique<sq::gui::Flow>(wide ? sq::gui::Flow::Direction::column
                                                      : sq::gui::Flow::Direction::row);
    tools->set_spacing(gap);
    for (std::size_t i = 0; i < tool_entries.size(); ++i) {
        auto b = std::make_unique<sq::gui::Button>(std::string(tool_entries[i].label),
                                                   [this, i] { use(static_cast<Tool>(i)); });
        if (sq::gui::DrawablePtr icon = icon_for(&stage_, tool_entries[i].icon)) {
            b->set_icon(std::move(icon));
        }
        tool_buttons_.push_back(static_cast<sq::gui::Button*>(tools->add(std::move(b))));
    }

    if (!wide) {
        // Portrait (the keyboard's way): the file and path, the palette, the
        // canvas, what is selected, the tools along the bottom.
        body->add(std::move(title))
            .fill_x()
            .grow_x()
            .pad(sq::gui::Insets{.left = margin, .top = margin * 0.5F, .right = margin});
        body->row();
        body->add(std::move(where))
            .fill_x()
            .grow_x()
            .pad(sq::gui::Insets{.left = margin, .right = margin});
        body->row();
        body->add(std::move(strip))
            .fill_x()
            .grow_x()
            .pad(sq::gui::Insets{.left = margin, .top = gap, .right = margin, .bottom = gap});
        body->row();
        body->add(std::move(slot)).fill().grow();
        body->row();
        body->add(std::move(details))
            .fill_x()
            .grow_x()
            .pad(sq::gui::Insets{.left = margin, .top = gap, .right = margin});
        body->row();
        body->add(std::move(tools))
            .fill_x()
            .grow_x()
            .pad(sq::gui::Insets{.left = margin, .top = gap, .right = margin, .bottom = margin});
    } else {
        // Landscape, as Pixel Studio is: the file along the top; the tools
        // down the left; the palette down the right; the canvas between,
        // what is selected beneath it.
        body->add(std::move(title))
            .column_span(3)
            .fill_x()
            .grow_x()
            .pad(sq::gui::Insets{.left = margin, .top = margin * 0.5F, .right = margin});
        body->row();
        body->add(std::move(where))
            .column_span(3)
            .fill_x()
            .grow_x()
            .pad(sq::gui::Insets{.left = margin, .right = margin});
        body->row();
        body->add(std::move(tools))
            .fill_y()
            .align(sq::gui::Alignment::start, sq::gui::Alignment::start)
            .pad(sq::gui::Insets{.left = margin, .top = gap, .bottom = margin});
        auto middle = std::make_unique<sq::gui::Table>();
        middle->add(std::move(slot)).fill().grow();
        middle->row();
        middle->add(std::move(details)).fill_x().grow_x().pad(sq::gui::Insets{.top = gap});
        body->add(std::move(middle))
            .fill()
            .grow()
            .pad(sq::gui::Insets{.left = gap, .top = gap, .right = gap, .bottom = margin});
        body->add(std::move(strip))
            .fill_y()
            .pad(sq::gui::Insets{.top = gap, .right = margin, .bottom = margin});
    }
    static_cast<void>(holder_->set_content(std::move(body)));
}

EditorView::Inputs EditorView::inputs() const noexcept {
    Inputs in;
    in.shown = shown_generation_;
    in.skin = skin_;
    in.selected = view_ != nullptr ? view_->selected() : sq::gui::LayoutView::none;
    in.file = file_;
    in.files = book_.size();
    in.camera = static_cast<std::uint8_t>(camera_mode_);
    in.layout = layout_.has_value();
    in.preview = preview_;
    in.sizes = sizes_;
    in.bad = message_bad_;
    if (layout_ && view_ != nullptr) {
        // Every widget's place in the design, mixed into one number: a
        // layout pass that moves one is seen, and nothing is made.
        std::uint64_t mixed = 1469598103934665603ULL;
        const auto mix = [&mixed](float value) noexcept {
            mixed ^= std::bit_cast<std::uint32_t>(value);
            mixed *= 1099511628211ULL;
        };
        const sq::gui::Size screen = view_->design_size();
        mix(screen.width);
        mix(screen.height);
        for (std::size_t i = 0; i < layout_->nodes().size(); ++i) {
            const sq::gui::Rectangle at = view_->design_bounds_of(i);
            mix(at.x);
            mix(at.y);
            mix(at.width);
            mix(at.height);
        }
        in.places = mixed;
    }
    return in;
}

void EditorView::show_texts() {
    if (title_ == nullptr) {
        return;  // not made yet: the first layout makes them
    }
    const Inputs in = inputs();
    if (texts_inputs_ == in && texts_path_ == path_ && texts_message_ == message_) {
        return;  // the same as last time: no text made
    }
    texts_inputs_ = in;
    texts_path_ = path_;
    texts_message_ = message_;
    std::vector<std::string> now;
    std::string title = "GUI editor";
    if (book_.size() > 0) {
        title += "  |  " + book_.name(file_) + ".json  (" + std::to_string(file_ + 1) + "/" +
                 std::to_string(book_.size()) + ")";
    }
    // How many the audit found here: each said when its widget is selected.
    if (const std::size_t found = findings().size(); found > 0) {
        title += "  |  " + std::to_string(found) + " to check";
    }
    now.push_back(std::move(title));
    now.push_back(path_.empty() ? "nothing selected" : path_);
    const std::vector<std::string> lines = describe();
    for (std::size_t k = 0; k < detail_labels_.size(); ++k) {
        now.push_back(k < lines.size() ? lines[k] : std::string());
    }
    const bool bad = message_bad_ && !preview_ && !sizes_;
    now.push_back(sizes_     ? std::string("Sizes: a phone, a small tablet, a big one, as the app "
                                           "shows them. Back to edit.")
                  : preview_ ? std::string("Preview: as the app shows it. Back to edit.")
                             : message_);
    now.emplace_back(bad ? "bad" : "");
    now.emplace_back(preview_ ? "preview" : "");
    now.emplace_back(sizes_ ? "sizes" : "");
    now.emplace_back(std::to_string(static_cast<int>(camera_mode_)));
    if (now == shown_) {
        return;
    }
    shown_ = now;
    title_->set_text(now[0]);
    where_->set_text(now[1]);
    for (std::size_t k = 0; k < detail_labels_.size(); ++k) {
        detail_labels_[k]->set_text(now[2 + k]);
    }
    set_message(*message_label_, now[2 + detail_labels_.size()]);
    message_label_->set_muted(!bad);
    const auto preview = static_cast<std::size_t>(Tool::preview);
    if (preview < tool_buttons_.size()) {
        tool_buttons_[preview]->set_text(preview_ ? "Back" : "Preview");
    }
    const auto sizes = static_cast<std::size_t>(Tool::sizes);
    if (sizes < tool_buttons_.size()) {
        tool_buttons_[sizes]->set_text(sizes_ ? "Back" : "Sizes");
    }
}

void EditorView::show_problems() {
    // When the file did not read: why, in the build's words, a line each.
    auto lines = std::make_unique<sq::gui::Table>();
    const auto& problems = book_.problems();
    if (!layout_ && book_.size() == 0 && problems.empty()) {
        auto none = std::make_unique<sq::gui::Label>(
            "No layouts yet. New, in the menu, makes the first in sq/layouts/; "
            "the build turns each into C++ (sqgui-gen).");
        none->set_overflow(sq::gui::TextOverflow::wrap);
        lines->add(std::move(none)).fill_x().grow_x();
        lines->row();
    }
    if (!layout_) {
        for (const sq::gui::FileProblem& p : problems) {
            lines->add(std::make_unique<sq::gui::Label>(p.where + ": " + p.what)).fill_x().grow_x();
            lines->row();
        }
    }
    lines->add(std::make_unique<sq::gui::Space>()).grow_y();
    static_cast<void>(problems_->set_content(std::move(lines)));
}

sq::gui::Rectangle EditorView::view_rect() const noexcept {
    return {canvas_->x() + view_->x(), canvas_->y() + view_->y(), view_->width(), view_->height()};
}

void EditorView::palette_tapped(std::size_t i) {
    if (i < palette_.entries.size()) {
        insert({palette_.entries[i].label, palette_.entries[i].json}, path_);
    } else if (!palette_.problems.empty()) {
        // The problems' entry: the first, and how many.
        const PaletteProblem& p = palette_.problems.front();
        message_ = p.where + ": " + p.what;
        if (palette_.problems.size() > 1) {
            message_ += std::format(" (and {} more)", palette_.problems.size() - 1);
        }
        message_bad_ = true;
    }
}

void EditorView::palette_dragged(void* context, sq::gui::Widget& pressed, float stage_x,
                                 float stage_y, Scroller::DragPhase phase) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    const auto found = std::ranges::find(self.palette_buttons_, &pressed);
    if (found == self.palette_buttons_.end()) {
        return;
    }
    const auto i = static_cast<std::size_t>(std::distance(self.palette_buttons_.begin(), found));
    const sq::gui::Rectangle mine = sq::gui::root_bounds(self);
    const float x = stage_x - mine.x;
    const float y = stage_y - mine.y;
    using Phase = Scroller::DragPhase;
    switch (phase) {
        case Phase::begin:
            if (i < self.palette_.entries.size()) {
                self.dragged_ = i;
                self.drag_x_ = x;
                self.drag_y_ = y;
            }
            return;
        case Phase::move:
            self.drag_x_ = x;
            self.drag_y_ = y;
            return;
        case Phase::drop:
            if (self.dragged_) {
                const std::size_t kind = *self.dragged_;
                self.dragged_.reset();
                // Put in after what it was dropped on (at the end, dropped on nothing).
                if (self.layout_ && inside(self.view_rect(), x, y)) {
                    self.drop({self.palette_.entries[kind].label, self.palette_.entries[kind].json},
                              self.drop_at(x, y));
                }
            }
            return;
        case Phase::cancel:
            self.dragged_.reset();
            return;
    }
}

// ---- the screen
// -----------------------------------------------------------------------------------

EditorView::EditorView(sq::Stage& stage)
    : stage_(stage),
      drawers_(stage),
      workspace_(editor_workspace),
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
    // The Table, then the canvas over its slot, the overlay, the drawers.
    holder_ = &static_cast<sq::gui::MarginContainer&>(
        add_actor(std::make_unique<sq::gui::MarginContainer>()));
    auto canvas = std::make_unique<Canvas>(*this);
    view_ = &static_cast<sq::gui::LayoutView&>(
        canvas->add_actor(std::make_unique<sq::gui::LayoutView>()));
    camera_ =
        &static_cast<sq::gui::Joystick&>(canvas->add_actor(std::make_unique<sq::gui::Joystick>()));
    pad_ =
        &static_cast<sq::gui::TrackPad&>(canvas->add_actor(std::make_unique<sq::gui::TrackPad>()));
    // The pads' names, and the file's problems, over them.
    const auto name = [&canvas](std::string text) {
        auto label = std::make_unique<sq::gui::Label>(std::move(text));
        label->set_muted(true);
        label->set_touchable(false);
        return &static_cast<sq::gui::Label&>(canvas->add_actor(std::move(label)));
    };
    camera_name_ = name("camera");
    // The camera pad's two modes, a small toggle each beside it.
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
    pointer_name_ = name("pointer");
    auto problems = std::make_unique<sq::gui::MarginContainer>();
    problems->set_touchable(false);
    problems_ = &static_cast<sq::gui::MarginContainer&>(canvas->add_actor(std::move(problems)));
    for (std::size_t k = 0; k < size_views_.size(); ++k) {
        auto size = std::make_unique<sq::gui::LayoutView>();
        show_screen(*size, class_sizes[k]);
        size->set_preview(true);
        size->set_visible(false);
        size_views_[k] = &static_cast<sq::gui::LayoutView&>(canvas->add_actor(std::move(size)));
        auto label = std::make_unique<sq::gui::Label>(std::string(class_names[k]));
        label->set_muted(true);
        label->set_touchable(false);
        label->set_visible(false);
        size_labels_[k] = &static_cast<sq::gui::Label&>(canvas->add_actor(std::move(label)));
    }
    canvas_ = &static_cast<Canvas&>(add_actor(std::move(canvas)));
    overlay_ = &static_cast<Overlay&>(add_actor(std::make_unique<Overlay>(*this)));
    view_->set_on_select(&EditorView::selected, this);
    view_->set_on_grab(&EditorView::grabbed, this);
    show_screen(*view_, portrait);
    camera_->set_on_held(&EditorView::held, this);
    camera_->set_dead_zone(camera_dead_zone);
    pad_->set_on_move(&EditorView::moved, this);
    pad_->set_on_tap(&EditorView::tapped, this);
    drawers_.set(screen_items(stage_), make_tabs());
    drawers_.attach(*this);  // over this screen, behind their tags
    if (sq::gui::Drawer* right = drawers_.right()) {
        right->set_on_change(&EditorView::drawer_changed, this);
        right->set_pin_from(sq::gui::WidthClass::expanded);  // beside the work on a tablet
    }
    read_again();
}

EditorView::~EditorView() = default;

void EditorView::read_again() {
    desk_.read();
    palette_ = read_palette(workspace_);
    built_wide_.reset();  // the palette's buttons made again
    open(file_);
}

void EditorView::open(std::size_t i) {
    file_ = book_.size() == 0 ? 0 : i % book_.size();
    layout_ = book_.compile(file_);
    path_.clear();
    show_pending_ = true;
    sizes_pending_ = sizes_;
    tree_dirty_ = true;
    model_dirty_ = true;
    screens_dirty_ = true;
    invalidate_layout();
}

void EditorView::show_address(const std::string& address) {
    // The open file first, then the others in turn.
    const std::size_t was = file_;
    for (std::size_t k = 0; k < book_.size(); ++k) {
        const std::size_t i = (file_ + k) % book_.size();
        if (i != file_ || !layout_) {
            open(i);
        }
        if (const std::vector<std::size_t> users = users_of(address); !users.empty()) {
            reselect_ = layout_path(*layout_, users.front());
            message_ = address + ": " + std::to_string(users.size()) + " widget" +
                       (users.size() == 1 ? "" : "s") + " in " + book_.name(file_);
            message_bad_ = false;
            show_pending_ = true;
            invalidate_layout();
            return;
        }
    }
    if (file_ != was) {
        open(was);  // none binds it: back where it was
    }
    message_ = "no widget binds " + address + " (Model lists the addresses)";
    message_bad_ = true;
}

sq::gui::Size EditorView::preferred_size(sq::gui::Painter& /*painter*/,
                                         const sq::gui::Skin& /*skin*/) const {
    return {320.0F, 480.0F};  // it grows to fill the screen
}

void EditorView::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    skin_ = &skin;  // the audit's (findings())
    {
        // The preview in the skin's colours: what is selected and the pointer
        // in its accent.
        sq::gui::LayoutView::Colors colors;
        colors.backdrop = skin.surface;
        colors.screen = skin.control;
        colors.outline = skin.accent;
        colors.pointer = skin.accent;
        view_->set_colors(colors);
    }
    if (show_pending_) {
        show_pending_ = false;
        ++shown_generation_;  // the texts and the audit read it again
        if (layout_) {
            sq::gui::LayoutHooks hooks;
            hooks.icon = &icon_for;  // the layout's icons, as the app draws them
            hooks.context = &stage_;
            // The same file again (after an edit, or Read again): the camera
            // stays where it was, so what you were looking at stays put; a
            // new file is fitted.
            const bool again =
                !shown_name_.empty() && file_ < book_.size() && book_.name(file_) == shown_name_;
            const sq::gui::LayoutView::Camera camera = view_->camera();
            static_cast<void>(view_->show(*layout_, skin, hooks));
            if (again) {
                view_->set_camera(camera);
            }
            shown_name_ = file_ < book_.size() ? std::string(book_.name(file_)) : std::string();
        } else {
            shown_name_.clear();
            view_->clear_layout();
        }
        view_->set_pointer_shown(true);
        show_problems();
        // After an edit: what it moved or put in, selected again.
        if (layout_ && !reselect_.empty()) {
            for (std::size_t i = 0; i < layout_->nodes().size(); ++i) {
                if (layout_path(*layout_, i) == reselect_) {
                    view_->select(i);
                    path_ = reselect_;
                    break;
                }
            }
        }
        reselect_.clear();
    }
    if (sizes_pending_) {
        // The three sizes: the open file, as the app shows it, each fitted.
        sizes_pending_ = false;
        ++shown_generation_;
        sq::gui::LayoutHooks hooks;
        hooks.icon = &icon_for;
        hooks.context = &stage_;
        for (sq::gui::LayoutView* size : size_views_) {
            if (layout_) {
                static_cast<void>(size->show(*layout_, skin, hooks));
            } else {
                size->clear_layout();
            }
        }
    }
    if (!built_wide_ || *built_wide_ != wide()) {
        build_body(wide());
    }
    show_texts();
    // The drawers first: pinned (a tablet), the right one takes its room
    // beside the work, which is laid out in the rest.
    drawers_.place(width(), height(), painter, skin);
    float room = width();
    if (const sq::gui::Drawer* right = drawers_.right(); right != nullptr && right->pinned()) {
        room = std::max(0.0F, right->panel_bounds().x);
    }
    // A drawer open (sliding) leaves the work beside it, never over the canvas.
    float left = 0.0F;
    covered_ = drawers_.covering();
    if (covered_ > 0.0F) {
        left = covered_;
    } else if (covered_ < 0.0F) {
        room = std::min(room, width() + covered_);
    }
    holder_->set_bounds(left, 0.0F, std::max(0.0F, room - left), height());
    holder_->invalidate_layout();
    holder_->validate_layout(painter, skin);
    // The canvas over its slot.
    const sq::gui::Rectangle mine = sq::gui::root_bounds(*this);
    const sq::gui::Rectangle slot = sq::gui::root_bounds(*canvas_slot_);
    canvas_->set_bounds(slot.x - mine.x, slot.y - mine.y, slot.width, slot.height);
    canvas_->invalidate_layout();
    canvas_->validate_layout(painter, skin);
    overlay_->set_bounds(0.0F, 0.0F, width(), height());
    sq::gui::Widget::layout(painter, skin);
}

void EditorView::act(double delta_seconds) {
    sq::gui::Widget::act(delta_seconds);
    // Settings' GUI editor, changed (or at first): the pointer's speed, the pads' size.
    if (const sq::preferences::Preferences* kept = sqterm::preferences();
        kept != nullptr && kept->generation() != settings_seen_) {
        settings_seen_ = kept->generation();
        pad_->set_speed(setting(pointer_speed_setting));
        invalidate_layout();
    }
    since_tap_ += delta_seconds;
    if (pointer_grab_ && !pad_->touched()) {
        // The pad's finger lifted: the grabbed widget goes where the pointer is.
        pointer_grab_ = false;
        grabbed(this, sq::gui::LayoutView::GrabPhase::drop, grabbed_.value_or(0),
                view_->pointer_x(), view_->pointer_y());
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
    if (!editor_show.empty()) {
        show_address(std::exchange(editor_show, {}));
    }
    act_pads(delta_seconds);
    // A drawer sliding: the work laid out again beside it, as it goes.
    if (drawers_.covering() != covered_) {
        invalidate_layout();
    }
    keep_camera();
    show_texts();
    // The drawer's pages made again here, never from inside a button's tap.
    if (tree_dirty_) {
        tree_dirty_ = false;
        show_tree();
    }
    if (model_dirty_) {
        model_dirty_ = false;
        show_model();
    }
    if (screens_dirty_) {
        screens_dirty_ = false;
        show_screens();
    }
}

void EditorView::watch_pad(const sq::gui::Widget& part, const sq::gui::PointerEvent& local) {
    using sq::gui::PointerAction;
    if (&part == pad_) {
        if (local.action == PointerAction::down && !pad_finger_) {
            pad_finger_ = local.pointer_id;
            pad_down_x_ = local.x;
            pad_down_y_ = local.y;
            pad_dragged_ = false;
        }
        if (pad_finger_ && *pad_finger_ == local.pointer_id) {
            pad_finger_x_ = local.x;
            pad_finger_y_ = local.y;
            pad_dragged_ =
                pad_dragged_ || std::hypot(local.x - pad_down_x_, local.y - pad_down_y_) >
                                    sq::gui::TrackPad::tap_slop;
            if (local.action != PointerAction::move && local.action != PointerAction::down) {
                pad_finger_.reset();
            }
        }
    }
}

void EditorView::act_pads(double seconds) {
    // A finger dragged to the pointer pad's edge: the pointer keeps going
    // that way, at one steady speed, as if the pad went on. Not a finger
    // that went down there and has not moved: that is a tap on its way,
    // and the pointer stays where the tap is meant.
    if (pad_finger_ && pad_dragged_ && pad_->touched() && !preview_) {
        const float w = pad_->width();
        const float h = pad_->height();
        const auto push = [](float at, float side) {
            const float band = side * edge_band;
            if (at < band) {
                return -1.0F;
            }
            if (at > side - band) {
                return 1.0F;
            }
            return 0.0F;
        };
        const float px = push(pad_finger_x_, w);
        const float py = push(pad_finger_y_, h);
        if (px != 0.0F || py != 0.0F) {
            // The same speed into a corner as along an edge.
            const float across =
                px != 0.0F && py != 0.0F ? std::numbers::sqrt2_v<float> * 0.5F : 1.0F;
            const float step = setting(edge_speed_setting) * across * static_cast<float>(seconds);
            moved(this, px * step, py * step);
            request_frame();  // the pointer goes on while the finger stays
        }
    }
}

void EditorView::set_camera_mode(CameraMode mode) {
    camera_mode_ = mode;  // first: the toggles' own callbacks then find it so
    if (mode == CameraMode::locked) {
        locked_at_ = view_->camera();
    }
    lock_button_->set_checked(mode == CameraMode::locked);
    zoom_button_->set_checked(mode == CameraMode::zoom);
    message_ = mode == CameraMode::locked ? "camera: locked (Lock again: unlock)"
               : mode == CameraMode::zoom ? "camera: zoom (push up, in; down, out)"
                                          : "camera: pan";
    message_bad_ = false;
}

void EditorView::keep_camera() noexcept {
    if (camera_mode_ == CameraMode::locked) {
        view_->set_camera(locked_at_);
    }
}

const std::vector<sq::gui::AuditFinding>& EditorView::findings() const {
    // squared's audit over the widgets the view built, at the size and the
    // classes it shows: a touch's size, an exit in a thumb's reach. Run
    // again only when what it reads has changed.
    Inputs in = inputs();
    // What only the texts read.
    in.selected = 0;
    in.file = 0;
    in.files = 0;
    in.camera = 0;
    in.bad = false;
    if (findings_inputs_ == in) {
        return findings_;
    }
    findings_inputs_ = in;
    findings_.clear();
    if (!layout_ || skin_ == nullptr || preview_ || sizes_) {
        return findings_;
    }
    std::vector<sq::gui::Widget*> widgets(layout_->nodes().size(), nullptr);
    for (std::size_t i = 0; i < widgets.size(); ++i) {
        widgets[i] = view_->widget_of(i);
    }
    const sq::gui::Size screen = view_->design_size();
    const sq::gui::LayoutClass classes =
        view_->layout_class().value_or(sq::gui::layout_class_of(*view_));
    findings_ = sq::gui::audit(*layout_, widgets, *skin_, screen, classes);
    return findings_;
}

std::vector<std::string> EditorView::describe() const {
    const std::size_t node = view_->selected();
    if (!layout_ || node == sq::gui::LayoutView::none) {
        return {"Tap a widget, or point at one and tap the pad."};
    }
    const LayoutNode& n = layout_->nodes()[node];
    std::vector<std::string> lines;
    // Its audit's finding first: what to change, before what it is.
    for (const sq::gui::AuditFinding& found : findings()) {
        if (found.node == node) {
            lines.push_back("To check: " + found.what);
            break;
        }
    }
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
    // What the model says of it: the address's type and verbs.
    const std::string_view bound = layout_->text(n.bind_text);
    const std::string_view tapped = tap_address(layout_->text(n.tap));
    if (const sq::gui::NameEntry* e = book_.schema().find(!bound.empty() ? bound : tapped)) {
        talks += "  (" + address_line(*e) + ")";
    }
    lines.push_back(talks.empty() ? "binds nothing, sends nothing" : talks);

    std::string cell;
    const auto add = [&cell](std::string_view word) {
        cell += (cell.empty() ? "" : " | ") + std::string(word);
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
    add(std::to_string(static_cast<int>(at.width)) + "x" +
        std::to_string(static_cast<int>(at.height)) + " at " +
        std::to_string(static_cast<int>(at.x)) + "," + std::to_string(static_cast<int>(at.y)));
    lines.push_back(std::move(cell));
    return lines;
}

void EditorView::paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
                       float stage_y) const {
    paint_background(painter, skin, {stage_x, stage_y, width(), height()});
}

void EditorView::paint_gaps(sq::gui::Painter& painter, const sq::gui::Skin& skin, Drop at, float ox,
                            float oy) const {
    const sq::gui::Rectangle r = view_->bounds_of(at.node);
    if (at.where == Drop::Where::onto) {
        painter.stroke_rectangle({ox + r.x, oy + r.y, r.width, r.height}, skin.accent, 3.0F);
        return;
    }
    // Every gap among the widget's neighbours, faint: between them and, in a
    // table, between its rows; the one it would land in, in the accent.
    const Layout::Nodes nodes = layout_->nodes();
    const auto parent = layout_parent(*layout_, at.node);
    const std::size_t first = parent ? *parent + 1 : 0;
    const std::size_t last = parent ? *parent + 1 + nodes[*parent].inside : nodes.size();
    const bool down = parent && nodes[*parent].type == NodeType::flow && nodes[*parent].vertical;
    const bool table = row_of(layout_path(*layout_, at.node)).has_value();
    const sq::gui::Rectangle around = parent
                                          ? view_->bounds_of(*parent)
                                          : sq::gui::Rectangle{0.0F, 0.0F, view_rect().width, 0.0F};
    // A row's extent, its top and bottom, as it is walked.
    float top = 0.0F;
    float bottom = 0.0F;
    bool in_row = false;
    bool target_row = false;
    const auto end_row = [&] {
        if (!in_row) {
            return;
        }
        const auto line = [&](float y, bool chosen) {
            painter.fill_rectangle({ox + around.x, oy + y - (chosen ? 2.0F : 0.5F), around.width,
                                    chosen ? 4.0F : 1.0F},
                                   chosen ? skin.accent : skin.border);
        };
        line(top, target_row && at.where == Drop::Where::above);
        line(bottom, target_row && at.where == Drop::Where::below);
    };
    for (std::size_t n = first; n < last; n = n + 1 + nodes[n].inside) {
        const sq::gui::Rectangle b = view_->bounds_of(n);
        if (table && (n == first || nodes[n].new_row)) {
            end_row();
            top = b.y;
            bottom = b.y + b.height;
            in_row = true;
            target_row = false;
        }
        top = std::min(top, b.y);
        bottom = std::max(bottom, b.y + b.height);
        target_row = target_row || n == at.node;
        const bool before = n == at.node && at.where == Drop::Where::before;
        const bool after = n == at.node && at.where == Drop::Where::after;
        if (down) {
            painter.fill_rectangle(
                {ox + b.x, oy + b.y - (before ? 2.0F : 0.5F), b.width, before ? 4.0F : 1.0F},
                before ? skin.accent : skin.border);
            if (after) {
                painter.fill_rectangle({ox + b.x, oy + b.y + b.height - 2.0F, b.width, 4.0F},
                                       skin.accent);
            }
        } else {
            painter.fill_rectangle(
                {ox + b.x - (before ? 2.0F : 0.5F), oy + b.y, before ? 4.0F : 1.0F, b.height},
                before ? skin.accent : skin.border);
            if (after) {
                painter.fill_rectangle({ox + b.x + b.width - 2.0F, oy + b.y, 4.0F, b.height},
                                       skin.accent);
            }
        }
    }
    end_row();
}

std::array<sq::gui::Rectangle, 3> EditorView::handles_of(std::size_t node) const {
    std::array<sq::gui::Rectangle, 3> h{};
    if (!layout_ || node >= layout_->nodes().size() || !row_of(layout_path(*layout_, node))) {
        return h;  // only a table cell's widget has a span, a grow and a fill
    }
    const sq::gui::Rectangle r = view_->bounds_of(node);
    // Inside it, so a touch on one is on it; smaller on a small widget.
    const float side = std::min(handle_side, std::min(r.width, r.height) / 3.0F);
    if (side <= 0.0F) {
        return h;
    }
    h[0] = {r.x + r.width - side, r.y + ((r.height - side) * 0.5F), side, side};  // span
    h[1] = {r.x + ((r.width - side) * 0.5F), r.y + r.height - side, side, side};  // grow
    h[2] = {r.x + r.width - side, r.y + r.height - side, side, side};             // fill
    return h;
}

EditorView::Handle EditorView::handle_at(float x, float y) const {
    const std::size_t node = view_->selected();
    if (node == sq::gui::LayoutView::none) {
        return Handle::none;
    }
    // A grab starts past the touch's slop: a touch near one is on it.
    const auto h = handles_of(node);
    Handle best = Handle::none;
    float nearest = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < h.size(); ++i) {
        if (h[i].width <= 0.0F) {
            continue;
        }
        const float d =
            std::hypot(x - (h[i].x + (h[i].width * 0.5F)), y - (h[i].y + (h[i].height * 0.5F)));
        if (d < h[i].width + handle_reach && d < nearest) {
            nearest = d;
            best = static_cast<Handle>(i + 1);
        }
    }
    return best;
}

std::vector<std::size_t> EditorView::after_in_row(std::size_t node) const {
    std::vector<std::size_t> after;
    const Layout::Nodes nodes = layout_->nodes();
    const auto parent = layout_parent(*layout_, node);
    const std::size_t first = parent ? *parent + 1 : 0;
    const std::size_t last = parent ? *parent + 1 + nodes[*parent].inside : nodes.size();
    bool seen = false;
    for (std::size_t n = first; n < last; n = n + 1 + nodes[n].inside) {
        if (seen && nodes[n].new_row) {
            break;
        }
        if (seen) {
            after.push_back(n);
        }
        seen = seen || n == node;
    }
    return after;
}

std::string EditorView::handle_value(float x, float y) const {
    const std::size_t node = view_->selected();
    if (!layout_ || node == sq::gui::LayoutView::none) {
        return {};
    }
    const LayoutNode& n = layout_->nodes()[node];
    const sq::gui::Rectangle r = view_->bounds_of(node);
    if (handle_ == Handle::span) {
        // Right: one more for each cell after it whose middle it passes;
        // left: one less for each column's width of its own it comes back.
        const std::size_t span = std::max<std::size_t>(n.span, 1);
        std::size_t to = span;
        for (const std::size_t next : after_in_row(node)) {
            const sq::gui::Rectangle b = view_->bounds_of(next);
            if (x <= b.x + (b.width * 0.5F)) {
                break;
            }
            to += std::max<std::size_t>(layout_->nodes()[next].span, 1);
        }
        if (to == span && x < r.x + r.width) {
            const float column = r.width / static_cast<float>(span);
            const auto back = static_cast<std::size_t>((r.x + r.width - x) / column + 0.5F);
            to = span - std::min(back, span - 1);
        }
        return to <= 1 ? std::string() : std::to_string(to);
    }
    // Grow and fill: from how it is, dragged right turns across on and left
    // off; down turns up and down on and up off. A handle's width snaps it.
    const float snap = handle_side;
    const bool was_x = handle_ == Handle::grow ? n.grow_x : n.fill_x;
    const bool was_y = handle_ == Handle::grow ? n.grow_y : n.fill_y;
    const float dx = x - handle_x_;
    const float dy = y - handle_y_;
    const bool on_x = dx > snap ? true : dx < -snap ? false : was_x;
    const bool on_y = dy > snap ? true : dy < -snap ? false : was_y;
    return on_x && on_y ? "both" : on_x ? "x" : on_y ? "y" : "";
}

void EditorView::paint_handles(sq::gui::Painter& painter, const sq::gui::Skin& skin, float ox,
                               float oy) const {
    const std::size_t node = view_->selected();
    if (!layout_ || node == sq::gui::LayoutView::none || node >= layout_->nodes().size()) {
        return;
    }
    const auto h = handles_of(node);
    for (std::size_t i = 0; i < h.size(); ++i) {
        if (h[i].width <= 0.0F) {
            continue;
        }
        const bool held = static_cast<std::size_t>(handle_) == i + 1;
        const sq::gui::Rectangle at{ox + h[i].x, oy + h[i].y, h[i].width, h[i].height};
        painter.fill_rectangle(at, held ? skin.accent : skin.surface);
        painter.stroke_rectangle(at, skin.accent, 1.5F);
    }
    if (handle_ == Handle::none) {
        return;
    }
    const sq::gui::Rectangle preview = view_rect();
    const float x = drag_x_ - preview.x;
    const float y = drag_y_ - preview.y;
    const std::string value = handle_value(x, y);
    if (handle_ == Handle::span) {
        // The columns it would take: to the right edge of the last cell taken.
        const sq::gui::Rectangle r = view_->bounds_of(node);
        float right = r.x + r.width;
        std::size_t to = 1;
        std::from_chars(value.data(), value.data() + value.size(), to);
        const std::size_t span = std::max<std::size_t>(layout_->nodes()[node].span, 1);
        std::size_t taken = span;
        for (const std::size_t next : after_in_row(node)) {
            if (taken >= to) {
                break;
            }
            const sq::gui::Rectangle b = view_->bounds_of(next);
            right = b.x + b.width;
            taken += std::max<std::size_t>(layout_->nodes()[next].span, 1);
        }
        if (to < span) {
            right = r.x + (r.width * static_cast<float>(to) / static_cast<float>(span));
        }
        painter.stroke_rectangle({ox + r.x, oy + r.y, right - r.x, r.height}, skin.accent, 2.0F);
    }
    static constexpr std::array<std::string_view, 4> names{"", "span", "grow", "fill"};
    const std::string label = std::string(names[static_cast<std::size_t>(handle_)]) + ": " +
                              (value.empty() ? (handle_ == Handle::span ? "1" : "none") : value);
    const sq::gui::Size size = painter.measure_text(label);
    const sq::gui::Rectangle chip{ox + x - (size.width * 0.5F) - margin,
                                  oy + y - size.height - (margin * 3.0F),
                                  size.width + (margin * 2.0F), size.height + margin};
    painter.fill_rectangle(chip, skin.accent);
    painter.draw_text(label, chip.x + margin, chip.y + (margin * 0.5F), skin.text);
}

void EditorView::paint_overlay(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
                               float stage_y) const {
    const sq::gui::Rectangle preview = view_rect();
    if (sizes_) {
        return;  // the three sizes: nothing of editing over them
    }
    if (!dragged_ && !grabbed_ && !preview_) {
        paint_handles(painter, skin, stage_x + preview.x, stage_y + preview.y);
    }
    if (dragged_ || grabbed_) {
        // Where it would go: the space it would take, or a bar on the side of
        // the widget it would go beside.
        if (const Drop at = drop_at(drag_x_, drag_y_); at.node != sq::gui::LayoutView::none) {
            paint_gaps(painter, skin, at, stage_x + preview.x, stage_y + preview.y);
        }
        // What is dragged, under the finger: above it, so the finger hides none.
        const sq::gui::Rectangle chip{0.0F, 0.0F, palette_width, button_height};
        const sq::gui::Rectangle at{drag_x_ - (chip.width * 0.5F),
                                    drag_y_ - chip.height - (margin * 2.0F), chip.width,
                                    chip.height};
        painter.fill_rectangle({stage_x + at.x, stage_y + at.y, at.width, at.height}, skin.accent);
        const std::string label =
            dragged_ ? std::string(palette_.entries[*dragged_].label)
                     : std::string(sq::gui::node_type_name(layout_->nodes()[*grabbed_].type));
        const sq::gui::Size size = painter.measure_text(label);
        painter.draw_text(label, stage_x + at.x + ((at.width - size.width) * 0.5F),
                          stage_y + at.y + ((at.height - size.height) * 0.5F), skin.text);
    }
}

// ---- editing
// --------------------------------------------------------------------------------------

namespace {

/// sqgui's edits (`set`, `unset`, `insert`, `remove`, `move`: its command
/// line's words, without the layout), one after another on `text`.
[[nodiscard]] sqgui::Changed edits_of(std::string text,
                                      std::span<const std::vector<std::string>> edits) {
    std::string did;
    for (const std::vector<std::string>& e : edits) {
        const auto at = e.size() > 1 ? sqgui::parse_path(e[1]) : std::nullopt;
        if (!at) {
            return std::unexpected("not a place in the file");
        }
        const std::string_view verb = e[0];
        std::expected<std::string, std::string> made = std::unexpected("not an edit");
        if (verb == "set" && e.size() > 2) {
            did = "Set " + e[1];
            made = sqgui::set_value(text, *at, e[2]);
        } else if (verb == "unset") {
            did = "Unset " + e[1];
            made = sqgui::unset_value(text, *at);
        } else if (verb == "insert" && e.size() > 2) {
            did = "Added at " + e[1];
            made = sqgui::insert_value(text, *at, e[2]);
        } else if (verb == "remove") {
            did = "Deleted " + sqgui::words_of(text, e[1]);
            made = sqgui::remove_value(text, *at);
        } else if (verb == "move" && e.size() > 2) {
            if (const auto to = sqgui::parse_path(e[2])) {
                did = "Moved " + sqgui::words_of(text, e[1]);
                made = sqgui::move_value(text, *at, *to);
            }
        }
        if (!made) {
            return std::unexpected(std::move(made.error()));
        }
        text = std::move(*made);
    }
    return sqgui::Change{std::move(text), {}, std::move(did)};
}

}  // namespace

void EditorView::request(std::vector<std::string> args, std::string then) {
    request_all({std::move(args)}, std::move(then));
}

void EditorView::request_all(std::vector<std::vector<std::string>> edits, std::string then) {
    if (book_.size() == 0 || edits.empty()) {
        return;
    }
    made(desk_.apply(file_, edits_of(desk_.text(file_), edits), path_), std::move(then));
}

void EditorView::made(const std::expected<sqgui::Change, std::string>& change, std::string then) {
    message_bad_ = !change;
    message_ = change ? change->did : change.error();
    if (!change) {
        layout_ = book_.compile(file_);  // the refused text's tables, made the old one's again
        return;
    }
    open(file_);
    reselect_ = std::move(then);
    save_layouts();
}

void EditorView::turned(const std::optional<sqgui::History::Turn>& turn, bool back) {
    message_bad_ = false;
    if (!turn) {
        message_ = back ? "nothing to undo" : "nothing to redo";
        return;
    }
    message_ = (back ? "Undone: " : "Again: ") + turn->did;
    open(file_);
    reselect_ = turn->select;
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
    message_ = news.said;
    message_bad_ = news.bad;
    if (news.reread == file_) {
        open(file_);
    }
}

// ---- the properties sheet -----------------------------------------------------------------------

namespace {

/// How many suggestions a key offers, at most: its menu (a Choice) scrolls.
constexpr std::size_t suggestion_count = 200;

}  // namespace

void EditorView::open_properties() {
    const std::size_t node = view_->selected();
    fields_.clear();
    const auto add = [&](std::string key, std::string_view value) {
        fields_.push_back({std::move(key), std::string(value), std::string(value)});
    };
    if (layout_ && path_.empty() && book_.size() > 0 &&
        book_.kind(file_) == sq::gui::LayoutKind::pane) {
        // Nothing selected on a pane: the pane's own shape, its file's keys.
        const sq::data::JsonValue& root = book_.root(file_);
        const auto word = [&](std::string_view key) -> std::string {
            const sq::data::JsonValue* v = root.find(key);
            if (v == nullptr) {
                return {};
            }
            if (const std::string* s = v->string_if()) {
                return *s == "center" ? std::string() : *s;
            }
            if (const bool* b = v->boolean_if()) {
                return *b ? "true" : "";
            }
            return {};
        };
        for (const std::string_view key : {"place", "modal", "fit", "title", "close"}) {
            add(std::string(key), word(key));
        }
        open_sheet("Pane  |  " + book_.name(file_), {});
        return;
    }
    if (!layout_ || node == sq::gui::LayoutView::none || path_.empty()) {
        message_ = "select a widget first";
        message_bad_ = true;
        return;
    }
    const LayoutNode& n = layout_->nodes()[node];
    switch (n.type) {
        case NodeType::label:
        case NodeType::check_box:
        case NodeType::text_field:
            add("text", layout_->text(n.text));
            add("bind", layout_->text(n.bind_text));
            add("style", layout_->text(n.style));
            break;
        case NodeType::button:
            add("text", layout_->text(n.text));
            add("tap", layout_->text(n.tap));
            add("icon", layout_->text(n.icon));
            add("style", layout_->text(n.style));
            break;
        case NodeType::slider:
        case NodeType::progress_bar:
            add("bind", layout_->text(n.bind_text));
            add("style", layout_->text(n.style));
            break;
        case NodeType::number_field: {
            // Its range and step (a node without numbers: 0 to 100, none).
            const std::span<const float> numbers = layout_->numbers();
            const auto number = [&](std::size_t which, float otherwise) {
                return n.has_numbers && std::size_t{n.numbers} + which < numbers.size()
                           ? numbers[n.numbers + which]
                           : otherwise;
            };
            add("min", std::format("{}", number(0, 0.0F)));
            add("max", std::format("{}", number(1, 100.0F)));
            const float step = number(2, 0.0F);
            add("step", step > 0.0F ? std::format("{}", step) : "");
            add("bind", layout_->text(n.bind_text));
            add("style", layout_->text(n.style));
            break;
        }
        case NodeType::image:
            add("text", layout_->text(n.text));
            break;
        case NodeType::help:
            add("text", layout_->text(n.text));  // what its card says
            add("style", layout_->text(n.style));
            break;
        case NodeType::choice: {
            // Its items, one a line in the layout: here "Off, On".
            std::string items(layout_->text(n.text));
            for (std::size_t at = items.find('\n'); at != std::string::npos;
                 at = items.find('\n', at)) {
                items.replace(at, 1, ", ");
            }
            add("items", items);
            add("bind", layout_->text(n.bind_text));
            add("style", layout_->text(n.style));
            break;
        }
        case NodeType::custom:
            add("name", layout_->text(n.text));
            break;
        default:
            break;  // no words: its cell's options only
    }
    // Its tooltip: one of the layout's extras, beside the nodes.
    add("tooltip", layout_->extra(node, sq::gui::NodeKey::tooltip));
    // Its help card: the words of a help marker beside it in its row.
    if (n.type != NodeType::help) {
        const auto marker = help_beside(node);
        add("help", marker ? layout_->text(layout_->nodes()[*marker].text) : std::string_view());
    }
    // Its cell: pad, span, grow, fill, align, as words.
    const auto cell = [&](std::string key, std::string value) {
        fields_.push_back({std::move(key), value, value, true});
    };
    const auto both = [](bool x, bool y) -> std::string {
        return x && y ? "both" : x ? "x" : y ? "y" : "";
    };
    cell("pad", n.pad >= 0.0F ? std::format("{}", n.pad) : "");
    cell("span", n.span > 1 ? std::to_string(n.span) : "");
    cell("grow", both(n.grow_x, n.grow_y));
    cell("fill", both(n.fill_x, n.fill_y));
    const auto name = [](sq::gui::Alignment a) -> std::string {
        return a == sq::gui::Alignment::start ? "start"
               : a == sq::gui::Alignment::end ? "end"
                                              : "center";
    };
    cell("align",
         n.align_x == sq::gui::Alignment::center && n.align_y == sq::gui::Alignment::center ? ""
         : n.align_y == sq::gui::Alignment::center ? name(n.align_x)
                                                   : name(n.align_x) + " " + name(n.align_y));
    open_sheet("Properties  |  " + path_, path_);
}

std::optional<std::size_t> EditorView::help_beside(std::size_t node) const {
    if (!layout_ || node >= layout_->nodes().size()) {
        return std::nullopt;
    }
    // The next node in the same list (past what this one holds), in the
    // same row: a help marker there is this widget's.
    const Layout::Nodes nodes = layout_->nodes();
    const std::size_t next = node + 1 + nodes[node].inside;
    if (next < nodes.size() && nodes[next].type == NodeType::help && !nodes[next].new_row &&
        layout_parent(*layout_, next) == layout_parent(*layout_, node)) {
        return next;
    }
    return std::nullopt;
}

void EditorView::open_sheet(std::string title, std::string path) {
    // A popup at the top, over the palette and the preview: the keyboard
    // covers the bottom.
    sq::gui::Popups* popups = sq::gui::popups_of(*this);
    if (popups == nullptr) {
        return;
    }
    PropertiesSheet::Hooks hooks;
    hooks.context = this;
    hooks.save = &EditorView::sheet_save;
    hooks.cancel = &EditorView::sheet_cancel;
    hooks.suggest = &EditorView::sheet_suggest;
    hooks.pick_icon = &EditorView::sheet_pick_icon;
    const sq::gui::Rectangle here = sq::gui::root_bounds(*this);
    // In landscape, the whole height below the bar: a short screen showed
    // three rows. Upright, the top 60%: the keyboard covers the rest.
    const float tall = wide() ? here.height - top_bar - margin : (here.height * 0.6F) - top_bar;
    const sq::gui::Size size{here.width, std::max(240.0F, tall)};
    auto sheet = std::make_unique<PropertiesSheet>(std::move(title), fields_, hooks, size);
    PropertiesSheet* made = sheet.get();
    if (popups->open(*this, std::move(sheet), {here.x, here.y + top_bar, here.width, 0.0F},
                     sq::gui::PopupPlace::below, &EditorView::sheet_closed, this) == nullptr) {
        return;
    }
    sheet_ = made;
    popups_ = popups;
    sheet_open_ = true;
    sheet_path_ = std::move(path);
}

void EditorView::close_properties() {
    if (sheet_ != nullptr && popups_ != nullptr) {
        popups_->close(*sheet_);  // sheet_closed forgets it
    }
    sheet_open_ = false;
}

// ---- the New sheet ------------------------------------------------------------------------------

void EditorView::open_new() {
    sq::gui::Popups* popups = sq::gui::popups_of(*this);
    if (popups == nullptr || new_sheet_ != nullptr || workspace_.empty()) {
        return;
    }
    NewLayoutSheet::Hooks hooks;
    hooks.context = this;
    hooks.make = &EditorView::new_make;
    hooks.cancel = &EditorView::new_cancel;
    // At the top, under the bar, as the properties: the keyboard has the bottom.
    const sq::gui::Rectangle here = sq::gui::root_bounds(*this);
    auto sheet = std::make_unique<NewLayoutSheet>(
        hooks, sq::gui::Size{here.width, (here.height * 0.6F) - top_bar});
    NewLayoutSheet* made = sheet.get();
    if (popups->open(*this, std::move(sheet), {here.x, here.y + top_bar, here.width, 0.0F},
                     sq::gui::PopupPlace::below, &EditorView::new_closed, this) == nullptr) {
        return;
    }
    new_sheet_ = made;
    popups_ = popups;
}

void EditorView::new_make(void* context, std::string name, std::string_view kind,
                          std::string_view shape) {
    auto& self = *static_cast<EditorView*>(context);
    if (self.new_sheet_ != nullptr && self.popups_ != nullptr) {
        self.popups_->close(*self.new_sheet_);  // after the tap: the Ui waits
    }
    // sqgui new NAME KIND SHAPE: it says why a name will not do (the bar
    // shows it); once made, it is opened.
    self.open_after_ = name;
    // An app's first layout: its folder made first (sqgui new needs one).
    if (!has_layouts(self.workspace_) && make_layouts_folder(self.workspace_).empty()) {
        self.message_ = "could not make the layouts folder (sq/layouts/)";
        self.message_bad_ = true;
        return;
    }
    self.ask_sqgui({"new", std::move(name), std::string(kind), std::string(shape)});
}

void EditorView::ask_sqgui(const std::vector<std::string>& args) {
    if (workspace_.empty()) {
        // Never a tap that does nothing: say why.
        message_ = "open a workspace first: sqgui edits a workspace's app";
        message_bad_ = true;
        return;
    }
    std::string list = "[";
    for (const std::string& a : args) {
        list += (list.size() > 1 ? ", " : "") + json_string(a);
    }
    list += "]";
    const std::string app = (fs::path(workspace_) / "sq_app").string();
    const std::string request = "{\"app\": " + json_string(app) + ", \"args\": " + list + "}";
    reselect_.clear();
    message_ = "...";
    message_bad_ = false;
    static_cast<void>(stage_.telegraph().do_(addresses::edit, std::string_view(request)));
}

void EditorView::open_rename() {
    sq::gui::Popups* popups = sq::gui::popups_of(*this);
    if (popups == nullptr || rename_sheet_ != nullptr || book_.size() == 0) {
        return;
    }
    NameSheet::Hooks hooks;
    hooks.context = this;
    hooks.done = &EditorView::rename_done;
    hooks.cancel = &EditorView::rename_cancel;
    const sq::gui::Rectangle here = sq::gui::root_bounds(*this);
    const std::string& now = book_.name(file_);
    auto sheet = std::make_unique<NameSheet>("Rename " + now, now, "Rename", hooks,
                                             sq::gui::Size{here.width, here.height * 0.4F});
    NameSheet* made = sheet.get();
    if (popups->open(*this, std::move(sheet), {here.x, here.y + top_bar, here.width, 0.0F},
                     sq::gui::PopupPlace::below, &EditorView::rename_closed, this) == nullptr) {
        return;
    }
    rename_sheet_ = made;
    popups_ = popups;
}

void EditorView::rename_done(void* context, std::string name) {
    auto& self = *static_cast<EditorView*>(context);
    if (self.rename_sheet_ != nullptr && self.popups_ != nullptr) {
        self.popups_->close(*self.rename_sheet_);  // after the tap: the Ui waits
    }
    const std::string now = self.book_.name(self.file_);
    if (name == now) {
        return;
    }
    // Opened by its new name once it is read again; sqgui says why not.
    self.open_after_ = name;
    self.ask_sqgui({"rename", now, std::move(name)});
}

void EditorView::rename_cancel(void* context) {
    auto& self = *static_cast<EditorView*>(context);
    if (self.rename_sheet_ != nullptr && self.popups_ != nullptr) {
        self.popups_->close(*self.rename_sheet_);
    }
}

void EditorView::rename_closed(void* context) noexcept {
    static_cast<EditorView*>(context)->rename_sheet_ = nullptr;
}

void EditorView::make_landing() {
    if (book_.size() == 0) {
        return;
    }
    const std::string& name = book_.name(file_);
    if (book_.kind(file_) == sq::gui::LayoutKind::pane) {
        message_ = name + " is a pane: the landing is a screen";
        message_bad_ = true;
        return;
    }
    if (name == book_.landing()) {
        message_ = name + " is the landing already";
        message_bad_ = false;
        return;
    }
    // sqgui landing NAME: squared_main's push changed in its C++.
    ask_sqgui({"landing", name});
}

void EditorView::new_cancel(void* context) {
    auto& self = *static_cast<EditorView*>(context);
    if (self.new_sheet_ != nullptr && self.popups_ != nullptr) {
        self.popups_->close(*self.new_sheet_);
    }
}

void EditorView::new_closed(void* context) noexcept {
    static_cast<EditorView*>(context)->new_sheet_ = nullptr;
}

void EditorView::sheet_closed(void* context) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    self.sheet_ = nullptr;
    self.sheet_open_ = false;
    if (self.picker_ != nullptr && self.popups_ != nullptr) {
        self.popups_->close(*self.picker_);
    }
}

void EditorView::sheet_save(void* context, const std::vector<PropertyField>& fields) {
    auto& self = *static_cast<EditorView*>(context);
    self.fields_ = fields;
    self.save_properties();
    if (self.sheet_open_ && self.sheet_ != nullptr) {
        self.sheet_->say(self.message_, self.message_bad_);  // why it did not
    }
}

void EditorView::sheet_cancel(void* context) {
    static_cast<EditorView*>(context)->close_properties();
}

std::vector<std::string> EditorView::sheet_suggest(void* context, std::string_view key) {
    return static_cast<const EditorView*>(context)->suggestions(key);
}

void EditorView::sheet_pick_icon(void* context, std::size_t field) {
    static_cast<EditorView*>(context)->open_picker(field);
}

void EditorView::picker_closed(void* context) noexcept {
    static_cast<EditorView*>(context)->picker_ = nullptr;
}

void EditorView::save_properties() {
    std::vector<std::vector<std::string>> edits;
    for (const Field& f : fields_) {
        if (f.value == f.was || f.key == "help") {
            continue;  // help: a marker of its own, last (below)
        }
        if (f.cell) {
            auto made = cell_edits(f, sheet_path_);
            if (!made) {
                message_ = f.key + ": " + made.error();
                message_bad_ = true;
                return;  // the sheet stays open, to be put right
            }
            for (auto& e : *made) {
                edits.push_back(std::move(e));
            }
            continue;
        }
        // The file's own key (a pane's shape), or the selected widget's.
        const std::string at = sheet_path_.empty() ? f.key : sheet_path_ + "." + f.key;
        if (f.key == "modal" || f.key == "fit" || f.key == "close") {
            // true, as JSON; false is the file without it.
            edits.push_back(f.value.empty() ? std::vector<std::string>{"unset", at}
                                            : std::vector<std::string>{"set", at, "true"});
            continue;
        }
        if (f.key == "items") {
            // "Off, On": a list of words, each trimmed; none empty.
            std::string list = "[";
            std::size_t count = 0;
            for (std::string_view rest = f.value; !rest.empty();) {
                const std::size_t comma = std::min(rest.find(','), rest.size());
                std::string_view item = rest.substr(0, comma);
                while (!item.empty() && item.front() == ' ') {
                    item.remove_prefix(1);
                }
                while (!item.empty() && item.back() == ' ') {
                    item.remove_suffix(1);
                }
                if (!item.empty()) {
                    list += (count++ == 0 ? "" : ", ") + json_string(std::string(item));
                }
                rest.remove_prefix(std::min(comma + 1, rest.size()));
            }
            if (count == 0) {
                message_ = "items: one or more, a comma between (Off, On)";
                message_bad_ = true;
                return;  // the sheet stays open, to be put right
            }
            edits.push_back({"set", at, list + "]"});
            continue;
        }
        if (!f.value.empty() && (f.key == "min" || f.key == "max" || f.key == "step")) {
            // A number, as JSON; the build checks the range.
            char* end = nullptr;
            const double number = std::strtod(f.value.c_str(), &end);
            if (end == f.value.c_str() || *end != '\0' || !std::isfinite(number)) {
                message_ = f.key + ": a number";
                message_bad_ = true;
                return;  // the sheet stays open, to be put right
            }
            edits.push_back({"set", at, f.value});
            continue;
        }
        if (f.value.empty()) {
            edits.push_back({"unset", at});
        } else {
            // As a JSON string, always: sqgui reads "true" or "3" as JSON.
            edits.push_back({"set", at, json_string(f.value)});
        }
    }
    // The help card last: putting a marker in after the widget moves none
    // of the paths the edits above name.
    for (const Field& f : fields_) {
        if (f.key != "help" || f.value == f.was || !layout_) {
            continue;
        }
        const std::size_t node = view_->selected();
        if (const auto marker = help_beside(node)) {
            const std::string at = layout_path(*layout_, *marker);
            edits.push_back(f.value.empty() ? std::vector<std::string>{"remove", at}
                                            : std::vector<std::string>{"set", at + ".text",
                                                                       json_string(f.value)});
        } else if (const std::size_t open = sheet_path_.rfind('['); open != std::string::npos) {
            // After the widget in its list: its index, one on.
            const std::size_t index = std::stoul(sheet_path_.substr(open + 1));
            edits.push_back({"insert",
                             sheet_path_.substr(0, open) + "[" + std::to_string(index + 1) + "]",
                             "{\"type\": \"help\", \"text\": " + json_string(f.value) + "}"});
        }
    }
    const std::string path = sheet_path_;
    close_properties();
    if (edits.empty()) {
        message_ = "no change";
        message_bad_ = false;
        return;
    }
    request_all(std::move(edits), path);
}

std::optional<EditorView::Grid> EditorView::grid() const {
    const std::size_t node = view_->selected();
    if (!layout_ || node == sq::gui::LayoutView::none || node >= layout_->nodes().size()) {
        return std::nullopt;
    }
    // A cell's path is ROWS[r][c]: the table's rows, its row, its column.
    const auto cell = split_index(path_);
    const auto row = cell ? split_index(cell->first) : std::nullopt;
    if (!row || !row->first.ends_with("rows")) {
        return std::nullopt;
    }
    Grid g{row->first, row->second, cell->second, {{}}};
    const Layout::Nodes nodes = layout_->nodes();
    const std::optional<std::size_t> holder = layout_parent(*layout_, node);
    const std::size_t first = holder ? *holder + 1 : 0;
    const std::size_t end = holder ? *holder + 1 + nodes[*holder].inside : nodes.size();
    for (std::size_t i = first; i < end; i = i + 1 + nodes[i].inside) {
        if (nodes[i].new_row && i != first) {
            g.cells.emplace_back();
        }
        g.cells.back().push_back(i);
    }
    if (g.row >= g.cells.size()) {
        return std::nullopt;
    }
    return g;
}

void EditorView::use_grid(Tool tool) {
    const auto g = grid();
    if (!g) {
        message_ = "select a cell of a table first";
        message_bad_ = true;
        return;
    }
    const Layout::Nodes nodes = layout_->nodes();
    constexpr std::string_view space = R"({"type": "space"})";
    const auto is_space = [&](std::size_t n) { return nodes[n].type == NodeType::space; };
    const auto cell = [&](std::size_t r, std::size_t c) { return indexed(indexed(g->rows, r), c); };
    switch (tool) {
        case Tool::add_row: {
            // Below this one, as many empty cells as it has.
            std::string row = "[";
            for (std::size_t c = 0; c < g->cells[g->row].size(); ++c) {
                row += (c > 0 ? ", " : "") + std::string(space);
            }
            row += "]";
            request({"insert", indexed(g->rows, g->row + 1), row}, cell(g->row + 1, 0));
            return;
        }
        case Tool::add_column: {
            // An empty cell after this column, in every row (at the end of a
            // shorter one).
            std::vector<std::vector<std::string>> edits;
            for (std::size_t r = 0; r < g->cells.size(); ++r) {
                const std::size_t at = std::min(g->column + 1, g->cells[r].size());
                edits.push_back({"insert", cell(r, at), std::string(space)});
            }
            request_all(std::move(edits), cell(g->row, g->column + 1));
            return;
        }
        case Tool::remove_row: {
            if (!std::ranges::all_of(g->cells[g->row], is_space)) {
                message_ = "only an empty row goes: every cell a Space";
                message_bad_ = true;
                return;
            }
            request({"remove", indexed(g->rows, g->row)}, "");
            return;
        }
        case Tool::remove_column: {
            std::vector<std::vector<std::string>> edits;
            for (std::size_t r = 0; r < g->cells.size(); ++r) {
                if (g->column >= g->cells[r].size()) {
                    continue;  // a shorter row: nothing there
                }
                if (!is_space(g->cells[r][g->column])) {
                    message_ =
                        "only an empty column goes: " + cell(r, g->column) + " is not a Space";
                    message_bad_ = true;
                    return;
                }
                edits.push_back({"remove", cell(r, g->column)});
            }
            request_all(std::move(edits), "");
            return;
        }
        default:
            return;
    }
}

std::vector<std::string> EditorView::suggestions(std::string_view key) const {
    std::vector<std::string> found;
    Field f;  // what is offered for an empty one: everything
    f.key = std::string(key);
    f.cell = key == "pad" || key == "span" || key == "grow" || key == "fill" || key == "align";
    const auto offer = [&](std::string s) {
        if (found.size() < suggestion_count && s.starts_with(f.value) && s != f.value) {
            found.push_back(std::move(s));
        }
    };
    if (f.cell) {
        const std::array<std::string_view, 4> none{};
        const auto& words =
            f.key == "pad"    ? std::array<std::string_view, 4>{"4", "8", "16", "24"}
            : f.key == "span" ? std::array<std::string_view, 4>{"2", "3", "4", ""}
            : f.key == "align"
                ? std::array<std::string_view, 4>{"start", "center", "end", "start start"}
            : f.key == "grow" || f.key == "fill"
                ? std::array<std::string_view, 4>{"both", "x", "y", ""}
                : none;
        for (const std::string_view w : words) {
            if (!w.empty()) {
                offer(std::string(w));
            }
        }
        return found;
    }
    if (f.key == "bind") {
        for (const sq::gui::NameEntry& e : book_.schema().names) {
            offer(e.name);
        }
    } else if (f.key == "tap") {
        offer("back");
        for (const sq::gui::LayoutTarget& t : book_.targets()) {
            offer((t.kind == sq::gui::LayoutKind::pane ? "open " : "push ") + t.name);
        }
        for (const std::string& name : book_.schema().screens) {
            offer("push " + name);  // a C++ screen (squared's Settings, or the app's)
        }
        for (const sq::gui::NameEntry& e : book_.schema().names) {
            if (e.verbs.has(sq::messaging::Verb::do_)) {
                offer("do " + e.name);
            }
        }
        offer("quit");
    }
    return found;
}

const sq::data::JsonValue* EditorView::node_json(std::string_view path) const {
    if (book_.size() == 0) {
        return nullptr;
    }
    // rows[1][0].rows[0][2]: keys and indexes, in turn.
    const sq::data::JsonValue* at = &book_.root(file_);
    std::size_t i = 0;
    while (i < path.size() && at != nullptr) {
        if (path[i] == '.') {
            ++i;
        } else if (path[i] == '[') {
            const std::size_t close = path.find(']', i);
            std::size_t n = 0;
            if (close == std::string_view::npos ||
                std::from_chars(path.data() + i + 1, path.data() + close, n).ec != std::errc()) {
                return nullptr;
            }
            const auto* list = at->array_if();
            at = list != nullptr && n < list->size() ? &(*list)[n] : nullptr;
            i = close + 1;
        } else {
            std::size_t end = path.find_first_of(".[", i);
            end = end == std::string_view::npos ? path.size() : end;
            at = at->find(path.substr(i, end - i));
            i = end;
        }
    }
    return at != nullptr && at->object_if() != nullptr ? at : nullptr;
}

std::expected<std::vector<std::vector<std::string>>, std::string> EditorView::cell_edits(
    const Field& f, const std::string& path) const {
    const sq::data::JsonValue* node = node_json(path);
    if (node == nullptr) {
        return std::unexpected("not found in its file: read it again");
    }
    const std::string at = path + ".";
    std::vector<std::vector<std::string>> edits;
    const auto unset = [&](std::string_view key) {
        if (node->find(key) != nullptr) {
            edits.push_back({"unset", at + std::string(key)});
        }
    };
    const std::string& v = f.value;
    if (f.key == "pad") {
        if (v.empty()) {
            unset("pad");
            return edits;
        }
        float pad = -1.0F;
        if (std::from_chars(v.data(), v.data() + v.size(), pad).ec != std::errc() || pad < 0.0F) {
            return std::unexpected("a number, 0 or more (8)");
        }
        edits.push_back({"set", at + "pad", std::format("{}", pad)});
        return edits;
    }
    if (f.key == "span") {
        unsigned span = 1;
        if (!v.empty() && (std::from_chars(v.data(), v.data() + v.size(), span).ec != std::errc() ||
                           span < 1 || span > 255)) {
            return std::unexpected("the columns it takes, 1 to 255");
        }
        if (span <= 1) {
            unset("span");
        } else {
            edits.push_back({"set", at + "span", std::to_string(span)});
        }
        return edits;
    }
    if (f.key == "grow" || f.key == "fill") {
        if (!v.empty() && v != "both" && v != "x" && v != "y") {
            return std::unexpected("both, x, y, or nothing");
        }
        // One key says it: grow, grow_x or grow_y; the others go.
        const std::string key = v.empty() ? "" : v == "both" ? f.key : f.key + "_" + v;
        for (const std::string& k : {f.key, f.key + "_x", f.key + "_y"}) {
            if (k != key) {
                unset(k);
            }
        }
        if (!key.empty() && node->find(key) == nullptr) {
            edits.push_back({"set", at + key, "true"});
        }
        return edits;
    }
    if (f.key == "align") {
        // One word (across) or two (across, then down).
        std::vector<std::string> words;
        for (std::size_t i = 0; i < v.size();) {
            const std::size_t end = std::min(v.find(' ', i), v.size());
            if (end > i) {
                words.emplace_back(v.substr(i, end - i));
            }
            i = end + 1;
        }
        for (const std::string& w : words) {
            if (w != "start" && w != "center" && w != "end") {
                return std::unexpected("start, center or end; or two: across, then down");
            }
        }
        if (words.empty()) {
            unset("align");
        } else if (words.size() == 1) {
            edits.push_back({"set", at + "align", json_string(words[0])});
        } else if (words.size() == 2) {
            edits.push_back({"set", at + "align",
                             "[" + json_string(words[0]) + ", " + json_string(words[1]) + "]"});
        } else {
            return std::unexpected("one word or two");
        }
        return edits;
    }
    return std::unexpected("not a cell's option");
}

void EditorView::open_picker(std::size_t field) {
    sq::gui::Popups* popups = sq::gui::popups_of(*this);
    if (popups == nullptr || picker_ != nullptr || sheet_ == nullptr) {
        return;
    }
    auto picker = std::make_unique<sq::icons::IconPicker>(app_icons(stage_));
    picker->set_on_chosen(&EditorView::icon_chosen, this);
    const std::vector<PropertyField> now = sheet_->values();
    if (field < now.size()) {
        picker->choose(now[field].value);
    }
    picker_field_ = field;
    // At the bottom of the screen, under the sheet: its search's keyboard
    // comes up over the rest.
    picker_ = popups->open(*this, std::move(picker), sq::gui::root_bounds(*this),
                           sq::gui::PopupPlace::sheet, &EditorView::picker_closed, this);
    popups_ = popups;
}

void EditorView::icon_chosen(void* context, std::string_view name) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    if (self.sheet_ != nullptr) {
        self.sheet_->set_value(self.picker_field_, std::string(name));
    }
    if (self.picker_ != nullptr && self.popups_ != nullptr) {
        self.popups_->close(*self.picker_);  // after the tap: the Ui waits
    }
}

// ---- the right drawer: File, Tree, Model ------------------------------------------------------

namespace {

std::unique_ptr<sq::gui::Label> quiet(std::string text) {
    auto label = std::make_unique<sq::gui::Label>(std::move(text));
    label->set_muted(true);
    return label;
}

}  // namespace

std::unique_ptr<sq::gui::Widget> EditorView::make_tabs() {
    auto tabs = std::make_unique<sq::gui::TabbedPane>();
    tabs_ = tabs.get();
    // Screens: the workspace's screens and panes, a card each (show_screens);
    // under them, the preview's fit and shape, the files read again.
    auto page = std::make_unique<sq::gui::Table>();
    auto list = std::make_unique<Scroller>(Scroller::Axis::y);
    screens_list_ = list.get();
    page->add(std::move(list)).fill().grow();
    page->row();
    // Two rows of three, each a third of the drawer: one row of six
    // widened the drawer past the canvas it lies beside.
    auto tools = std::make_unique<sq::gui::Table>();
    int in_row = 0;
    const auto item = [&](std::string label, std::function<void()> tap) {
        if (in_row++ == 3) {
            tools->row();
        }
        tools
            ->add(std::make_unique<sq::gui::Button>(std::move(label),
                                                    [this, tap = std::move(tap)] {
                                                        close_drawer();
                                                        tap();
                                                    }))
            .fill_x()
            .grow_x()
            .pad(2.0F);
    };
    item("New", [this] { open_new(); });
    // The open screen made the one squared_main pushes first.
    item("Landing", [this] { make_landing(); });
    item("Rename", [this] { open_rename(); });
    item("Fit", [this] { view_->fit(); });
    item("Turn", [this] {
        landscape_ = !landscape_;
        show_screen(*view_, landscape_ ? landscape : portrait);
        view_->fit();
        invalidate_layout();
    });
    item("Read again", [this] { read_again(); });
    page->add(std::move(tools)).fill_x().grow_x().pad(4.0F);
    static_cast<void>(tabs->add_tab("Screens", std::move(page)));
    auto tree = std::make_unique<Scroller>(Scroller::Axis::y);
    tree_list_ = tree.get();
    static_cast<void>(tabs->add_tab("Tree", std::move(tree)));
    auto model = std::make_unique<sq::gui::MarginContainer>();
    model_page_ = model.get();
    static_cast<void>(tabs->add_tab("Model", std::move(model)));
    return tabs;
}

void EditorView::open_tab(Tab tab) {
    if (tabs_ != nullptr) {
        tabs_->select(static_cast<std::size_t>(tab));
    }
    tree_dirty_ = true;
    model_dirty_ = true;
    screens_dirty_ = true;
    if (sq::gui::Drawer* right = drawers_.right()) {
        right->open();
    }
}

void EditorView::close_drawer() noexcept {
    if (sq::gui::Drawer* right = drawers_.right()) {
        right->close();
    }
}

void EditorView::drawer_changed(void* context, sq::gui::Drawer& /*drawer*/, bool open) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    if (open) {
        self.tree_dirty_ = true;  // what is selected now, marked
        self.model_dirty_ = true;
        self.screens_dirty_ = true;
    }
}

void EditorView::show_screens() {
    if (screens_list_ == nullptr) {
        return;
    }
    constexpr float margin = 8.0F;
    constexpr float gap = 6.0F;
    auto rows = std::make_unique<sq::gui::Table>();
    const auto add = [&](std::unique_ptr<sq::gui::Card> card) {
        rows->add(std::move(card))
            .fill_x()
            .grow_x()
            .pad(sq::gui::Insets{.left = margin, .top = gap, .right = margin});
        rows->row();
    };
    // The layout files in the flow's order (the landing, then what its taps
    // reach): tapped, opened in the canvas.
    const std::vector<std::size_t> order = book_.flow();
    std::vector<bool> reached(book_.size(), false);
    for (std::size_t i = 0; i < book_.size(); ++i) {
        for (const sq::gui::LayoutTap& e : book_.exits(i)) {
            for (std::size_t j = 0; j < book_.size(); ++j) {
                reached[j] = reached[j] || book_.name(j) == e.target;
            }
        }
    }
    for (const std::size_t i : order) {
        const bool pane = book_.kind(i) == sq::gui::LayoutKind::pane;
        std::string what = pane ? "pane" : "screen";
        if (book_.name(i) == book_.landing()) {
            what += "  ·  landing";
        }
        if (i == file_) {
            what += "  ·  open";
        }
        auto card = std::make_unique<sq::gui::Card>(book_.name(i), [this, i] {
            close_drawer();
            open(i);
        });
        if (!reached[i] && book_.name(i) != book_.landing()) {
            // A pane no layout opens is opened by the app's C++, if at all.
            what += pane ? "  ·  from code" : "  ·  no tap reaches it";
        }
        // Where its taps go, a line each: "to settings, numbers", "opens quit".
        std::string to;
        std::string opens;
        for (const sq::gui::LayoutTap& e : book_.exits(i)) {
            std::string& list = e.verb == "open" ? opens : to;
            list += (list.empty() ? "" : ", ") + e.target;
        }
        std::vector<std::string> lines{std::move(what)};
        if (!to.empty()) {
            lines.push_back("to " + to);
        }
        if (!opens.empty()) {
            lines.push_back("opens " + opens);
        }
        card->set_lines(std::move(lines));
        add(std::move(card));
        // Under the open screen: each pane it opens and the widget whose tap
        // opens it; tapped, that widget selected.
        if (i == file_ && layout_) {
            const Layout::Nodes nodes = layout_->nodes();
            for (std::size_t n = 0; n < nodes.size(); ++n) {
                const std::string_view tap = layout_->text(nodes[n].tap);
                if (!tap.starts_with("open ")) {
                    continue;
                }
                std::string by(sq::gui::node_type_name(nodes[n].type));
                if (const std::string_view text = layout_->text(nodes[n].text); !text.empty()) {
                    by += " \"" + std::string(text) + "\"";
                }
                rows->add(std::make_unique<sq::gui::Button>(
                              "opens " + std::string(tap.substr(5)) + "  ·  " + by,
                              [this, n] {
                                  close_drawer();
                                  view_->select(n);
                                  selected(this, n);
                              }))
                    .align(sq::gui::Alignment::start)
                    .pad(sq::gui::Insets{.left = margin * 3.0F, .top = 2.0F, .right = margin});
                rows->row();
            }
        }
    }
    // names.json's C++ screens: drawn by code, so not in the canvas. A tap
    // makes the selected button open it (its tap: `push NAME`).
    for (const std::string& name : book_.schema().screens) {
        auto card = std::make_unique<sq::gui::Card>(name, [this, name] {
            close_drawer();
            const std::size_t node = view_->selected();
            if (!layout_ || node == sq::gui::LayoutView::none ||
                layout_->nodes()[node].type != sq::gui::NodeType::button) {
                message_ = "select a button, then tap " + name + ": the button opens it";
                message_bad_ = true;
                return;
            }
            const std::string at = layout_path(*layout_, node);
            request_all({{"set", at + ".tap", json_string("push " + name)}}, at);
        });
        card->set_lines({"C++ screen  ·  tap: the selected button opens it"});
        add(std::move(card));
        if (name == "settings") {
            // squared's Settings: its entries are the app's settings.json.
            auto entries = std::make_unique<sq::gui::Card>("Settings entries", [this] {
                close_drawer();
                static_cast<void>(stage_.push<SettingsEditScreen>());
            });
            entries->set_lines({"tap: add and edit the app's settings, with a preview"});
            add(std::move(entries));
        }
    }
    // squared's built-in screens, added by name (`sqgui add`): its line in
    // squared_main, its import, names.json and build.lua. Once added, it is
    // one of names.json's C++ screens above.
    constexpr std::array<std::pair<std::string_view, std::string_view>, 1> built_ins{{
        {"settings", "squared's Settings screen"},
    }};
    for (const auto& [name, what] : built_ins) {
        if (std::ranges::contains(book_.schema().screens, name)) {
            continue;
        }
        auto card = std::make_unique<sq::gui::Card>(std::string(name), [this, name] {
            close_drawer();
            ask_sqgui({"add", std::string(name)});
        });
        card->set_lines({"built-in  ·  tap to add", std::string(what)});
        add(std::move(card));
    }
    if (book_.size() == 0 && book_.schema().screens.empty()) {
        rows->add(quiet("No screens yet")).fill_x().grow_x().pad(margin);
        rows->row();
    }
    rows->add(std::make_unique<sq::gui::Space>()).grow_y();
    static_cast<void>(screens_list_->set_content(std::move(rows)));
}

void EditorView::show_tree() {
    if (tree_list_ == nullptr) {
        return;
    }
    auto rows = std::make_unique<sq::gui::Table>();
    if (!layout_) {
        rows->add(quiet("The file did not read: nothing to list")).fill_x().grow_x().pad(8.0F);
        rows->row();
    } else {
        // Every node, a button each, indented by depth; a list's row's nodes
        // (no widget of their own) say so.
        const Layout::Nodes nodes = layout_->nodes();
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            std::size_t depth = 0;
            for (auto up = layout_parent(*layout_, i); up; up = layout_parent(*layout_, *up)) {
                ++depth;
            }
            std::string row = view_->selected() == i ? "> " : "";
            row += sq::gui::node_type_name(nodes[i].type);
            if (const std::string_view text = layout_->text(nodes[i].text); !text.empty()) {
                row += "  \"" + std::string(text) + "\"";
            }
            if (const std::string_view bind = layout_->text(nodes[i].bind_text); !bind.empty()) {
                row += "  " + std::string(bind);
            }
            if (view_->widget_of(i) == nullptr) {
                row += "  (a list's row)";
            }
            rows->add(std::make_unique<sq::gui::Button>(row,
                                                        [this, i] {
                                                            view_->select(i);
                                                            selected(this, i);
                                                            close_drawer();
                                                        }))
                .align(sq::gui::Alignment::start)
                .pad(sq::gui::Insets{.left = 4.0F + (static_cast<float>(depth) * 16.0F),
                                     .top = 2.0F,
                                     .right = 4.0F,
                                     .bottom = 2.0F});
            rows->row();
        }
    }
    rows->add(std::make_unique<sq::gui::Space>()).grow_y();
    static_cast<void>(tree_list_->set_content(std::move(rows)));
}

void EditorView::show_model() {
    if (model_page_ == nullptr) {
        return;
    }
    const auto& names = book_.schema().names;
    // What the selected widget uses: marked.
    std::string_view bound;
    std::string_view tapped;
    if (layout_ && view_->selected() != sq::gui::LayoutView::none) {
        const LayoutNode& n = layout_->nodes()[view_->selected()];
        bound = layout_->text(n.bind_text);
        tapped = tap_address(layout_->text(n.tap));
    }
    auto rows = std::make_unique<sq::gui::Table>();
    if (names.empty()) {
        rows->add(quiet("names.json has no addresses")).fill_x().grow_x().pad(8.0F);
        rows->row();
    }
    for (std::size_t i = 0; i < names.size(); ++i) {
        const sq::gui::NameEntry& e = names[i];
        const std::size_t users = users_of(e.name).size();
        std::string head = e.name == bound || e.name == tapped ? "> " : "";
        head += e.name;
        if (users > 0) {
            head += "  (" + std::to_string(users) + " here)";
        }
        rows->add(std::make_unique<sq::gui::Button>(head,
                                                    [this, i] {
                                                        model_card_ = i;
                                                        model_next_ = 0;
                                                        model_dirty_ = true;
                                                    }))
            .align(sq::gui::Alignment::start)
            .pad(sq::gui::Insets{.left = 4.0F, .top = 6.0F, .right = 4.0F});
        rows->row();
        rows->add(quiet(address_line(e)))
            .fill_x()
            .grow_x()
            .pad(sq::gui::Insets{.left = 12.0F, .right = 4.0F});
        rows->row();
    }
    rows->add(std::make_unique<sq::gui::Space>()).grow_y();
    auto list = std::make_unique<Scroller>(Scroller::Axis::y);
    static_cast<void>(list->set_content(std::move(rows)));
    auto page = std::make_unique<sq::gui::Table>();
    page->add(std::move(list)).fill().grow();
    page->row();
    if (model_card_ && *model_card_ < names.size()) {
        // The card, at the bottom: the address, what it is, where; Widget,
        // Code, Types, Close.
        const sq::gui::NameEntry& e = names[*model_card_];
        const std::size_t users = users_of(e.name).size();
        auto card = std::make_unique<sq::gui::Table>();
        const auto line_of = [&](std::unique_ptr<sq::gui::Widget> w) {
            card->add(std::move(w))
                .fill_x()
                .grow_x()
                .pad(sq::gui::Insets{.left = 8.0F, .right = 8.0F});
            card->row();
        };
        line_of(std::make_unique<sq::gui::Label>(e.name));
        line_of(quiet(address_line(e)));
        line_of(quiet(
            (users == 0 ? std::string("no widget here binds it")
                        : std::to_string(users) + " widget" + (users == 1 ? "" : "s") + " here") +
            (e.note.empty() ? "" : "  |  " + e.note)));
        if (types_for_ == e.name) {
            for (const std::string& t : types_) {
                line_of(std::make_unique<sq::gui::Label>(t));
            }
        }
        auto buttons = std::make_unique<sq::gui::Flow>();
        buttons->set_spacing(gap);
        const std::string name = e.name;
        auto widget = std::make_unique<sq::gui::Button>("Widget", [this, name] {
            // The next of this file's widgets using it, selected.
            const std::vector<std::size_t> found = users_of(name);
            if (!found.empty()) {
                const std::size_t node = found[model_next_++ % found.size()];
                view_->select(node);
                selected(this, node);
                close_drawer();
            }
        });
        widget->set_enabled(users > 0);
        static_cast<void>(buttons->add(std::move(widget)));
        static_cast<void>(buttons->add(std::make_unique<sq::gui::Button>("Code", [this, name] {
            if (!open_address_code(name)) {
                message_ = "no C++ under sq_app/src names " + name;
                message_bad_ = true;
            }
            close_drawer();
        })));
        const std::size_t card_index = *model_card_;
        static_cast<void>(
            buttons->add(std::make_unique<sq::gui::Button>("Types", [this, card_index] {
                if (card_index < book_.schema().names.size()) {
                    ask_types(book_.schema().names[card_index]);
                    model_dirty_ = true;
                }
            })));
        static_cast<void>(buttons->add(std::make_unique<sq::gui::Button>("Close", [this] {
            model_card_.reset();
            model_dirty_ = true;
        })));
        card->add(std::move(buttons)).fill_x().grow_x().pad(8.0F);
        page->add(std::move(card)).fill_x().grow_x();
    }
    static_cast<void>(model_page_->set_content(std::move(page)));
}

std::vector<std::size_t> EditorView::users_of(std::string_view address) const {
    std::vector<std::size_t> found;
    if (!layout_) {
        return found;
    }
    const Layout::Nodes nodes = layout_->nodes();
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (layout_->text(nodes[i].bind_text) == address ||
            tap_address(layout_->text(nodes[i].tap)) == address) {
            found.push_back(i);
        }
    }
    return found;
}

void EditorView::open_code(std::string_view file, std::int64_t line) {
    if (workspace_.empty()) {
        return;
    }
    std::error_code error;
    const bool running = fs::exists(nvim_socket(workspace_), error);
    if (running) {
        const std::string go = "{\"workspace\": " + json_string(workspace_) +
                               ", \"file\": " + json_string(file) +
                               ", \"line\": " + std::to_string(line) + "}";
        static_cast<void>(stage_.telegraph().do_(addresses::go_to, std::string_view(go)));
    }
    // Code: the workspace's nvim, embedded (code_editor.cppm), started at
    // the file when it is not running.
    open_code_editor(stage_, workspace_, std::string(file), line);
}

bool EditorView::open_address_code(std::string_view address) {
    const auto at = address_code(address);
    if (!at) {
        return false;
    }
    open_code(at->first, at->second);
    return true;
}

std::optional<std::pair<std::string, std::int64_t>> EditorView::address_code(
    std::string_view address) const {
    // Where the C++ names it: "settings.sound", in quotes (a Key's name).
    const std::string quoted = "\"" + std::string(address) + "\"";
    const fs::path src = fs::path(workspace_) / "sq_app" / "src";
    std::error_code error;
    if (!fs::is_directory(src, error)) {
        return std::nullopt;
    }
    std::vector<fs::path> files;
    for (auto it = fs::recursive_directory_iterator(src, error);
         !error && it != fs::recursive_directory_iterator(); it.increment(error)) {
        const std::string ext = it->path().extension().string();
        if (ext == ".cpp" || ext == ".cppm" || ext == ".hpp" || ext == ".h") {
            files.push_back(it->path());
        }
    }
    std::ranges::sort(files);
    for (const fs::path& f : files) {
        std::ifstream in(f);
        std::string text;
        for (std::int64_t n = 1; std::getline(in, text); ++n) {
            if (text.find(quoted) != std::string::npos) {
                return std::pair{f.lexically_relative(workspace_).string(), n};
            }
        }
    }
    return std::nullopt;
}

void EditorView::ask_types(const sq::gui::NameEntry& entry) {
    types_for_ = entry.name;
    const auto at = address_code(entry.name);
    if (!at) {
        types_ = {"no C++ under sq_app/src names it: nothing to ask clangd"};
        return;
    }
    types_ = {"asking clangd (Code's neovim) ..."};
    const std::string request =
        "{\"workspace\": " + json_string(workspace_) + ", \"file\": " + json_string(at->first) +
        ", \"line\": " + std::to_string(at->second) + ", \"address\": " + json_string(entry.name) +
        ", \"element\": " + json_string(entry.list) + "}";
    static_cast<void>(stage_.telegraph().do_(addresses::describe, std::string_view(request)));
}

void EditorView::described(std::string_view json) {
    model_dirty_ = true;  // the card says what clangd did
    const auto parsed = sq::data::parse_json(json);
    if (!parsed.has_value() || text_of(parsed->find("address")) != types_for_) {
        return;
    }
    types_.clear();
    if (const std::string error = text_of(parsed->find("error")); !error.empty()) {
        types_.push_back(error);
        return;
    }
    const sq::data::JsonValue* answer = parsed->find("answer");
    if (answer == nullptr) {
        return;
    }
    if (const std::string error = text_of(answer->find("error")); !error.empty()) {
        types_.push_back(error);
        return;
    }
    // The hover's first line of code: the Key's type.
    const std::string hover = text_of(answer->find("hover"));
    for (std::size_t i = 0; i < hover.size();) {
        const std::size_t end = std::min(hover.find('\n', i), hover.size());
        std::string l = hover.substr(i, end - i);
        i = end + 1;
        if (!l.empty() && !l.starts_with("```") && !l.starts_with("---")) {
            types_.push_back(std::move(l));
            if (types_.size() >= 2) {
                break;
            }
        }
    }
    if (const sq::data::JsonValue* e = answer->find("element"); e != nullptr) {
        std::string head = "row: " + text_of(e->find("name"));
        std::int64_t size = 0;
        if (const sq::data::JsonValue* s = e->find("size")) {
            if (const auto* u = s->unsigned_integer_if()) {
                size = static_cast<std::int64_t>(*u);
            } else if (const auto* v = s->signed_integer_if()) {
                size = *v;
            }
        }
        if (size > 0) {
            head += std::format("  {} bytes  (100 rows: {} KB)", size, (size * 100 + 1023) / 1024);
        }
        types_.push_back(std::move(head));
        std::string fields;
        if (const sq::data::JsonValue* f = e->find("fields"); f != nullptr && f->array_if()) {
            for (const auto& field : *f->array_if()) {
                fields += (fields.empty() ? "" : " | ") + text_of(field.find("name")) + " " +
                          text_of(field.find("type"));
            }
        }
        if (!fields.empty()) {
            types_.push_back(std::move(fields));
        }
    }
    if (types_.empty()) {
        types_.push_back("clangd said nothing of it");
    }
}

void EditorView::insert(const Kind& kind, std::string_view after) {
    if (!layout_) {
        return;
    }
    const Layout::Nodes nodes = layout_->nodes();
    // After that one, in its list; with none, at the end of the last row.
    if (const auto at = split_index(after)) {
        const std::string to = indexed(at->first, at->second + 1);
        request({"insert", to, std::string(kind.json)}, to);
        return;
    }
    if (nodes.empty()) {
        request({"insert", "rows[0]", "[" + std::string(kind.json) + "]"}, "rows[0][0]");
        return;
    }
    std::size_t row = 0;
    std::size_t cells = 0;
    for (std::size_t at = 0; at < nodes.size(); at = at + 1 + nodes[at].inside) {
        if (nodes[at].new_row && at != 0) {
            ++row;
            cells = 0;
        }
        ++cells;
    }
    const std::string to = indexed(indexed("rows", row), cells);
    request({"insert", to, std::string(kind.json)}, to);
}

EditorView::Drop EditorView::drop_at(float x, float y) const {
    Drop at;
    const sq::gui::Rectangle preview = view_rect();
    if (!layout_ || !inside(preview, x, y)) {
        return at;
    }
    const float local_x = x - preview.x;
    const std::size_t node = view_->node_at(local_x, y - preview.y);
    if (node == sq::gui::LayoutView::none || node >= layout_->nodes().size()) {
        return at;
    }
    at.node = node;
    if (layout_->nodes()[node].type == NodeType::space) {
        at.where = Drop::Where::onto;
        return at;
    }
    // In a table's row: the top and bottom quarters are a new row of its own,
    // above or below; the rest is beside it. In a flow that runs down, beside
    // is above or below it in the flow.
    const sq::gui::Rectangle r = view_->bounds_of(node);
    const float local_y = y - preview.y;
    if (row_of(layout_path(*layout_, node))) {
        const float quarter = r.height * 0.25F;
        if (local_y < r.y + quarter) {
            at.where = Drop::Where::above;
            return at;
        }
        if (local_y > r.y + r.height - quarter) {
            at.where = Drop::Where::below;
            return at;
        }
    }
    const auto parent = layout_parent(*layout_, node);
    const bool down = parent && layout_->nodes()[*parent].type == NodeType::flow &&
                      layout_->nodes()[*parent].vertical;
    const bool first = down ? local_y < r.y + (r.height * 0.5F) : local_x < r.x + (r.width * 0.5F);
    at.where = first ? Drop::Where::before : Drop::Where::after;
    return at;
}

void EditorView::drop(const Kind& kind, Drop at) {
    if (!layout_) {
        return;
    }
    const std::string path =
        at.node == sq::gui::LayoutView::none ? std::string() : layout_path(*layout_, at.node);
    const auto split = split_index(path);
    if (at.where == Drop::Where::end || !split) {
        insert(kind, {});
        return;
    }
    if (at.where == Drop::Where::onto) {
        // In the space's place, in one edit (one undo), with its cell's keys.
        request({"set", path, with_cell(kind.json, layout_->nodes()[at.node])}, path);
        return;
    }
    if (at.where == Drop::Where::above || at.where == Drop::Where::below) {
        // A row of its own: one cell, the widget.
        const auto row = row_of(path);
        if (!row) {
            return;
        }
        const std::string to =
            indexed(row->first, row->second + (at.where == Drop::Where::below ? 1 : 0));
        request({"insert", to, "[" + std::string(kind.json) + "]"}, indexed(to, 0));
        return;
    }
    const std::string to =
        indexed(split->first, split->second + (at.where == Drop::Where::after ? 1 : 0));
    request({"insert", to, std::string(kind.json)}, to);
}

void EditorView::grabbed(void* context, sq::gui::LayoutView::GrabPhase phase, std::size_t node,
                         float x, float y) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    using Phase = sq::gui::LayoutView::GrabPhase;
    // The finger's place, in the editor's units (the drop's).
    const sq::gui::Rectangle preview = self.view_rect();
    self.drag_x_ = preview.x + x;
    self.drag_y_ = preview.y + y;
    if (phase == Phase::begin) {
        self.handle_ = self.handle_at(x, y);
        self.handle_x_ = x;
        self.handle_y_ = y;
    }
    if (self.handle_ != Handle::none) {
        // A handle: the widget stays; the lift sets what it snapped to.
        if (phase == Phase::drop && self.layout_) {
            static constexpr std::array<std::string_view, 4> keys{"", "span", "grow", "fill"};
            Field f;
            f.key = std::string(keys[static_cast<std::size_t>(self.handle_)]);
            f.value = self.handle_value(x, y);
            const std::string path = layout_path(*self.layout_, node);
            if (auto made = self.cell_edits(f, path); !made) {
                self.message_ = f.key + ": " + made.error();
                self.message_bad_ = true;
            } else if (made->empty()) {
                self.message_ = f.key + ": as it was";
                self.message_bad_ = false;
            } else {
                self.request_all(std::move(*made), path);
            }
        }
        if (phase == Phase::drop || phase == Phase::cancel) {
            self.handle_ = Handle::none;
        }
        self.request_frame();
        return;
    }
    switch (phase) {
        case Phase::begin:
        case Phase::move:
            self.grabbed_ = node;
            break;
        case Phase::drop:
            self.grabbed_.reset();
            self.move_to(node, self.drop_at(self.drag_x_, self.drag_y_));
            break;
        case Phase::cancel:
            self.grabbed_.reset();
            break;
    }
}

void EditorView::move_to(std::size_t node, Drop at) {
    if (!layout_ || node >= layout_->nodes().size() || at.node == sq::gui::LayoutView::none ||
        at.node == node) {
        return;
    }
    const std::string from = layout_path(*layout_, node);
    const std::string target = layout_path(*layout_, at.node);
    const auto source = split_index(from);
    const auto split = split_index(target);
    if (!source || !split) {
        message_ = "that widget does not move (a scroll's or a list's own)";
        message_bad_ = true;
        return;
    }
    if (at.where == Drop::Where::onto) {
        // In the space's place, with the space's cell keys and none of its own;
        // then out of where it was: one edit, one Undo.
        const sq::data::JsonValue* object = node_json(from);
        if (object == nullptr || object->object_if() == nullptr) {
            return;
        }
        sq::data::JsonValue::Object kept = *object->object_if();
        for (const std::string_view key :
             {"grow", "grow_x", "grow_y", "fill", "fill_x", "fill_y", "pad", "span", "align"}) {
            if (const auto found = kept.find(key); found != kept.end()) {
                kept.erase(found);
            }
        }
        const sq::data::JsonWriteResult json =
            sq::data::write_json(sq::data::JsonValue(std::move(kept)));
        if (!json.has_value()) {
            return;
        }
        request_all(
            {{"set", target, with_cell(*json, layout_->nodes()[at.node])}, {"remove", from}},
            target);
        return;
    }
    if (at.where == Drop::Where::above || at.where == Drop::Where::below) {
        move_to_row(from, target, at.where == Drop::Where::below);
        return;
    }
    // Beside a widget: sqgui's move reads where to as the file is with it
    // taken out, so a later place in its own list is one less.
    std::size_t to = split->second + (at.where == Drop::Where::after ? 1 : 0);
    if (split->first == source->first) {
        if (source->second < to) {
            --to;
        }
        if (to == source->second) {
            return;  // where it is
        }
    }
    const std::string where = indexed(split->first, to);
    request({"move", from, where}, where);
}

void EditorView::move_to_row(const std::string& from, const std::string& target, bool below) {
    const auto row = row_of(target);
    if (!row || target.starts_with(from + ".") || target.starts_with(from + "[")) {
        message_ = "a widget does not go inside itself";
        message_bad_ = true;
        return;
    }
    const std::size_t to = row->second + (below ? 1 : 0);
    // Its row goes too when it held only this widget: no empty row stays.
    std::string out = from;
    if (const auto own = row_of(from)) {
        const sq::data::JsonValue* cells = node_json(indexed(own->first, own->second));
        if (cells != nullptr && cells->array_if() != nullptr && cells->array_if()->size() == 1) {
            if (own->first == row->first && (to == own->second || to == own->second + 1)) {
                return;  // a row of its own already, where it is
            }
            out = indexed(own->first, own->second);
        }
    }
    const sq::data::JsonValue* object = node_json(from);
    if (object == nullptr) {
        return;
    }
    const sq::data::JsonWriteResult json = sq::data::write_json(*object);
    if (!json.has_value()) {
        return;
    }
    // In first, then out of where it was, which the new row may have moved
    // down: one edit, one Undo.
    const std::string where = indexed(row->first, to);
    const std::string gone = shifted(out, row->first, to);
    request_all({{"insert", where, "[" + *json + "]"}, {"remove", gone}},
                indexed(removed(where, gone), 0));
}

void EditorView::set_preview(bool on) {
    preview_ = on;
    view_->set_preview(on);
    grabbed_.reset();
    show_pending_ = true;  // built again: spaces' room is the build's
    invalidate_layout();
}

void EditorView::set_sizes(bool on) {
    sizes_ = on;
    sizes_pending_ = on;
    grabbed_.reset();
    dragged_.reset();
    // The editing parts, away while the three sizes show.
    view_->set_visible(!on);
    camera_->set_visible(!on);
    pad_->set_visible(!on);
    camera_name_->set_visible(!on);
    lock_button_->set_visible(!on);
    zoom_button_->set_visible(!on);
    pointer_name_->set_visible(!on);
    problems_->set_visible(!on);
    for (std::size_t k = 0; k < size_views_.size(); ++k) {
        size_views_[k]->set_visible(on);
        size_labels_[k]->set_visible(on);
    }
    canvas_->invalidate_layout();
    invalidate_layout();
}

bool EditorView::key_text(std::string_view text, sq::app::KeyModifiers modifiers) {
    if (modifiers.control && (text == "p" || text == "P")) {
        set_preview(!preview_);
        return true;
    }
    return false;
}

bool EditorView::key_down(sq::app::Key key, sq::app::KeyModifiers) {
    if (key == sq::app::Key::f5) {
        set_preview(!preview_);
        return true;
    }
    return false;
}

void EditorView::use(Tool tool) {
    if (tool == Tool::sizes) {
        set_sizes(!sizes_);
        return;
    }
    if (sizes_) {
        set_sizes(false);  // any other tool: back to editing first
    }
    if (tool == Tool::preview) {
        set_preview(!preview_);
        return;
    }
    if (preview_) {
        set_preview(false);  // any other tool: back to editing first
    }
    if (tool == Tool::model) {
        model_card_.reset();
        if (book_.schema().names.empty()) {
            message_ = "names.json has no addresses: the model has nothing to show";
            message_bad_ = true;
            return;
        }
        open_tab(Tab::model);
        return;
    }
    if (tool >= Tool::add_row) {
        use_grid(tool);
        return;
    }
    if (tool == Tool::edit) {
        open_properties();
        return;
    }
    if (tool == Tool::undo) {
        turned(desk_.undo(file_), true);
        return;
    }
    if (tool == Tool::redo) {
        turned(desk_.redo(file_), false);
        return;
    }
    const std::size_t node = view_->selected();
    const auto at = split_index(path_);
    if (!layout_ || node == sq::gui::LayoutView::none || !at) {
        message_ = "select a widget first";
        message_bad_ = true;
        return;
    }
    const LayoutNode& n = layout_->nodes()[node];
    switch (tool) {
        case Tool::remove:
            request({"remove", path_}, "");
            return;
        case Tool::grow:
            if (n.grow_x || n.grow_y) {
                request({"unset", path_ + ".grow"}, path_);
            } else {
                request({"set", path_ + ".grow", "true"}, path_);
            }
            return;
        case Tool::fill:
            if (n.fill_x || n.fill_y) {
                request({"unset", path_ + ".fill"}, path_);
            } else {
                request({"set", path_ + ".fill", "true"}, path_);
            }
            return;
        case Tool::undo:
        case Tool::redo:
        case Tool::edit:
        case Tool::add_row:
        case Tool::add_column:
        case Tool::remove_row:
        case Tool::remove_column:
        case Tool::model:
        case Tool::preview:
        case Tool::sizes:
            return;
    }
}

void EditorView::edited(std::string_view json) {
    const auto parsed = sq::data::parse_json(json);
    if (!parsed.has_value()) {
        return;
    }
    std::int64_t status = -1;
    if (const sq::data::JsonValue* s = parsed->find("status")) {
        if (const std::int64_t* n = s->signed_integer_if()) {
            status = *n;
        } else if (const std::uint64_t* u = s->unsigned_integer_if()) {
            status = static_cast<std::int64_t>(*u);
        }
    }
    const std::string output = text_of(parsed->find("output"));
    if (status != 0) {
        // sqgui's words: the last line says why (the build's problem first).
        std::string said = output;
        while (!said.empty() && (said.back() == '\n' || said.back() == '\r')) {
            said.pop_back();
        }
        const std::size_t first_line = said.find('\n');
        message_ = first_line == std::string::npos ? said : said.substr(0, first_line);
        message_bad_ = true;
        reselect_.clear();
        open_after_.clear();
        return;
    }
    const auto result = sq::data::parse_json(output);
    message_ = result.has_value() ? text_of(result->find("did")) : std::string();
    if (message_.empty()) {
        message_ = "no change";
    }
    message_bad_ = false;
    const std::string keep = reselect_;
    read_again();
    reselect_ = keep;
    // A file New made: opened, now it is read.
    if (const std::string name = std::exchange(open_after_, {}); !name.empty()) {
        for (std::size_t i = 0; i < book_.size(); ++i) {
            if (book_.name(i) == name) {
                open(i);
                break;
            }
        }
    }
}

// ---- the pads and the preview
// ---------------------------------------------------------------------

void EditorView::selected(void* context, std::size_t node) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    try {
        self.path_ = self.layout_ ? layout_path(*self.layout_, node) : std::string();
    } catch (...) {
        self.path_.clear();  // no room for the words: the path goes unsaid
    }
}

void EditorView::held(void* context, float x, float y, double seconds) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    if (self.camera_mode_ == CameraMode::locked) {
        return;
    }
    if (self.camera_mode_ == CameraMode::zoom) {
        // Pushed up (y below 0), in; down, out: about the view's middle.
        const float factor = std::exp(-y * zoom_speed * static_cast<float>(seconds));
        self.view_->zoom_by(factor, self.view_->width() * 0.5F, self.view_->height() * 0.5F);
        return;
    }
    // Pushed right, the camera goes right: what it shows moves left.
    const float step = pan_speed * static_cast<float>(seconds);
    self.view_->pan(-x * step, -y * step);
}

void EditorView::moved(void* context, float dx, float dy) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    constexpr double regrab = 0.5;  // seconds from a tap to the touch that drags
    const std::size_t chosen = self.view_->selected();
    if (!self.pointer_grab_ && !self.preview_ && self.since_tap_ < regrab &&
        chosen != sq::gui::LayoutView::none &&
        inside(self.view_->bounds_of(chosen), self.view_->pointer_x(), self.view_->pointer_y())) {
        self.pointer_grab_ = true;
        grabbed(context, sq::gui::LayoutView::GrabPhase::begin, chosen, self.view_->pointer_x(),
                self.view_->pointer_y());
    }
    self.view_->move_pointer(dx, dy);
    if (self.pointer_grab_) {
        grabbed(context, sq::gui::LayoutView::GrabPhase::move, chosen, self.view_->pointer_x(),
                self.view_->pointer_y());
    }
}

void EditorView::tapped(void* context, int taps) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    self.since_tap_ = 0.0;
    if (taps == 1 || !self.layout_) {
        static_cast<void>(self.view_->select_at_pointer());
        return;
    }
    // A double tap: the widget holding the one selected.
    const std::size_t node = self.view_->selected();
    if (node == sq::gui::LayoutView::none) {
        return;
    }
    if (const std::optional<std::size_t> up = layout_parent(*self.layout_, node)) {
        self.view_->select(*up);
        selected(context, *up);
    }
}

sq::gui::Widget* EditorView::part_at(float x, float y) const noexcept {
    if (sizes_) {
        return nullptr;  // looked at, not edited: Sizes again to edit
    }
    // The camera's toggles and the pads first: they lie over the canvas.
    for (sq::gui::Widget* part :
         {static_cast<sq::gui::Widget*>(lock_button_), static_cast<sq::gui::Widget*>(zoom_button_),
          static_cast<sq::gui::Widget*>(camera_), static_cast<sq::gui::Widget*>(pad_),
          static_cast<sq::gui::Widget*>(view_)}) {
        if (inside({part->x(), part->y(), part->width(), part->height()}, x, y)) {
            return part;
        }
    }
    return nullptr;
}

bool EditorView::canvas_pointer(const sq::gui::PointerEvent& event) {
    using sq::gui::PointerAction;
    // Each finger to the part it went down on, until it is lifted.
    if (event.action == PointerAction::down) {
        if (sq::gui::Widget* part = part_at(event.x, event.y)) {
            held_.emplace_back(event.pointer_id, part);
            watch_pad(*part, inside_of(*part, event));
            static_cast<void>(part->pointer_event(inside_of(*part, event)));
            keep_camera();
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
    // On the camera's joystick or the pointer's pad, a second finger is the
    // other pad's; on the preview, two fingers still zoom.
    for (const sq::gui::Widget* pad : {static_cast<const sq::gui::Widget*>(camera_),
                                       static_cast<const sq::gui::Widget*>(pad_)}) {
        if (inside({pad->x(), pad->y(), pad->width(), pad->height()}, x, y)) {
            return true;
        }
    }
    return false;
}

bool EditorView::canvas_pinch(const sq::gui::PinchEvent& event) {
    if (sizes_) {
        return true;  // the three sizes keep their fit
    }
    // On the preview, it moves the preview's camera (not while the camera
    // is locked); anywhere else the Stage has it: the UI zooms, and two
    // fingers tapped bring the keyboard (the app's two-finger tap).
    if (event.phase == sq::gui::PinchPhase::begin) {
        pinch_on_view_ =
            inside({view_->x(), view_->y(), view_->width(), view_->height()}, event.x, event.y);
    }
    if (pinch_on_view_ && camera_mode_ == CameraMode::locked) {
        return false;
    }
    if (pinch_on_view_) {
        sq::gui::PinchEvent local = event;
        local.x -= view_->x();
        local.y -= view_->y();
        static_cast<void>(view_->pinch(local));
        return true;
    }
    return false;
}

sq::SettingSection editor_settings() noexcept {
    return {.title = "GUI editor", .entries = editor_entries, .plugin = {}, .id = "gui_editor", .icon = "md-view_dashboard_edit_outline"};
}

void EditorScreen::build(sq::gui::LayoutWriter& root) {
    root.add_custom("editor_view").grow();
}

std::unique_ptr<sq::gui::Widget> make_editor(sq::Stage& stage) {
    if (editor_workspace.empty()) {
        bring_back_workspace(stage);
        editor_workspace = workspace_path();
    }
    return std::make_unique<EditorView>(stage);
}

}  // namespace sqide
