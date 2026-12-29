// Code starts its language server on a thread of its own (Jesse's log,
// 2026-12-29: clangd's start in the frame took up to 174 ms) and gives it
// the C++ files it kept meanwhile once it is ready.
//
// The server here is a stand-in for clangd: a script that writes what it is
// sent to a file. The app is sqIDE's own (squared_main), opened headless.

#include <signal.h>
#include <stdio.h>
#include <sys/stat.h>

import sq.walk;
import sqide;

import std;

namespace {

int failures = 0;

#define CHECK(...)                                                                         \
    do {                                                                                   \
        if (!(__VA_ARGS__)) {                                                              \
            std::fprintf(stderr, "code_server_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
            ++failures;                                                                    \
        }                                                                                  \
    } while (false)

namespace fs = std::filesystem;

fs::path fresh(std::string_view name) {
    const fs::path dir = fs::temp_directory_path() / "sqide-test" / name;
    std::error_code error;
    fs::remove_all(dir, error);
    fs::create_directories(dir);
    return dir;
}

void write(const fs::path& file, std::string_view text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file) << text;
}

std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

}  // namespace

int main() {
    // A stand-in that ends early must fail a check, not end the test.
    ::signal(SIGPIPE, SIG_IGN);
    const fs::path app_dir = fresh("server-app");
    write(app_dir / "sq_app" / "src" / "main.cpp", "int main() { return 0; }\n");
    const fs::path local = fresh("server-local");
    const fs::path heard = local / "heard.txt";
    // The stand-in: it answers initialize (the client's first request, id
    // 1) at once, then keeps what it is sent.
    const std::string answer = R"({"jsonrpc":"2.0","id":1,"result":{"capabilities":{}}})";
    const fs::path clangd = local / "usr" / "bin" / "clangd";
    write(clangd, "#!/bin/sh\nprintf 'Content-Length: " + std::to_string(answer.size()) +
                      "\\r\\n\\r\\n%s' '" + answer + "'\nexec /bin/cat > '" + heard.string() +
                      "'\n");
    ::chmod(clangd.c_str(), 0755);

    sq::walk::Headless::Options options;
    options.assets = fs::absolute("sq_android/assets").string();
    options.local = local.string();
    sq::walk::Headless window(options);
    sq::App app;
    CHECK(window.open(app));
    window.frame(app);
    sqide::set_workspace_path(app_dir.string());
    CHECK(sqide::open_native_file(app.stage, app_dir.string(), "sq_app/src/main.cpp", 0));
    static_cast<void>(app.stage.push<sqide::CodeScreen>());

    // Started away from the frames; the file given to it once it is ready.
    bool opened = false;
    for (int i = 0; i < 200 && !opened; ++i) {
        window.frame(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        opened = read(heard).find("textDocument/didOpen") != std::string::npos;
    }
    CHECK(opened);
    CHECK(read(heard).find("main.cpp") != std::string::npos);

    if (failures != 0) {
        std::fprintf(stderr, "code_server_test: %d failed\n", failures);
        return 1;
    }
    std::printf("code_server_test: all passed\n");
    return 0;
}
