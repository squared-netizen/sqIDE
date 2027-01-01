// sqterm: the model. The shell in a pty, on the model's thread.
//
// This file is YOURS (ownership class: seeded, sqterm's own).
//
// The model sleeps until the shell writes (Telegraph::watch on the pty), the
// UI sends keys or a size, or Android's lifecycle reaches it: no tick, no
// polling. Each time the shell writes, what it wrote goes through the
// Terminal and the whole screen is published as a snapshot; the UI draws the
// newest one. When the shell ends, the terminal says so as Termux does,
// `[Process completed (code N) - press Enter]`, and what is typed after is
// dropped: Enter closes that session (the widget sees term.completed), and
// sqterm with the last one.
//
// Sessions: several terminals, each its own program in its own pty, one
// shown (term.session) and typed to; the others keep running, their output
// read into their terminals as it comes. A new one (term.new_session) is a
// login shell, or a command the shell runs (sqIDE's Code: `cd DIR && exec
// nvim`). One the app names (term.open_session) it finds again: shown if it
// runs, run again in its place if it ended. The list (term.sessions) is
// published when one starts, ends,
// changes its title or is closed, and only when it says something new. Every session has the grid
// the widget asked for, and the theme's palette.
//
// A selection's text (do term.copy, two places) is made here, where the
// scrollback is: Terminal::copy_text into the snapshot term.copied, which the
// widget gives the clipboard. A selection may run back through the whole
// scrollback, so it is never sent through the rings' text.
//
// The shell is zsh from sqterm's prefix (12.5): the packages squared_main
// copied out of the APK are unpacked first, here, on this thread, the
// terminal saying which as it goes. Without zsh (a build with no packages,
// or one that did not unpack) it is Android's sh, as before.

module;

#include <unistd.h>

module sqterm;

import sqterm.unpack;

namespace sqterm {

namespace {

/// Read at most this much in one turn before publishing: a flood of output
/// still shows, and keys still get through.
constexpr std::size_t read_per_turn = std::size_t{256} * 1024;
constexpr std::size_t buffer_bytes = std::size_t{16} * 1024;

/// Writing keys waits no longer than this for a shell that is not reading.
constexpr int key_wait_ms = 100;

/// Android's shell: what runs when the prefix has no zsh.
constexpr std::string_view android_shell = "/system/bin/sh";

}  // namespace

Shell::Shell(Places places)
    : places_(std::move(places)),
      theme_(read_theme(places_.home)),
      buffer_(std::make_unique_for_overwrite<std::byte[]>(buffer_bytes)) {}

Shell::~Shell() = default;

bool Shell::watches(int fd) const noexcept {
    return std::ranges::any_of(sessions_,
                               [fd](const auto& session) { return session->pty.fd() == fd; });
}

void Shell::start(sq::messaging::Telegraph& t) {
    environment();
    static_cast<void>(add());  // the first session: the unpacking is said in it
    install(t);
    static_cast<void>(t.event(addresses::ready));
    spawn(t, shown(), {});
    publish_list(t);
}

void Shell::environment() {
    // zsh from the prefix when it is there; Android's sh when it is not.
    const std::string zsh = places_.prefix + "/bin/zsh";
    have_zsh_ = !places_.prefix.empty() && ::access(zsh.c_str(), X_OK) == 0;
    program_ = have_zsh_ ? zsh : std::string(android_shell);
    // The environment every session starts with; $PREFIX/etc/zshrc and the
    // user's ~/.zshrc add the rest.
    const std::string bin = places_.prefix.empty() ? std::string() : places_.prefix + "/bin:";
    // Android's trust store, for curl (pkg's downloads) and what else
    // speaks TLS: the one Google Play updates (Android 14 and later) where it
    // is there, else the system's.
    const char* certificates = ::access("/apex/com.android.conscrypt/cacerts", R_OK) == 0
                                   ? "/apex/com.android.conscrypt/cacerts"
                                   : "/system/etc/security/cacerts";
    const std::array<std::string, 12> text{
        "TERM=sqterm",
        "COLORTERM=truecolor",
        "LANG=en_US.UTF-8",
        "HOME=" + places_.home,
        "TMPDIR=" + places_.tmp,
        "PREFIX=" + places_.prefix,
        "PATH=" + bin + "/system/bin:/system/xbin",
        "SHELL=" + program_,
        "SQTERM=1",
        // What Android's own tools (am, pm) look for, as an app's process has them.
        "ANDROID_DATA=/data",
        "ANDROID_ROOT=/system",
        std::string("SSL_CERT_DIR=") + certificates,
    };
    environment_text_ = text;
    environment_count_ = 0;
    for (const std::string& line : environment_text_) {
        environment_[environment_count_++] = line;
    }
}

void Shell::install(sq::messaging::Telegraph& t) {
    if (!places_.staged.empty()) {
        unpack_staged(t);
    }
    // Every start: what a package still holds of the folder it was built for
    // (one an older pkg left unrewritten), rewritten to this app's. Only the
    // files each manifest lists are read (docs/plans/packages-for-every-app.md,
    // step 5).
    if (places_.prefix.empty()) {
        return;
    }
    std::array<char, 512> error{};
    const long rewritten = repair_prefix(places_.prefix.c_str(), error.data(), error.size());
    if (rewritten < 0) {
        say("[" + places_.name + ": " + std::string(error.data()) + "]\r\n");
    } else if (rewritten > 0) {
        say("[" + places_.name + ": " + std::to_string(rewritten) +
            " file(s) rewritten to this app's folder]\r\n");
    }
}

void Shell::unpack_staged(sq::messaging::Telegraph& t) {
    bool all = true;
    for (const Staged& package : places_.staged) {
        std::array<char, 128> line{};
        int n = std::snprintf(line.data(), line.size(), "[%s: unpacking %s]\r\n",
                              places_.name.c_str(), package.name.c_str());
        say({line.data(), static_cast<std::size_t>(n > 0 ? n : 0)});
        publish(t);  // shown as it goes: the first start takes a few seconds
        // package.name is "name version".
        const std::string error =
            unpack_package(package.archive, places_.prefix,
                           std::string_view(package.name).substr(0, package.name.find(' ')));
        if (!error.empty()) {
            // The whole message: a path cut at 100 characters misled (2026-11-17).
            say("[" + places_.name + ": " + error + "]\r\n");
            all = false;
            break;
        }
        static_cast<void>(std::remove(package.archive.c_str()));
    }
    // Recorded only when every one is in: the next start tries again otherwise.
    if (all && !record_installed(places_)) {
        say("[" + places_.name + ": the packages are in, but could not be recorded]\r\n");
    }
    places_.staged.clear();
    places_.staged.shrink_to_fit();
    places_.index.clear();
    places_.index.shrink_to_fit();
}

Shell::Session& Shell::add() {
    sessions_.push_back(std::make_unique<Session>(
        sq::term::TerminalConfig{.columns = columns_, .rows = rows_, .palette = theme_.palette}));
    active_ = sessions_.size() - 1;
    return *sessions_.back();
}

void Shell::spawn(sq::messaging::Telegraph& t, Session& session, std::string_view command,
                  std::string_view program) {
    session.pty = sq::term::Pty{};
    session.completed = false;
    session.login = command.empty() && program.empty();
    session.started = std::chrono::steady_clock::now();
    const std::string runs = program.empty() ? program_ : std::string(program);
    const std::string name = runs.substr(runs.rfind('/') + 1);
    session.label = command.empty() ? name : std::string(command);
    // A login shell, or the shell running the command (a login one, zsh's:
    // its profile sets what the command needs, $PATH and the rest).
    std::array<std::string_view, 3> arguments{};
    std::size_t count = 0;
    if (have_zsh_ && program.empty()) {
        arguments[count++] = "-l";  // it reads $PREFIX/etc/zprofile and ~/.zprofile too
    }
    if (!command.empty()) {
        arguments[count++] = "-c";
        arguments[count++] = command;
    }
    // In the app's open project (term.start_in) while it is there; else home.
    std::error_code missing;
    const std::string& folder =
        !start_in_.empty() && std::filesystem::is_directory(start_in_, missing) ? start_in_
                                                                               : places_.home;
    const sq::term::PtyConfig config{
        .program = runs,
        .arguments = std::span<const std::string_view>(arguments.data(), count),
        .environment = std::span(environment_.data(), environment_count_),
        .directory = folder,
        .columns = session.terminal.columns(),
        .rows = session.terminal.rows(),
    };
    if (const sq::term::PtyResult started = session.pty.spawn(config); !started.has_value()) {
        std::array<char, 160> line{};
        const int n = std::snprintf(line.data(), line.size(), "\r\n[%s: %s (errno %d)]\r\n",
                                    places_.name.c_str(), started.error().what(),
                                    started.error().system);
        session.terminal.feed(
            std::string_view{line.data(), static_cast<std::size_t>(n > 0 ? n : 0)});
        session.terminal.feed(std::string_view{"[Process completed - press Enter]"});
        session.completed = true;
    } else if (!t.watch(session.pty.fd())) {
        session.terminal.feed("\r\n[" + places_.name + ": cannot watch the shell]\r\n");
    }
    if (&session == &shown()) {
        static_cast<void>(t.state(addresses::completed, session.completed));
        publish(t);
    }
}

void Shell::receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received) {
    const sq::messaging::Name to = received.telegram.address().name;
    if (to == addresses::input.name()) {
        Session& session = shown();
        if (session.completed) {
            return;  // Enter closes the session: the widget's to do
        }
        if (session.publisher.scrolled_back() != 0) {
            session.publisher.scroll_back(0);  // typing goes back to the prompt
            publish(t);
        }
        static_cast<void>(session.pty.write(received.data, key_wait_ms));
    } else if (to == addresses::size.name()) {
        const std::array<float, 4> wanted = received.telegram.as_floats();
        const auto clamp = [](float value) {
            return static_cast<std::uint16_t>(std::clamp(value, 2.0F, 1000.0F));
        };
        const std::uint16_t columns = clamp(wanted[0]);
        const std::uint16_t rows = clamp(wanted[1]);
        if (columns != columns_ || rows != rows_) {
            columns_ = columns;
            rows_ = rows;
            for (const auto& session : sessions_) {
                session->terminal.resize(columns, rows);
                session->pty.resize(columns, rows);
            }
            publish(t);
        }
    } else if (to == addresses::copy.name()) {
        copy(t, received.data);
    } else if (to == addresses::theme.name()) {
        // Settings changed theme.json: the palette from it, for what the
        // programs write from now on (what is on the screen keeps its
        // colours), and the widget told to read its part again.
        theme_ = read_theme(places_.home);
        for (const auto& session : sessions_) {
            session->terminal.set_palette(theme_.palette);
        }
        static_cast<void>(t.state(addresses::theme_generation, ++theme_generation_));
        publish(t);
    } else if (to == addresses::scroll.name()) {
        const std::int64_t lines = received.telegram.as_integer();
        shown().publisher.scroll_back(lines > 0 ? static_cast<std::size_t>(lines) : 0);
        publish(t);
    } else if (to == addresses::new_session.name()) {
        const std::string_view command(reinterpret_cast<const char*>(received.data.data()),
                                       received.data.size());
        spawn(t, add(), command);
        publish_list(t);
    } else if (to == addresses::rename_session.name()) {
        const std::string_view text(reinterpret_cast<const char*>(received.data.data()),
                                    received.data.size());
        const std::size_t tab = text.find('\t');
        std::size_t which = 0;
        if (tab != std::string_view::npos &&
            std::from_chars(text.data(), text.data() + tab, which).ec == std::errc() &&
            which < sessions_.size()) {
            std::string given(text.substr(tab + 1));
            std::erase_if(given, [](char c) { return c == '\n' || c == '\r' || c == '\t'; });
            sessions_[which]->given = std::move(given);
            publish_list(t);
        }
    } else if (to == addresses::start_in.name()) {
        start_in_.assign(reinterpret_cast<const char*>(received.data.data()), received.data.size());
    } else if (to == addresses::open_session.name()) {
        open(t, {reinterpret_cast<const char*>(received.data.data()), received.data.size()});
    } else if (to == addresses::session.name()) {
        const std::int64_t which = received.telegram.as_integer();
        if (which >= 0 && static_cast<std::size_t>(which) < sessions_.size()) {
            show(t, static_cast<std::size_t>(which));
        }
    } else if (to == addresses::close_session.name()) {
        const std::int64_t which = received.telegram.as_integer();
        if (which >= 0 && static_cast<std::size_t>(which) < sessions_.size()) {
            close(t, static_cast<std::size_t>(which));
        }
    }
}

void Shell::open(sq::messaging::Telegraph& t, std::string_view request) {
    const auto parsed = sq::data::parse_json(request);
    if (!parsed.has_value()) {
        return;
    }
    const auto text = [&](std::string_view key) {
        const sq::data::JsonValue* value = parsed->find(key);
        const std::string* s = value != nullptr ? value->string_if() : nullptr;
        return s != nullptr ? *s : std::string();
    };
    const std::string name = text("name");
    if (name.empty()) {
        return;  // a session nobody can find again: term.new_session's
    }
    const std::string command = text("command");
    for (std::size_t i = 0; i < sessions_.size(); ++i) {
        Session& session = *sessions_[i];
        if (session.name != name) {
            continue;
        }
        if (session.completed) {
            // Ended (nvim quit): it runs again, where it was in the list.
            spawn(t, session, command);
            session.label = text("label").empty() ? session.label : text("label");
        }
        show(t, i);
        return;
    }
    Session& made = add();
    spawn(t, made, command);
    made.name = name;
    if (std::string label = text("label"); !label.empty()) {
        made.label = std::move(label);
    }
    show(t, sessions_.size() - 1);
}

void Shell::show(sq::messaging::Telegraph& t, std::size_t which) {
    active_ = which;
    static_cast<void>(t.state(addresses::completed, shown().completed));
    publish(t);
    publish_list(t);
}

void Shell::close(sq::messaging::Telegraph& t, std::size_t which) {
    if (sessions_.size() == 1) {
        return;  // the last one ends with sqterm: the widget's to do
    }
    Session& session = *sessions_[which];
    if (!session.completed) {
        t.unwatch(session.pty.fd());
        session.pty.hang_up();  // its program told the terminal is gone, and reaped
    }
    sessions_.erase(sessions_.begin() + static_cast<std::ptrdiff_t>(which));
    if (active_ > which || active_ >= sessions_.size()) {
        active_ = active_ > 0 ? active_ - 1 : 0;
    }
    show(t, active_);
}

void Shell::readable(sq::messaging::Telegraph& t, int fd) {
    const auto found = std::ranges::find_if(
        sessions_, [fd](const auto& session) { return session->pty.fd() == fd; });
    if (found == sessions_.end()) {
        t.unwatch(fd);  // a closed session's: it is gone
        return;
    }
    Session& session = **found;
    std::size_t total = 0;
    while (total < read_per_turn) {
        const std::size_t got = session.pty.read({buffer_.get(), buffer_bytes});
        if (got == 0) {
            break;
        }
        session.terminal.feed(std::span<const std::byte>(buffer_.get(), got));
        total += got;
    }
    // What the terminal answers (where the cursor is, what it is) goes back.
    if (const auto replies = session.terminal.replies(); !replies.empty()) {
        static_cast<void>(session.pty.write(replies, key_wait_ms));
        session.terminal.clear_replies();
    }
    const sq::term::TerminalEvents events = session.terminal.take_events();
    bool listed = events.title;  // its title changed: the list says it
    if (events.app) {
        // A message for the app: which session sent it, and what it says.
        const std::string message = session.name + "\t" + std::string(session.terminal.app_message());
        const std::span<std::byte> room = t.snapshot(addresses::app_message, message.size());
        if (room.size() >= message.size()) {
            std::memcpy(room.data(), message.data(), message.size());
            static_cast<void>(t.publish(addresses::app_message, message.size()));
        }
    }
    if (session.pty.closed()) {
        ended(t, session);
        listed = true;
    }
    if (&session == &shown()) {
        publish(t);
    }
    if (listed) {
        publish_list(t);
    }
}

void Shell::ended(sq::messaging::Telegraph& t, Session& session) {
    t.unwatch(session.pty.fd());
    session.pty.hang_up();  // reaps it
    const std::optional<sq::term::ProcessExit> exit = session.pty.poll_exit();
    std::array<char, 96> line{};
    int n = 0;
    // Termux's words, on a line of their own.
    if (exit && exit->signal != 0) {
        n = std::snprintf(line.data(), line.size(),
                          "\r\n[Process completed (signal %d) - press Enter]", exit->signal);
    } else {
        n = std::snprintf(line.data(), line.size(),
                          "\r\n[Process completed (code %d) - press Enter]", exit ? exit->code : 0);
    }
    // zsh that could not even start (127 at once: the pty said why above,
    // as after a reinstall on Jesse's phone, 2026-12-28): Android's sh in
    // its place, so the terminal is still usable; a new session tries zsh.
    if (session.login && have_zsh_ && exit && exit->signal == 0 && exit->code == 127 &&
        std::chrono::steady_clock::now() - session.started < std::chrono::seconds(3)) {
        session.terminal.feed("\r\n[" + places_.name +
                              ": zsh did not start (why is above). This is Android's sh in its "
                              "place; a new session tries zsh again.]\r\n");
        spawn(t, session, {}, android_shell);
        publish_list(t);
        if (&session == &shown()) {
            publish(t);
        }
        return;
    }
    session.terminal.feed(std::string_view{line.data(), static_cast<std::size_t>(n > 0 ? n : 0)});
    session.completed = true;
    if (session.publisher.scrolled_back() != 0) {
        session.publisher.scroll_back(0);  // the words are at the bottom
    }
    if (&session == &shown()) {
        static_cast<void>(t.state(addresses::completed, true));
    }
}

void Shell::copy(sq::messaging::Telegraph& t, std::span<const std::byte> asked) {
    // "from_line from_column to_line to_column", decimal.
    const std::string_view text(reinterpret_cast<const char*>(asked.data()), asked.size());
    std::array<std::uint64_t, 4> number{};
    const char* at = text.data();
    const char* const end = text.data() + text.size();
    for (std::uint64_t& n : number) {
        while (at < end && *at == ' ') {
            ++at;
        }
        const std::from_chars_result read = std::from_chars(at, end, n);
        if (read.ec != std::errc{}) {
            return;  // not what the widget sends
        }
        at = read.ptr;
    }
    const auto column = [](std::uint64_t n) {
        return static_cast<std::uint16_t>(std::min<std::uint64_t>(n, 0xFFFF));
    };
    const sq::term::TextPoint from{.line = number[0], .column = column(number[1])};
    const sq::term::TextPoint to{.line = number[2], .column = column(number[3])};
    sq::term::Terminal& terminal = shown().terminal;
    const std::size_t size = terminal.copy_text(from, to, {});
    if (size == 0) {
        return;  // nothing to copy: the clipboard keeps what it had
    }
    const std::span<std::byte> room = t.snapshot(addresses::copied, size);
    if (room.size() < size) {
        return;
    }
    const std::span<char> out(reinterpret_cast<char*>(room.data()), size);
    static_cast<void>(terminal.copy_text(from, to, out));
    static_cast<void>(t.publish(addresses::copied, size));
}

void Shell::say(std::string_view text) {
    shown().terminal.feed(text);
}

void Shell::publish(sq::messaging::Telegraph& t) {
    Session& session = shown();
    const std::span<std::byte> room =
        t.snapshot(addresses::screen, session.publisher.bytes_for(session.terminal));
    if (room.empty()) {
        return;
    }
    const std::size_t written = session.publisher.write(session.terminal, room);
    if (written != 0) {
        static_cast<void>(t.publish(addresses::screen, written));
    }
}

void Shell::publish_list(sq::messaging::Telegraph& t) {
    // Built in the model's frame scratch (reset each turn), and sent only when
    // it says something new: a shell sets its title at every prompt, and the
    // list it makes is most often the one already sent.
    sq::ArenaText text(sq::scratch());
    text.format("{}\n", active_);
    for (const auto& session : sessions_) {
        const std::string_view title = session->terminal.title();
        text += session->completed ? "1\t" : "0\t";
        text += session->name;
        text += '\t';
        // One line each: a title or command with a line break in it is cut there.
        // A named one is the app's: its own label, whatever its program calls itself.
        // The person's name for it first; then a named one's (the app's)
        // label; then its program's title, or what it runs.
        const std::string_view label = !session->given.empty() ? std::string_view(session->given)
                                       : title.empty() || !session->name.empty()
                                           ? std::string_view(session->label)
                                           : title;
        text += label.substr(0, label.find_first_of("\r\n"));
        text += '\n';
    }
    const std::string_view list = text;
    if (list == listed_) {
        return;
    }
    const std::span<std::byte> room = t.snapshot(addresses::sessions, list.size());
    if (room.size() < list.size()) {
        return;
    }
    std::memcpy(room.data(), list.data(), list.size());
    if (t.publish(addresses::sessions, list.size())) {
        listed_.assign(list);
    }
}

}  // namespace sqterm
