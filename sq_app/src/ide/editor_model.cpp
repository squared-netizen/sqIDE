// sqIDE: the GUI editor's part of the model, and the way to its screen
// (editor.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module;

#include <stdio.h>  // stderr

module sqide;

import sqterm;
import std;

namespace sqide {

namespace fs = std::filesystem;

namespace {

/// The workspace the editor opens next (Home's), and an address to show then.
std::string editor_workspace;
std::string editor_show;

/// nvim's client asks a program that answers at once, or is not there.
constexpr int nvim_ms = 15'000;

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

namespace {

/// nvim's own client, sending `what` to the workspace's nvim at `socket`.
[[nodiscard]] ProgramRan tell_nvim(const sqterm::Places& places, const std::string& workspace,
                                   std::string option, std::string what,
                                   const std::stop_token& stop) {
    return run_program(places,
                       {.name = "nvim",
                        .arguments = {"--server", nvim_socket(workspace), std::move(option),
                                      std::move(what)},
                        .directory = workspace,
                        .most_ms = nvim_ms},
                       stop);
}

/// ed.goto's keys for nvim: normal mode from wherever it is, then :edit at
/// the line; a space in the name escaped for the command line.
[[nodiscard]] std::string keys_to(std::string_view file, std::int64_t line) {
    std::string escaped;
    for (const char c : file) {
        if (c == ' ' || c == '\\' || c == '|' || c == '"') {
            escaped += '\\';
        }
        escaped += c;
    }
    return "<C-\\><C-N>:edit +" + std::to_string(std::max<std::int64_t>(1, line)) + " " + escaped +
           "<CR>";
}

/// ed.described's text: what the workspace's nvim (its clangd) knows of an address.
[[nodiscard]] std::string describe_address(const sqterm::Places& places, std::string_view request,
                                           const std::stop_token& stop) {
    const auto parsed = sq::data::parse_json(request);
    const std::string workspace = parsed.has_value() ? text_of(parsed->find("workspace")) : "";
    const std::string address = parsed.has_value() ? text_of(parsed->find("address")) : "";
    const auto answer = [&](const std::string& body) {
        return "{\"address\": " + json_string(address) + ", " + body + "}";
    };
    std::error_code error;
    if (workspace.empty() || !fs::exists(nvim_socket(workspace), error)) {
        return answer(R"("error": "Code is not running: open Code, then ask again")");
    }
    // luaeval's string: the request, in a Vim string ('' for ').
    std::string quoted;
    for (const char c : request) {
        quoted += c == '\'' ? std::string("''") : std::string(1, c);
    }
    const ProgramRan ran =
        tell_nvim(places, workspace, "--remote-expr",
                  "luaeval('require(\"sqide\").describe_json(_A)', '" + quoted + "')", stop);
    if (!ran.well() || !sq::data::parse_json(ran.output).has_value()) {
        const std::string said = ran.said();
        return answer("\"error\": " + json_string(said.empty() ? "Code's neovim did not answer"
                                                               : said.substr(0, 400)));
    }
    return answer("\"answer\": " + ran.output);
}

/// ed.edited's text: `request`'s edits made by sqgui, the prefix's.
[[nodiscard]] std::string make_edits(const sqterm::Places& places, std::string_view request) {
    const auto parsed = sq::data::parse_json(request);
    const sq::data::JsonValue* args = parsed.has_value() ? parsed->find("args") : nullptr;
    if (args == nullptr || args->array_if() == nullptr) {
        return R"({"status": 2, "output": "not an edit"})";
    }
    const std::string app = text_of(parsed->find("app"));
    const auto sqgui_ran = [&](std::vector<std::string> arguments) {
        arguments.insert(arguments.begin(), {"--json", "--app", app});
        ProgramRan ran =
            run_program(places, {.name = "sqgui", .arguments = std::move(arguments)});
        if (ran.missing()) {
            ran.errors = "sqgui is not installed: pkg install sqgui";
            ran.output.clear();
        }
        return ran;
    };
    const auto said = [](const ProgramRan& ran) {
        return "{\"status\": " + std::to_string(ran.status) +
               ", \"output\": " + json_string(ran.said()) + "}";
    };
    // One edit (["set", ...]) or several in turn ([["set", ...], ["unset", ...]]),
    // stopping at the first refused: the properties' fields, saved together.
    std::vector<std::vector<std::string>> edits;
    const auto words = [&edits](const sq::data::JsonValue::Array& edit) {
        std::vector<std::string>& into = edits.emplace_back();
        for (const auto& word : edit) {
            into.push_back(text_of(&word));
        }
    };
    const auto& list = *args->array_if();
    if (!list.empty() && list.front().array_if() != nullptr) {
        for (const auto& one : list) {
            if (one.array_if() != nullptr) {
                words(*one.array_if());
            }
        }
    } else {
        words(list);
    }
    // Several: one sqgui batch (checked once, one step for Undo), each edit
    // its words without the layout; an older sqgui has none, and they run
    // in turn.
    if (edits.size() > 1 && edits.front().size() > 1) {
        const std::string layout = edits.front()[1];
        const bool one_layout = std::ranges::all_of(
            edits, [&](const auto& edit) { return edit.size() > 1 && edit[1] == layout; });
        if (one_layout) {
            std::string batch = "[";
            for (const auto& edit : edits) {
                batch += (batch.size() > 1 ? ", [" : "[") + json_string(edit[0]);
                for (std::size_t i = 2; i < edit.size(); ++i) {
                    batch += ", " + json_string(edit[i]);
                }
                batch += "]";
            }
            batch += "]";
            const ProgramRan ran = sqgui_ran({"batch", layout, batch});
            if (ran.status != 2 || !ran.said().contains("no command batch")) {
                return said(ran);
            }
        }
    }
    ProgramRan last{.status = 0};
    for (std::vector<std::string>& edit : edits) {
        last = sqgui_ran(std::move(edit));
        if (!last.well()) {
            break;
        }
    }
    return said(last);
}

}  // namespace

void Editor::save(sq::messaging::Telegraph& t) {
    std::optional<LayoutSave> next = writing_ ? std::nullopt : waiting_.take();
    if (!next) {
        return;
    }
    // One at a time: what the last one left in a file is what the next may
    // write over.
    writing_ = true;
    const auto last = written_.find(next->path);
    t.work(
        *this,
        [save = std::move(*next),
         before = last != written_.end() ? std::optional(last->second) : std::nullopt] {
            return LayoutWritten{.path = save.path,
                                 .saved = write_layout(save, before),
                                 .mark = text_mark(save.text)};
        },
        [](Editor& me, sq::messaging::Telegraph& tt, LayoutWritten written) {
            if (written.saved.how == LayoutSaved::How::written) {
                me.written_[written.path] = written.mark;
            }
            static_cast<void>(tt.send(addresses::saved, std::move(written)));
            me.writing_ = false;
            me.save(tt);
        },
        sq::messaging::finish);
}

void Editor::go_to(sq::messaging::Telegraph& t, std::string_view request) {
    const auto parsed = sq::data::parse_json(request);
    if (!parsed.has_value()) {
        return;
    }
    std::string workspace = text_of(parsed->find("workspace"));
    const std::string file = text_of(parsed->find("file"));
    std::int64_t line = 1;
    if (const sq::data::JsonValue* n = parsed->find("line")) {
        if (const std::int64_t* v = n->signed_integer_if()) {
            line = *v;
        } else if (const std::uint64_t* u = n->unsigned_integer_if()) {
            line = static_cast<std::int64_t>(*u);
        }
    }
    std::error_code error;
    if (workspace.empty() || file.empty() || !fs::exists(nvim_socket(workspace), error)) {
        return;
    }
    going_ = t.work(
        *this,
        [places = places_, workspace = std::move(workspace),
         keys = keys_to(file, line)](const std::stop_token& stop) {
            static_cast<void>(tell_nvim(places, workspace, "--remote-send", keys, stop));
        },
        [](Editor& /*me*/, sq::messaging::Telegraph& /*t*/) {});
}

void Editor::receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received) {
    if (auto one = unpack(received, addresses::save)) {
        waiting_.put(std::move(*one));
        save(t);
        return;
    }
    const sq::messaging::Name to = received.telegram.address().name;
    if (to == addresses::go_to.name()) {
        go_to(t, words_of(received));
    } else if (to == addresses::describe.name()) {
        describing_ = t.work(
            *this,
            [places = places_, request = std::string(words_of(received))](
                const std::stop_token& stop) { return describe_address(places, request, stop); },
            [](Editor& /*me*/, sq::messaging::Telegraph& tt, const std::string& answer) {
                publish_text(tt, addresses::described, answer);
            });
    } else if (to == addresses::edit.name()) {
        t.work(
            *this,
            [places = places_, request = std::string(words_of(received))] {
                return make_edits(places, request);
            },
            [](Editor& /*me*/, sq::messaging::Telegraph& tt, const std::string& answer) {
                publish_text(tt, addresses::edited, answer);
            },
            sq::messaging::in_order("sqgui"), sq::messaging::finish);
    }
}

}  // namespace sqide
