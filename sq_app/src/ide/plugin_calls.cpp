// sqIDE: PluginCalls (plugin_calls.cppm says what it is).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import sq.data;
import sq.tool;

namespace sqide {

namespace {

/// The longest a plugin may take to say what it offers, or how it is.
constexpr std::chrono::seconds ask_most_time{10};

/// `asked`'s program called, its answer read.
[[nodiscard]] PluginAnswer call_plugin(const PluginCall& asked, const std::stop_token& stop) {
    const PluginCommand& command = asked.command;
    PluginAnswer answer{
        .title = ":" + command.ex, .root = asked.root, .from_home = asked.from_home};
    const auto got = sq::tool::call({.program = command.program,
                                     .command = command.command,
                                     .args = asked.args,
                                     .context = asked.context,
                                     .stop = stop});
    if (!got.has_value()) {
        answer.text = got.error().code == sq::tool::ToolErrorCode::NotFound
                          ? command.plugin + "'s program is not installed (Packages has it)."
                          : command.plugin + ": " + got.error().what();
    } else if (!command.versions.empty() && !got->version.empty() &&
               !sq::tool::version_in(got->version, command.versions)) {
        // Its cartridge was made for other versions of the program: act on nothing.
        answer.text =
            std::format("{}: its program is {}, and it was made for {}. Update it in Packages.",
                        command.plugin, got->version, command.versions);
    } else if (!got->ok) {
        answer.text = got->message.empty() ? command.plugin + ": " + got->code : got->message;
    } else {
        answer.ok = true;
        answer.answer = sq::tool::answer_of(got->result);
        if (answer.answer.kind == sq::tool::AnswerKind::edits) {
            // Shown for a yes as a refactor's is.
            answer.plan = {.root = asked.root, .nothing = answer.title + " changes nothing."};
            read_plan(answer.answer.plan, answer.plan, stop);
        }
    }
    play_trace(std::format("Plugins: {} answered: {}{}", answer.title,
                           answer.ok ? "ok" : "failed: ",
                           answer.ok ? std::format(" (kind {}, play action {}, has build {})",
                                                   static_cast<int>(answer.answer.kind),
                                                   static_cast<int>(answer.answer.action),
                                                   answer.answer.start.find("build") != nullptr)
                                     : answer.text));
    return answer;
}

[[nodiscard]] HealthAnswer ask_health(const HealthAsk::One& plugin, std::uint64_t round,
                                      const std::stop_token& stop) {
    HealthAnswer answer{.round = round, .id = plugin.id};
    const auto got = sq::tool::call({.program = plugin.program,
                                     .command = "health",
                                     .args = {},
                                     .context = plugin.context,
                                     .stop = stop,
                                     .most_time = ask_most_time});
    if (!got.has_value()) {
        answer.found = got.error().code != sq::tool::ToolErrorCode::NotFound;
        if (answer.found) {
            answer.failure = got.error().what();
        }
        return answer;
    }
    answer.version = got->version;
    if (got->ok) {
        answer.lines = sq::tool::health_of(got->result);
    } else {
        answer.failure = got->message.empty() ? got->code : got->message;
    }
    return answer;
}

[[nodiscard]] Described describe_plugins(const DescribeAsk& ask, const std::stop_token& stop) {
    Described said{.round = ask.round};
    for (const auto& [id, program] : ask.plugins) {
        const auto described =
            sq::tool::describe_tool({.program = program, .most_time = ask_most_time, .stop = stop});
        if (described.has_value()) {
            said.declares.emplace_back(id, sq::tool::declared(*described));
        } else {
            said.failed.emplace_back(id, described.error());
        }
    }
    return said;
}

}  // namespace

void PluginCalls::receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received) {
    if (received.telegram.address().name == addresses::plugin_stop.name()) {
        stop(t);
    } else if (auto asked = unpack(received, addresses::plugin_call)) {
        call(t, std::move(*asked));
    } else if (auto ask = unpack(received, addresses::health_ask)) {
        health_.clear();  // the last round's, no longer wanted
        for (HealthAsk::One& plugin : ask->plugins) {
            health_.push_back(t.work(
                *this,
                [plugin = std::move(plugin), round = ask->round](const std::stop_token& token) {
                    return ask_health(plugin, round, token);
                },
                [](PluginCalls& /*me*/, sq::messaging::Telegraph& tt, HealthAnswer answer) {
                    static_cast<void>(tt.send(addresses::health_answered, std::move(answer)));
                }));
        }
    } else if (auto ask = unpack(received, addresses::describe_ask)) {
        describing_ = t.work(
            *this,
            [ask = std::move(*ask)](const std::stop_token& token) {
                return describe_plugins(ask, token);
            },
            [](PluginCalls& /*me*/, sq::messaging::Telegraph& tt, Described said) {
                static_cast<void>(tt.send(addresses::described_plugins, std::move(said)));
            });
    }
}

void PluginCalls::call(sq::messaging::Telegraph& t, PluginCall asked) {
    std::erase_if(running_, [](const Running& one) { return !one.job.running(); });
    const std::string title = ":" + asked.command.ex;
    PluginAnswer stopped{.title = title,
                         .root = asked.root,
                         .from_home = asked.from_home,
                         .text = title + " stopped"};
    const std::uint16_t port = asked.link_port;
    running_.push_back(
        {.stopped = std::move(stopped),
         .job = t.work(
             *this,
             [asked = std::move(asked)](const std::stop_token& token) {
                 return call_plugin(asked, token);
             },
             [port](PluginCalls& /*me*/, sq::messaging::Telegraph& tt, PluginAnswer answer) {
                 if (answer.ok && answer.answer.kind == sq::tool::AnswerKind::play) {
                     static_cast<void>(
                         tt.send(addresses::play_ask, PlayAsk{.action = answer.answer.action,
                                                              .start = answer.answer.start,
                                                              .port = port,
                                                              .title = answer.title,
                                                              .root = answer.root,
                                                              .from_home = answer.from_home}));
                 }
                 // A game's too: the screen that asked waits until it has this.
                 static_cast<void>(tt.send(addresses::plugin_answered, std::move(answer)));
             })});
}

void PluginCalls::stop(sq::messaging::Telegraph& t) {
    bool any = false;
    for (Running& one : std::exchange(running_, {})) {
        if (one.job.running()) {
            any = true;
            one.job.drop();
            static_cast<void>(t.send(addresses::plugin_answered, std::move(one.stopped)));
        }
    }
    if (!any) {
        static_cast<void>(t.send(addresses::plugin_answered,
                                 PluginAnswer{.text = "No plugin command is running."}));
    }
}

}  // namespace sqide
