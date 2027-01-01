// The line Code shows while a plugin's command runs (":X... (:SqPluginStop stops
// it)") goes when its answer is here, whatever the answer is and whichever
// screen is shown, and allocates nothing while it waits (Jesse's log, 2027-01-01:
// a game started from Code; the line stayed for good, and each frame wrote nvim's
// line and then that one over it: an allocation, and the screen laid out again,
// every frame). Counted with this program's own operator new.
#include <signal.h>
#include <stdio.h>

import sq.dev;
import sq.preferences;
import sq.walk;
import sqide;

import std;

/// The Stage's widgets: internal to squared, a test's to look at (its probe).
struct sq::detail::StageProbe final {
    [[nodiscard]] static sq::gui::Ui* ui(sq::Stage& stage) noexcept { return stage.ui(); }
};

namespace {

int failures = 0;

#define CHECK(...)                                                                     \
    do {                                                                               \
        if (!(__VA_ARGS__)) {                                                          \
            std::fprintf(stderr, "waiting_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
            ++failures;                                                                \
        }                                                                              \
    } while (false)

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

void write(const fs::path& file, std::string_view text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file) << text;
}

template <typename W>
void each(sq::gui::Actor& actor, const auto& visit) {
    if (auto* found = dynamic_cast<W*>(&actor)) {
        visit(*found);
    }
    if (auto* group = dynamic_cast<sq::gui::Group*>(&actor)) {
        for (std::size_t i = 0; i < group->child_count(); ++i) {
            each<W>(*group->child_at(i), visit);
        }
    }
}

struct Phone {
    explicit Phone(const sq::walk::Headless::Options& options) : window(options) {
        CHECK(window.open(app));
        frames(4);
    }
    sq::walk::Headless window;
    sq::App app;

    void frames(int count) {
        for (int i = 0; i < count; ++i) {
            window.frame(app);
        }
    }
    bool until(const auto& there, milliseconds most) {
        const Clock::time_point end = Clock::now() + most;
        while (Clock::now() < end) {
            frames(1);
            if (there()) {
                return true;
            }
            std::this_thread::sleep_for(milliseconds(5));
        }
        return false;
    }
    [[nodiscard]] bool shows(std::string_view part) {
        sq::gui::Ui* ui = sq::detail::StageProbe::ui(app.stage);
        bool found = false;
        if (ui != nullptr && ui->content() != nullptr) {
            each<sq::gui::SelectableText>(*ui->content(), [&](sq::gui::SelectableText& text) {
                found = found || (text.visible() && std::string_view(text.text()).contains(part));
            });
        }
        return found;
    }
    void code() {
        if (!app.stage.showing<sqide::CodeScreen>()) {
            static_cast<void>(app.stage.push<sqide::CodeScreen>());
        }
        frames(4);
    }
    /// What `count` frames allocate, once what is new has settled.
    [[nodiscard]] std::uint64_t allocated(int count) {
        frames(10);
        std::uint64_t made = 0;
        for (int i = 0; i < count; ++i) {
            sq::dev::frame_begin();
            window.frame(app);
            made += sq::dev::frame_end().count;
            CHECK(shows("stops it"));  // one line, not nvim's now and then
        }
        return made;
    }
    /// `command`'s line comes, and goes: every answer is the end of it.
    void waits(const char* command) {
        sqide::run_in_code(app.stage, command);
        CHECK(until([&] { return shows(std::string(command) + "..."); }, milliseconds(2000)));
        const bool gone = until([&] { return !shows("stops it"); }, milliseconds(4000));
        if (!gone) {
            std::fprintf(stderr, "%s is waited for still\n", command);
        }
        CHECK(gone);
    }
};

}  // namespace

int main() {
    ::signal(SIGPIPE, SIG_IGN);
    const fs::path root = fs::temp_directory_path() / "sqide-test" / "waiting";
    std::error_code error;
    fs::remove_all(root, error);
    const fs::path local = root / "local";
    const fs::path work = root / "work";
    write(work / "SQ-INF" / "manifest.json", R"({"kind": "workspace", "title": "work"})");
    write(work / "a.cpp", "int first;\nint second;\n");
    write(work / "plugins" / "p" / "SQ-INF" / "manifest.json",
          R"({"title": "wait", "consumers": {"squared": {"plugin": {"program": "work-wait"},)"
          R"("declares": {"command": [{"id": "say", "summary": "Say"},)"
          R"({"id": "play", "summary": "Play"}, {"id": "fail", "summary": "Fail"}]}}}})");
    // A plugin that thinks for a moment, then says something, plays, or fails.
    const fs::path program = local / "usr" / "bin" / "work-wait";
    write(program,
          "#!/bin/sh\nin=$(/bin/cat)\n/bin/sleep 0.8\ncase \"$in\" in\n"
          "*'\"play\"'*) echo '{\"sq\": 1, \"ok\": true, \"result\": {\"kind\": \"play\", "
          "\"action\": \"stop\"}}' ;;\n"
          "*'\"fail\"'*) echo '{\"sq\": 1, \"ok\": false, \"error\": {\"code\": \"no\", "
          "\"message\": \"it would not\"}}' ;;\n"
          "*) echo '{\"sq\": 1, \"ok\": true, \"result\": \"said by the plugin\"}' ;;\nesac\n");
    fs::permissions(program, fs::perms::owner_all);
    const bool has_nvim = fs::exists("/usr/bin/nvim");
    if (has_nvim) {
        fs::create_symlink("/usr/bin/nvim", local / "usr" / "bin" / "nvim");
    }
    sq::walk::Headless::Options options;
    options.assets = fs::absolute("sq_android/assets").string();
    options.local = local.string();
    Phone phone(options);
    sq::Stage& stage = phone.app.stage;
    sqide::set_workspace_path(work.string());
    sqide::set_workspace_open(true);

    for (const bool vim : {false, true}) {
        if (vim && !has_nvim) {
            std::printf("waiting_test: no nvim here: Vim keys not looked at\n");
            break;
        }
        static_cast<void>(sqide::code_vim.set_bool(*sq::preferences::current(), vim));
        CHECK(sqide::open_native_file(stage, work.string(), "a.cpp", 0));
        phone.code();
        static_cast<void>(phone.until([] { return false; }, milliseconds(vim ? 1500 : 100)));

        phone.waits(":WorkWaitSay");
        sqide::ask_code(sqide::CodeAsk::pane);  // its note closed, as a tap does
        phone.frames(4);
        sqide::go_home(stage);
        phone.frames(4);
        phone.code();
        phone.waits(":WorkWaitPlay");
        phone.waits(":WorkWaitFail");

        // While it waits, the screen is still and nothing is allocated.
        sqide::run_in_code(stage, ":WorkWaitPlay");
        CHECK(phone.until([&] { return phone.shows(":WorkWaitPlay..."); }, milliseconds(2000)));
        const std::uint64_t made = phone.allocated(30);
        std::fprintf(stderr, "waiting, Vim keys %s: %llu allocations in 30 frames\n",
                     vim ? "on" : "off", static_cast<unsigned long long>(made));
        CHECK(made == 0);

        // Home shown when the answer comes: Code does not wait on, later.
        sqide::go_home(stage);
        static_cast<void>(phone.until([] { return false; }, milliseconds(1500)));
        phone.code();
        CHECK(!phone.shows("stops it"));
    }

    if (failures != 0) {
        std::fprintf(stderr, "waiting_test: %d failed\n", failures);
        return 1;
    }
    std::printf("waiting_test: all passed\n");
    return 0;
}
