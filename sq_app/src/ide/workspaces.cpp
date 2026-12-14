// sqIDE: the Workspaces screen (workspaces.cppm says what is here).
//
// This file is sqIDE's own (sqterm has none of it).

module;

#include <stdio.h>  // popen, pclose
#include <sys/wait.h>

module sqide;

import sqterm;

namespace sqide {

namespace {

constexpr float margin = 16.0F;
constexpr float card_gap = 10.0F;

}  // namespace

std::string text_of(const sq::data::JsonValue* value) {
    const std::string* s = value != nullptr ? value->string_if() : nullptr;
    return s != nullptr ? *s : std::string();
}

std::string json_string(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            out += std::format("\\u{:04x}", static_cast<unsigned>(c));
        } else {
            out += c;
        }
    }
    return out + "\"";
}

std::string shell_quoted(std::string_view s) {
    std::string out = "'";
    for (const char c : s) {
        out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    }
    return out + "'";
}

namespace {

void publish(sq::messaging::Telegraph& t, const sq::messaging::SnapshotKey& key,
             std::string_view text) {
    const std::span<std::byte> room = t.snapshot(key, text.size());
    if (room.size() < text.size()) {
        return;
    }
    std::memcpy(room.data(), text.data(), text.size());
    static_cast<void>(t.publish(key, text.size()));
}

}  // namespace

// ---- the model's part ---------------------------------------------------------------------------

Workspaces::Workspaces(sqterm::Places places) : places_(std::move(places)) {}

void Workspaces::start(sq::messaging::Telegraph& t) {
    find(t);
}

void Workspaces::receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received) {
    const sq::messaging::Name to = received.telegram.address().name;
    if (to == addresses::refresh.name()) {
        find(t);
    } else if (to == addresses::open.name()) {
        open(t, std::string(reinterpret_cast<const char*>(received.data.data()),
                            received.data.size()));
    } else if (to == addresses::templates.name()) {
        templates(t);
    } else if (to == addresses::create.name()) {
        create(t, {reinterpret_cast<const char*>(received.data.data()), received.data.size()});
    } else if (to == addresses::add_kit.name()) {
        add_kit(t, {reinterpret_cast<const char*>(received.data.data()), received.data.size()});
    } else if (to == addresses::export_.name()) {
        export_workspace(t, std::string(reinterpret_cast<const char*>(received.data.data()),
                                        received.data.size()));
    } else if (to == addresses::remove.name()) {
        remove(t, std::string(reinterpret_cast<const char*>(received.data.data()),
                              received.data.size()));
    } else if (to == addresses::clone.name()) {
        clone(t, {reinterpret_cast<const char*>(received.data.data()), received.data.size()});
    }
}

std::pair<int, std::string> Workspaces::run(std::string_view program, std::string_view arguments,
                                            bool with_stderr, std::string_view also) const {
    // The environment the terminal's commands have (HOME for sqpg's own
    // resources, PATH for what these run in turn), as NAME='value' words.
    std::string command;
    for (const std::string& e : environment(places_)) {
        const std::size_t eq = e.find('=');
        command += e.substr(0, eq + 1) + shell_quoted(e.substr(eq + 1)) + " ";
    }
    if (!also.empty()) {
        command += std::string(also) + " ";
    }
    command += shell_quoted(places_.prefix + "/bin/" + std::string(program)) + " " +
               std::string(arguments) + (with_stderr ? " 2>&1" : " 2>/dev/null");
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
    return {status, out};
}

void Workspaces::find(sq::messaging::Telegraph& t, std::string_view said) {
    auto [status, out] = square("--json find " + shell_quoted(places_.home));
    if (status != 0 || out.empty()) {
        out =
            "{\"error\": " +
            json_string(status == 127 || out.empty() ? "square is not installed: pkg install square"
                                                     : out) +
            "}";
    }
    // What a change said, in the object: {"said": ..., the rest}.
    if (const std::size_t brace = out.find('{'); !said.empty() && brace != std::string::npos) {
        out.insert(brace + 1, "\"said\": " + json_string(said) + ", ");
    }
    publish(t, addresses::cards, out);
}

void Workspaces::export_workspace(sq::messaging::Telegraph& t, const std::string& path) {
    // square packs it beside itself (build/ left out): a .sq to copy or share.
    const auto [status, out] = square("--json --workspace " + shell_quoted(path) + " pack");
    const auto answer = sq::data::parse_json(out);
    const std::string packed =
        answer.has_value() ? text_of(answer->find("cartridge")) : std::string();
    if (status == 0) {
        find(t, "exported to " + (packed.empty() ? std::string("a .sq beside it") : packed));
    } else {
        find(t, "not exported: " + out.substr(0, out.find('\n')));
    }
}

void Workspaces::remove(sq::messaging::Telegraph& t, const std::string& path) {
    // Only what is in the home folder, and never the folder itself.
    namespace fs = std::filesystem;
    std::error_code error;
    const fs::path home = fs::weakly_canonical(places_.home, error);
    const fs::path it = fs::weakly_canonical(path, error);
    const fs::path inside = it.lexically_relative(home);
    if (error || path.empty() || inside.empty() || inside == "." ||
        inside.native().starts_with("..")) {
        find(t, "not deleted: " + path + " is not in " + places_.home);
        return;
    }
    fs::remove_all(it, error);
    find(t, error ? "not deleted: " + error.message() : "deleted " + it.filename().string());
}

void Workspaces::open(sq::messaging::Telegraph& t, std::string path, std::string note,
                      std::string ask) {
    publish(t, addresses::home, "{\"opening\": " + json_string(path) + "}");
    std::string ran = "[";
    // A .sq is always exploded to work on: into home, beside the others.
    if (path.ends_with(".sq")) {
        const std::string args = "explode " + shell_quoted(path) + " " + shell_quoted(places_.home);
        ran += json_string("square " + args);
        const auto [status, out] = square("--json " + args);
        const auto parsed = sq::data::parse_json(out);
        const std::string exploded =
            parsed.has_value() ? text_of(parsed->find("workspace")) : std::string();
        if (status != 0 || exploded.empty()) {
            publish(t, addresses::home,
                    "{\"error\": " + json_string(out) + ", \"ran\": " + ran + "]}");
            find(t);
            return;
        }
        path = exploded;
        ran += ", ";
    }
    const std::string args = "--workspace " + shell_quoted(path) + " info";
    ran += json_string("square " + args);
    const auto [status, out] = square("--json " + args);
    if (status != 0) {
        publish(t, addresses::home, "{\"error\": " + json_string(out) + ", \"ran\": " + ran + "]}");
        find(t);
        return;
    }
    // What its build can do: sqmake's verbs (build always; run, test,
    // install as the build file says) and the actions it names.
    const std::string request =
        R"({"sq": 1, "command": "plan", "args": {"dir": )" + json_string(path) + "}}";
    const std::string asked = places_.tmp + "/sqide-plan.json";
    if (std::ofstream file(asked, std::ios::trunc); file) {
        file << request;
    }
    const auto [planned, plan] = run("sqmake", "call < " + shell_quoted(asked), false);
    ran += ", " + json_string("sqmake call (plan)") + "]";
    std::string verbs = "[]";
    std::string actions = "[]";
    if (const auto p = sq::data::parse_json(plan); planned == 0 && p.has_value()) {
        const sq::data::JsonValue* result = p->find("result");
        const sq::data::JsonValue& r = result != nullptr ? *result : *p;
        if (const sq::data::JsonValue* v = r.find("verbs");
            v != nullptr && v->array_if() != nullptr) {
            verbs = "[";
            for (const auto& name : *v->array_if()) {
                verbs += (verbs.size() > 1 ? ", " : "") + json_string(text_of(&name));
            }
            verbs += "]";
        }
        if (const sq::data::JsonValue* a = r.find("actions");
            a != nullptr && a->array_if() != nullptr) {
            actions = "[";
            for (const auto& action : *a->array_if()) {
                actions +=
                    (actions.size() > 1 ? ", " : "") + json_string(text_of(action.find("name")));
            }
            actions += "]";
        }
    }
    // An Android app's APK is signed with apkpack's key, sqmake's default
    // (~/.android/apkpack.pem): this app's home, not sqterm's (each app has
    // its own). Home offers to import one, or make one, while there is none.
    std::string key;
    if (const auto info = sq::data::parse_json(out); info.has_value()) {
        const sq::data::JsonValue* made = info->find("made_from");
        if (text_of(made != nullptr ? made->find("template") : nullptr)
                .starts_with("template.android")) {
            const std::string at = places_.home + "/.android/apkpack.pem";
            std::error_code error;
            key = ", \"key\": {\"path\": " + json_string(at) +
                  ", \"present\": " + (std::filesystem::exists(at, error) ? "true" : "false") + "}";
        }
    }
    publish(t, addresses::home,
            "{\"path\": " + json_string(path) + ", \"info\": " + out + ", \"verbs\": " + verbs +
                ", \"actions\": " + actions + key + ", \"ran\": " + ran +
                (note.empty() ? std::string() : ", \"note\": " + json_string(note)) +
                (ask.empty() ? std::string() : ", \"ask\": " + ask) + "}");
    find(t);  // the cards: a .sq exploded is a folder now too
}

void Workspaces::templates(sq::messaging::Telegraph& t) {
    const auto [status, out] = run("sqpg", "list template --json", false);
    const auto listed = sq::data::parse_json(out);
    if (status != 0 || !listed.has_value() || listed->array_if() == nullptr) {
        publish(t, addresses::template_list,
                "{\"error\": " +
                    json_string(status == 127 || out.empty()
                                    ? "sqpg is not installed: pkg install squared-pg"
                                    : out) +
                    "}");
        return;
    }
    // Each with its parameters, which only `show` says.
    std::string list = "{\"templates\": [";
    bool first = true;
    for (const auto& item : *listed->array_if()) {
        const std::string id = text_of(item.find("id"));
        if (id.empty()) {
            continue;
        }
        const auto [shown, text] = run("sqpg", "show " + shell_quoted(id) + " --json", false);
        if (shown != 0 || !sq::data::parse_json(text).has_value()) {
            continue;
        }
        list += (first ? "" : ", ") + text;
        first = false;
    }
    // And the kits and packages a workspace may have besides (sqpg list's).
    const auto listed_json = [this](std::string_view kind) {
        const auto [code, text] = run("sqpg", "list " + std::string(kind) + " --json", false);
        const auto read = sq::data::parse_json(text);
        return code == 0 && read.has_value() && read->array_if() != nullptr ? text
                                                                            : std::string("[]");
    };
    publish(t, addresses::template_list,
            list + "], \"kits\": " + listed_json("kit") +
                ", \"packages\": " + listed_json("package") + "}");
}

namespace {

/// sqpg's error, said in a line: its message, and what it names.
std::string sqpg_error(const sq::data::JsonValue& answer) {
    const sq::data::JsonValue* error = answer.find("error");
    if (error == nullptr) {
        return "sqpg failed";
    }
    std::string said = text_of(error->find("message"));
    if (const sq::data::JsonValue* d = error->find("diagnostics")) {
        for (const char* list : {"missing", "invalid"}) {
            const sq::data::JsonValue* names = d->find(list);
            if (names == nullptr || names->array_if() == nullptr || names->array_if()->empty()) {
                continue;
            }
            said += std::string(" (") + list + ":";
            for (const auto& n : *names->array_if()) {
                said += " " + text_of(&n);
            }
            said += ")";
        }
    }
    return said;
}

}  // namespace

void Workspaces::create(sq::messaging::Telegraph& t, std::string_view request) {
    const auto parsed = sq::data::parse_json(request);
    const std::string id = parsed.has_value() ? text_of(parsed->find("template")) : std::string();
    const std::string name = parsed.has_value() ? text_of(parsed->find("name")) : std::string();
    if (id.empty() || name.empty()) {
        publish(t, addresses::created, R"({"error": "a template and a name, both", "ran": []})");
        return;
    }
    publish(t, addresses::created, "{\"creating\": " + json_string(name) + "}");
    std::string args = "new " + shell_quoted(name) + " --template " + shell_quoted(id) + " -o " +
                       shell_quoted(places_.home + "/" + name);
    if (const sq::data::JsonValue* params = parsed->find("params");
        params != nullptr && params->object_if() != nullptr) {
        for (const auto& [key, value] : *params->object_if()) {
            if (const std::string v = text_of(&value); !v.empty()) {
                args += " -p " + shell_quoted(key + "=" + v);
            }
        }
    }
    // The kits and packages chosen, in order.
    std::vector<std::string> kits;
    const auto chosen = [&](const char* list, const char* option, std::vector<std::string>* keep) {
        const sq::data::JsonValue* ids = parsed->find(list);
        if (ids == nullptr || ids->array_if() == nullptr) {
            return;
        }
        for (const auto& item : *ids->array_if()) {
            if (const std::string id = text_of(&item); !id.empty()) {
                args += std::string(" ") + option + " " + shell_quoted(id);
                if (keep != nullptr) {
                    keep->push_back(id);
                }
            }
        }
    };
    chosen("kits", "-k", &kits);
    chosen("packages", "--package", nullptr);
    std::string ran = "[" + json_string("sqpg " + args);
    auto [status, out] = run("sqpg", args + " --json", false);
    auto answer = sq::data::parse_json(out);
    // A template that needs a kit says which: made again with them.
    if (status != 0 && answer.has_value()) {
        const sq::data::JsonValue* error = answer->find("error");
        const sq::data::JsonValue* d = error != nullptr ? error->find("diagnostics") : nullptr;
        const sq::data::JsonValue* needed = d != nullptr ? d->find("required_kits") : nullptr;
        if (text_of(error != nullptr ? error->find("code") : nullptr) == "template.kit.required" &&
            needed != nullptr && needed->array_if() != nullptr) {
            for (const auto& k : *needed->array_if()) {
                if (const std::string id = text_of(&k); !std::ranges::contains(kits, id)) {
                    args += " -k " + shell_quoted(id);
                }
            }
            ran += ", " + json_string("sqpg " + args);
            std::tie(status, out) = run("sqpg", args + " --json", false);
            answer = sq::data::parse_json(out);
        }
    }
    ran += "]";
    const std::string workspace =
        answer.has_value() ? text_of(answer->find("workspace")) : std::string();
    if (status != 0 || workspace.empty()) {
        const std::string why =
            !answer.has_value()
                ? (status == 127 || out.empty()
                       ? std::string("sqpg is not installed: pkg install squared-pg")
                       : out)
                : sqpg_error(*answer);
        publish(t, addresses::created,
                "{\"error\": " + json_string(why) + ", \"ran\": " + ran + "}");
        return;
    }
    publish(t, addresses::created,
            "{\"workspace\": " + json_string(workspace) + ", \"ran\": " + ran + "}");
    open(t, workspace);  // Home shows it, the cards have it
}

std::string clone_name(std::string_view url) {
    while (!url.empty() && (url.back() == '/' || url.back() == ' ')) {
        url.remove_suffix(1);
    }
    if (const std::size_t cut = url.find_last_of("/:"); cut != std::string_view::npos) {
        url.remove_prefix(cut + 1);
    }
    if (url.ends_with(".git")) {
        url.remove_suffix(4);
    }
    if (url.empty() || url == "." || url == ".." || url.starts_with('-') ||
        url.find('\0') != std::string_view::npos) {
        return {};
    }
    return std::string(url);
}

void Workspaces::clone(sq::messaging::Telegraph& t, std::string_view asked) {
    constexpr std::string_view blank = " \t\r\n";
    const std::size_t first = asked.find_first_not_of(blank);
    const std::string url =
        first == std::string_view::npos
            ? std::string()
            : std::string(asked.substr(first, asked.find_last_not_of(blank) - first + 1));
    publish(t, addresses::home, "{\"cloning\": " + json_string(url) + "}");
    const auto refused = [&](std::string_view why, std::string_view ran) {
        publish(t, addresses::home,
                "{\"error\": " + json_string(why) + ", \"ran\": [" + std::string(ran) + "]}");
        find(t);
    };
    const std::string name = clone_name(url);
    if (url.starts_with('-') || name.empty()) {
        refused("not a git URL: " + url, "");
        return;
    }
    const std::string target = places_.home + "/" + name;
    if (std::error_code error; std::filesystem::exists(target, error)) {
        refused(target + " is already there: open it, or delete it first", "");
        return;
    }
    // No password asked of no one: a private repository says so and stops.
    const std::string args = "clone -- " + shell_quoted(url) + " " + shell_quoted(target);
    const auto [status, out] = run("git", args, true, "GIT_TERMINAL_PROMPT=0");
    if (status != 0) {
        // git's last line says why (fatal: ...); it leaves no folder behind.
        std::string_view said = out;
        while (!said.empty() && (said.back() == '\n' || said.back() == '\r')) {
            said.remove_suffix(1);
        }
        if (const std::size_t line = said.find_last_of('\n'); line != std::string_view::npos) {
            said.remove_prefix(line + 1);
        }
        refused(status == 127  ? std::string_view("git is not installed: pkg install git")
                : said.empty() ? std::string_view("git could not clone it")
                               : said,
                json_string("git " + args));
        return;
    }
    open(t, target, "cloned from " + url);
}

void Workspaces::add_kit(sq::messaging::Telegraph& t, std::string_view request) {
    const auto parsed = sq::data::parse_json(request);
    const std::string path = parsed.has_value() ? text_of(parsed->find("path")) : std::string();
    const std::string id = parsed.has_value() ? text_of(parsed->find("id")) : std::string();
    const std::string on =
        parsed.has_value() ? text_of(parsed->find("on_conflict")) : std::string();
    if (path.empty() || id.empty() ||
        (!on.empty() && on != "mine" && on != "theirs" && on != "beside")) {
        return;
    }
    publish(t, addresses::home, "{\"opening\": " + json_string(path) + "}");
    // square asks sqpg for the kit's files, and the template's it changes
    // (the PATH the terminal's commands have), and moves them in as one
    // change. --json: a refusal's detail (its plan) follows its line.
    const auto [status, out] = run("square",
                                   "--json --workspace " + shell_quoted(path) + " add " +
                                       shell_quoted(id) + (on.empty() ? std::string() : " --" + on),
                                   true);
    if (status != 0) {
        // Edited here, and changed by the kit: Home asks what to do with them.
        const std::size_t brace = out.find('{');
        const auto detail = brace != std::string::npos
                                ? sq::data::parse_json(std::string_view(out).substr(brace))
                                : sq::data::JsonParseResult{};
        const sq::data::JsonValue* conflicts =
            detail.has_value() ? detail->find("conflicts") : nullptr;
        if (conflicts != nullptr && conflicts->array_if() != nullptr &&
            !conflicts->array_if()->empty()) {
            std::string list = "[";
            std::string names;
            for (const auto& c : *conflicts->array_if()) {
                list += (list.size() > 1 ? ", " : "") + json_string(text_of(&c));
                names += (names.empty() ? "" : ", ") + text_of(&c);
            }
            open(t, path, id + " changes files edited here: " + names,
                 "{\"kit\": " + json_string(id) + ", \"conflicts\": " + list + "]}");
            return;
        }
    }
    if (status == 0) {
        // Its answer: what was added, at its version (kit.lua@0.6.0).
        const auto answer = sq::data::parse_json(out);
        std::string added = answer.has_value() ? text_of(answer->find("id")) : std::string();
        open(t, path, "added " + (added.empty() ? id : added) + ": rebuild to use it");
        return;
    }
    // Why not: its first line, "square: ..."; nothing when square is not there.
    std::string said = out.substr(0, out.find('\n'));
    if (said.starts_with("square: ")) {
        said = said.substr(8);
    }
    if (status == 127 || said.empty()) {
        said = "square is not installed: pkg install square";
    }
    open(t, path, "not added: " + said);
}

// ---- the widget ---------------------------------------------------------------------------------

WorkspacesView::WorkspacesView(sq::Stage& stage) noexcept : stage_(stage), drawers_(stage) {
    // The title, then the cards in a list that scrolls under it.
    auto body = std::make_unique<sq::gui::Table>();
    body->add(std::make_unique<sq::gui::Label>("Workspaces")).fill_x().grow_x().pad(margin);
    body->row();
    auto scroll = std::make_unique<Scroller>(Scroller::Axis::y);
    scroll_ = scroll.get();
    body->add(std::move(scroll)).fill_x().fill_y().grow_x().grow_y();
    body_ = &static_cast<sq::gui::Table&>(add_actor(std::move(body)));
    show_cards();

    drawers_.set(
        screen_items(stage_),
        {{"New workspace", [this] { static_cast<void>(stage_.push<NewScreen>()); }},
         {"Clone", [this] { ask_clone(); }},
         {"Refresh", [this] { static_cast<void>(stage_.telegraph().do_(addresses::refresh)); }}});
    drawers_.attach(*this);  // over this screen, behind their tags
    // Shown again (back from Home): the cards as they are now.
    static_cast<void>(stage_.telegraph().do_(addresses::refresh));
}

void WorkspacesView::layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) {
    body_->set_bounds(0.0F, 0.0F, width(), height());
    body_->invalidate_layout();
    body_->validate_layout(painter, skin);
    drawers_.place(width(), height(), painter, skin);
    sq::gui::Widget::layout(painter, skin);
}

sq::gui::Size WorkspacesView::preferred_size(sq::gui::Painter& /*painter*/,
                                             const sq::gui::Skin& /*skin*/) const {
    return {320.0F, 480.0F};  // it grows to fill the screen
}

void WorkspacesView::act(double delta_seconds) {
    sq::gui::Widget::act(delta_seconds);
    if (clone_soon_) {
        // Not from inside the button's or the field's own event: closing the
        // sheet frees them. The URL is read first, while the field is there.
        clone_soon_ = false;
        const std::string url =
            clone_url_ != nullptr && sheet_ != nullptr ? clone_url_->text() : std::string();
        if (url.find_first_not_of(" \t") != std::string::npos) {
            if (sq::gui::Popups* popups = sq::gui::popups_of(*this)) {
                popups->close(*sheet_);
            }
            clone_url_ = nullptr;
            // The model clones it, then opens it; Home shows both.
            static_cast<void>(stage_.telegraph().do_(addresses::clone, std::string_view(url)));
            set_workspace_open(true);
            static_cast<void>(stage_.push<HomeScreen>());
        }
    }
    if (const auto shot = stage_.telegraph().snapshot(addresses::cards);
        shot && (!have_cards_ || shot->sequence != sequence_)) {
        sequence_ = shot->sequence;
        have_cards_ = true;
        read_cards({reinterpret_cast<const char*>(shot->bytes.data()), shot->bytes.size()});
        show_cards();
    }
}

void WorkspacesView::read_cards(std::string_view json) {
    cards_.clear();
    message_.clear();
    const auto parsed = sq::data::parse_json(json);
    if (!parsed.has_value()) {
        message_ = "square's answer is not JSON";
        return;
    }
    if (const std::string error = text_of(parsed->find("error")); !error.empty()) {
        message_ = error;
        return;
    }
    said_ = text_of(parsed->find("said"));
    const sq::data::JsonValue* list = parsed->find("workspaces");
    if (list != nullptr && list->array_if() != nullptr) {
        for (const auto& w : *list->array_if()) {
            cards_.push_back({.path = text_of(w.find("path")),
                              .form = text_of(w.find("form")),
                              .id = text_of(w.find("id")),
                              .title = text_of(w.find("title")),
                              .version = text_of(w.find("version")),
                              .template_id = text_of(w.find("template"))});
        }
    }
    if (cards_.empty()) {
        message_ = "No workspaces yet. The right drawer's tag: New workspace.";
    }
}

void WorkspacesView::show_cards() {
    // Each card: its title as a button that opens it, then what it is, quiet.
    auto list = std::make_unique<sq::gui::Table>();
    if (!have_cards_) {
        list->add(std::make_unique<sq::gui::Label>("Looking for workspaces...")).pad(margin);
    } else if (!message_.empty()) {
        list->add(std::make_unique<sq::gui::Label>(message_)).pad(margin);
    }
    if (!said_.empty()) {
        auto said = std::make_unique<sq::gui::Label>(said_);
        said->set_muted(true);
        said->set_overflow(sq::gui::TextOverflow::wrap);
        list->row();
        list->add(std::move(said)).fill_x().grow_x().pad(margin);
    }
    for (const Card& c : cards_) {
        list->row();
        const std::string path = c.path;
        std::string what = c.id + "  " + c.version;
        if (!c.template_id.empty()) {
            what += "  ·  " + c.template_id;
        }
        if (c.form == "compressed") {
            what += "  ·  .sq";
        }
        // A card: its title, then what it is and where, quieter.
        auto card = std::make_unique<sq::gui::Card>(c.title.empty() ? c.id : c.title,
                                                    [this, c] { ask(c); });
        card->set_lines({std::move(what), c.path});
        list->add(std::move(card))
            .fill_x()
            .grow_x()
            .pad(sq::gui::Insets{.left = margin, .top = card_gap, .right = margin});
    }
    list->row();
    list->add(std::make_unique<sq::gui::Space>()).grow_y();
    static_cast<void>(scroll_->set_content(std::move(list)));
    invalidate_layout();
}

void WorkspacesView::open(const std::string& path) {
    // The model opens it (exploding a .sq first); Home shows it.
    static_cast<void>(stage_.telegraph().do_(addresses::open, std::string_view(path)));
    set_workspace_open(true);
    static_cast<void>(stage_.push<HomeScreen>());
}

std::unique_ptr<sq::gui::Button> WorkspacesView::choice(std::string label,
                                                        std::function<void()> then) {
    // Closing the sheet frees this button: what it does is copied out first.
    sq::gui::Widget** sheet = &sheet_;
    sq::gui::Popups* popups = sq::gui::popups_of(*this);
    return std::make_unique<sq::gui::Button>(std::move(label),
                                             [popups, sheet, then = std::move(then)] {
                                                 const std::function<void()> act = then;
                                                 if (popups != nullptr && *sheet != nullptr) {
                                                     popups->close(**sheet);
                                                 }
                                                 if (act) {
                                                     act();
                                                 }
                                             });
}

void WorkspacesView::show_sheet(std::unique_ptr<sq::gui::Table> body) {
    sq::gui::Popups* popups = sq::gui::popups_of(*this);
    if (popups == nullptr) {
        return;
    }
    if (sheet_ != nullptr) {
        popups->close(*sheet_);
    }
    clone_url_ = nullptr;  // a sheet of its own sets it again
    sheet_ = popups->open(
        *this, std::make_unique<Sheet>(std::move(body)), sq::gui::root_bounds(*this),
        sq::gui::PopupPlace::sheet,
        [](void* context) noexcept { *static_cast<sq::gui::Widget**>(context) = nullptr; },
        &sheet_);
}

void WorkspacesView::ask(const Card& card) {
    auto body = std::make_unique<sq::gui::Table>();
    const auto line = [&](std::string text, bool quiet) {
        auto label = std::make_unique<sq::gui::Label>(std::move(text));
        label->set_muted(quiet);
        label->set_overflow(sq::gui::TextOverflow::wrap);
        body->add(std::move(label)).fill_x().grow_x().align(sq::gui::Alignment::start);
        body->row();
    };
    // What it is: its name, id and version, template, where.
    const bool packed = card.form == "compressed";
    const bool is_open = workspace_open() && workspace_path() == card.path;
    line(card.title.empty() ? card.id : card.title, false);
    line(card.id + "  " + card.version + (is_open ? "  ·  open" : ""), true);
    if (!card.template_id.empty()) {
        line("made from " + card.template_id, true);
    }
    line(card.path + (packed ? "  (a .sq: opened, it is unpacked beside it)" : ""), true);
    // What to do with it: in a thumb's reach, at the sheet's foot.
    sq::Stage* stage = &stage_;
    WorkspacesView* self = this;
    const std::string path = card.path;
    auto buttons = std::make_unique<sq::gui::Table>();
    const auto button = [&](std::unique_ptr<sq::gui::Button> b) {
        buttons->add(std::move(b)).fill_x().grow_x().pad(4.0F);
    };
    button(choice("Open", [self, path] { self->open(path); }));
    if (!packed) {
        button(choice("Terminal here", [stage, path] {
            const std::string cd = "cd " + shell_quoted(path) + "\r";
            static_cast<void>(
                stage->telegraph().do_(sqterm::addresses::input, std::string_view(cd)));
            go_terminal(*stage);
        }));
    }
    buttons->row();
    if (!packed) {
        button(choice("Export (.sq)", [stage, path] {
            static_cast<void>(stage->telegraph().do_(addresses::export_, std::string_view(path)));
        }));
    }
    if (is_open) {
        button(choice("Close", [stage] { close_workspace(*stage); }));
    }
    button(choice("Delete", [self, card] { self->ask_remove(card); }));
    buttons->row();
    button(choice("Cancel", {}));
    body->add(std::move(buttons)).fill_x().grow_x().pad(sq::gui::Insets{.top = margin});
    show_sheet(std::move(body));
}

void WorkspacesView::ask_clone() {
    auto body = std::make_unique<sq::gui::Table>();
    auto said = std::make_unique<sq::gui::Label>("Clone a git repository");
    body->add(std::move(said)).fill_x().grow_x().align(sq::gui::Alignment::start);
    body->row();
    auto field = std::make_unique<sq::gui::TextField>();
    sq::gui::TextField* url = field.get();
    field->set_on_commit(&WorkspacesView::clone_committed, this);
    body->add(std::move(field)).fill_x().grow_x().pad(sq::gui::Insets{.top = margin});
    body->row();
    auto hint = std::make_unique<sq::gui::Label>(
        "Its URL (https://host/owner/name.git). It goes in a folder named after it, beside "
        "the other workspaces, then opens. A private one needs git's credentials set up in "
        "the terminal: nothing asks for a password here.");
    hint->set_muted(true);
    hint->set_overflow(sq::gui::TextOverflow::wrap);
    body->add(std::move(hint)).fill_x().grow_x().align(sq::gui::Alignment::start);
    body->row();
    auto buttons = std::make_unique<sq::gui::Table>();
    WorkspacesView* self = this;
    buttons->add(std::make_unique<sq::gui::Button>("Clone", [self] { self->clone_soon_ = true; }))
        .fill_x()
        .grow_x()
        .pad(4.0F);
    buttons->add(choice("Cancel", {})).fill_x().grow_x().pad(4.0F);
    body->add(std::move(buttons)).fill_x().grow_x().pad(sq::gui::Insets{.top = margin});
    show_sheet(std::move(body));
    clone_url_ = url;
    static_cast<void>(stage_.focus(*url));
}

void WorkspacesView::clone_committed(void* context, sq::gui::TextField& field) noexcept {
    // Enter, the field still focused: not a focus that moved away.
    if (field.focused()) {
        static_cast<WorkspacesView*>(context)->clone_soon_ = true;
    }
}

void WorkspacesView::ask_remove(const Card& card) {
    auto body = std::make_unique<sq::gui::Table>();
    auto said = std::make_unique<sq::gui::Label>(
        "Delete " + (card.title.empty() ? card.id : card.title) + "? " + card.path +
        (card.form == "compressed" ? " goes." : " and everything in it go. It cannot be undone."));
    said->set_overflow(sq::gui::TextOverflow::wrap);
    body->add(std::move(said)).fill_x().grow_x();
    body->row();
    sq::Stage* stage = &stage_;
    const std::string path = card.path;
    const bool is_open = workspace_open() && workspace_path() == card.path;
    auto buttons = std::make_unique<sq::gui::Table>();
    buttons->add(choice("Cancel", {})).fill_x().grow_x().pad(4.0F);
    buttons
        ->add(choice("Delete",
                     [stage, path, is_open] {
                         if (is_open) {
                             close_workspace(*stage);  // not open while it goes
                         }
                         static_cast<void>(
                             stage->telegraph().do_(addresses::remove, std::string_view(path)));
                     }))
        .fill_x()
        .grow_x()
        .pad(4.0F);
    body->add(std::move(buttons)).fill_x().grow_x().pad(sq::gui::Insets{.top = margin});
    show_sheet(std::move(body));
}

void WorkspacesView::paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
                           float stage_y) const {
    paint_background(painter, skin, {stage_x, stage_y, width(), height()});
}

// ---- the screen ---------------------------------------------------------------------------------

void WorkspacesScreen::build(sq::gui::LayoutWriter& root) {
    root.add_custom("workspaces_view").grow();
}

std::unique_ptr<sq::gui::Widget> make_workspaces(sq::Stage& stage) {
    return std::make_unique<WorkspacesView>(stage);
}

}  // namespace sqide
