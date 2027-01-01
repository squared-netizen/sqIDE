// The Workspaces part of the model: what it is asked goes on side by side.
// A clone that takes its time holds up nothing; another workspace opened
// meanwhile stays shown, and the cards say what became of the clone; what
// several changes said is all said; and one edited twice in a row is changed
// in that order.
//
// The programs are stand-ins: scripts in the app's own prefix.

#include <stdio.h>

import sq.data;
import sq.walk;
import sqide;

import std;

namespace {

int failures = 0;

#define CHECK(...)                                                                        \
    do {                                                                                  \
        if (!(__VA_ARGS__)) {                                                             \
            std::fprintf(stderr, "workspaces_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (false)

namespace fs = std::filesystem;
using std::chrono::milliseconds;

fs::path fresh(std::string_view name) {
    const fs::path dir = fs::temp_directory_path() / "sqide-test" / name;
    std::error_code error;
    fs::remove_all(dir, error);
    fs::create_directories(dir);
    return dir;
}

void script(const fs::path& file, std::string_view text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file) << "#!/bin/sh\n" << text;
    fs::permissions(file, fs::perms::owner_all);
}

struct Phone {
    explicit Phone(const fs::path& local) {
        options.assets = fs::absolute("sq_android/assets").string();
        options.local = local.string();
        window.emplace(options);
        CHECK(window->open(app));
        window->frame(app);
    }
    sq::walk::Headless::Options options;
    std::optional<sq::walk::Headless> window;
    sq::App app;

    [[nodiscard]] std::string says(const sq::messaging::SnapshotKey& key) {
        const auto shot = app.stage.telegraph().snapshot(key);
        return shot ? std::string(reinterpret_cast<const char*>(shot->bytes.data()),
                                  shot->bytes.size())
                    : std::string();
    }
    bool until(const auto& there, milliseconds most = milliseconds(6000)) {
        const auto end = std::chrono::steady_clock::now() + most;
        while (std::chrono::steady_clock::now() < end) {
            window->frame(app);
            if (there()) {
                return true;
            }
            std::this_thread::sleep_for(milliseconds(5));
        }
        return false;
    }
    void ask(const auto& key, std::string_view text) {
        static_cast<void>(app.stage.telegraph().do_(key, text));
    }
};

}  // namespace

int main() {
    const fs::path local = fresh("workspaces-local");
    const fs::path bin = local / "usr" / "bin";
    const fs::path log = local / "log";
    // square: what it is asked kept, in the order it is done.
    script(bin / "square",
           "echo \"$*\" >> '" + log.string() +
               "'\ncase \"$*\" in\n*' add '*) /bin/sleep 0.4; echo '{\"id\": \"kit@1\"}' ;;\n"
               "*' find '*) echo '{\"workspaces\": []}' ;;\n"
               "*) echo '{\"id\": \"it\", \"title\": \"it\"}' ;;\nesac\n");
    script(bin / "git", "/bin/sleep 1\n/bin/mkdir -p \"$4\"\n");
    script(bin / "sqpg",
           "case \"$*\" in\nnew*) /bin/sleep 0.5; echo '{\"workspace\": \"/made/it\"}' ;;\n"
           "*) echo '[]' ;;\nesac\n");

    Phone phone(local);
    using namespace sqide;
    go_home(phone.app.stage);

    // A clone, and another workspace opened while it goes on: shown at once,
    // and still shown when the clone is in.
    phone.ask(addresses::clone, " https://host/owner/cloned.git\n");
    CHECK(phone.until([&] { return phone.says(addresses::home).contains("cloning"); }));
    phone.ask(addresses::open, "/work/other");
    CHECK(phone.until([&] { return phone.says(addresses::home).contains("\"info\""); },
                      milliseconds(700)));
    CHECK(phone.says(addresses::home).contains("/work/other"));
    CHECK(phone.until([&] { return phone.says(addresses::cards).contains("cloned from https"); }));
    CHECK(fs::exists(local / "home" / "cloned"));
    CHECK(phone.says(addresses::home).contains("/work/other"));

    // Nothing opened meanwhile: the clone is shown as it is in, and says so.
    phone.ask(addresses::clone, "git@host:owner/second");
    CHECK(phone.until(
        [&] { return phone.says(addresses::home).contains("cloned from git@host:owner/second"); }));
    // Again: it is there already, and nothing is cloned over it.
    phone.ask(addresses::clone, "git@host:owner/second");
    CHECK(phone.until([&] { return phone.says(addresses::home).contains("already there"); }));

    // New, and another opened before it is made: New is told where it is, and
    // Home goes on showing the other.
    phone.ask(addresses::create, R"({"template": "t", "name": "it"})");
    CHECK(phone.until([&] { return phone.says(addresses::created).contains("creating"); }));
    phone.ask(addresses::open, "/work/other");
    CHECK(phone.until([&] { return phone.says(addresses::created).contains("/made/it"); }));
    CHECK(phone.until([&] { return phone.says(addresses::cards).contains("made it"); }));
    CHECK(phone.says(addresses::home).contains("/work/other"));

    // Two kits added to one workspace: one after the other, and what each
    // said is said.
    fs::remove(log);
    phone.ask(addresses::add_kit, R"({"path": "/work/one", "id": "first"})");
    phone.ask(addresses::add_kit, R"({"path": "/work/one", "id": "second"})");
    // The first is said over the cards as the second goes on, and is off them
    // again once it is in: so both are looked for at each frame.
    bool first = false;
    bool second = false;
    CHECK(phone.until([&] {
        first = first || phone.says(addresses::cards).contains("added kit@1");
        second = second || phone.says(addresses::home).contains("added kit@1: rebuild to use it");
        return first && second;
    }));
    std::ifstream in(log);
    const std::string done{std::istreambuf_iterator<char>(in), {}};
    CHECK(done.find("add first") < done.find("add second") &&
          done.find("add second") != std::string::npos);

    // A delete outside the home folder is refused, one inside is done: both said.
    phone.ask(addresses::remove, "/work/one");
    phone.ask(addresses::remove, (local / "home" / "cloned").string());
    std::string said;
    CHECK(phone.until([&] {
        said += phone.says(addresses::cards);
        return said.contains("deleted cloned") && said.contains("is not in");
    }));
    CHECK(!fs::exists(local / "home" / "cloned"));

    if (failures != 0) {
        std::fprintf(stderr, "workspaces_test: %d failed\n", failures);
        return 1;
    }
    std::printf("workspaces_test: all passed\n");
    return 0;
}
