// sqIDE: the Workspaces screen's part of the model (workspaces.cppm says what
// is here).
//
// This file is sqIDE's own (sqterm has none of it).
//
// Each thing asked of square, sqpg, sqmake or git is a function of its own,
// below, done by a job (Telegraph::work): none touches the model, which goes
// on answering meanwhile, and takes what came of it in `told`.

module sqide;

import sqterm;
import sq.tool;

namespace sqide {

namespace fs = std::filesystem;

/// A change made to a workspace, or why not.
struct Workspaces::Made {
    std::string path = {};   ///< the workspace to open then; empty: none
    std::string note = {};   ///< what it said, for Home or over the cards
    std::string ask = {};    ///< a question for Home, as JSON (an Add kit's conflicts)
    std::string error = {};  ///< why not; empty: it did
    std::string ran = {};    ///< the commands, JSON strings, commas between
};

// ---- what the jobs do --------------------------------------------------------------------------

namespace {

using sq::messaging::in_order;
using Made = Workspaces::Made;

[[nodiscard]] ProgramRan square(const sqterm::Places& places, std::vector<std::string> arguments,
                                const std::stop_token& stop = {}) {
    arguments.insert(arguments.begin(), "--json");
    return run_program(places, {.name = "square", .arguments = std::move(arguments)}, stop);
}

[[nodiscard]] ProgramRan sqpg(const sqterm::Places& places, std::vector<std::string> arguments,
                              const std::stop_token& stop = {}) {
    arguments.emplace_back("--json");
    return run_program(places, {.name = "sqpg", .arguments = std::move(arguments)}, stop);
}

/// A command as the person would type it, as a JSON string (Home shows what ran).
[[nodiscard]] std::string typed(std::string_view program, std::span<const std::string> arguments) {
    std::string line(program);
    for (const std::string& a : arguments) {
        const bool plain = !a.empty() && std::ranges::all_of(a, [](char c) {
            return std::isalnum(static_cast<unsigned char>(c)) != 0 ||
                   std::string_view("-_./:@=+,%").contains(c);
        });
        line += " " + (plain ? a : shell_quoted(a));
    }
    return json_string(line);
}

/// square's answer to `find` as ws.cards has it: its JSON, or {"error"}.
[[nodiscard]] std::string find_cards(const sqterm::Places& places, const std::stop_token& stop) {
    ProgramRan ran = square(places, {"find", places.home}, stop);
    if (ran.well() && ran.output.contains('{')) {
        return std::move(ran.output);
    }
    std::string why = ran.said();
    if (ran.missing()) {
        why = "square is not installed: pkg install square";
    } else if (why.empty()) {
        why = std::format("square ended with status {} and said nothing", ran.status);
    }
    return "{\"error\": " + json_string(why) + "}";
}

/// What a build can do, as ws.home has it: sqmake's verbs (build always; run,
/// test, install as the build file says) and the actions it names.
[[nodiscard]] std::string build_of(const sqterm::Places& places, const std::string& path,
                                   const std::stop_token& stop) {
    std::string verbs = "[";
    std::string actions = "[";
    const auto plan = sq::tool::call({.program = places.prefix + "/bin/sqmake",
                                      .command = "plan",
                                      .args = sq::data::JsonValue(sq::data::JsonValue::Object{
                                          {"dir", sq::data::JsonValue(path)}}),
                                      .stop = stop});
    if (plan.has_value() && plan->ok) {
        const sq::data::JsonValue& r = plan->result;
        if (const sq::data::JsonValue* v = r.find("verbs");
            v != nullptr && v->array_if() != nullptr) {
            for (const auto& name : *v->array_if()) {
                verbs += (verbs.size() > 1 ? ", " : "") + json_string(text_of(&name));
            }
        }
        if (const sq::data::JsonValue* a = r.find("actions");
            a != nullptr && a->array_if() != nullptr) {
            for (const auto& action : *a->array_if()) {
                // Its name, what it does and where it is listed (sqmake
                // 0.14's group; "other" from an older sqmake).
                std::string group = text_of(action.find("group"));
                if (group.empty()) {
                    group = "other";
                }
                actions +=
                    std::string(actions.size() > 1 ? ", " : "") +
                    "{\"name\": " + json_string(text_of(action.find("name"))) +
                    ", \"description\": " + json_string(text_of(action.find("description"))) +
                    ", \"group\": " + json_string(group) + "}";
            }
        }
    }
    return "\"verbs\": " + verbs + "], \"actions\": " + actions + "]";
}

/// The workspace at `path` as ws.home has it: what square and sqmake say it
/// is. `ran`: what was run before this, for Home.
[[nodiscard]] std::string look_at(const sqterm::Places& places, const std::string& path,
                                  std::string ran, const std::string& note, const std::string& ask,
                                  const std::stop_token& stop) {
    const std::vector<std::string> arguments{"--workspace", path, "info"};
    ran += (ran.empty() ? "" : ", ") + typed("square", arguments);
    const ProgramRan info = square(places, arguments, stop);
    if (!info.well()) {
        return "{\"error\": " +
               json_string(info.missing() ? "square is not installed: pkg install square"
                                          : info.said()) +
               ", \"ran\": [" + ran + "]}";
    }
    const std::string build = build_of(places, path, stop);
    ran += ", " + json_string("sqmake call (plan)");
    // An Android app's APK is signed with apkpack's key, sqmake's default
    // (~/.android/apkpack.pem): this app's home, not sqterm's (each app has
    // its own). Home offers to import one, or make one, while there is none.
    std::string key;
    if (const auto read = sq::data::parse_json(info.output); read.has_value()) {
        const sq::data::JsonValue* made = read->find("made_from");
        if (text_of(made != nullptr ? made->find("template") : nullptr)
                .starts_with("template.android")) {
            const std::string at = places.home + "/.android/apkpack.pem";
            std::error_code error;
            key = ", \"key\": {\"path\": " + json_string(at) +
                  ", \"present\": " + (fs::exists(at, error) ? "true" : "false") + "}";
        }
    }
    return "{\"path\": " + json_string(path) + ", \"info\": " + info.output + ", " + build + key +
           ", \"ran\": [" + ran + "]" +
           (note.empty() ? std::string() : ", \"note\": " + json_string(note)) +
           (ask.empty() ? std::string() : ", \"ask\": " + ask) + "}";
}

/// A .sq exploded into home, beside the others: always, to work on it.
[[nodiscard]] Made explode(const sqterm::Places& places, const std::string& path) {
    const std::vector<std::string> arguments{"explode", path, places.home};
    Made made{.ran = typed("square", arguments)};
    const ProgramRan ran = square(places, arguments);
    const auto answer = sq::data::parse_json(ran.output);
    made.path = ran.well() && answer.has_value() ? text_of(answer->find("workspace")) : "";
    if (made.path.empty()) {
        made.error = ran.missing() ? "square is not installed: pkg install square" : ran.said();
    }
    return made;
}

/// Packed beside itself by square (build/ left out): a .sq to copy or share.
[[nodiscard]] std::string pack(const sqterm::Places& places, const std::string& path) {
    const ProgramRan ran = square(places, {"--workspace", path, "pack"});
    const auto answer = sq::data::parse_json(ran.output);
    const std::string packed =
        answer.has_value() ? text_of(answer->find("cartridge")) : std::string();
    if (ran.well()) {
        return "exported to " + (packed.empty() ? std::string("a .sq beside it") : packed);
    }
    const std::string said = ran.said();
    return "not exported: " + said.substr(0, said.find('\n'));
}

/// Deleted: only what is in the home folder, and never the folder itself.
[[nodiscard]] std::string erase(const sqterm::Places& places, const std::string& path) {
    std::error_code error;
    const fs::path home = fs::weakly_canonical(places.home, error);
    const fs::path it = fs::weakly_canonical(path, error);
    const fs::path inside = it.lexically_relative(home);
    if (error || path.empty() || inside.empty() || inside == "." ||
        inside.native().starts_with("..")) {
        return "not deleted: " + path + " is not in " + places.home;
    }
    fs::remove_all(it, error);
    return error ? "not deleted: " + error.message() : "deleted " + it.filename().string();
}

/// The templates, kits and packages sqpg knows, as ws.template_list has them.
[[nodiscard]] std::string list_templates(const sqterm::Places& places,
                                         const std::stop_token& stop) {
    const ProgramRan ran = sqpg(places, {"list", "template"}, stop);
    const auto listed = sq::data::parse_json(ran.output);
    if (!ran.well() || !listed.has_value() || listed->array_if() == nullptr) {
        return "{\"error\": " +
               json_string(ran.missing() || ran.output.empty()
                               ? "sqpg is not installed: pkg install squared-pg"
                               : ran.output) +
               "}";
    }
    // Each with its parameters, which only `show` says.
    std::string list = "{\"templates\": [";
    bool first = true;
    for (const auto& item : *listed->array_if()) {
        const std::string id = text_of(item.find("id"));
        if (id.empty() || stop.stop_requested()) {
            continue;
        }
        const ProgramRan shown = sqpg(places, {"show", id}, stop);
        if (!shown.well() || !sq::data::parse_json(shown.output).has_value()) {
            continue;
        }
        list += (first ? "" : ", ") + shown.output;
        first = false;
    }
    // And the kits and packages a workspace may have besides (sqpg list's).
    const auto listed_json = [&](const char* kind) {
        ProgramRan asked = sqpg(places, {"list", kind}, stop);
        const auto read = sq::data::parse_json(asked.output);
        return asked.well() && read.has_value() && read->array_if() != nullptr
                   ? std::move(asked.output)
                   : std::string("[]");
    };
    return list + "], \"kits\": " + listed_json("kit") +
           ", \"packages\": " + listed_json("package") + "}";
}

/// sqpg's error, said in a line: its message, and what it names.
[[nodiscard]] std::string sqpg_error(const sq::data::JsonValue& answer) {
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

/// `sqpg new`'s arguments for ws.create's request, and the kits among them.
struct NewWorkspace {
    std::string name = {};
    std::vector<std::string> arguments = {};
    std::vector<std::string> kits = {};
};

/// Nothing when it has no template or no name.
[[nodiscard]] std::optional<NewWorkspace> read_create(const sqterm::Places& places,
                                                      std::string_view request) {
    const auto parsed = sq::data::parse_json(request);
    const std::string id = parsed.has_value() ? text_of(parsed->find("template")) : std::string();
    NewWorkspace wanted{.name = parsed.has_value() ? text_of(parsed->find("name")) : std::string()};
    if (id.empty() || wanted.name.empty()) {
        return std::nullopt;
    }
    wanted.arguments = {"new", wanted.name, "--template",
                        id,    "-o",        places.home + "/" + wanted.name};
    if (const sq::data::JsonValue* params = parsed->find("params");
        params != nullptr && params->object_if() != nullptr) {
        for (const auto& [key, value] : *params->object_if()) {
            if (const std::string v = text_of(&value); !v.empty()) {
                wanted.arguments.insert(wanted.arguments.end(), {"-p", key + "=" + v});
            }
        }
    }
    // The kits and packages chosen, in order.
    const auto chosen = [&](const char* list, const char* option, bool kit) {
        const sq::data::JsonValue* ids = parsed->find(list);
        if (ids == nullptr || ids->array_if() == nullptr) {
            return;
        }
        for (const auto& item : *ids->array_if()) {
            if (const std::string one = text_of(&item); !one.empty()) {
                wanted.arguments.insert(wanted.arguments.end(), {option, one});
                if (kit) {
                    wanted.kits.push_back(one);
                }
            }
        }
    };
    chosen("kits", "-k", true);
    chosen("packages", "--package", false);
    return wanted;
}

[[nodiscard]] Made make_new(const sqterm::Places& places, NewWorkspace wanted) {
    Made made{.ran = typed("sqpg", wanted.arguments)};
    ProgramRan ran = sqpg(places, wanted.arguments);
    auto answer = sq::data::parse_json(ran.output);
    // A template that needs a kit says which: made again with them.
    if (!ran.well() && answer.has_value()) {
        const sq::data::JsonValue* error = answer->find("error");
        const sq::data::JsonValue* d = error != nullptr ? error->find("diagnostics") : nullptr;
        const sq::data::JsonValue* needed = d != nullptr ? d->find("required_kits") : nullptr;
        if (text_of(error != nullptr ? error->find("code") : nullptr) == "template.kit.required" &&
            needed != nullptr && needed->array_if() != nullptr) {
            for (const auto& k : *needed->array_if()) {
                if (const std::string id = text_of(&k); !std::ranges::contains(wanted.kits, id)) {
                    wanted.arguments.insert(wanted.arguments.end(), {"-k", id});
                }
            }
            made.ran += ", " + typed("sqpg", wanted.arguments);
            ran = sqpg(places, wanted.arguments);
            answer = sq::data::parse_json(ran.output);
        }
    }
    made.path = ran.well() && answer.has_value() ? text_of(answer->find("workspace")) : "";
    if (made.path.empty()) {
        made.error = answer.has_value() ? sqpg_error(*answer)
                     : ran.missing() || ran.output.empty()
                         ? std::string("sqpg is not installed: pkg install squared-pg")
                         : ran.output;
    }
    return made;
}

[[nodiscard]] Made clone_repository(const sqterm::Places& places, const std::string& url,
                                    const std::stop_token& stop) {
    const std::string name = clone_name(url);
    if (url.starts_with('-') || name.empty()) {
        return {.error = "not a git URL: " + url};
    }
    const std::string target = places.home + "/" + name;
    if (std::error_code error; fs::exists(target, error)) {
        return {.error = target + " is already there: open it, or delete it first"};
    }
    // No password asked of no one: a private repository says so and stops.
    const std::vector<std::string> arguments{"clone", "--", url, target};
    const ProgramRan ran = run_program(
        places, {.name = "git", .arguments = arguments, .also = {"GIT_TERMINAL_PROMPT=0"}}, stop);
    if (ran.well()) {
        return {.path = target, .note = "cloned from " + url};
    }
    // git's last line says why (fatal: ...); it leaves no folder behind.
    std::string_view said = ran.errors;
    while (!said.empty() && (said.back() == '\n' || said.back() == '\r')) {
        said.remove_suffix(1);
    }
    if (const std::size_t line = said.find_last_of('\n'); line != std::string_view::npos) {
        said.remove_prefix(line + 1);
    }
    return {.error = ran.missing()  ? std::string("git is not installed: pkg install git")
                     : said.empty() ? std::string("git could not clone it")
                                    : std::string(said),
            .ran = typed("git", arguments)};
}

/// square adds the kit `id`: it asks sqpg for its files, and the template's
/// it changes, and moves them in as one change. `on`: what to do with the
/// files edited here that it would change; empty: ask.
[[nodiscard]] Made put_kit(const sqterm::Places& places, const std::string& path,
                           const std::string& id, const std::string& on) {
    std::vector<std::string> arguments{"--workspace", path, "add", id};
    if (!on.empty()) {
        arguments.push_back("--" + on);
    }
    const ProgramRan ran = square(places, arguments);
    if (ran.well()) {
        // Its answer: what was added, at its version (kit.lua@0.6.0).
        const auto answer = sq::data::parse_json(ran.output);
        const std::string added = answer.has_value() ? text_of(answer->find("id")) : std::string();
        return {.path = path,
                .note = "added " + (added.empty() ? id : added) + ": rebuild to use it"};
    }
    // Edited here, and changed by the kit: Home asks what to do with them.
    const std::string said = ran.said();
    const std::size_t brace = said.find('{');
    const auto detail = brace != std::string::npos
                            ? sq::data::parse_json(std::string_view(said).substr(brace))
                            : sq::data::JsonParseResult{};
    const sq::data::JsonValue* conflicts = detail.has_value() ? detail->find("conflicts") : nullptr;
    if (conflicts != nullptr && conflicts->array_if() != nullptr &&
        !conflicts->array_if()->empty()) {
        std::string list = "[";
        std::string names;
        for (const auto& c : *conflicts->array_if()) {
            list += (list.size() > 1 ? ", " : "") + json_string(text_of(&c));
            names += (names.empty() ? "" : ", ") + text_of(&c);
        }
        return {.path = path,
                .note = id + " changes files edited here: " + names,
                .ask = "{\"kit\": " + json_string(id) + ", \"conflicts\": " + list + "]}"};
    }
    // Why not: its first line, "square: ..."; nothing when square is not there.
    std::string why = said.substr(0, said.find('\n'));
    if (why.starts_with("square: ")) {
        why = why.substr(8);
    }
    if (ran.missing() || why.empty()) {
        why = "square is not installed: pkg install square";
    }
    return {.path = path, .note = "not added: " + why};
}

}  // namespace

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

// ---- the model's part --------------------------------------------------------------------------

Workspaces::Workspaces(sqterm::Places places) : places_(std::move(places)) {}

void Workspaces::receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received) {
    const sq::messaging::Name to = received.telegram.address().name;
    if (to == sqterm::addresses::ready.name()) {
        ready_.now([&](sq::messaging::Name name, std::string_view text) { asked(t, name, text); });
        find(t);
    } else if (!ready_.hold(to, words_of(received))) {
        asked(t, to, words_of(received));
    }
}

void Workspaces::asked(sq::messaging::Telegraph& t, sq::messaging::Name to, std::string_view text) {
    if (to == addresses::refresh.name()) {
        find(t);
    } else if (to == addresses::open.name()) {
        ++turn_;
        open(t, std::string(text));
    } else if (to == addresses::templates.name()) {
        templates(t);
    } else if (to == addresses::create.name()) {
        create(t, text);
    } else if (to == addresses::add_kit.name()) {
        add_kit(t, text);
    } else if (to == addresses::export_.name()) {
        t.work(
            *this, [places = places_, path = std::string(text)] { return pack(places, path); },
            [](Workspaces& me, sq::messaging::Telegraph& tt, const std::string& said) {
                me.find(tt, said);
            },
            in_order(text), sq::messaging::finish);
    } else if (to == addresses::remove.name()) {
        t.work(
            *this, [places = places_, path = std::string(text)] { return erase(places, path); },
            [](Workspaces& me, sq::messaging::Telegraph& tt, const std::string& said) {
                me.find(tt, said);
            },
            in_order(text), sq::messaging::finish);
    } else if (to == addresses::clone.name()) {
        clone(t, text);
    }
}

void Workspaces::find(sq::messaging::Telegraph& t, std::string_view said) {
    if (!said.empty()) {
        said_ += (said_.empty() ? "" : "\n") + std::string(said);
    }
    // One looked for already may have missed what was asked for since: again.
    looking_ = t.work(
        *this, [places = places_](const std::stop_token& stop) { return find_cards(places, stop); },
        [](Workspaces& me, sq::messaging::Telegraph& tt, std::string cards) {
            // What a change said, in the object: {"said": ..., the rest}.
            if (const std::size_t brace = cards.find('{'); !me.said_.empty()) {
                cards.insert(brace + 1, "\"said\": " + json_string(me.said_) + ", ");
                me.said_.clear();
            }
            publish_text(tt, addresses::cards, cards);
        });
}

void Workspaces::open(sq::messaging::Telegraph& t, std::string path, std::string ran,
                      std::string note, std::string ask) {
    publish_text(t, addresses::home, "{\"opening\": " + json_string(path) + "}");
    if (path.ends_with(".sq")) {
        // Exploded first, then opened: unless another is opened meanwhile.
        opening_.drop();
        const auto order = in_order(path);
        t.work(
            *this, [places = places_, path = std::move(path)] { return explode(places, path); },
            [turn = turn_](Workspaces& me, sq::messaging::Telegraph& tt, Made made) {
                me.made(tt, turn, std::move(made));
            },
            order, sq::messaging::finish);
        return;
    }
    opening_ = t.work(
        *this,
        [places = places_, path = std::move(path), ran = std::move(ran), note = std::move(note),
         ask = std::move(ask)](const std::stop_token& stop) {
            return look_at(places, path, ran, note, ask, stop);
        },
        [](Workspaces& me, sq::messaging::Telegraph& tt, const std::string& home) {
            publish_text(tt, addresses::home, home);
            me.find(tt);  // the cards: a .sq exploded is a folder now too
        });
}

void Workspaces::made(sq::messaging::Telegraph& t, std::uint64_t turn, Made made) {
    if (turn != turn_) {
        // Another was opened since: that one stays shown, and the cards say
        // what became of this.
        find(t, made.error.empty() ? made.note : made.error);
    } else if (made.error.empty()) {
        open(t, std::move(made.path), std::move(made.ran), std::move(made.note),
             std::move(made.ask));
    } else {
        publish_text(t, addresses::home,
                     "{\"error\": " + json_string(made.error) + ", \"ran\": [" + made.ran + "]}");
        find(t);
    }
}

void Workspaces::templates(sq::messaging::Telegraph& t) {
    if (listing_.running()) {
        return;  // on its way
    }
    listing_ = t.work(
        *this,
        [places = places_](const std::stop_token& stop) { return list_templates(places, stop); },
        [](Workspaces& /*me*/, sq::messaging::Telegraph& tt, const std::string& list) {
            publish_text(tt, addresses::template_list, list);
        });
}

void Workspaces::create(sq::messaging::Telegraph& t, std::string_view request) {
    std::optional<NewWorkspace> wanted = read_create(places_, request);
    if (!wanted) {
        publish_text(t, addresses::created,
                     R"({"error": "a template and a name, both", "ran": []})");
        return;
    }
    ++turn_;
    opening_.drop();
    publish_text(t, addresses::created, "{\"creating\": " + json_string(wanted->name) + "}");
    t.work(
        *this,
        [places = places_, wanted = std::move(*wanted)]() mutable {
            return make_new(places, std::move(wanted));
        },
        [turn = turn_](Workspaces& me, sq::messaging::Telegraph& tt, Made made) {
            if (!made.error.empty()) {
                publish_text(
                    tt, addresses::created,
                    "{\"error\": " + json_string(made.error) + ", \"ran\": [" + made.ran + "]}");
                return;
            }
            publish_text(
                tt, addresses::created,
                "{\"workspace\": " + json_string(made.path) + ", \"ran\": [" + made.ran + "]}");
            made.ran.clear();
            if (turn == me.turn_) {
                me.open(tt, std::move(made.path));  // Home shows it, the cards have it
            } else {
                me.find(tt, "made " + fs::path(made.path).filename().string());
            }
        },
        sq::messaging::finish);
}

void Workspaces::clone(sq::messaging::Telegraph& t, std::string_view asked) {
    constexpr std::string_view blank = " \t\r\n";
    const std::size_t first = asked.find_first_not_of(blank);
    std::string url =
        first == std::string_view::npos
            ? std::string()
            : std::string(asked.substr(first, asked.find_last_not_of(blank) - first + 1));
    ++turn_;
    opening_.drop();
    publish_text(t, addresses::home, "{\"cloning\": " + json_string(url) + "}");
    const auto order = in_order(places_.home + "/" + clone_name(url));
    // Not `finish`: sqIDE may quit under a long one, and git takes its
    // half-made folder away as it is stopped.
    cloning_.keep(t.work(
        *this,
        [places = places_, url = std::move(url)](const std::stop_token& stop) {
            return clone_repository(places, url, stop);
        },
        [turn = turn_](Workspaces& me, sq::messaging::Telegraph& tt, Made made) {
            me.made(tt, turn, std::move(made));
        },
        order));
}

void Workspaces::add_kit(sq::messaging::Telegraph& t, std::string_view request) {
    const auto parsed = sq::data::parse_json(request);
    std::string path = parsed.has_value() ? text_of(parsed->find("path")) : std::string();
    std::string id = parsed.has_value() ? text_of(parsed->find("id")) : std::string();
    std::string on = parsed.has_value() ? text_of(parsed->find("on_conflict")) : std::string();
    if (path.empty() || id.empty() ||
        (!on.empty() && on != "mine" && on != "theirs" && on != "beside")) {
        return;
    }
    ++turn_;
    opening_.drop();
    publish_text(t, addresses::home, "{\"opening\": " + json_string(path) + "}");
    const auto order = in_order(path);
    t.work(
        *this,
        [places = places_, path = std::move(path), id = std::move(id), on = std::move(on)] {
            return put_kit(places, path, id, on);
        },
        [turn = turn_](Workspaces& me, sq::messaging::Telegraph& tt, Made made) {
            me.made(tt, turn, std::move(made));
        },
        order, sq::messaging::finish);
}

}  // namespace sqide
