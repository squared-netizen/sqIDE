// sqIDE: the Runner (runner.cppm says what it is).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import sq.term;
import sq.time;

namespace sqide {

namespace {

/// What output keeps: its last 16 KiB, cut back to 12 at a line's start.
constexpr std::size_t output_most = 16U * 1024U;
constexpr std::size_t output_kept = 12U * 1024U;

}  // namespace

std::string run_request(std::string_view cwd, std::span<const std::string> argv,
                        std::string_view title, std::string_view asker) {
    std::string list = "[";
    for (const std::string& a : argv) {
        list += (list.size() > 1 ? ", " : "") + json_string(a);
    }
    return "{\"cwd\": " + json_string(cwd) + ", \"argv\": " + list +
           "], \"title\": " + json_string(title) + ", \"for\": " + json_string(asker) + "}";
}

std::optional<RunEnded> read_run_ended(std::string_view text) {
    const auto parsed = sq::data::parse_json(text);
    if (!parsed.has_value()) {
        return std::nullopt;
    }
    return RunEnded{.asker = text_of(parsed->find("for")), .state = text_of(parsed->find("state"))};
}

Runner::Runner(sqterm::Places places) : places_(std::move(places)) {}

void Runner::receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received) {
    const sq::messaging::Name to = received.telegram.address().name;
    if (to == sqterm::addresses::ready.name()) {
        ready_.now([&](sq::messaging::Name /*name*/, std::string_view text) { start(t, text); });
    } else if (to == addresses::run.name()) {
        if (!ready_.hold(to, words_of(received))) {
            start(t, words_of(received));
        }
    } else if (to == addresses::stop.name() && state_ == "running") {
        stopped_ = true;
        process_.ask_to_end();  // and what it started: sqmake's compilers too
    }
}

void Runner::start(sq::messaging::Telegraph& t, std::string_view request) {
    const auto parsed = sq::data::parse_json(request);
    std::string asker = parsed.has_value() ? text_of(parsed->find("for")) : std::string();
    if (state_ == "running") {
        say_ended(t, asker, "busy");
        return;  // one at a time: the UI offers Stop meanwhile
    }
    asker_ = std::move(asker);
    const sq::data::JsonValue* list = parsed.has_value() ? parsed->find("argv") : nullptr;
    std::vector<std::string> argv;
    if (list != nullptr && list->array_if() != nullptr) {
        for (const auto& a : *list->array_if()) {
            argv.push_back(text_of(&a));
        }
    }
    ++id_;
    title_ = parsed.has_value() ? text_of(parsed->find("title")) : std::string();
    cwd_ = parsed.has_value() ? text_of(parsed->find("cwd")) : std::string();
    command_.clear();
    for (const std::string& a : argv) {
        command_ += (command_.empty() ? "" : " ") + a;
    }
    output_.clear();
    escape_.clear();
    cr_ = false;
    stopped_ = false;
    status_ = 0;
    if (argv.empty() || argv.front().empty()) {
        state_ = "failed";
        output_ = "nothing to run\n";
        publish(t);
        return;
    }
    // By its path, which is its argv[0] too (programs.cpp says why).
    std::string program = argv.front();
    if (!program.contains('/')) {
        program = places_.prefix + "/bin/" + program;
    }
    const std::vector<std::string_view> arguments(argv.begin() + 1, argv.end());
    const std::vector<std::string> settings = environment(places_);
    const std::vector<std::string_view> names(settings.begin(), settings.end());
    const auto started = process_.spawn({.program = program,
                                         .arguments = arguments,
                                         .environment = names,
                                         .directory = cwd_,
                                         .errors_with_output = true});
    if (!started.has_value()) {
        state_ = "failed";
        output_ =
            "sqIDE: cannot run " + program + ": " + sq::term::describe(started.error().code) + "\n";
        publish(t);
        return;
    }
    process_.close_input();
    watched_ = process_.fd();
    if (!t.watch(watched_)) {
        watched_ = -1;
        process_.end();
        take("sqIDE: cannot watch its output\n");
        finish(t);
        return;
    }
    state_ = "running";
    publish(t);
}

void Runner::readable(sq::messaging::Telegraph& t, int fd) {
    if (fd != watched_) {
        return;
    }
    std::array<std::byte, 8192> buffer{};
    while (const std::size_t n = process_.read(buffer)) {
        take({reinterpret_cast<const char*>(buffer.data()), n});
    }
    if (process_.closed()) {
        // The end of its output: it has ended, or does in a moment.
        t.unwatch(std::exchange(watched_, -1));
        ending(t);
        return;
    }
    publish(t);
}

void Runner::due(sq::messaging::Telegraph& t, sq::time::TimePoint /*now*/) {
    ending(t);
}

void Runner::ending(sq::messaging::Telegraph& t) {
    look_ = std::nullopt;
    if (process_.poll_exit()) {
        finish(t);
    } else {
        look_ = sq::time::now() + std::chrono::milliseconds{10};
    }
}

void Runner::finish(sq::messaging::Telegraph& t) {
    if (const auto exit = process_.poll_exit()) {
        status_ = exit->signal != 0 ? 128 + exit->signal : exit->code;
    }
    state_ = stopped_ ? "stopped" : status_ == 0 ? "done" : "failed";
    publish(t);
}

void Runner::take(std::string_view bytes) {
    for (const char c : bytes) {
        // Escape sequences (colours, cursor moves) are a terminal's: left out.
        if (!escape_.empty()) {
            if (escape_ == "\x1b") {
                escape_ = c == '[' || c == ']' ? std::string(1, c) : std::string();
            } else if (escape_ == "[") {
                if (c >= 0x40 && c <= 0x7e) {
                    escape_.clear();  // the final byte
                }
            } else if (c == '\a' || c == '\x1b') {
                escape_.clear();  // an OSC's end
            }
            continue;
        }
        if (c == '\x1b') {
            escape_ = "\x1b";
            continue;
        }
        if (cr_) {
            cr_ = false;
            output_ += '\n';  // \r\n, or a \r alone (a progress line): one line end
            if (c == '\n') {
                continue;
            }
        }
        if (c == '\r') {
            cr_ = true;
            continue;
        }
        output_ += c;
    }
    if (output_.size() > output_most) {
        std::size_t from = output_.size() - output_kept;
        if (const std::size_t nl = output_.find('\n', from); nl != std::string::npos) {
            from = nl + 1;
        }
        output_.erase(0, from);
    }
}

void Runner::say_ended(sq::messaging::Telegraph& t, std::string_view asker,
                       std::string_view state) {
    if (!asker.empty()) {
        static_cast<void>(t.event(addresses::run_ended,
                                  std::string_view("{\"for\": " + json_string(asker) +
                                                   ", \"state\": " + json_string(state) + "}")));
    }
}

void Runner::publish(sq::messaging::Telegraph& t) {
    const std::string text =
        "{\"id\": " + std::to_string(id_) + ", \"title\": " + json_string(title_) +
        ", \"command\": " + json_string(command_) + ", \"cwd\": " + json_string(cwd_) +
        ", \"state\": " + json_string(state_) + ", \"status\": " + std::to_string(status_) +
        ", \"output\": " + json_string(output_) + "}";
    publish_text(t, addresses::output, text);
    if (state_ != "running") {
        say_ended(t, std::exchange(asker_, {}), state_);
    }
}

}  // namespace sqide
