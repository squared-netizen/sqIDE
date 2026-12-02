// sqIDE: the GUI editor (editor.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module;

#include <stdio.h>  // popen, pclose
#include <sys/wait.h>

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
/// The pads' side now: small, over the canvas's bottom corners.
constexpr float pad_small = 96.0F;
/// How fast the camera zooms in its zoom mode, pushed all the way: e-folds a second.
constexpr float zoom_speed = 1.6F;
/// A press on the camera pad this long, unmoved, locks or unlocks it.
constexpr double lock_press = 0.6;
/// Two taps on the camera pad this close: its zoom mode, on or off.
constexpr double double_tap = 0.35;
/// The share of the pointer pad, from each edge, where a finger keeps the
/// pointer going, at one speed (view units a second): steady, so it can be
/// aimed. TODO(settings): let the user set this, and the pad's own speed,
/// once sqIDE's Settings screen is in.
constexpr float edge_band = 0.18F;
constexpr float edge_speed = 360.0F;
/// The camera pad's dead zone, a share of its radius: a press held still to
/// lock it does not pan first.
constexpr float camera_dead_zone = 0.35F;
/// A tool's button in landscape: its icon over its words.
constexpr float tool_width = 64.0F;
constexpr float tool_height = 48.0F;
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
constexpr std::array<ToolEntry, 11> tool_entries{{
    {"Edit", "md-pencil"},
    {"Delete", "md-delete"},
    {"Grow", "md-arrow_expand_all"},
    {"Fill", "md-arrow_expand_horizontal"},
    {"Undo", "md-undo"},
    {"+Row", "md-table_row_plus_after"},
    {"+Col", "md-table_column_plus_after"},
    {"-Row", "md-table_row_remove"},
    {"-Col", "md-table_column_remove"},
    {"Model", "md-database"},
    {"Preview", "md-play"},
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
constexpr std::size_t tool_base = 100;  ///< a tool's place in button_held_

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

std::string editor_workspace;
/// An address to show when the editor next acts (show_in_editor).
std::string editor_show;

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
    while (!text.empty() && painter.measure_text(text + "...").width > width) {
        text.pop_back();
        while (!text.empty() && (static_cast<unsigned char>(text.back()) & 0xC0U) == 0x80U) {
            text.pop_back();
        }
    }
    return text + "...";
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
            if (!font || icons.open(font.file.bytes()).code != sq::font::FaceErrorCode::none) {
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
    return !workspace.empty() && fs::is_directory(fs::path(workspace) / "sq_app/layouts", error);
}

// ---- the model's part: sqgui's edits ------------------------------------------------------------

void Editor::go_to(std::string_view request) {
    const auto parsed = sq::data::parse_json(request);
    if (!parsed) {
        return;
    }
    const std::string workspace = text_of(parsed.value.find("workspace"));
    const std::string file = text_of(parsed.value.find("file"));
    std::int64_t line = 1;
    if (const sq::data::JsonValue* n = parsed.value.find("line")) {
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
    const std::string workspace = parsed ? text_of(parsed.value.find("workspace")) : "";
    const std::string address = parsed ? text_of(parsed.value.find("address")) : "";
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
    const std::string expr =
        "luaeval('require(\"sqide\").describe_json(_A)', '" + quoted + "')";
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
    if (status != 0 || !sq::data::parse_json(out)) {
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
    if (received.telegram.address().name != addresses::edit.name()) {
        return;
    }
    const auto parsed = sq::data::parse_json(
        {reinterpret_cast<const char*>(received.data.data()), received.data.size()});
    const sq::data::JsonValue* args = parsed ? parsed.value.find("args") : nullptr;
    if (!parsed || args == nullptr || args->array_if() == nullptr) {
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
              shell_quoted(text_of(parsed.value.find("app")));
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
    view_->set_on_grab(&EditorView::grabbed, this);
    view_->set_design_size(portrait);
    sq::gui::LayoutView::Colors colors;
    colors.backdrop = colour::background;
    colors.screen = colour::card;
    colors.outline = colour::magenta;
    colors.pointer = colour::cyan;
    view_->set_colors(colors);
    camera_->set_on_held(&EditorView::held, this);
    camera_->set_dead_zone(camera_dead_zone);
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
                  {"Read again", [this] { read_again(); }},
                  {"Tree", [this] {
                       tree_open_ = layout_.has_value();
                       tree_scroll_ = 0.0F;
                   }}});
    read_again();
}

EditorView::~EditorView() = default;

void EditorView::read_again() {
    book_.read(workspace_);
    palette_ = read_palette(workspace_);
    palette_icons_.clear();
    for (const PaletteEntry& e : palette_.entries) {
        palette_icons_.push_back(e.icon.empty() ? nullptr : icon_for(&stage_, e.icon));
    }
    palette_scroll_ = std::clamp(palette_scroll_, 0.0F, palette_most_scroll());
    open(file_);
}

void EditorView::open(std::size_t i) {
    file_ = book_.size() == 0 ? 0 : i % book_.size();
    layout_ = book_.compile(file_);
    path_.clear();
    show_pending_ = true;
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
            reselect_ = path_of(*layout_, users.front());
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
    if (show_pending_) {
        show_pending_ = false;
        if (layout_) {
            sq::gui::LayoutHooks hooks;
            hooks.icon = &icon_for;  // the layout's icons, as the app draws them
            hooks.context = &stage_;
            static_cast<void>(view_->show(*layout_, skin, hooks));
        } else {
            view_->clear_layout();
        }
        view_->set_pointer_shown(true);
        // After an edit: what it moved or put in, selected again.
        if (layout_ && !reselect_.empty()) {
            for (std::size_t i = 0; i < layout_->nodes().size(); ++i) {
                if (path_of(*layout_, i) == reselect_) {
                    view_->select(i);
                    path_ = reselect_;
                    break;
                }
            }
        }
        reselect_.clear();
    }
    if (tool_icons_.empty()) {
        for (const ToolEntry& t : tool_entries) {
            tool_icons_.push_back(icon_for(&stage_, t.icon));
        }
    }
    // The pads: small, in the canvas's bottom corners, over it.
    const float side = std::min(pad_small, std::min(width(), height()) * 0.22F);
    if (wide()) {
        // Landscape, as Pixel Studio is: the file along the top; the tools
        // down the left; the palette down the right; the canvas between,
        // what is selected in a strip beneath it.
        const sq::gui::Rectangle tools = tools_area();
        const sq::gui::Rectangle palette = palette_area();
        palette_y_ = palette.y;
        const float left = tools.x + tools.width + gap;
        const float right = palette.x - gap;
        const float details_height = (2.0F * line) + 4.0F;
        details_ = {left, height() - margin - details_height, std::max(0.0F, right - left),
                    details_height};
        view_->set_bounds(left, top_bar, std::max(0.0F, right - left),
                          std::max(0.0F, details_.y - gap - top_bar));
    } else {
        // Portrait (the keyboard's way): the file and path, the palette, the
        // canvas, what is selected, the tools along the bottom.
        palette_y_ = top_bar;
        const sq::gui::Rectangle tools = tools_area();
        const float details_height = static_cast<float>(detail_lines + 1) * line;
        details_ = {0.0F, tools.y - gap - details_height, width(), details_height};
        const float view_top = palette_y_ + button_height + gap;
        view_->set_bounds(0.0F, view_top, width(), std::max(0.0F, details_.y - view_top));
    }
    const float pads_top = view_->y() + view_->height() - side - gap;
    camera_->set_bounds(view_->x() + gap, pads_top, side, side);
    pad_->set_bounds(view_->x() + view_->width() - side - gap, pads_top, side, side);
    for (sq::gui::Widget* part :
         {static_cast<sq::gui::Widget*>(view_.get()), static_cast<sq::gui::Widget*>(camera_.get()),
          static_cast<sq::gui::Widget*>(pad_.get())}) {
        part->invalidate_layout();
        part->validate_layout(painter, skin);
    }
}

void EditorView::act(double delta_seconds) {
    sq::gui::Widget::act(delta_seconds);
    since_tap_ += delta_seconds;
    if (pointer_grab_ && !pad_->touched()) {
        // The pad's finger lifted: the grabbed widget goes where the pointer is.
        pointer_grab_ = false;
        grabbed(this, sq::gui::LayoutView::GrabPhase::drop, grabbed_.value_or(0),
                view_->pointer_x(), view_->pointer_y());
    }
    if (const auto shot = stage_.telegraph().snapshot(addresses::edited);
        shot && (!have_edited_ || shot->sequence != edited_sequence_)) {
        const bool first = !have_edited_;
        edited_sequence_ = shot->sequence;
        have_edited_ = true;
        if (!first) {  // an answer from before this screen is no one's
            edited({reinterpret_cast<const char*>(shot->bytes.data()), shot->bytes.size()});
        }
    }
    if (const auto shot = stage_.telegraph().snapshot(addresses::described);
        shot && (!have_described_ || shot->sequence != described_sequence_)) {
        const bool first = !have_described_;
        described_sequence_ = shot->sequence;
        have_described_ = true;
        if (!first) {
            described({reinterpret_cast<const char*>(shot->bytes.data()), shot->bytes.size()});
        }
    }
    if (!editor_show.empty()) {
        show_address(std::exchange(editor_show, {}));
    }
    view_->act(delta_seconds);
    camera_->act(delta_seconds);
    pad_->act(delta_seconds);
    act_pads(delta_seconds);
    keep_camera();
}

void EditorView::watch_pad(const sq::gui::Widget& part, const sq::gui::PointerEvent& local) {
    using sq::gui::PointerAction;
    if (&part == camera_.get()) {
        if (local.action == PointerAction::down && !camera_finger_) {
            camera_finger_ = local.pointer_id;
            camera_down_x_ = local.x;
            camera_down_y_ = local.y;
            camera_down_for_ = 0.0;
            camera_moved_ = false;
            camera_long_ = false;
        } else if (camera_finger_ && *camera_finger_ == local.pointer_id) {
            constexpr float slop = 12.0F;
            if (std::hypot(local.x - camera_down_x_, local.y - camera_down_y_) > slop) {
                camera_moved_ = true;
            }
            if (local.action == PointerAction::up && !camera_moved_ && !camera_long_ &&
                camera_down_for_ < lock_press) {
                // A tap; the second soon after it: zoom mode, on or off.
                if (since_camera_tap_ < double_tap) {
                    camera_mode_ =
                        camera_mode_ == CameraMode::zoom ? CameraMode::pan : CameraMode::zoom;
                    message_ = camera_mode_ == CameraMode::zoom
                                   ? "camera: zoom (push up, in; down, out; double tap: pan)"
                                   : "camera: pan";
                    message_bad_ = false;
                    since_camera_tap_ = 1e9;
                } else {
                    since_camera_tap_ = 0.0;
                }
            }
            if (local.action != PointerAction::move) {
                camera_finger_.reset();
            }
        }
        return;
    }
    if (&part == pad_.get()) {
        if (local.action == PointerAction::down && !pad_finger_) {
            pad_finger_ = local.pointer_id;
        }
        if (pad_finger_ && *pad_finger_ == local.pointer_id) {
            pad_finger_x_ = local.x;
            pad_finger_y_ = local.y;
            if (local.action != PointerAction::move && local.action != PointerAction::down) {
                pad_finger_.reset();
            }
        }
    }
}

void EditorView::act_pads(double seconds) {
    since_camera_tap_ += seconds;
    // A press held still on the camera pad: locked, or unlocked.
    if (camera_finger_ && !camera_moved_ && !camera_long_) {
        camera_down_for_ += seconds;
        if (camera_down_for_ >= lock_press) {
            camera_long_ = true;
            if (camera_mode_ == CameraMode::locked) {
                camera_mode_ = CameraMode::pan;
                message_ = "camera: unlocked";
            } else {
                camera_mode_ = CameraMode::locked;
                locked_at_ = view_->camera();
                message_ = "camera: locked (long press: unlock)";
            }
            message_bad_ = false;
        }
    }
    // A finger at the pointer pad's edge: the pointer keeps going that way,
    // at one steady speed, as if the pad went on.
    if (pad_finger_ && pad_->touched() && !preview_) {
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
            const float step = edge_speed * across * static_cast<float>(seconds);
            moved(this, px * step, py * step);
        }
    }
}

void EditorView::keep_camera() noexcept {
    if (camera_mode_ == CameraMode::locked) {
        view_->set_camera(locked_at_);
    }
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
    painter.fill_rectangle({stage_x, stage_y, width(), height()}, colour::background);
    const float x = stage_x + margin;
    const float text_width = width() - (margin * 2.0F);

    // The file, and where the selected widget is in it.
    std::string title = "GUI editor";
    if (book_.size() > 0) {
        title += "  |  " + book_.name(file_) + ".json  (" + std::to_string(file_ + 1) + "/" +
                 std::to_string(book_.size()) + ")";
    }
    painter.draw_text(fit(painter, title, text_width), x, stage_y + (margin * 0.5F), colour::cyan);
    std::string where = path_.empty() ? "nothing selected" : path_;
    painter.draw_text(fit(painter, where, text_width), x, stage_y + (margin * 0.5F) + line,
                      colour::dim);

    // The palette: a tap puts that widget in, after the selected one.
    const auto button = [&](sq::gui::Rectangle r, std::string_view label, bool held) {
        painter.fill_rectangle({stage_x + r.x, stage_y + r.y, r.width, r.height},
                               held ? colour::pressed : colour::card);
        const std::string fitted = fit(painter, std::string(label), r.width - 4.0F);
        const sq::gui::Size size = painter.measure_text(fitted);
        painter.draw_text(fitted, stage_x + r.x + ((r.width - size.width) * 0.5F),
                          stage_y + r.y + ((r.height - size.height) * 0.5F), colour::text);
    };
    // Scrolled along, inside the margins; hand-made ones outlined; the
    // problems' entry, when there are some, at the end.
    const sq::gui::Rectangle area = palette_area();
    painter.push_clip({stage_x + area.x, stage_y + area.y, area.width, area.height});
    for (std::size_t i = 0; i < palette_count(); ++i) {
        const sq::gui::Rectangle r = palette_button(i);
        if (r.x + r.width < area.x || r.x > area.x + area.width || r.y + r.height < area.y ||
            r.y > area.y + area.height) {
            continue;
        }
        const bool held = button_held_ && button_held_->second == i;
        if (i == palette_.entries.size()) {
            button(r, std::format("! {}", palette_.problems.size()), held);
            painter.stroke_rectangle({stage_x + r.x, stage_y + r.y, r.width, r.height},
                                     colour::magenta, 2.0F);
            continue;
        }
        const PaletteEntry& e = palette_.entries[i];
        const sq::gui::DrawablePtr& icon = palette_icons_[i];
        if (icon == nullptr) {
            button(r, e.label, held);
        } else {
            painter.fill_rectangle({stage_x + r.x, stage_y + r.y, r.width, r.height},
                                   held ? colour::pressed : colour::card);
            constexpr float side = 18.0F;
            icon->draw(painter, {stage_x + r.x + ((r.width - side) * 0.5F), stage_y + r.y + 2.0F,
                                 side, side},
                       colour::cyan);
            const std::string fitted = fit(painter, e.label, r.width - 4.0F);
            const sq::gui::Size size = painter.measure_text(fitted);
            painter.draw_text(fitted, stage_x + r.x + ((r.width - size.width) * 0.5F),
                              stage_y + r.y + r.height - size.height - 2.0F, colour::text);
        }
        if (e.hand_made) {
            painter.stroke_rectangle({stage_x + r.x, stage_y + r.y, r.width, r.height},
                                     colour::cyan, 1.0F);
        }
    }
    painter.pop_clip();
    // The tools: each its icon over its words; Preview lit while it is on.
    for (std::size_t i = 0; i < tool_entries.size(); ++i) {
        const sq::gui::Rectangle r = tool_button(i);
        const bool lit = static_cast<Tool>(i) == Tool::preview && preview_;
        const bool held = button_held_ && button_held_->second == tool_base + i;
        painter.fill_rectangle({stage_x + r.x, stage_y + r.y, r.width, r.height},
                               held ? colour::pressed : lit ? colour::cyan : colour::card);
        constexpr float side = 20.0F;
        if (i < tool_icons_.size() && tool_icons_[i] != nullptr) {
            tool_icons_[i]->draw(painter,
                                 {stage_x + r.x + ((r.width - side) * 0.5F), stage_y + r.y + 3.0F,
                                  side, side},
                                 lit ? colour::background : colour::cyan);
        }
        const std::string fitted = fit(painter, std::string(tool_entries[i].label), r.width - 4.0F);
        const sq::gui::Size size = painter.measure_text(fitted);
        painter.draw_text(fitted, stage_x + r.x + ((r.width - size.width) * 0.5F),
                          stage_y + r.y + r.height - size.height - 2.0F,
                          lit ? colour::background : colour::text);
    }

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
    // In landscape a strip of two lines under the canvas: the first of
    // what it is, and the message.
    painter.fill_rectangle({stage_x + details_.x, stage_y + details_.y, details_.width,
                            details_.height},
                           colour::card);
    const float dx = stage_x + details_.x + margin;
    const float detail_width = details_.width - (margin * 2.0F);
    float y = stage_y + details_.y + 2.0F;
    const std::vector<std::string> lines = describe();
    const std::size_t shown_lines = wide() ? std::min<std::size_t>(1, lines.size()) : lines.size();
    for (std::size_t i = 0; i < shown_lines; ++i) {
        painter.draw_text(fit(painter, lines[i], detail_width), dx, y, colour::text);
        y += line;
    }
    if (preview_ || !message_.empty()) {
        const std::string said =
            preview_ ? std::string("Preview: as the app shows it. Preview again to edit.")
                     : message_;
        const float message_y = wide() ? stage_y + details_.y + 2.0F + line
                                       : stage_y + details_.y + 2.0F +
                                             (static_cast<float>(detail_lines) * line);
        painter.draw_text(fit(painter, said, detail_width), dx, message_y,
                          message_bad_ && !preview_ ? colour::magenta : colour::cyan);
    }

    // The pads, each named.
    sq::gui::paint_tree(*camera_, painter, skin, stage_x, stage_y);
    sq::gui::paint_tree(*pad_, painter, skin, stage_x, stage_y);
    // The camera pad's mode, in its colour: red locked, lighter zooming.
    const sq::gui::Rectangle cam{stage_x + camera_->x(), stage_y + camera_->y(), camera_->width(),
                                 camera_->height()};
    if (camera_mode_ == CameraMode::locked) {
        painter.fill_rectangle(cam, {.red = 0.9F, .green = 0.1F, .blue = 0.1F, .alpha = 0.45F});
    } else if (camera_mode_ == CameraMode::zoom) {
        painter.fill_rectangle(cam, {.red = 1.0F, .green = 1.0F, .blue = 1.0F, .alpha = 0.22F});
    }
    const char* camera_name = camera_mode_ == CameraMode::locked ? "locked"
                              : camera_mode_ == CameraMode::zoom ? "zoom"
                                                                 : "camera";
    painter.draw_text(camera_name, stage_x + camera_->x() + 6.0F, stage_y + camera_->y() + 4.0F,
                      camera_mode_ == CameraMode::pan ? colour::dim : colour::text);
    painter.draw_text("pointer", stage_x + pad_->x() + 6.0F, stage_y + pad_->y() + 4.0F,
                      colour::dim);

    if (dragged_ || grabbed_) {
        // Where it would go: the space it would take, or a bar on the side of
        // the widget it would go beside.
        if (const Drop at = drop_at(drag_x_, drag_y_); at.node != sq::gui::LayoutView::none) {
            const sq::gui::Rectangle r = view_->bounds_of(at.node);
            const float ox = stage_x + view_->x();
            const float oy = stage_y + view_->y();
            if (at.where == Drop::Where::onto) {
                painter.stroke_rectangle({ox + r.x, oy + r.y, r.width, r.height}, colour::cyan,
                                         3.0F);
            } else {
                const float bar_x = at.where == Drop::Where::before ? r.x - 2.0F
                                                                    : r.x + r.width - 2.0F;
                painter.fill_rectangle({ox + bar_x, oy + r.y, 4.0F, r.height}, colour::cyan);
            }
        }
        // What is dragged, under the finger: above it, so the finger hides none.
        const sq::gui::Rectangle chip{0.0F, 0.0F, palette_width, button_height};
        const sq::gui::Rectangle at{drag_x_ - (chip.width * 0.5F),
                                    drag_y_ - chip.height - (margin * 2.0F), chip.width,
                                    chip.height};
        painter.fill_rectangle({stage_x + at.x, stage_y + at.y, at.width, at.height},
                               colour::magenta);
        const std::string label =
            dragged_ ? std::string(palette_.entries[*dragged_].label)
                     : std::string(sq::gui::node_type_name(layout_->nodes()[*grabbed_].type));
        const sq::gui::Size size = painter.measure_text(label);
        painter.draw_text(label, stage_x + at.x + ((at.width - size.width) * 0.5F),
                          stage_y + at.y + ((at.height - size.height) * 0.5F), colour::text);
    }
    paint_tree_sheet(painter, stage_x, stage_y);
    paint_model_sheet(painter, stage_x, stage_y);
    drawers_.paint(painter, stage_x, stage_y, width(), height());
}

// ---- editing
// --------------------------------------------------------------------------------------

sq::gui::Rectangle EditorView::tools_area() const noexcept {
    const auto n = static_cast<float>(tool_entries.size());
    if (wide()) {
        // Down the left, in as many columns as it takes to fit.
        const float room = std::max(tool_height, height() - top_bar - margin);
        const float per_column = std::max(1.0F, std::floor((room + gap) / (tool_height + gap)));
        const float columns = std::ceil(n / per_column);
        return {margin, top_bar, (columns * tool_width) + ((columns - 1.0F) * gap), room};
    }
    // Along the bottom: one row, or two when they do not fit.
    const float room = width() - (margin * 2.0F);
    const float rows = (n * (tool_width + gap)) - gap > room ? 2.0F : 1.0F;
    const float h = (rows * tool_height) + ((rows - 1.0F) * gap);
    return {margin, height() - margin - h, room, h};
}

sq::gui::Rectangle EditorView::palette_area() const noexcept {
    if (wide()) {
        return {width() - margin - palette_width, top_bar, palette_width,
                std::max(0.0F, height() - top_bar - margin)};
    }
    return {margin, top_bar, width() - (margin * 2.0F), button_height};
}

std::size_t EditorView::palette_count() const noexcept {
    return palette_.entries.size() + (palette_.problems.empty() ? 0 : 1);
}

float EditorView::palette_most_scroll() const noexcept {
    const sq::gui::Rectangle area = palette_area();
    const float along = wide() ? button_height + 8.0F : palette_width;
    const float all = (static_cast<float>(palette_count()) * (along + gap)) - gap;
    return std::max(0.0F, all - (wide() ? area.height : area.width));
}

sq::gui::Rectangle EditorView::palette_button(std::size_t i) const noexcept {
    const sq::gui::Rectangle area = palette_area();
    const auto at = static_cast<float>(i);
    if (wide()) {
        // Down the right, scrolled up and down.
        const float h = button_height + 8.0F;
        return {area.x, area.y + (at * (h + gap)) - palette_scroll_, area.width, h};
    }
    // Along the top: as wide as the row allows when they all fit; else a
    // fixed width, scrolled sideways.
    const float n = static_cast<float>(std::max<std::size_t>(1, palette_count()));
    const float fitted = (area.width - (gap * (n - 1.0F))) / n;
    const float w = fitted >= palette_width ? fitted : palette_width;
    return {area.x + (at * (w + gap)) - palette_scroll_, area.y, w, area.height};
}

sq::gui::Rectangle EditorView::tool_button(std::size_t i) const noexcept {
    const sq::gui::Rectangle area = tools_area();
    const auto n = tool_entries.size();
    if (wide()) {
        const auto per_column = static_cast<std::size_t>(
            std::max(1.0F, std::floor((area.height + gap) / (tool_height + gap))));
        const auto column = static_cast<float>(i / per_column);
        const auto row = static_cast<float>(i % per_column);
        return {area.x + (column * (tool_width + gap)), area.y + (row * (tool_height + gap)),
                tool_width, tool_height};
    }
    const bool two = area.height > tool_height + 1.0F;
    const std::size_t per_row = two ? (n + 1) / 2 : n;
    const auto row = static_cast<float>(i / per_row);
    const auto column = static_cast<float>(i % per_row);
    const float w = (area.width - (gap * static_cast<float>(per_row - 1))) /
                    static_cast<float>(per_row);
    return {area.x + (column * (w + gap)), area.y + (row * (tool_height + gap)), w, tool_height};
}

void EditorView::request(std::vector<std::string> args, std::string then) {
    if (book_.size() == 0 || workspace_.empty()) {
        return;
    }
    args.insert(args.begin() + 1, book_.name(file_));  // sqgui VERB LAYOUT ...
    std::string list = "[";
    for (const std::string& a : args) {
        list += (list.size() > 1 ? ", " : "") + json_string(a);
    }
    list += "]";
    const std::string app = (fs::path(workspace_) / "sq_app").string();
    const std::string request = "{\"app\": " + json_string(app) + ", \"args\": " + list + "}";
    reselect_ = std::move(then);
    message_ = "...";
    message_bad_ = false;
    static_cast<void>(stage_.telegraph().do_(addresses::edit, std::string_view(request)));
}

// ---- the properties sheet -----------------------------------------------------------------------

namespace {

/// How many suggestions a key offers, at most: its menu (a Choice) scrolls.
constexpr std::size_t suggestion_count = 200;

}  // namespace

void EditorView::open_properties() {
    const std::size_t node = view_->selected();
    if (!layout_ || node == sq::gui::LayoutView::none || path_.empty()) {
        message_ = "select a widget first";
        message_bad_ = true;
        return;
    }
    const LayoutNode& n = layout_->nodes()[node];
    fields_.clear();
    const auto add = [&](std::string key, std::string_view value) {
        fields_.push_back({std::move(key), std::string(value), std::string(value)});
    };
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
            for (std::size_t at = items.find('\n'); at != std::string::npos; at = items.find('\n', at)) {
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
    cell("align", n.align_x == sq::gui::Alignment::center && n.align_y == sq::gui::Alignment::center
                      ? ""
                  : n.align_y == sq::gui::Alignment::center
                      ? name(n.align_x)
                      : name(n.align_x) + " " + name(n.align_y));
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
    auto sheet = std::make_unique<PropertiesSheet>("Properties  |  " + path_, fields_, hooks, size);
    PropertiesSheet* made = sheet.get();
    if (popups->open(*this, std::move(sheet), {here.x, here.y + top_bar, here.width, 0.0F},
                     sq::gui::PopupPlace::below, &EditorView::sheet_closed, this) == nullptr) {
        return;
    }
    sheet_ = made;
    popups_ = popups;
    sheet_open_ = true;
    sheet_path_ = path_;
}

void EditorView::close_properties() {
    if (sheet_ != nullptr && popups_ != nullptr) {
        popups_->close(*sheet_);  // sheet_closed forgets it
    }
    sheet_open_ = false;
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
        if (f.value == f.was) {
            continue;
        }
        if (f.cell) {
            auto made = cell_edits(f);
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
        const std::string at = sheet_path_ + "." + f.key;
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
    const std::string path = sheet_path_;
    close_properties();
    if (edits.empty()) {
        message_ = "no change";
        message_bad_ = false;
        return;
    }
    request_all(std::move(edits), path);
}

void EditorView::request_all(std::vector<std::vector<std::string>> edits, std::string then) {
    if (book_.size() == 0 || workspace_.empty() || edits.empty()) {
        return;
    }
    std::string list = "[";
    for (auto& e : edits) {
        e.insert(e.begin() + 1, book_.name(file_));
        std::string one = "[";
        for (const std::string& a : e) {
            one += (one.size() > 1 ? ", " : "") + json_string(a);
        }
        list += (list.size() > 1 ? ", " : "") + one + "]";
    }
    list += "]";
    const std::string app = (fs::path(workspace_) / "sq_app").string();
    const std::string request = "{\"app\": " + json_string(app) + ", \"args\": " + list + "}";
    reselect_ = std::move(then);
    message_ = "...";
    message_bad_ = false;
    static_cast<void>(stage_.telegraph().do_(addresses::edit, std::string_view(request)));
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
    const std::optional<std::size_t> holder = parent_of(*layout_, node);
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
    const auto cell = [&](std::size_t r, std::size_t c) {
        return indexed(indexed(g->rows, r), c);
    };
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
                    message_ = "only an empty column goes: " + cell(r, g->column) +
                               " is not a Space";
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
        const auto& words = f.key == "pad"    ? std::array<std::string_view, 4>{"4", "8", "16", "24"}
                            : f.key == "span" ? std::array<std::string_view, 4>{"2", "3", "4", ""}
                            : f.key == "align"
                                ? std::array<std::string_view, 4>{"start", "center", "end",
                                                                  "start start"}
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
    const Field& f) const {
    const sq::data::JsonValue* node = node_json(sheet_path_);
    if (node == nullptr) {
        return std::unexpected("not found in its file: read it again");
    }
    const std::string at = sheet_path_ + ".";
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
        if (!v.empty() &&
            (std::from_chars(v.data(), v.data() + v.size(), span).ec != std::errc() || span < 1 ||
             span > 255)) {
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

// ---- the tree
// -------------------------------------------------------------------------------------

namespace {

constexpr float tree_row = 36.0F;

}  // namespace

sq::gui::Rectangle EditorView::tree_rows() const noexcept {
    return {margin, top_bar, width() - (margin * 2.0F), height() - top_bar - margin};
}

void EditorView::paint_tree_sheet(sq::gui::Painter& painter, float stage_x, float stage_y) const {
    if (!tree_open_ || !layout_) {
        return;
    }
    const sq::gui::Rectangle area = tree_rows();
    painter.fill_rectangle({stage_x, stage_y, width(), height()}, colour::shade);
    painter.fill_rectangle({stage_x + area.x, stage_y + area.y, area.width, area.height},
                           colour::background);
    painter.push_clip({stage_x + area.x, stage_y + area.y, area.width, area.height});
    const Layout::Nodes nodes = layout_->nodes();
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const float y = area.y + (static_cast<float>(i) * tree_row) - tree_scroll_;
        if (y + tree_row < area.y || y > area.y + area.height) {
            continue;
        }
        std::size_t depth = 0;
        for (auto up = parent_of(*layout_, i); up; up = parent_of(*layout_, *up)) {
            ++depth;
        }
        if (view_->selected() == i) {
            painter.fill_rectangle({stage_x + area.x, stage_y + y, area.width, tree_row},
                                   colour::pressed);
        }
        std::string row(sq::gui::node_type_name(nodes[i].type));
        if (const std::string_view text = layout_->text(nodes[i].text); !text.empty()) {
            row += "  \"" + std::string(text) + "\"";
        }
        if (const std::string_view bind = layout_->text(nodes[i].bind_text); !bind.empty()) {
            row += "  " + std::string(bind);
        }
        const float indent = 8.0F + (static_cast<float>(depth) * 20.0F);
        painter.draw_text(fit(painter, row, area.width - indent - 8.0F), stage_x + area.x + indent,
                          stage_y + y + ((tree_row - line) * 0.5F),
                          view_->widget_of(i) != nullptr ? colour::text : colour::dim);
    }
    painter.pop_clip();
}

bool EditorView::tree_pointer(const sq::gui::PointerEvent& event) {
    using sq::gui::PointerAction;
    const sq::gui::Rectangle area = tree_rows();
    switch (event.action) {
        case PointerAction::down:
            if (!inside(area, event.x, event.y)) {
                tree_open_ = false;  // a tap beside it puts it away
                return true;
            }
            tree_finger_ = event.pointer_id;
            tree_press_y_ = tree_last_y_ = event.y;
            tree_dragged_ = false;
            return true;
        case PointerAction::move:
            if (tree_finger_ != event.pointer_id) {
                return true;
            }
            if (std::abs(event.y - tree_press_y_) > 10.0F) {
                tree_dragged_ = true;
            }
            if (tree_dragged_) {
                const float most = std::max(
                    0.0F, (static_cast<float>(layout_ ? layout_->nodes().size() : 0) * tree_row) -
                              area.height);
                tree_scroll_ = std::clamp(tree_scroll_ - (event.y - tree_last_y_), 0.0F, most);
            }
            tree_last_y_ = event.y;
            return true;
        case PointerAction::up:
            if (tree_finger_ == event.pointer_id && !tree_dragged_ && layout_) {
                const float at = event.y - area.y + tree_scroll_;
                const auto i = static_cast<std::size_t>(std::max(0.0F, at) / tree_row);
                if (i < layout_->nodes().size()) {
                    view_->select(i);
                    selected(this, i);
                    tree_open_ = false;
                }
            }
            tree_finger_.reset();
            return true;
        case PointerAction::cancel:
            tree_finger_.reset();
            return true;
    }
    return true;
}

// ---- the model's addresses --------------------------------------------------------------------

namespace {

constexpr float model_row = 52.0F;

}  // namespace

sq::gui::Rectangle EditorView::model_rows() const noexcept {
    // Over the canvas; the card, when one is shown, along its bottom.
    return {view_->x() + margin, top_bar, std::max(0.0F, view_->width() - (margin * 2.0F)),
            std::max(0.0F, view_->y() + view_->height() - top_bar)};
}

sq::gui::Rectangle EditorView::model_button(std::size_t i) const noexcept {
    const sq::gui::Rectangle area = model_rows();
    const float w = (area.width - (margin * 2.0F) - (gap * 3.0F)) / 4.0F;
    return {area.x + margin + (static_cast<float>(i) * (w + gap)),
            area.y + area.height - margin - button_height, w, button_height};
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
    std::string nvim = "cd " + shell_quoted(workspace_) +
                       " && mkdir -p build && exec nvim --listen build/.nvim.sock";
    if (!running) {
        nvim += " +" + std::to_string(std::max<std::int64_t>(1, line)) + " " +
                shell_quoted(std::string(file));
    }
    const std::string folder = workspace_.substr(workspace_.find_last_of('/') + 1);
    const std::string request = "{\"name\": " + json_string("code:" + workspace_) +
                                ", \"label\": " + json_string("Code | " + folder) +
                                ", \"command\": " + json_string(nvim) + "}";
    static_cast<void>(
        stage_.telegraph().do_(sqterm::addresses::open_session, std::string_view(request)));
    go_terminal(stage_);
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
        ", \"line\": " + std::to_string(at->second) + ", \"address\": " +
        json_string(entry.name) + ", \"element\": " + json_string(entry.list) + "}";
    static_cast<void>(stage_.telegraph().do_(addresses::describe, std::string_view(request)));
}

void EditorView::described(std::string_view json) {
    const auto parsed = sq::data::parse_json(json);
    if (!parsed || text_of(parsed.value.find("address")) != types_for_) {
        return;
    }
    types_.clear();
    if (const std::string error = text_of(parsed.value.find("error")); !error.empty()) {
        types_.push_back(error);
        return;
    }
    const sq::data::JsonValue* answer = parsed.value.find("answer");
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

void EditorView::paint_model_sheet(sq::gui::Painter& painter, float stage_x, float stage_y) const {
    if (!model_open_) {
        return;
    }
    const sq::gui::Rectangle area = model_rows();
    painter.fill_rectangle({stage_x, stage_y, width(), height()}, colour::shade);
    painter.fill_rectangle({stage_x + area.x, stage_y + area.y, area.width, area.height},
                           colour::background);
    const auto& names = book_.schema().names;
    // What the selected widget uses: marked.
    std::string_view bound;
    std::string_view tapped;
    if (layout_ && view_->selected() != sq::gui::LayoutView::none) {
        const LayoutNode& n = layout_->nodes()[view_->selected()];
        bound = layout_->text(n.bind_text);
        tapped = tap_address(layout_->text(n.tap));
    }
    const bool types_shown = model_card_ && model_card_ < names.size() &&
                             types_for_ == names[*model_card_].name && !types_.empty();
    const float card_h =
        model_card_ ? (line * (3.0F + (types_shown ? static_cast<float>(types_.size()) : 0.0F))) +
                          button_height + (margin * 2.0F)
                    : 0.0F;
    const sq::gui::Rectangle list{area.x, area.y, area.width, area.height - card_h};
    painter.push_clip({stage_x + list.x, stage_y + list.y, list.width, list.height});
    for (std::size_t i = 0; i < names.size(); ++i) {
        const float y = list.y + (static_cast<float>(i) * model_row) - model_scroll_;
        if (y + model_row < list.y || y > list.y + list.height) {
            continue;
        }
        const sq::gui::NameEntry& e = names[i];
        const bool mine = e.name == bound || e.name == tapped;
        if (mine || model_card_ == i) {
            painter.fill_rectangle({stage_x + list.x, stage_y + y, list.width, model_row},
                                   colour::pressed);
        }
        const std::size_t users = users_of(e.name).size();
        const std::string count = users == 0 ? "" : std::to_string(users) + " here";
        const float count_w = painter.measure_text(count).width;
        painter.draw_text(fit(painter, e.name, list.width - count_w - 24.0F),
                          stage_x + list.x + 8.0F, stage_y + y + 2.0F,
                          mine ? colour::cyan : colour::text);
        painter.draw_text(count, stage_x + list.x + list.width - count_w - 8.0F,
                          stage_y + y + 2.0F, colour::cyan);
        painter.draw_text(fit(painter, address_line(e), list.width - 16.0F),
                          stage_x + list.x + 8.0F, stage_y + y + 2.0F + line - 4.0F, colour::dim);
    }
    painter.pop_clip();
    if (model_card_ && *model_card_ < names.size()) {
        // The card: the address, what it is, where; Widget, Code, Close.
        const sq::gui::NameEntry& e = names[*model_card_];
        const float top = area.y + area.height - card_h;
        painter.fill_rectangle({stage_x + area.x, stage_y + top, area.width, card_h},
                               colour::card);
        const float x = stage_x + area.x + margin;
        const float w = area.width - (margin * 2.0F);
        painter.draw_text(fit(painter, e.name, w), x, stage_y + top + margin * 0.5F,
                          colour::cyan);
        painter.draw_text(fit(painter, address_line(e), w), x,
                          stage_y + top + margin * 0.5F + line, colour::text);
        const std::size_t users = users_of(e.name).size();
        const std::string where =
            (users == 0 ? std::string("no widget here binds it")
                        : std::to_string(users) + " widget" + (users == 1 ? "" : "s") + " here") +
            (e.note.empty() ? "" : "  |  " + e.note);
        painter.draw_text(fit(painter, where, w), x, stage_y + top + margin * 0.5F + (line * 2.0F),
                          colour::dim);
        if (types_shown) {
            for (std::size_t i = 0; i < types_.size(); ++i) {
                painter.draw_text(fit(painter, types_[i], w), x,
                                  stage_y + top + margin * 0.5F +
                                      (line * (3.0F + static_cast<float>(i))),
                                  colour::magenta);
            }
        }
        constexpr std::array<std::string_view, 4> labels{"Widget", "Code", "Types", "Close"};
        for (std::size_t i = 0; i < labels.size(); ++i) {
            const sq::gui::Rectangle b = model_button(i);
            const bool off = i == 0 && users == 0;
            painter.fill_rectangle({stage_x + b.x, stage_y + b.y, b.width, b.height},
                                   colour::pressed);
            const sq::gui::Size size = painter.measure_text(labels[i]);
            painter.draw_text(labels[i], stage_x + b.x + ((b.width - size.width) * 0.5F),
                              stage_y + b.y + ((b.height - size.height) * 0.5F),
                              off ? colour::dim : colour::text);
        }
    }
}

bool EditorView::model_pointer(const sq::gui::PointerEvent& event) {
    using sq::gui::PointerAction;
    const sq::gui::Rectangle area = model_rows();
    const auto& names = book_.schema().names;
    switch (event.action) {
        case PointerAction::down:
            if (!inside(area, event.x, event.y)) {
                model_open_ = false;  // a tap beside it puts it away
                return true;
            }
            model_finger_ = event.pointer_id;
            model_press_y_ = model_last_y_ = event.y;
            model_dragged_ = false;
            return true;
        case PointerAction::move:
            if (model_finger_ != event.pointer_id) {
                return true;
            }
            if (std::abs(event.y - model_press_y_) > 10.0F) {
                model_dragged_ = true;
            }
            if (model_dragged_) {
                const float most =
                    std::max(0.0F, (static_cast<float>(names.size()) * model_row) - area.height);
                model_scroll_ = std::clamp(model_scroll_ - (event.y - model_last_y_), 0.0F, most);
            }
            model_last_y_ = event.y;
            return true;
        case PointerAction::up: {
            if (model_finger_ != event.pointer_id || model_dragged_) {
                model_finger_.reset();
                return true;
            }
            model_finger_.reset();
            if (model_card_) {
                const sq::gui::NameEntry& e = names[*model_card_];
                if (inside(model_button(0), event.x, event.y)) {
                    // Widget: the next of this file's widgets using it, selected.
                    const std::vector<std::size_t> users = users_of(e.name);
                    if (!users.empty()) {
                        const std::size_t node = users[model_next_++ % users.size()];
                        view_->select(node);
                        selected(this, node);
                        model_open_ = false;
                    }
                    return true;
                }
                if (inside(model_button(1), event.x, event.y)) {
                    if (!open_address_code(e.name)) {
                        message_ = "no C++ under sq_app/src names " + e.name;
                        message_bad_ = true;
                    }
                    model_open_ = false;
                    return true;
                }
                if (inside(model_button(2), event.x, event.y)) {
                    ask_types(e);
                    return true;
                }
                if (inside(model_button(3), event.x, event.y)) {
                    model_card_.reset();
                    return true;
                }
            }
            const float at = event.y - area.y + model_scroll_;
            const auto i = static_cast<std::size_t>(std::max(0.0F, at) / model_row);
            if (i < names.size()) {
                model_card_ = i;
                model_next_ = 0;
            }
            return true;
        }
        case PointerAction::cancel:
            model_finger_.reset();
            return true;
    }
    return true;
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
    const sq::gui::Rectangle preview{view_->x(), view_->y(), view_->width(), view_->height()};
    if (!layout_ || !inside(preview, x, y)) {
        return at;
    }
    const float local_x = x - view_->x();
    const std::size_t node = view_->node_at(local_x, y - view_->y());
    if (node == sq::gui::LayoutView::none || node >= layout_->nodes().size()) {
        return at;
    }
    at.node = node;
    if (layout_->nodes()[node].type == NodeType::space) {
        at.where = Drop::Where::onto;
        return at;
    }
    const sq::gui::Rectangle r = view_->bounds_of(node);
    at.where = local_x < r.x + (r.width * 0.5F) ? Drop::Where::before : Drop::Where::after;
    return at;
}

void EditorView::drop(const Kind& kind, Drop at) {
    if (!layout_) {
        return;
    }
    const std::string path =
        at.node == sq::gui::LayoutView::none ? std::string() : path_of(*layout_, at.node);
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
    const std::string to = indexed(split->first, split->second +
                                                     (at.where == Drop::Where::after ? 1 : 0));
    request({"insert", to, std::string(kind.json)}, to);
}

void EditorView::grabbed(void* context, sq::gui::LayoutView::GrabPhase phase, std::size_t node,
                         float x, float y) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    using Phase = sq::gui::LayoutView::GrabPhase;
    // The finger's place, in the editor's units (the drop's).
    self.drag_x_ = self.view_->x() + x;
    self.drag_y_ = self.view_->y() + y;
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
    const std::string from = path_of(*layout_, node);
    const std::string target = path_of(*layout_, at.node);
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
        for (const std::string_view key : {"grow", "grow_x", "grow_y", "fill", "fill_x", "fill_y",
                                           "pad", "span", "align"}) {
            if (const auto found = kept.find(key); found != kept.end()) {
                kept.erase(found);
            }
        }
        const sq::data::JsonWriteResult json = sq::data::write_json(sq::data::JsonValue(std::move(kept)));
        if (!json) {
            return;
        }
        request_all({{"set", target, with_cell(json.text, layout_->nodes()[at.node])},
                     {"remove", from}},
                    target);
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

void EditorView::set_preview(bool on) {
    preview_ = on;
    view_->set_preview(on);
    grabbed_.reset();
    show_pending_ = true;  // built again: spaces' room is the build's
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
    if (tool == Tool::preview) {
        set_preview(!preview_);
        return;
    }
    if (preview_) {
        set_preview(false);  // any other tool: back to editing first
    }
    if (tool == Tool::model) {
        model_open_ = book_.size() > 0;
        model_card_.reset();
        model_scroll_ = 0.0F;
        if (book_.schema().names.empty()) {
            message_ = "names.json has no addresses: the model has nothing to show";
            message_bad_ = true;
            model_open_ = false;
        }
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
        request({"undo"}, path_);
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
        case Tool::edit:
        case Tool::add_row:
        case Tool::add_column:
        case Tool::remove_row:
        case Tool::remove_column:
        case Tool::model:
        case Tool::preview:
            return;
    }
}

void EditorView::edited(std::string_view json) {
    const auto parsed = sq::data::parse_json(json);
    if (!parsed) {
        return;
    }
    std::int64_t status = -1;
    if (const sq::data::JsonValue* s = parsed.value.find("status")) {
        if (const std::int64_t* n = s->signed_integer_if()) {
            status = *n;
        } else if (const std::uint64_t* u = s->unsigned_integer_if()) {
            status = static_cast<std::int64_t>(*u);
        }
    }
    const std::string output = text_of(parsed.value.find("output"));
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
        return;
    }
    const auto result = sq::data::parse_json(output);
    message_ = result ? text_of(result.value.find("did")) : std::string();
    if (message_.empty()) {
        message_ = "no change";
    }
    message_bad_ = false;
    const std::string keep = reselect_;
    read_again();
    reselect_ = keep;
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
        self.view_->node_at(self.view_->pointer_x(), self.view_->pointer_y()) == chosen) {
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
    if (const std::optional<std::size_t> up = parent_of(*self.layout_, node)) {
        self.view_->select(*up);
        selected(context, *up);
    }
}

sq::gui::Widget* EditorView::part_at(float x, float y) const noexcept {
    // The pads first: they lie over the canvas's corners.
    for (sq::gui::Widget* part :
         {static_cast<sq::gui::Widget*>(camera_.get()), static_cast<sq::gui::Widget*>(pad_.get()),
          static_cast<sq::gui::Widget*>(view_.get())}) {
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
    if (tree_open_) {
        return tree_pointer(event);
    }
    if (model_open_) {
        return model_pointer(event);
    }
    // The palette's and the tools' buttons: a tap, down and up on the same one.
    const auto button_at = [&](float x, float y) -> std::optional<std::size_t> {
        const bool in_row = inside(palette_area(), x, y);
        for (std::size_t i = 0; in_row && i < palette_count(); ++i) {
            if (inside(palette_button(i), x, y)) {
                return i;
            }
        }
        for (std::size_t i = 0; i < tool_entries.size(); ++i) {
            if (inside(tool_button(i), x, y)) {
                return tool_base + i;
            }
        }
        return std::nullopt;
    };
    if (button_held_ && button_held_->first == event.pointer_id) {
        const std::size_t held = button_held_->second;
        if (event.action == PointerAction::move) {
            if (button_at(event.x, event.y) != held) {
                button_held_.reset();
                // Along the palette: it scrolls. Out of it, toward the canvas
                // (down from a row, left from a column): a drag.
                const sq::gui::Rectangle area = palette_area();
                const bool out = wide() ? event.x < area.x : event.y > area.y + area.height;
                if (held < tool_base && !out && palette_most_scroll() > 0.0F) {
                    palette_finger_ = event.pointer_id;
                    palette_finger_x_ = wide() ? event.y : event.x;
                    return true;
                }
                if (held < palette_.entries.size() && out) {
                    dragged_ = held;
                    drag_finger_ = event.pointer_id;
                    drag_x_ = event.x;
                    drag_y_ = event.y;
                }
            }
            return true;
        }
        button_held_.reset();
        if (event.action == PointerAction::up && button_at(event.x, event.y) == held) {
            if (held >= tool_base) {
                use(static_cast<Tool>(held - tool_base));
            } else if (held < palette_.entries.size()) {
                insert({palette_.entries[held].label, palette_.entries[held].json}, path_);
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
        return true;
    }
    // The palette scrolled along by a finger, until it lifts.
    if (palette_finger_ && *palette_finger_ == event.pointer_id) {
        const float along = wide() ? event.y : event.x;
        palette_scroll_ = std::clamp(palette_scroll_ - (along - palette_finger_x_), 0.0F,
                                     palette_most_scroll());
        palette_finger_x_ = along;
        if (event.action != PointerAction::move) {
            palette_finger_.reset();
        }
        return true;
    }
    // A palette entry dragged: under the finger until it lifts, then put in
    // after what it was dropped on (at the end, dropped on nothing).
    if (dragged_ && drag_finger_ == event.pointer_id) {
        drag_x_ = event.x;
        drag_y_ = event.y;
        if (event.action == PointerAction::move) {
            return true;
        }
        const std::size_t kind = *dragged_;
        dragged_.reset();
        const sq::gui::Rectangle preview{view_->x(), view_->y(), view_->width(), view_->height()};
        if (event.action == PointerAction::up && layout_ && inside(preview, event.x, event.y)) {
            drop({palette_.entries[kind].label, palette_.entries[kind].json},
                 drop_at(event.x, event.y));
        }
        return true;
    }
    if (event.action == PointerAction::down) {
        if (const auto b = button_at(event.x, event.y)) {
            button_held_ = std::pair{event.pointer_id, *b};
            return true;
        }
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

bool EditorView::keeps_fingers(float local_x, float local_y) const {
    // On the camera's joystick or the pointer's pad, a second finger is the
    // other pad's; on the preview, two fingers still zoom.
    for (const sq::gui::Widget* pad : {static_cast<const sq::gui::Widget*>(camera_.get()),
                                       static_cast<const sq::gui::Widget*>(pad_.get())}) {
        if (inside({pad->x(), pad->y(), pad->width(), pad->height()}, local_x, local_y)) {
            return true;
        }
    }
    return false;
}

bool EditorView::pinch(const sq::gui::PinchEvent& event) {
    // On the preview, it zooms; anywhere else, two fingers tapped bring the
    // keyboard, as on every screen. Taken either way: the screen never zooms.
    if (event.phase == sq::gui::PinchPhase::begin) {
        pinch_on_view_ =
            inside({view_->x(), view_->y(), view_->width(), view_->height()}, event.x, event.y);
    }
    if (pinch_on_view_ && camera_mode_ == CameraMode::locked) {
        return false;  // the camera is locked: a pinch zooms the editor's UI, as on any screen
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
