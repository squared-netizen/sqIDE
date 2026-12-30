// sqIDE driven by hand, or by a script, with pictures of what it draws: the
// app as the phone makes it (squared_main), on the backend a phone draws with,
// off screen (window.cpp). Lines on standard input:
//
//   frames N                 N frames, 16 ms each
//   tap X Y                  a finger down and up
//   hold X Y [MS]            down, still for MS (600), up
//   drag X Y X2 Y2 [STILL]   down, STILL ms still, then across in 12 moves, up
//   down|move|up X Y
//   text WORDS               as a keyboard types them
//   key NAME                 enter, escape, tab, backspace, up, down, left, right, f5
//   back                     Android's Back
//   shot FILE.ppm            the screen as it is
//   slowest                  the longest frame since the last `slowest`, this
//                            thread's own time: what the app did, what it drew
//   words                    every text on screen, with where it is
//   editor DIR               the GUI editor on that workspace
//   code DIR FILE / home     (as the tests do)
//
// Places are in pixels of the picture. The size and dpi: the first arguments.

#include <GLES3/gl3.h>
#include <stdio.h>
#include <time.h>

import sq.app;
import sq.assets;
import sq.files;
import sq.graphics;
import sq.stage;
import sqide;

import std;

struct sq::detail::StageProbe final {
    [[nodiscard]] static sq::gui::Ui* ui(sq::Stage& stage) noexcept { return stage.ui(); }
};

namespace picture {
extern int width;
extern int height;
}  // namespace picture

namespace {

namespace fs = std::filesystem;
using Type = sq::app::Event::Type;

struct Keyboard final : sq::app::TextInputService {
    void start(const sq::app::TextInputRequest&) override { up = true; }
    void update_area(const sq::app::TextInputArea&) override {}
    void stop() override { up = false; }
    [[nodiscard]] bool active() const noexcept override { return up; }
    bool up = false;
};

struct Clipboard final : sq::app::ClipboardService {
    [[nodiscard]] std::size_t text(std::span<char> out) override {
        if (out.size() >= kept.size()) {
            std::ranges::copy(kept, out.begin());
        }
        return kept.size();
    }
    bool set_text(std::string_view text) override {
        kept = text;
        return true;
    }
    std::string kept;
};

/// This thread's own time, in milliseconds.
[[nodiscard]] double own_ms() {
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return static_cast<double>(t.tv_sec) * 1e3 + static_cast<double>(t.tv_nsec) / 1e6;
}

struct Drive final {
    sq::graphics::Context graphics;
    sq::files::PosixFileSystem files;
    sq::assets::AssetManager cache{files};
    sq::app::Runtime runtime{graphics, files, cache};
    sq::App app;

    explicit Drive(sq::files::PosixFileSystemRoots roots) : files(std::move(roots)) {}

    void frame(int ms = 16) {
        const double began = own_ms();
        app.update(std::chrono::milliseconds(ms));
        const double drew = own_ms();
        app.render(graphics);
        const double done = own_ms();
        if (done - began + event_ms > worst_update + worst_render) {
            worst_update = drew - began + event_ms;
            worst_render = done - drew;
        }
        event_ms = 0.0;
    }
    double worst_update = 0.0;
    double worst_render = 0.0;
    double event_ms = 0.0;  ///< the event's own, in the frame that follows it
    void frames(int n) {
        for (int i = 0; i < n; ++i) {
            frame();
        }
    }
    void pointer(Type type, float x, float y, int id = 0) {
        sq::app::Event e;
        e.type = type;
        e.x = x;
        e.y = y;
        e.pointer_id = id;
        const double began = own_ms();
        app.handle_event(e);
        event_ms += own_ms() - began;
        frame();
    }
    void shot(const std::string& file) {
        app.redraw_all();
        app.render(graphics);
        glFinish();
        const int w = picture::width;
        const int h = picture::height;
        std::vector<unsigned char> rgba(static_cast<std::size_t>(w) * h * 4);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        std::ofstream out(file, std::ios::binary);
        out << "P6\n" << w << ' ' << h << "\n255\n";
        std::string row(static_cast<std::size_t>(w) * 3, '\0');
        for (int y = h - 1; y >= 0; --y) {
            for (int x = 0; x < w; ++x) {
                const unsigned char* p = &rgba[(static_cast<std::size_t>(y) * w + x) * 4];
                for (int c = 0; c < 3; ++c) {
                    row[static_cast<std::size_t>(x) * 3 + c] = static_cast<char>(p[c]);
                }
            }
            out << row;
        }
    }
};

const std::map<std::string, sq::app::Key> keys{
    {"enter", sq::app::Key::enter},   {"escape", sq::app::Key::escape},
    {"tab", sq::app::Key::tab},       {"backspace", sq::app::Key::backspace},
    {"up", sq::app::Key::up},         {"down", sq::app::Key::down},
    {"left", sq::app::Key::left},     {"right", sq::app::Key::right},
    {"f5", sq::app::Key::f5},         {"delete", sq::app::Key::delete_key},
};

}  // namespace

int main(int argc, char** argv) {
    if (argc < 5) {
        std::fprintf(stderr, "drive WIDTH HEIGHT DPI LOCAL [ASSETS] < script\n");
        return 2;
    }
    picture::width = std::atoi(argv[1]);
    picture::height = std::atoi(argv[2]);
    sq::files::PosixFileSystemRoots roots;
    roots.local_root = argv[4];
    roots.internal_root = argc > 5 ? argv[5] : fs::absolute("sq_android/assets").string();
    Drive drive(std::move(roots));
    sq::graphics::ContextConfig config;
    config.logical_width = picture::width;
    config.logical_height = picture::height;
    config.native_window = &drive;  // any: window.cpp makes the surface
    if (!drive.graphics.create(config)) {
        std::fprintf(stderr, "drive: no GLES 3.0 here\n");
        return 1;
    }
    Keyboard keyboard;
    Clipboard clipboard;
    drive.app.set_text_input_service(&keyboard);
    drive.app.set_clipboard_service(&clipboard);
    if (!drive.app.create(drive.runtime)) {
        return 1;
    }
    drive.app.density_changed(std::atoi(argv[3]));
    drive.app.surface_created(drive.graphics);
    drive.app.resize(picture::width, picture::height);
    drive.frames(3);
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream in(line);
        std::string what;
        in >> what;
        float x = 0;
        float y = 0;
        if (what == "frames") {
            int n = 1;
            in >> n;
            drive.frames(n);
        } else if (what == "wait") {  // real time: the model's thread at work
            int ms = 100;
            in >> ms;
            for (int t = 0; t < ms; t += 16) {
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
                drive.frame();
            }
        } else if (what == "tap") {
            in >> x >> y;
            drive.pointer(Type::PointerDown, x, y);
            drive.frames(2);
            drive.pointer(Type::PointerUp, x, y);
            drive.frames(3);
        } else if (what == "hold") {
            int ms = 700;
            in >> x >> y >> ms;
            drive.pointer(Type::PointerDown, x, y);
            drive.frames(ms / 16);
            drive.pointer(Type::PointerUp, x, y);
            drive.frames(3);
        } else if (what == "drag") {
            float x2 = 0;
            float y2 = 0;
            int still = 0;
            in >> x >> y >> x2 >> y2 >> still;
            drive.pointer(Type::PointerDown, x, y);
            drive.frames(still / 16);
            for (int i = 1; i <= 12; ++i) {
                const float t = static_cast<float>(i) / 12.0F;
                drive.pointer(Type::PointerMove, x + (x2 - x) * t, y + (y2 - y) * t);
            }
            drive.pointer(Type::PointerUp, x2, y2);
            drive.frames(3);
        } else if (what == "down" || what == "move" || what == "up") {
            in >> x >> y;
            drive.pointer(what == "down"   ? Type::PointerDown
                          : what == "move" ? Type::PointerMove
                                           : Type::PointerUp,
                          x, y);
        } else if (what == "text") {
            sq::app::Event e;
            e.type = Type::TextInput;
            e.text = line.size() > 5 ? line.substr(5) : "";
            drive.app.handle_event(e);
            drive.frames(2);
        } else if (what == "key") {
            std::string name;
            in >> name;
            if (const auto found = keys.find(name); found != keys.end()) {
                for (const Type type : {Type::KeyDown, Type::KeyUp}) {
                    sq::app::Event e;
                    e.type = type;
                    e.key = found->second;
                    drive.app.handle_event(e);
                }
            }
            drive.frames(2);
        } else if (what == "back") {
            sq::app::Event e;
            e.type = Type::BackRequested;
            drive.app.handle_event(e);
            drive.frames(3);
        } else if (what == "slowest") {
            std::printf("slowest: did %.2f ms, drew %.2f ms\n", drive.worst_update,
                        drive.worst_render);
            drive.worst_update = drive.worst_render = 0.0;
        } else if (what == "shot") {
            std::string file;
            in >> file;
            drive.shot(file);
        } else if (what == "editor") {
            std::string dir;
            in >> dir;
            sqide::set_editor_workspace(dir);
            sqide::set_workspace_path(dir);
            sqide::go_editor(drive.app.stage);
            drive.frames(4);
        } else if (!what.empty() && what[0] != '#') {
            std::printf("? %s\n", what.c_str());
        }
        std::printf("ok %s%s\n", line.c_str(), keyboard.up ? "  [keyboard]" : "");
        std::fflush(stdout);
    }
    drive.app.quit();
    drive.app.dispose();
    return 0;
}
