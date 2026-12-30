// sqIDE: the GUI editor's part of the model, and the way to its screen
// (editor.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module;

#include <stdio.h>  // popen, pclose
#include <sys/wait.h>

module sqide;

import sqterm;
import std;

namespace sqide {

namespace fs = std::filesystem;

namespace {

/// The workspace the editor opens next (Home's), and an address to show then.
std::string editor_workspace;
std::string editor_show;

void publish_text(sq::messaging::Telegraph& t, const sq::messaging::SnapshotKey& key,
                  std::string_view text) {
    const std::span<std::byte> room = t.snapshot(key, text.size());
    if (room.size() < text.size()) {
        return;
    }
    std::memcpy(room.data(), text.data(), text.size());
    static_cast<void>(t.publish(key, text.size()));
}

}  // namespace

const std::string& asked_editor_workspace() noexcept {
    return editor_workspace;
}

std::string take_editor_show() {
    return std::exchange(editor_show, {});
}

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
    OwnWidgets::shared().restore(graphics);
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

}  // namespace sqide
