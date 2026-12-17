// sqIDE: the plugins and what each offers (plugins.cppm says what it is).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sq.data;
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
    settings.set_plugins_changed(
        [](void* context) noexcept {
            auto* settings = static_cast<sq::Settings*>(context);
            try {
                the().ask(settings->plugins());
            } catch (...) {
                // No memory or no thread: the plugins as they were offered.
            }
        },
        &settings);
    ask(settings.plugins());
}

void PluginCatalog::ask(std::vector<sq::PluginName> plugins) {
    auto answer = std::make_shared<Answer>();
    pending_ = answer;
    std::thread([answer, plugins = std::move(plugins)] {
        std::set<std::string, std::less<>> taken;
        for (const sq::PluginName& plugin : plugins) {
            const auto described = sq::tool::describe_tool(
                {.program = plugin.program, .most_time = describe_most_time});
            if (!described.has_value()) {
                answer->failures.push_back(failed(plugin.title, described.error()));
                continue;
            }
            for (const sq::tool::ToolCommand& offered : described->commands) {
                std::string ex = plugin_ex_name(described->tool, offered.name);
                if (ex.size() < 2 || !taken.insert(ex).second) {
                    answer->failures.push_back(std::format("{}: {} has no name of its own here",
                                                           plugin.title, offered.name));
                    continue;
                }
                answer->commands.push_back({.ex = std::move(ex),
                                            .command = offered.name,
                                            .summary = offered.summary,
                                            .arguments = in_line_order(offered.arguments),
                                            .program = plugin.program,
                                            .plugin = plugin.title});
            }
        }
        answer->done = true;
    }).detach();
}

bool PluginCatalog::follow() {
    if (pending_ == nullptr || !pending_->done.load()) {
        return false;
    }
    const std::shared_ptr<Answer> answer = std::exchange(pending_, nullptr);
    commands_ = std::move(answer->commands);
    failures_ = std::move(answer->failures);
    ++version_;
    return true;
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
    for (const sq::tool::ToolArgument& argument : command.arguments) {
        out += std::format("\n  {}  {}{}", argument.name,
                           argument.type.empty() ? "text" : argument.type,
                           argument.required ? "" : ", may be left out");
    }
    return out;
}

}  // namespace sqide
