// sqIDE: the plugins and what each offers (plugins.cppm says what it is).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sq.data;
import sq.declare;
import sq.settings;
import sq.tool;
import std;

namespace sqide {

namespace {

/// How long a plugin may take to say what it offers.
constexpr std::chrono::milliseconds describe_most_time{10'000};

/// Why a plugin could not be asked, in a line: "sqgame: <why>".
std::string failed(std::string_view title, const sq::tool::ToolError& error) {
    if (error.code == sq::tool::ToolErrorCode::NotFound) {
        return std::format("{}: its program is not installed (Packages has it).", title);
    }
    return std::format("{}: {}", title, error.what());
}

/// `arguments` with the required first, each kept in its own order.
std::vector<sq::tool::ToolArgument> in_line_order(std::vector<sq::tool::ToolArgument> arguments) {
    std::ranges::stable_partition(arguments, &sq::tool::ToolArgument::required);
    return arguments;
}

/// The text of `item`'s field `name`; empty when it has none.
std::string text_of(const sq::declare::Item& item, std::string_view name) {
    const sq::data::JsonValue* value = item.field(name);
    const std::string* text = value != nullptr ? value->string_if() : nullptr;
    return text != nullptr ? *text : std::string();
}

/// A declared command's arguments (`[{"name", "type", "required"}]`);
/// none when one has no name.
std::optional<std::vector<sq::tool::ToolArgument>> arguments_of(const sq::declare::Item& item) {
    std::vector<sq::tool::ToolArgument> out;
    const sq::data::JsonValue* list = item.field("arguments");
    if (list == nullptr) {
        return out;
    }
    const sq::data::JsonValue::Array* entries = list->array_if();
    if (entries == nullptr) {
        return std::nullopt;
    }
    for (const sq::data::JsonValue& entry : *entries) {
        const sq::data::JsonValue* name = entry.find("name");
        const sq::data::JsonValue* type = entry.find("type");
        const sq::data::JsonValue* required = entry.find("required");
        if (name == nullptr || name->string_if() == nullptr || name->string_if()->empty()) {
            return std::nullopt;
        }
        out.push_back({.name = *name->string_if(),
                       .type = type != nullptr && type->string_if() != nullptr ? *type->string_if()
                                                                               : "string",
                       .required = required != nullptr && required->boolean_if() != nullptr &&
                                   *required->boolean_if()});
    }
    return in_line_order(std::move(out));
}

/// What `plugins` declare, merged in their order (by id), as Ex commands;
/// what could not be taken, a line each. On the UI thread: reading, no process.
void take(const std::vector<sq::PluginName>& plugins, std::vector<PluginCommand>& commands,
          std::vector<std::string>& failures) {
    sq::declare::Declarations merged;
    for (const sq::PluginName& plugin : plugins) {
        if (!plugin.declares.is_null()) {
            merged.add(plugin.id, plugin.declares);
        }
    }
    const auto plugin_of = [&](std::string_view id) -> const sq::PluginName* {
        const auto at = std::ranges::find(plugins, id, &sq::PluginName::id);
        return at == plugins.end() ? nullptr : &*at;
    };
    for (const sq::declare::Problem& problem : merged.problems()) {
        const sq::PluginName* plugin = plugin_of(problem.source);
        failures.push_back(std::format("{}: {} {}: {}",
                                       plugin != nullptr ? plugin->title : problem.source,
                                       problem.kind, problem.id, problem.why));
    }
    std::set<std::string, std::less<>> taken;
    for (const sq::declare::Item* item : merged.items("command")) {
        const sq::PluginName* plugin = plugin_of(item->source);
        if (plugin == nullptr) {
            continue;
        }
        std::optional<std::vector<sq::tool::ToolArgument>> arguments = arguments_of(*item);
        std::string ex = plugin_ex_name(plugin->program, item->id);
        if (!arguments.has_value()) {
            failures.push_back(
                std::format("{}: {} has an argument with no name", plugin->title, item->id));
            continue;
        }
        if (ex.size() < 2 || !taken.insert(ex).second) {
            failures.push_back(
                std::format("{}: {} has no name of its own here", plugin->title, item->id));
            continue;
        }
        commands.push_back({.ex = std::move(ex),
                            .command = item->id,
                            .summary = text_of(*item, "summary"),
                            .arguments = std::move(*arguments),
                            .program = plugin->program,
                            .plugin = plugin->title,
                            .id = plugin->id,
                            .versions = plugin->versions,
                            .runs_in = text_of(*item, "runs_in"),
                            .console = text_of(*item, "console"),
                            .form = text_of(*item, "form"),
                            .home = text_of(*item, "home"),
                            .label = text_of(*item, "label")});
    }
}

/// The line's words: split on blanks.
std::vector<std::string_view> words_of(std::string_view line) {
    std::vector<std::string_view> out;
    while (!line.empty()) {
        const std::size_t start = line.find_first_not_of(" \t");
        if (start == std::string_view::npos) {
            break;
        }
        line.remove_prefix(start);
        const std::size_t end = std::min(line.find_first_of(" \t"), line.size());
        out.push_back(line.substr(0, end));
        line.remove_prefix(end);
    }
    return out;
}

/// `word` read as `type` says; none when it does not read as one.
std::optional<sq::data::JsonValue> value_of(std::string_view word, std::string_view type) {
    if (type == "integer") {
        std::int64_t n = 0;
        const auto [end, ec] = std::from_chars(word.data(), word.data() + word.size(), n);
        if (ec != std::errc{} || end != word.data() + word.size()) {
            return std::nullopt;
        }
        return sq::data::JsonValue(n);
    }
    if (type == "number") {
        double n = 0.0;
        const auto [end, ec] = std::from_chars(word.data(), word.data() + word.size(), n);
        if (ec != std::errc{} || end != word.data() + word.size()) {
            return std::nullopt;
        }
        return sq::data::JsonValue(n);
    }
    if (type == "boolean") {
        if (word == "true") {
            return sq::data::JsonValue(true);
        }
        if (word == "false") {
            return sq::data::JsonValue(false);
        }
        return std::nullopt;
    }
    return sq::data::JsonValue(std::string(word));
}

}  // namespace

PluginCatalog& PluginCatalog::the() {
    static PluginCatalog catalog;
    return catalog;
}

void PluginCatalog::watch(sq::Settings& settings) {
    settings_ = &settings;
    settings.set_plugins_changed(
        [](void* /*context*/) noexcept {
            try {
                the().reload();
            } catch (...) {
                // No memory or no thread: the plugins as they were offered.
            }
        },
        &settings);
    // Remove leaves nothing: pins to its commands, its off-list line and
    // its library go with it (told before the plugins changed, while its
    // commands are still in the catalog).
    settings.set_plugin_removed([](void*, const sq::RemovedPlugin& removed) noexcept {
        try {
            std::vector<std::string> gone;
            for (const PluginCommand& command : the().commands()) {
                if (command.id == removed.id) {
                    gone.push_back(command.ex);
                }
            }
            unpin_commands(gone);
            PluginLibraries::the().removed(removed);
        } catch (...) {
            // No memory: what it left stays, as before Remove did this.
        }
    });
    reload();
}

void PluginCatalog::reload() {
    if (settings_ == nullptr) {
        return;
    }
    // Every plugin off (:SqPluginsOff): none asked, none loaded.
    std::vector<sq::PluginName> plugins =
        PluginLibraries::the().all_off() ? std::vector<sq::PluginName>{} : settings_->plugins();
    PluginLibraries::the().load(plugins);  // the imported ones' libraries
    describe_failed_.clear();              // changed or turned on: each asked again
    ask(std::move(plugins));
}

std::string PluginCatalog::data_of(std::string_view id) const {
    return settings_ != nullptr ? settings_->plugin_data(id) : std::string();
}

std::string PluginCatalog::made_by(std::string_view path) const {
    const std::string extension = std::filesystem::path(path).extension().string();
    if (settings_ == nullptr || extension.empty()) {
        return {};
    }
    const std::optional<sq::FileKindOwner> owner = settings_->removed_kind(extension);
    if (!owner.has_value()) {
        return {};
    }
    return std::format(
        "{} made this kind of file, and it is no longer imported: Settings, Plugins, "
        "Import a plugin... brings it back.",
        owner->title);
}

namespace {

/// A workspace's own plugins: each `plugins/<id>/SQ-INF/manifest.json` that
/// names a program on PATH and declares what it adds, by its folder's name.
std::vector<sq::PluginName> workspace_plugins(const std::string& root,
                                              std::vector<std::string>& failures) {
    std::vector<sq::PluginName> out;
    std::error_code error;
    const std::filesystem::path folder = std::filesystem::path(root) / "plugins";
    if (root.empty() || !std::filesystem::is_directory(folder, error)) {
        return out;
    }
    std::vector<std::filesystem::path> each;
    for (const auto& entry : std::filesystem::directory_iterator(folder, error)) {
        if (entry.is_directory(error)) {
            each.push_back(entry.path());
        }
    }
    std::ranges::sort(each);
    for (const std::filesystem::path& dir : each) {
        const std::string name = dir.filename().string();
        std::ifstream in(dir / "SQ-INF" / "manifest.json", std::ios::binary);
        if (!in) {
            continue;  // not a cartridge's folder
        }
        const std::string text{std::istreambuf_iterator<char>(in), {}};
        const sq::data::JsonParseResult manifest = sq::data::parse_json(text);
        const sq::data::JsonValue* consumers =
            manifest.has_value() ? manifest->find("consumers") : nullptr;
        const sq::data::JsonValue* squared =
            consumers != nullptr ? consumers->find("squared") : nullptr;
        const sq::data::JsonValue* plugin = squared != nullptr ? squared->find("plugin") : nullptr;
        const sq::data::JsonValue* program = plugin != nullptr ? plugin->find("program") : nullptr;
        const sq::data::JsonValue* declares =
            manifest.has_value() ? sq::declare::declares_of(*manifest) : nullptr;
        const std::string* called = program != nullptr ? program->string_if() : nullptr;
        if (called == nullptr || called->empty() || called->find('/') != std::string::npos ||
            declares == nullptr) {
            failures.push_back(std::format(
                "plugins/{}: not a plugin (it names no program, or declares nothing)", name));
            continue;
        }
        const sq::data::JsonValue* title = manifest->find("title");
        const sq::data::JsonValue* versions = plugin->find("versions");
        out.push_back({.id = name,
                       .title = title != nullptr && title->string_if() != nullptr
                                    ? *title->string_if()
                                    : name,
                       .program = *called,
                       .declares = *declares,
                       .versions = versions != nullptr && versions->string_if() != nullptr
                                       ? *versions->string_if()
                                       : std::string{}});
    }
    return out;
}

/// The plugins for a workspace: its own, then those of each workspace that
/// holds it, nearest first (the player inside sqgame gets sqgame's: Jesse,
/// Dec 24, "their relationship ia inheritance"). An id met again is the
/// nearer one's. A holder is a folder above with an SQ-INF/manifest.json.
std::vector<sq::PluginName> plugins_for(const std::string& root,
                                        std::vector<std::string>& failures) {
    std::vector<sq::PluginName> out = workspace_plugins(root, failures);
    if (root.empty()) {
        return out;
    }
    std::error_code error;
    std::filesystem::path at = std::filesystem::path(root).lexically_normal();
    if (!at.has_filename()) {
        at = at.parent_path();  // a trailing slash
    }
    for (std::filesystem::path up = at.parent_path(); !up.empty() && up != at;
         at = up, up = up.parent_path()) {
        if (!std::filesystem::is_regular_file(up / "SQ-INF" / "manifest.json", error)) {
            continue;
        }
        std::vector<std::string> theirs;
        for (sq::PluginName& held : workspace_plugins(up.string(), theirs)) {
            if (std::ranges::find(out, held.id, &sq::PluginName::id) == out.end()) {
                out.push_back(std::move(held));
            }
        }
        for (std::string& failure : theirs) {
            failures.push_back(up.filename().string() + "/" + failure);
        }
    }
    return out;
}

}  // namespace

std::vector<sq::PluginName> PluginCatalog::workspace_plugins_for(
    const std::string& root, std::vector<std::string>& failures) {
    return plugins_for(root, failures);
}

std::vector<PluginCommand> PluginCatalog::commands_of(const std::vector<sq::PluginName>& plugins,
                                                      std::vector<std::string>& failures) {
    std::vector<PluginCommand> out;
    take(plugins, out, failures);
    return out;
}

void PluginCatalog::set_workspace(std::string_view root) {
    if (root == workspace_) {
        return;
    }
    workspace_ = std::string(root);
    if (settings_ != nullptr) {
        ask(settings_->plugins());
    }
}

void PluginCatalog::ask(std::vector<sq::PluginName> plugins) {
    auto answer = std::make_shared<Answer>();
    pending_ = answer;
    std::vector<std::pair<std::string, std::string>> undeclared;  // id, program
    for (const sq::PluginName& plugin : plugins) {
        if (!plugin.declares.is_null()) {
            continue;
        }
        // One that failed earlier is not waited for again: its reason stands.
        if (const auto failed = std::ranges::find(describe_failed_, plugin.id,
                                                  &std::pair<std::string, std::string>::first);
            failed != describe_failed_.end()) {
            answer->failures.push_back(failed->second);
            continue;
        }
        undeclared.emplace_back(plugin.id, plugin.program);
    }
    answer->plugins = std::move(plugins);
    // The workspace's own, after: read here, as they are small (none while
    // every plugin is off).
    for (sq::PluginName& own : PluginLibraries::the().all_off()
                                   ? std::vector<sq::PluginName>{}
                                   : plugins_for(workspace_, answer->failures)) {
        answer->plugins.push_back(std::move(own));
    }
    if (undeclared.empty()) {
        answer->done = true;  // all read: taken at the next follow()
        return;
    }
    std::thread([answer, undeclared = std::move(undeclared)] {
        for (const auto& [id, program] : undeclared) {
            const auto described =
                sq::tool::describe_tool({.program = program, .most_time = describe_most_time});
            if (!described.has_value()) {
                const auto at = std::ranges::find(answer->plugins, id, &sq::PluginName::id);
                answer->failures.push_back(failed(at->title, described.error()));
                answer->failed.emplace_back(id, answer->failures.back());
                continue;
            }
            answer->described.emplace_back(id, sq::tool::declared(*described));
        }
        answer->done = true;
    }).detach();
}

bool PluginCatalog::follow() {
    if (pending_ == nullptr || !pending_->done.load()) {
        return false;
    }
    const std::shared_ptr<Answer> answer = std::exchange(pending_, nullptr);
    for (auto& failed : answer->failed) {
        describe_failed_.push_back(std::move(failed));
    }
    // What the programs that declared nothing said: kept, so later launches
    // ask nothing, and taken now.
    for (auto& [id, declares] : answer->described) {
        if (settings_ != nullptr) {
            static_cast<void>(settings_->keep_described(id, declares));
        }
        const auto at = std::ranges::find(answer->plugins, id, &sq::PluginName::id);
        if (at != answer->plugins.end()) {
            at->declares = std::move(declares);
        }
    }
    commands_.clear();
    failures_ = std::move(answer->failures);
    take(answer->plugins, commands_, failures_);
    plugins_ = std::move(answer->plugins);
    ++version_;
    return true;
}

sq::data::JsonValue PluginCatalog::settings_of(std::string_view id) const {
    sq::data::JsonValue::Object values;
    const auto at = std::ranges::find(plugins_, id, &sq::PluginName::id);
    if (settings_ == nullptr || at == plugins_.end()) {
        return sq::data::JsonValue(std::move(values));
    }
    const std::string prefix = std::format("plugin.{}.", id);
    auto* preferences = &settings_->preferences();
    for (const sq::SettingEntry* entry : settings_->declared_settings(*at)) {
        std::string name(entry->key.substr(std::min(prefix.size(), entry->key.size())));
        switch (entry->type) {
            case sq::SettingType::toggle:
                values.emplace(std::move(name), sq::data::JsonValue(entry->get_bool(preferences)));
                break;
            case sq::SettingType::number:
                values.emplace(std::move(name),
                               sq::data::JsonValue(entry->get_number(preferences)));
                break;
            case sq::SettingType::choice:
                values.emplace(std::move(name),
                               sq::data::JsonValue(std::string(entry->get_choice(preferences))));
                break;
            case sq::SettingType::text:
                values.emplace(std::move(name), sq::data::JsonValue(entry->get_text(preferences)));
                break;
            case sq::SettingType::action:
                break;
        }
    }
    return sq::data::JsonValue(std::move(values));
}

std::vector<PluginCommand> PluginCatalog::commands() const {
    return commands_;
}

std::vector<std::string> PluginCatalog::failures() const {
    return failures_;
}

std::optional<PluginCommand> PluginCatalog::find(std::string_view ex) const {
    const auto at = std::ranges::find(commands_, ex, &PluginCommand::ex);
    if (at == commands_.end()) {
        return std::nullopt;
    }
    return *at;
}

std::string plugin_ex_name(std::string_view tool, std::string_view command) {
    std::string out;
    bool word_start = true;
    for (const std::string_view part : {tool, command}) {
        word_start = true;
        for (const char c : part) {
            const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
            const bool digit = c >= '0' && c <= '9';
            if (!letter && !digit) {
                word_start = true;
                continue;
            }
            if (out.empty() && !letter) {
                continue;  // an Ex command starts with a capital
            }
            out += word_start && c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
            word_start = false;
        }
    }
    return out;
}

std::optional<sq::data::JsonValue> plugin_arguments(const PluginCommand& command,
                                                    std::string_view line, std::string& why) {
    const std::vector<std::string_view> words = words_of(line);
    if (words.size() > command.arguments.size()) {
        why = std::format(":{} takes {} argument{}", command.ex, command.arguments.size(),
                          command.arguments.size() == 1 ? "" : "s");
        return std::nullopt;
    }
    sq::data::JsonValue::Object args;
    for (std::size_t i = 0; i < command.arguments.size(); ++i) {
        const sq::tool::ToolArgument& argument = command.arguments[i];
        if (i >= words.size()) {
            if (argument.required) {
                why = std::format(":{} needs {}", command.ex, argument.name);
                return std::nullopt;
            }
            continue;
        }
        std::optional<sq::data::JsonValue> value = value_of(words[i], argument.type);
        if (!value.has_value()) {
            why = std::format(":{}: {} is {}, not {}", command.ex, argument.name, argument.type,
                              words[i]);
            return std::nullopt;
        }
        args.emplace(argument.name, std::move(*value));
    }
    return sq::data::JsonValue(std::move(args));
}

std::string plugin_answer_text(const sq::data::JsonValue& result) {
    if (const std::string* text = result.string_if()) {
        return *text;
    }
    if (result.is_null()) {
        return "Done.";
    }
    auto written = sq::data::write_json(result, {.pretty = true});
    return written.has_value() ? *written : std::string("(an answer that could not be shown)");
}

std::string plugin_quickref(const PluginCommand& command) {
    std::string out = ":" + command.ex;
    for (const sq::tool::ToolArgument& argument : command.arguments) {
        out += argument.required ? std::format(" {{{}}}", argument.name)
                                 : std::format(" [{}]", argument.name);
    }
    out +=
        std::format("\n\n{} ({}'s {}).", command.summary.empty() ? "No summary" : command.summary,
                    command.plugin, command.command);
    if (command.runs_in == "play") {
        // A game command: typed as the game's console takes it.
        out += std::format("\n\nRuns in the game in the play window, as its `{}`.",
                           command.form.empty() ? command.console : command.form);
    }
    for (const sq::tool::ToolArgument& argument : command.arguments) {
        out += std::format("\n  {}  {}{}", argument.name,
                           argument.type.empty() ? "text" : argument.type,
                           argument.required ? "" : ", may be left out");
    }
    return out;
}

}  // namespace sqide
