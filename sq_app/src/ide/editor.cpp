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
/// The pads' side, at most.
constexpr float pad_most = 150.0F;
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
/// The tools: the first nine in their row, the grid's four in the row above.
constexpr std::array<std::string_view, 14> tool_labels{
    "Edit", "Delete", "<",    ">",    "Up",   "Down",  "Grow",
    "Fill", "Undo",   "+Row", "+Col", "-Row", "-Col", "Model"};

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
        out += (out.empty() ? "" : " · ") + verbs;
    }
    if (e.uid) {
        out += " · per row";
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
constexpr std::size_t first_row_tools = 9;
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
    // Top to bottom: the file and path, the palette, the preview, what is
    // selected, the tools, and the pads along the bottom.
    palette_y_ = top_bar;
    const float side = std::min(pad_most, (width() - (margin * 3.0F)) * 0.5F);
    const float pads_top = height() - margin - side;
    camera_->set_bounds(margin, pads_top, side, side);
    pad_->set_bounds(width() - margin - side, pads_top, side, side);
    tools_y_ = pads_top - margin - button_height;
    grid_y_ = tools_y_ - gap - button_height;
    const float details_height = static_cast<float>(detail_lines + 1) * line;
    details_ = {0.0F, grid_y_ - gap - details_height, width(), details_height};
    if (picker_) {
        // Over the top half: the keyboard, for its search, is beneath.
        picker_->set_bounds(margin, top_bar, width() - (margin * 2.0F),
                            std::max(240.0F, (height() * 0.5F) - top_bar));
        picker_->invalidate_layout();
        picker_->validate_layout(painter, skin);
    }
    const float view_top = palette_y_ + button_height + gap;
    view_->set_bounds(0.0F, view_top, width(), std::max(0.0F, details_.y - view_top));
    for (sq::gui::Widget* part :
         {static_cast<sq::gui::Widget*>(view_.get()), static_cast<sq::gui::Widget*>(camera_.get()),
          static_cast<sq::gui::Widget*>(pad_.get())}) {
        part->invalidate_layout();
        part->validate_layout(painter, skin);
    }
}

void EditorView::act(double delta_seconds) {
    sq::gui::Widget::act(delta_seconds);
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
    painter.push_clip({stage_x + margin, stage_y + palette_y_, width() - (margin * 2.0F), button_height});
    for (std::size_t i = 0; i < palette_count(); ++i) {
        const sq::gui::Rectangle r = palette_button(i);
        if (r.x + r.width < 0.0F || r.x > width()) {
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
    for (std::size_t i = 0; i < tool_labels.size(); ++i) {
        button(tool_button(i), tool_labels[i],
               button_held_ && button_held_->second == tool_base + i);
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
    painter.fill_rectangle({stage_x, stage_y + details_.y, width(), details_.height}, colour::card);
    float y = stage_y + details_.y + 2.0F;
    for (const std::string& l : describe()) {
        painter.draw_text(fit(painter, l, text_width), x, y, colour::text);
        y += line;
    }
    if (!message_.empty()) {
        painter.draw_text(fit(painter, message_, text_width), x,
                          stage_y + details_.y + 2.0F + (static_cast<float>(detail_lines) * line),
                          message_bad_ ? colour::magenta : colour::cyan);
    }

    // The pads, each named.
    sq::gui::paint_tree(*camera_, painter, skin, stage_x, stage_y);
    sq::gui::paint_tree(*pad_, painter, skin, stage_x, stage_y);
    painter.draw_text("camera", stage_x + camera_->x() + 6.0F, stage_y + camera_->y() + 4.0F,
                      colour::dim);
    painter.draw_text("pointer", stage_x + pad_->x() + 6.0F, stage_y + pad_->y() + 4.0F,
                      colour::dim);

    if (dragged_) {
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
        const sq::gui::Rectangle chip = palette_button(*dragged_);
        const sq::gui::Rectangle at{drag_x_ - (chip.width * 0.5F),
                                    drag_y_ - chip.height - (margin * 2.0F), chip.width,
                                    chip.height};
        painter.fill_rectangle({stage_x + at.x, stage_y + at.y, at.width, at.height},
                               colour::magenta);
        const std::string label(palette_.entries[*dragged_].label);
        const sq::gui::Size size = painter.measure_text(label);
        painter.draw_text(label, stage_x + at.x + ((at.width - size.width) * 0.5F),
                          stage_y + at.y + ((at.height - size.height) * 0.5F), colour::text);
    }
    paint_tree_sheet(painter, stage_x, stage_y);
    paint_model_sheet(painter, stage_x, stage_y);
    paint_sheet(painter, stage_x, stage_y);
    if (picker_open_ && picker_) {
        painter.fill_rectangle({stage_x, stage_y, width(), height()}, colour::shade);
        sq::gui::paint_tree(*picker_, painter, skin, stage_x, stage_y);
    }
    drawers_.paint(painter, stage_x, stage_y, width(), height());
}

// ---- editing
// --------------------------------------------------------------------------------------

std::size_t EditorView::palette_count() const noexcept {
    return palette_.entries.size() + (palette_.problems.empty() ? 0 : 1);
}

float EditorView::palette_most_scroll() const noexcept {
    const float all = (static_cast<float>(palette_count()) * (palette_width + gap)) - gap;
    return std::max(0.0F, all - (width() - (margin * 2.0F)));
}

sq::gui::Rectangle EditorView::palette_button(std::size_t i) const noexcept {
    // As wide as the row allows when they all fit; else a fixed width, scrolled.
    const float n = static_cast<float>(std::max<std::size_t>(1, palette_count()));
    const float room = width() - (margin * 2.0F);
    const float fitted = (room - (gap * (n - 1.0F))) / n;
    const float w = fitted >= palette_width ? fitted : palette_width;
    return {margin + (static_cast<float>(i) * (w + gap)) - palette_scroll_, palette_y_, w,
            button_height};
}

sq::gui::Rectangle EditorView::tool_button(std::size_t i) const noexcept {
    const bool grid_row = i >= first_row_tools;
    const float n = static_cast<float>(grid_row ? tool_labels.size() - first_row_tools
                                                : first_row_tools);
    const float at = static_cast<float>(grid_row ? i - first_row_tools : i);
    const float w = (width() - (margin * 2.0F) - (gap * (n - 1.0F))) / n;
    return {margin + (at * (w + gap)), grid_row ? grid_y_ : tools_y_, w, button_height};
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

constexpr float field_height = 44.0F;
constexpr std::size_t suggestion_count = 4;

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
        case NodeType::image:
            add("text", layout_->text(n.text));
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
    sheet_open_ = true;
    sheet_path_ = path_;
    active_field_ = 0;
    stage_.show_keyboard(true);
}

void EditorView::close_properties() {
    sheet_open_ = false;
    active_field_.reset();
    sheet_held_.reset();
    stage_.show_keyboard(false);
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

std::vector<std::string> EditorView::suggestions() const {
    std::vector<std::string> found;
    if (!active_field_ || *active_field_ >= fields_.size()) {
        return found;
    }
    const Field& f = fields_[*active_field_];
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

sq::gui::Rectangle EditorView::sheet() const noexcept {
    // At the top, over the palette and the preview: the keyboard covers the bottom.
    std::size_t words = 0;
    std::size_t cells = 0;
    for (const Field& f : fields_) {
        ++(f.cell ? cells : words);
    }
    const float rows = static_cast<float>(words + ((cells + 1) / 2));
    const float h = (margin * 2.0F) + line + (rows * (line + field_height + gap)) +
                    (button_height + gap) * 2.0F;
    return {margin, top_bar, width() - (margin * 2.0F), h};
}

sq::gui::Rectangle EditorView::field_box(std::size_t i) const noexcept {
    const sq::gui::Rectangle s = sheet();
    // The words a row each; then the cell's, two to a row.
    std::size_t words = 0;
    while (words < fields_.size() && !fields_[words].cell) {
        ++words;
    }
    const bool cell = i >= words;
    const std::size_t row = cell ? words + ((i - words) / 2) : i;
    const float y =
        s.y + margin + line + (static_cast<float>(row) * (line + field_height + gap)) + line;
    const float full = s.width - (margin * 2.0F);
    if (!cell) {
        return {s.x + margin, y, full, field_height};
    }
    const float half = (full - gap) * 0.5F;
    const float x = s.x + margin + (((i - words) % 2 == 1) ? half + gap : 0.0F);
    return {x, y, half, field_height};
}

sq::gui::Rectangle EditorView::suggestion_box(std::size_t i) const noexcept {
    const sq::gui::Rectangle s = sheet();
    const float n = static_cast<float>(suggestion_count);
    const float w = (s.width - (margin * 2.0F) - (gap * (n - 1.0F))) / n;
    const float y = s.y + s.height - margin - (button_height * 2.0F) - gap;
    return {s.x + margin + (static_cast<float>(i) * (w + gap)), y, w, button_height};
}

sq::gui::Rectangle EditorView::sheet_button(std::size_t i) const noexcept {
    const sq::gui::Rectangle s = sheet();
    const float w = (s.width - (margin * 2.0F) - gap) * 0.5F;
    return {s.x + margin + (static_cast<float>(i) * (w + gap)),
            s.y + s.height - margin - button_height, w, button_height};
}

void EditorView::paint_sheet(sq::gui::Painter& painter, float stage_x, float stage_y) const {
    if (!sheet_open_) {
        return;
    }
    painter.fill_rectangle({stage_x, stage_y, width(), height()}, colour::shade);
    const sq::gui::Rectangle s = sheet();
    painter.fill_rectangle({stage_x + s.x, stage_y + s.y, s.width, s.height}, colour::background);
    const float text_width = s.width - (margin * 2.0F);
    painter.draw_text(fit(painter, "Properties  ·  " + sheet_path_, text_width),
                      stage_x + s.x + margin, stage_y + s.y + margin, colour::cyan);
    for (std::size_t i = 0; i < fields_.size(); ++i) {
        const sq::gui::Rectangle b = field_box(i);
        const bool active = active_field_ == i;
        const Field& f = fields_[i];
        painter.draw_text(f.key + (f.value != f.was ? "  (changed)" : ""), stage_x + b.x,
                          stage_y + b.y - line, colour::dim);
        painter.fill_rectangle({stage_x + b.x, stage_y + b.y, b.width, b.height},
                               active ? colour::pressed : colour::card);
        const std::string shown = f.value + (active ? "_" : "");
        painter.draw_text(fit(painter, shown, b.width - 16.0F), stage_x + b.x + 8.0F,
                          stage_y + b.y + ((b.height - line) * 0.5F),
                          f.value.empty() && !active ? colour::dim : colour::text);
    }
    const std::vector<std::string> offered = suggestions();
    for (std::size_t i = 0; i < offered.size(); ++i) {
        const sq::gui::Rectangle b = suggestion_box(i);
        painter.fill_rectangle({stage_x + b.x, stage_y + b.y, b.width, b.height},
                               sheet_held_ == 100 + i ? colour::pressed : colour::card);
        painter.draw_text(fit(painter, offered[i], b.width - 8.0F), stage_x + b.x + 4.0F,
                          stage_y + b.y + ((b.height - line) * 0.5F), colour::cyan);
    }
    const std::array<std::string_view, 2> labels{"Cancel", "Save"};
    for (std::size_t i = 0; i < labels.size(); ++i) {
        const sq::gui::Rectangle b = sheet_button(i);
        painter.fill_rectangle({stage_x + b.x, stage_y + b.y, b.width, b.height},
                               sheet_held_ == 200 + i ? colour::pressed : colour::card);
        const sq::gui::Size size = painter.measure_text(labels[i]);
        painter.draw_text(labels[i], stage_x + b.x + ((b.width - size.width) * 0.5F),
                          stage_y + b.y + ((b.height - size.height) * 0.5F),
                          i == 1 ? colour::cyan : colour::text);
    }
}

bool EditorView::sheet_pointer(const sq::gui::PointerEvent& event) {
    using sq::gui::PointerAction;
    const auto at = [&](float x, float y) -> std::optional<std::size_t> {
        for (std::size_t i = 0; i < fields_.size(); ++i) {
            if (inside(field_box(i), x, y)) {
                return i;
            }
        }
        const std::size_t offered = suggestions().size();
        for (std::size_t i = 0; i < offered; ++i) {
            if (inside(suggestion_box(i), x, y)) {
                return 100 + i;
            }
        }
        for (std::size_t i = 0; i < 2; ++i) {
            if (inside(sheet_button(i), x, y)) {
                return 200 + i;
            }
        }
        return std::nullopt;
    };
    switch (event.action) {
        case PointerAction::down:
            sheet_held_ = at(event.x, event.y);
            break;
        case PointerAction::move:
            if (sheet_held_ && at(event.x, event.y) != sheet_held_) {
                sheet_held_.reset();
            }
            break;
        case PointerAction::up: {
            const auto held = sheet_held_;
            sheet_held_.reset();
            if (!held || at(event.x, event.y) != held) {
                if (!inside(sheet(), event.x, event.y) && !held) {
                    close_properties();  // a tap beside it: as Cancel
                }
                break;
            }
            if (*held < 100) {
                active_field_ = *held;
                stage_.show_keyboard(true);
                if (fields_[*held].key == "icon") {
                    open_picker();  // a name from the icons, not typed
                }
            } else if (*held < 200) {
                const std::vector<std::string> offered = suggestions();
                if (active_field_ && *held - 100 < offered.size()) {
                    fields_[*active_field_].value = offered[*held - 100];
                }
            } else if (*held == 200) {
                close_properties();
            } else {
                save_properties();
            }
            break;
        }
        case PointerAction::cancel:
            sheet_held_.reset();
            break;
    }
    return true;
}

void EditorView::open_picker() {
    if (!picker_) {
        picker_ = std::make_unique<sq::icons::IconPicker>(app_icons(stage_));
        picker_->set_on_chosen(&EditorView::icon_chosen, this);
    }
    picker_->set_query("");
    if (active_field_) {
        picker_->choose(fields_[*active_field_].value);
    }
    picker_open_ = true;
    invalidate_layout();
}

void EditorView::icon_chosen(void* context, std::string_view name) noexcept {
    auto& self = *static_cast<EditorView*>(context);
    if (self.active_field_ && *self.active_field_ < self.fields_.size()) {
        self.fields_[*self.active_field_].value = std::string(name);
    }
    self.picker_open_ = false;
}

bool EditorView::text_input(std::string_view text) {
    if (picker_open_ && picker_) {
        return picker_->text_input(text);
    }
    if (!sheet_open_ || !active_field_ || text.empty()) {
        return false;
    }
    for (const char c : text) {
        if (c == '\n' || c == '\r') {
            active_field_ = (*active_field_ + 1) % fields_.size();  // Enter: the next field
            return true;
        }
    }
    fields_[*active_field_].value += text;
    return true;
}

bool EditorView::key_down(sq::app::Key key, sq::app::KeyModifiers modifiers) {
    if (picker_open_ && picker_) {
        if (key == sq::app::Key::escape) {
            picker_open_ = false;
            return true;
        }
        return picker_->key_down(key, modifiers);
    }
    if (!sheet_open_ || !active_field_) {
        return false;
    }
    using sq::app::Key;
    std::string& value = fields_[*active_field_].value;
    switch (key) {
        case Key::backspace:
            // A whole UTF-8 character: its continuation bytes, then its first.
            while (!value.empty() && (static_cast<unsigned char>(value.back()) & 0xC0U) == 0x80U) {
                value.pop_back();
            }
            if (!value.empty()) {
                value.pop_back();
            }
            return true;
        case Key::enter:
        case Key::tab:
            active_field_ = (*active_field_ + 1) % fields_.size();
            return true;
        case Key::escape:
            close_properties();
            return true;
        default:
            return false;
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
    // Over the preview; the card, when one is shown, along its bottom.
    const float bottom = grid_y_ - gap;
    return {margin, top_bar, width() - (margin * 2.0F), std::max(0.0F, bottom - top_bar)};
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
                                ", \"label\": " + json_string("Code · " + folder) +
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
                fields += (fields.empty() ? "" : " · ") + text_of(field.find("name")) + " " +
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
            (e.note.empty() ? "" : "  ·  " + e.note);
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

void EditorView::use(Tool tool) {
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
    const auto& [list, index] = *at;
    switch (tool) {
        case Tool::remove:
            request({"remove", path_}, "");
            return;
        case Tool::left:
            if (index > 0) {
                request({"move", path_, indexed(list, index - 1)}, indexed(list, index - 1));
            }
            return;
        case Tool::right:
            request({"move", path_, indexed(list, index + 1)}, indexed(list, index + 1));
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
        case Tool::up:
        case Tool::down:
            break;
        case Tool::undo:
        case Tool::edit:
        case Tool::add_row:
        case Tool::add_column:
        case Tool::remove_row:
        case Tool::remove_column:
        case Tool::model:
            return;
    }
    // Up and down: to the row above (at its end) or below (at its start), in
    // a table's rows: the list's own path ends with the row, rows[r].
    const auto row = split_index(list);
    if (!row || !row->first.ends_with("rows")) {
        message_ = "only a table's cells go up and down";
        message_bad_ = true;
        return;
    }
    const auto& [rows, r] = *row;
    // How many cells each row of this table holds, from the nodes.
    const Layout::Nodes nodes = layout_->nodes();
    const std::optional<std::size_t> holder = parent_of(*layout_, node);
    const std::size_t first = holder ? *holder + 1 : 0;
    const std::size_t end = holder ? *holder + 1 + nodes[*holder].inside : nodes.size();
    std::vector<std::size_t> cells{0};
    for (std::size_t i = first; i < end; i = i + 1 + nodes[i].inside) {
        if (nodes[i].new_row && i != first) {
            cells.push_back(0);
        }
        ++cells.back();
    }
    if (tool == Tool::up) {
        if (r == 0) {
            return;
        }
        const std::string to = indexed(indexed(rows, r - 1), cells[r - 1]);
        request({"move", path_, to}, to);
    } else {
        if (r + 1 >= cells.size()) {
            message_ = "no row below";
            message_bad_ = true;
            return;
        }
        const std::string to = indexed(indexed(rows, r + 1), 0);
        request({"move", path_, to}, to);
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
    if (picker_open_ && picker_) {
        // The picker takes what is on it; a tap beside it puts it away.
        const sq::gui::Rectangle r{picker_->x(), picker_->y(), picker_->width(),
                                   picker_->height()};
        if (inside(r, event.x, event.y) || event.action != sq::gui::PointerAction::down) {
            static_cast<void>(picker_->pointer_event(inside_of(*picker_, event)));
        } else {
            picker_open_ = false;
        }
        return true;
    }
    if (sheet_open_) {
        return sheet_pointer(event);
    }
    if (tree_open_) {
        return tree_pointer(event);
    }
    if (model_open_) {
        return model_pointer(event);
    }
    // The palette's and the tools' buttons: a tap, down and up on the same one.
    const auto button_at = [&](float x, float y) -> std::optional<std::size_t> {
        const bool in_row = x >= margin && x <= width() - margin;
        for (std::size_t i = 0; in_row && i < palette_count(); ++i) {
            if (inside(palette_button(i), x, y)) {
                return i;
            }
        }
        for (std::size_t i = 0; i < tool_labels.size(); ++i) {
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
                // Along the palette: it scrolls.
                if (held < tool_base && event.y <= palette_y_ + button_height &&
                    palette_most_scroll() > 0.0F) {
                    palette_finger_ = event.pointer_id;
                    palette_finger_x_ = event.x;
                    return true;
                }
                // Off a palette entry, down toward the preview: a drag (not the problems').
                if (held < palette_.entries.size() && event.y > palette_y_ + button_height) {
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
        palette_scroll_ = std::clamp(palette_scroll_ - (event.x - palette_finger_x_), 0.0F,
                                     palette_most_scroll());
        palette_finger_x_ = event.x;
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
