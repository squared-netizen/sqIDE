// sqIDE: Refactors (refactors.cppm says what it is).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import sq.code;
import sq.data;
import sq.text;
import sq.tool;

namespace sqide {

namespace {
/// :SqReplace's look through a workspace: its files, not those under a
/// folder that starts with '.' (.git, .cache) or its build folder, and not
/// a file too large to be source or that holds a NUL (a binary).
constexpr std::uintmax_t replace_largest_file = std::uintmax_t{8} << 20U;
constexpr std::size_t replace_lines_shown = 300;

/// `text`'s changes, as edits at lines and columns (bytes), in order.
std::vector<sq::code::TextEdit> as_edits(std::string_view text,
                                         const std::vector<sq::text::TextChange>& changes) {
    std::vector<sq::code::TextEdit> edits;
    edits.reserve(changes.size());
    std::size_t line = 0;
    std::size_t line_start = 0;
    std::size_t scanned = 0;
    const auto place = [&](std::size_t at) {
        for (; scanned < at; ++scanned) {
            if (text[scanned] == '\n') {
                ++line;
                line_start = scanned + 1;
            }
        }
        return sq::gui::TextPosition{line, at - line_start};
    };
    for (const sq::text::TextChange& c : changes) {
        const sq::gui::TextPosition from = place(static_cast<std::size_t>(c.begin));
        const sq::gui::TextPosition to = place(static_cast<std::size_t>(c.end));
        edits.push_back({.from = from, .to = to, .text = c.text});
    }
    return edits;
}

/// A change as the preview shows it: where, what goes, what comes.
std::string change_line(std::string_view name, std::size_t line, std::string_view old_text,
                        std::string_view new_text) {
    constexpr std::size_t most = 40;
    const auto cut = [](std::string_view s) {
        std::string out;
        for (const char c : s.substr(0, most)) {
            out += c == '\n' ? ' ' : c;
        }
        return s.size() > most ? out + "..." : out;
    };
    return std::string(name) + ":" + std::to_string(line + 1) + "  " + cut(old_text) + " -> " +
           cut(new_text);
}

}  // namespace

namespace {

/// How long sqedit may take: listing its recipes, and planning or making one.
constexpr std::chrono::milliseconds recipes_most_time{10'000};
constexpr std::chrono::milliseconds refactor_most_time{60'000};

/// What sqedit said when it could not, or why it could not be asked; one
/// too old for recipes (before 0.4) said so, as that is what to do about it.
std::string sqedit_said(const sq::tool::ToolResult<sq::tool::ToolResponse>& got) {
    if (!got.has_value()) {
        if (got.error().code == sq::tool::ToolErrorCode::NotFound) {
            return "sqedit is not installed (Packages has it).";
        }
        return std::string("sqedit: ") + got.error().what();
    }
    if (got->code == "command") {
        return "This sqedit has no recipes: refactors need sqedit 0.4 or later.";
    }
    return got->message.empty() ? "sqedit: " + got->code : got->message;
}

const std::string* text_of(const sq::data::JsonValue& in, std::string_view key) {
    const sq::data::JsonValue* at = in.find(key);
    return at != nullptr ? at->string_if() : nullptr;
}

std::optional<std::uint64_t> whole_of(const sq::data::JsonValue& in, std::string_view key) {
    const sq::data::JsonValue* at = in.find(key);
    if (at == nullptr) {
        return std::nullopt;
    }
    if (const std::uint64_t* n = at->unsigned_integer_if()) {
        return *n;
    }
    if (const std::int64_t* n = at->signed_integer_if(); n != nullptr && *n >= 0) {
        return static_cast<std::uint64_t>(*n);
    }
    return std::nullopt;
}

}  // namespace

void read_plan(const sq::data::JsonValue& result, ReplacePlan& plan, const std::stop_token& stop) {
    const std::string inside = plan.root + "/";
    const auto shown_name = [&inside](const std::string& path) {
        return std::string_view(path).substr(path.starts_with(inside) ? inside.size() : 0);
    };
    if (const sq::data::JsonValue* moves = result.find("moves")) {
        if (const sq::data::JsonValue::Array* each = moves->array_if()) {
            for (const sq::data::JsonValue& m : *each) {
                const std::string* from = text_of(m, "from");
                const std::string* to = text_of(m, "to");
                if (from != nullptr && to != nullptr) {
                    plan.moves.emplace_back(*from, *to);
                    plan.shown.push_back("move " + std::string(shown_name(*from)) + " -> " +
                                         std::string(shown_name(*to)));
                }
            }
        }
    }
    const sq::data::JsonValue* files = result.find("files");
    const sq::data::JsonValue::Array* listed = files != nullptr ? files->array_if() : nullptr;
    for (std::size_t f = 0; listed != nullptr && f < listed->size() && !stop.stop_requested();
         ++f) {
        const sq::data::JsonValue& file = (*listed)[f];
        const std::string* path = text_of(file, "path");
        const std::string* hash = text_of(file, "hash");
        const std::optional<std::uint64_t> size = whole_of(file, "size");
        const sq::data::JsonValue* changed = file.find("changes");
        const sq::data::JsonValue::Array* changes =
            changed != nullptr ? changed->array_if() : nullptr;
        if (path == nullptr || hash == nullptr || !size || changes == nullptr) {
            plan.failed = "sqedit's plan could not be read.";
            break;
        }
        ++plan.looked_at;
        std::ifstream in(*path, std::ios::binary);
        const std::string text(std::istreambuf_iterator<char>(in), {});
        sq::text::TextStamp stamp{.size = *size};
        const auto [end, error] =
            std::from_chars(hash->data(), hash->data() + hash->size(), stamp.hash, 16);
        if (error != std::errc{} || sq::text::stamp_of(text) != stamp) {
            plan.failed = std::string(shown_name(*path)) + " changed while it was planned.";
            break;
        }
        std::vector<sq::text::TextChange> made;
        made.reserve(changes->size());
        for (const sq::data::JsonValue& c : *changes) {
            const std::optional<std::uint64_t> begin = whole_of(c, "begin");
            const std::optional<std::uint64_t> stop_at = whole_of(c, "end");
            const std::string* put = text_of(c, "new");
            if (!begin || !stop_at || put == nullptr || *begin > *stop_at ||
                *stop_at > text.size()) {
                plan.failed = "sqedit's plan could not be read.";
                break;
            }
            made.push_back({.begin = *begin, .end = *stop_at, .text = *put});
        }
        if (!plan.failed.empty()) {
            break;
        }
        PlannedFile planned{.path = *path, .stamp = stamp, .edits = as_edits(text, made)};
        for (std::size_t i = 0; i < made.size() && plan.shown.size() < replace_lines_shown; ++i) {
            const sq::text::TextChange& c = made[i];
            plan.shown.push_back(
                change_line(shown_name(*path), planned.edits[i].from.line,
                            std::string_view(text).substr(c.begin, c.end - c.begin), c.text));
        }
        plan.count += made.size();
        plan.files.push_back(std::move(planned));
    }
    if (!plan.failed.empty()) {
        plan.files.clear();
        plan.moves.clear();
    } else if (!plan.moves.empty()) {
        plan.sqedit_plan = result;  // made by sqedit, moves and all
    }
}

namespace {

[[nodiscard]] RecipeList list_recipes(const std::string& root, const std::stop_token& stop) {
    RecipeList list{.root = root};
    const auto got = sq::tool::call({.program = "sqedit",
                                     .command = "recipe.list",
                                     .args = sq::data::JsonValue(sq::data::JsonValue::Object{
                                         {"root", sq::data::JsonValue(root)}}),
                                     .stop = stop,
                                     .most_time = recipes_most_time});
    if (!got.has_value() || !got->ok) {
        list.failed = sqedit_said(got);
            return list;
    }
    const sq::data::JsonValue* recipes = got->result.find("recipes");
    if (const sq::data::JsonValue::Array* each =
            recipes != nullptr ? recipes->array_if() : nullptr) {
        for (const sq::data::JsonValue& r : *each) {
            const std::string* name = text_of(r, "name");
            if (name == nullptr) {
                continue;
            }
            Recipe recipe{.name = *name};
            if (const std::string* summary = text_of(r, "summary")) {
                recipe.summary = *summary;
            }
            if (const sq::data::JsonValue* args = r.find("args")) {
                if (const sq::data::JsonValue::Array* names = args->array_if()) {
                    for (const sq::data::JsonValue& a : *names) {
                        if (const std::string* arg = a.string_if()) {
                            recipe.args.push_back(*arg);
                        }
                    }
                }
            }
            list.recipes.push_back(std::move(recipe));
        }
    }
    return list;
}

/// The recipe `ask` names, planned by sqedit.
[[nodiscard]] ReplacePlan plan_recipe(const PlanAsk& ask, const std::stop_token& stop) {
    ReplacePlan plan{.root = ask.root};
    sq::data::JsonValue::Array args;
    for (const std::string& arg : ask.args) {
        args.emplace_back(arg);
    }
    const auto got = sq::tool::call({.program = "sqedit",
                                     .command = "recipe.plan",
                                     .args = sq::data::JsonValue(sq::data::JsonValue::Object{
                                         {"root", sq::data::JsonValue(ask.root)},
                                         {"name", sq::data::JsonValue(ask.name)},
                                         {"args", sq::data::JsonValue(std::move(args))},
                                     }),
                                     .stop = stop,
                                     .most_time = refactor_most_time});
    if (!got.has_value() || !got->ok) {
        plan.failed = sqedit_said(got);
        return plan;
    }
    plan.nothing = "The " + ask.name + " recipe changes nothing here.";
    read_plan(got->result, plan, stop);
    return plan;
}

/// :SqReplace's look through the workspace.
[[nodiscard]] ReplacePlan plan_text(const PlanAsk& ask, const std::stop_token& stop) {
    ReplacePlan plan{.root = ask.root};
    namespace fs = std::filesystem;
    auto compiled =
        ask.pattern ? sq::text::Pattern::compile(ask.what)
                : sq::text::PatternResult<sq::text::Pattern>(sq::text::Pattern::literal(ask.what));
    auto replacement = sq::text::Replacement::compile(ask.with);
    if (!compiled.has_value() || !replacement.has_value()) {
        return plan;
    }
    const std::string inside = plan.root + "/";
    std::error_code error;
    std::vector<std::string> paths;
    for (auto it = fs::recursive_directory_iterator(
             ask.root, fs::directory_options::skip_permission_denied, error);
         !error && it != fs::recursive_directory_iterator(); it.increment(error)) {
        if (stop.stop_requested()) {
            return plan;
        }
        const std::string name = it->path().filename().string();
        if (it->is_directory(error)) {
            if (name.starts_with(".") || (it.depth() == 0 && name == "build")) {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (!it->is_regular_file(error) || it->file_size(error) > replace_largest_file) {
            continue;
        }
        if (paths.size() == replace_most_files) {
            plan.cut = true;
            break;
        }
        paths.push_back(it->path().string());
    }
    std::ranges::sort(paths);
    for (const std::string& path : paths) {
        if (stop.stop_requested()) {
            break;
        }
        ++plan.looked_at;
        std::ifstream in(path, std::ios::binary);
        std::string text(std::istreambuf_iterator<char>(in), {});
        if (!in.good() && !in.eof()) {
            continue;
        }
        if (text.find('\0') != std::string::npos) {
            continue;  // a binary
        }
        auto changes = sq::text::plan_changes(text, *compiled, *replacement);
        if (!changes.has_value()) {
            const sq::text::PatternErrorCode code = changes.error().code;
            const bool in_with = code == sq::text::PatternErrorCode::NoSuchCaptureNumber ||
                                 code == sq::text::PatternErrorCode::NoSuchCaptureName;
            plan.failed = (path.starts_with(inside) ? path.substr(inside.size()) : path) +
                           ": " + (in_with ? "replacement: " : "pattern: ") +
                           changes.error().what();
            plan.files.clear();
            break;
        }
        if (changes->empty()) {
            continue;
        }
        PlannedFile file{
            .path = path, .stamp = sq::text::stamp_of(text), .edits = as_edits(text, *changes)};
        const std::string_view name =
            std::string_view(path).substr(path.starts_with(inside) ? inside.size() : 0);
        for (std::size_t i = 0; i < changes->size() && plan.shown.size() < replace_lines_shown;
             ++i) {
            const sq::text::TextChange& c = (*changes)[i];
            plan.shown.push_back(
                change_line(name, file.edits[i].from.line,
                            std::string_view(text).substr(c.begin, c.end - c.begin), c.text));
        }
        plan.count += changes->size();
        plan.files.push_back(std::move(file));
    }
    return plan;
}

/// `plan` made by sqedit: every file, or none, then its moves.
[[nodiscard]] RefactorMade make_plan(ReplacePlan plan) {
    RefactorMade made{.root = std::move(plan.root), .moves = std::move(plan.moves),
                      .count = plan.count};
    const auto got = sq::tool::call({.program = "sqedit",
                                     .command = "replace.apply",
                                     .args = std::move(plan.sqedit_plan),
                                     .most_time = refactor_most_time});
    if (!got.has_value() || !got->ok) {
        made.failed = sqedit_said(got);
    }
    return made;
}

}  // namespace

void Refactors::receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received) {
    if (received.telegram.address().name == addresses::recipes_ask.name()) {
        listing_ = t.work(
            *this,
            [root = std::string(words_of(received))](const std::stop_token& stop) {
                return list_recipes(root, stop);
            },
            [](Refactors& /*me*/, sq::messaging::Telegraph& tt, RecipeList list) {
                static_cast<void>(tt.send(addresses::recipes, std::move(list)));
            });
    } else if (auto ask = unpack(received, addresses::plan_ask)) {
        planning_ = t.work(
            *this,
            [ask = std::move(*ask)](const std::stop_token& stop) {
                return ask.name.empty() ? plan_text(ask, stop) : plan_recipe(ask, stop);
            },
            [](Refactors& /*me*/, sq::messaging::Telegraph& tt, ReplacePlan plan) {
                static_cast<void>(tt.send(addresses::planned, std::move(plan)));
            });
    } else if (auto plan = unpack(received, addresses::plan_apply)) {
        t.work(
            *this,
            [plan = std::move(*plan)]() mutable { return make_plan(std::move(plan)); },
            [](Refactors& /*me*/, sq::messaging::Telegraph& tt, RefactorMade made) {
                static_cast<void>(tt.send(addresses::refactor_made, std::move(made)));
            },
            sq::messaging::finish);
    }
}

}  // namespace sqide
