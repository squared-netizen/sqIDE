// The GUI editor worked as a phone works it: every act here is a finger, a key
// or Back sent to the app, where the thing is on the screen, and what is
// checked is what is then shown and written. A small app's screen is built
// from the template's to its last row, with no JSON opened.
//
// Nothing a tap does moves a part of the screen (Jesse, 2026-12-28), each edit
// shows in the next frame (the first after a start never did), and Back is one
// step.
//
// The app is sqIDE's own (squared_main), opened headless (sq.walk).

#include <stdio.h>

import sq.data;
import sq.dev;
import sq.walk;
import sqide;

import std;

/// The Stage's widgets: internal to squared, a test's to look at (its probe).
struct sq::detail::StageProbe final {
    [[nodiscard]] static sq::gui::Ui* ui(sq::Stage& stage) noexcept { return stage.ui(); }
};

namespace {

int failures = 0;

#define CHECK(...)                                                                          \
    do {                                                                                    \
        if (!(__VA_ARGS__)) {                                                               \
            std::fprintf(stderr, "editor_touch_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
            ++failures;                                                                     \
        }                                                                                   \
    } while (false)

namespace fs = std::filesystem;
using sq::gui::Rectangle;
using Kind = sqide::Outline::Item::Kind;
using Type = sq::app::Event::Type;
using Command = sqide::EditorView::Command;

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

std::string text_of(const fs::path& file) {
    std::ifstream in(file);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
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

template <typename W>
W* first(sq::gui::Actor& actor) {
    W* found = nullptr;
    each<W>(actor, [&](W& w) { found = found == nullptr ? &w : found; });
    return found;
}

/// The app on a phone held on its side, and a hand.
struct Phone {
    static constexpr int wide = 2340;
    static constexpr int tall = 1080;

    explicit Phone(const sq::walk::Headless::Options& options) : window(options) {}

    sq::walk::Headless window;
    sq::App app;
    /// Where each part of the editor was when it was first looked at.
    std::vector<std::pair<const sq::gui::Actor*, Rectangle>> parts;

    [[nodiscard]] sq::gui::Ui& ui() { return *sq::detail::StageProbe::ui(app.stage); }
    [[nodiscard]] sq::gui::Widget& screen() { return *ui().content(); }
    template <typename W>
    [[nodiscard]] W& the() {
        return *first<W>(screen());
    }

    void frames(int count = 2) {
        for (int i = 0; i < count; ++i) {
            window.frame(app);
        }
    }
    void send(Type type, float x, float y) {
        const float scale = static_cast<float>(tall) / screen_short();
        sq::app::Event e;
        e.type = type;
        e.x = x * scale;
        e.y = y * scale;
        app.handle_event(e);
    }
    /// squared's units along the shorter side (docs/programmer/stage.md).
    [[nodiscard]] static float screen_short() { return 720.0F; }
    void tap(float x, float y) {
        send(Type::PointerDown, x, y);
        frames(1);
        send(Type::PointerUp, x, y);
        frames();
        still();
    }
    void tap(const Rectangle& at) { tap(at.x + (at.width * 0.5F), at.y + (at.height * 0.5F)); }
    void tap(sq::gui::Widget& widget) { tap(sq::gui::root_bounds(widget)); }
    /// Held until it is a hold, then moved there and let go.
    void drag(std::pair<float, float> from, std::pair<float, float> to, int still_for) {
        send(Type::PointerDown, from.first, from.second);
        frames(still_for);
        for (int i = 1; i <= 8; ++i) {
            const float share = static_cast<float>(i) / 8.0F;
            send(Type::PointerMove, std::lerp(from.first, to.first, share),
                 std::lerp(from.second, to.second, share));
            frames(1);
        }
        send(Type::PointerUp, to.first, to.second);
        frames();
        still();
    }
    void type(std::string_view words) {
        sq::app::Event e;
        e.type = Type::TextInput;
        e.text = words;
        app.handle_event(e);
        frames();
    }
    void key(sq::app::Key k, sq::app::KeyModifiers modifiers = {}) {
        sq::app::Event e;
        e.type = Type::KeyDown;
        e.key = k;
        e.modifiers = modifiers;
        app.handle_event(e);
        frames();
    }
    void control(std::string_view letter, bool shift = false) {
        sq::app::Event e;
        e.type = Type::TextInput;
        e.text = letter;
        e.modifiers.control = true;
        e.modifiers.shift = shift;
        app.handle_event(e);
        frames();
    }
    /// As Android sends it: a cancel as it goes down, the request as it comes up.
    void back() {
        sq::app::Event e;
        e.type = Type::KeyDown;
        app.handle_event(e);
        e.type = Type::NavigationInput;
        e.navigation = sq::app::Navigation::cancel;
        app.handle_event(e);
        frames(1);
        e = {};
        e.type = Type::BackRequested;
        app.handle_event(e);
        frames();
    }

    /// What a finger aims at stays where it is, whatever was tapped.
    void still() {
        for (const auto& [part, was] : parts) {
            const Rectangle now = sq::gui::root_bounds(*part);
            if (now.x != was.x || now.y != was.y || now.width != was.width ||
                now.height != was.height) {
                std::fprintf(stderr, "moved: %g %g %g %g to %g %g %g %g\n", was.x, was.y, was.width,
                             was.height, now.x, now.y, now.width, now.height);
                ++failures;
            }
        }
    }
    void remember_parts() {
        parts.clear();
        for (std::size_t i = 0; i < the<sqide::EditorView>().child_count(); ++i) {
            const auto* part = the<sqide::EditorView>().child_at(i);
            if (dynamic_cast<const sq::gui::Drawer*>(part) == nullptr) {
                parts.emplace_back(part, sq::gui::root_bounds(*part));
            }
        }
    }

    // ---- the editor's parts ----

    [[nodiscard]] sqide::Outline& outline() { return the<sqide::Outline>(); }
    [[nodiscard]] sqide::Inspector& inspector() { return the<sqide::Inspector>(); }
    [[nodiscard]] sq::gui::LayoutView& view() { return the<sq::gui::LayoutView>(); }
    [[nodiscard]] Rectangle place(std::string_view path, Kind kind = Kind::widget) {
        const auto at = outline().bounds_of(path, kind);
        if (!at) {
            std::fprintf(stderr, "no place for %.*s\n", static_cast<int>(path.size()), path.data());
            ++failures;
            return {};
        }
        const Rectangle all = sq::gui::root_bounds(outline());
        return {all.x + at->x, all.y + at->y, at->width, at->height};
    }
    [[nodiscard]] std::pair<float, float> middle(std::string_view path) {
        const Rectangle at = place(path);
        return {at.x + (at.width * 0.5F), at.y + (at.height * 0.5F)};
    }
    void choose(std::string_view path) {
        frames(30);  // not a second tap on what was tapped before: that edits its words
        tap(place(path));
    }
    /// The outline as words, a row each: "Dice Settings | count".
    [[nodiscard]] std::string rows() {
        std::string all;
        for (const auto& item : outline().items()) {
            if (item.kind == Kind::row) {
                all += all.empty() ? "" : " |";
            } else if (item.kind == Kind::widget) {
                all += (all.empty() ? "" : " ") + (item.empty ? "." : item.words);
            }
        }
        return all;
    }
    /// A button of the editor's, or of what is open over it, by what it says.
    [[nodiscard]] sq::gui::Button* button(sq::gui::Actor& in, std::string_view words) {
        sq::gui::Button* found = nullptr;
        each<sq::gui::Button>(in, [&](sq::gui::Button& b) {
            if (found == nullptr && b.text() == words) {
                found = &b;
            }
        });
        return found;
    }
    void press(std::string_view words) {
        sq::gui::Button* b = ui().count() > 0 ? button(*ui().top(), words) : nullptr;
        b = b != nullptr ? b : button(screen(), words);
        CHECK(b != nullptr);
        if (b != nullptr) {
            tap(*b);
        }
    }
    void press(Command command) {
        sq::gui::Button* b = the<sqide::EditorView>().button_of(command);
        CHECK(b != nullptr && b->enabled());
        if (b != nullptr) {
            tap(*b);
        }
    }
    /// The open menu's item, counted from the top.
    void pick(std::uint32_t item) {
        auto* menu = ui().count() == 1 ? dynamic_cast<sq::gui::ContextMenu*>(ui().top()) : nullptr;
        CHECK(menu != nullptr && item < menu->item_count());
        if (menu != nullptr) {
            const Rectangle at = menu->item_bounds(item);
            const Rectangle all = sq::gui::root_bounds(*menu);
            tap({all.x + at.x, all.y + at.y, at.width, at.height});
        }
    }
    /// The control of the property `key`, as the inspector shows it.
    void fill_in(std::string_view label, std::string_view words) {
        sq::gui::Widget* line = property(label);
        CHECK(line != nullptr);
        if (line != nullptr) {
            sq::gui::TextField* field = first<sq::gui::TextField>(*line);
            CHECK(field != nullptr);
            tap(*field);
            type(words);
        }
    }
    void suggest(std::string_view label, std::string_view words) {
        sq::gui::Widget* line = property(label);
        CHECK(line != nullptr);
        if (sq::gui::Choice* list = line != nullptr ? first<sq::gui::Choice>(*line) : nullptr) {
            const auto at = std::ranges::find(list->items(), words);
            CHECK(at != list->items().end());
            list->set_selected(static_cast<std::size_t>(at - list->items().begin()));
            frames();
        }
    }
    [[nodiscard]] sq::gui::Widget* property(std::string_view label) {
        sq::gui::Widget* found = nullptr;
        each<sq::gui::Label>(inspector(), [&](sq::gui::Label& l) {
            if (l.text() == label && found == nullptr) {
                found = dynamic_cast<sq::gui::Widget*>(l.parent());
            }
        });
        return found;
    }
};

}  // namespace

int main() {
    const fs::path app_dir = fresh("touch-app");
    const fs::path landing = app_dir / "sq" / "layouts" / "landing.json";
    write(app_dir / "sq" / "build" / "template.lua", "-- the template\n");
    write(landing,
          "{\n  \"rows\": [\n"
          "    [ { \"type\": \"label\", \"text\": \"Hello\" } ],\n"
          "    [ { \"type\": \"button\", \"text\": \"Quit\", \"tap\": \"quit\" } ]\n  ]\n}\n");
    write(app_dir / "sq" / "names.json", R"({"names": {
  "dice.count": {"type": "int", "verbs": ["state", "set"]},
  "dice.sides": {"type": "text", "verbs": ["state", "set"]},
  "dice.result": {"type": "text", "verbs": ["state"]},
  "dice.roll": {"verbs": ["do"]},
  "dice.clear": {"verbs": ["do"]}
}})");
    sqide::set_editor_workspace(app_dir.string());

    sq::walk::Headless::Options options;
    options.assets = fs::absolute("sq_android/assets").string();
    options.local = fresh("touch-local").string();
    options.pixel_width = Phone::wide;
    options.pixel_height = Phone::tall;
    Phone phone(options);
    CHECK(phone.window.open(phone.app));
    phone.frames(1);
    sqide::set_workspace_path(app_dir.string());
    sqide::go_editor(phone.app.stage);
    phone.frames(6);
    if (first<sqide::EditorView>(phone.screen()) == nullptr) {
        std::fprintf(stderr, "editor_touch_test: no editor\n");
        return 1;
    }
    phone.remember_parts();
    phone.key(sq::app::Key::down);  // a keyboard works before anything is touched
    CHECK(phone.outline().bounds_of("rows[0][0]") && phone.inspector().properties().size() > 3);
    const std::size_t depth = phone.app.stage.depth();
    CHECK(phone.rows() == " Hello | Quit" || phone.rows() == "Hello | Quit");

    // ---- a small app's screen, by touch -----------------------------------------------------
    //
    // The words of a label; a button beside it, that opens Settings.
    phone.choose("rows[0][0]");
    phone.fill_in("Words", "Dice");
    CHECK(phone.view().widget_of(0) != nullptr);
    CHECK(static_cast<sq::gui::Label*>(phone.view().widget_of(0))->text() == "Dice");
    phone.tap(phone.place("rows[0]", Kind::add));
    phone.press("Button");
    CHECK(phone.ui().count() == 0);
    phone.fill_in("Words", "About");
    phone.suggest("Tap", "back");

    // A row each: how many, how many sides, what was rolled.
    const auto row = [&](std::string_view widget) {
        phone.tap(phone.place("", Kind::add_row));
        phone.press(widget);
    };
    row("Label");
    phone.fill_in("Words", "How many");
    phone.tap(phone.place("rows[2]", Kind::add));
    phone.press("Number");
    phone.suggest("Shows", "dice.count");
    row("Label");
    phone.fill_in("Words", "Sides");
    phone.tap(phone.place("rows[3]", Kind::add));
    phone.press("Choice");
    phone.fill_in("Items", "4, 6, 8, 20");
    phone.suggest("Shows", "dice.sides");
    row("Label");
    phone.fill_in("Words", "");
    phone.suggest("Shows", "dice.result");
    row("Button");
    phone.fill_in("Words", "Roll");
    phone.suggest("Tap", "do dice.roll");
    row("Button");
    phone.fill_in("Words", "Clear");
    phone.suggest("Tap", "do dice.clear");

    // Quit, held and dragged beside Clear; its row goes with it.
    phone.drag(phone.middle("rows[1][0]"),
               {phone.place("rows[6][0]").x + phone.place("rows[6][0]").width - 4.0F,
                phone.middle("rows[6][0]").second},
               45);
    CHECK(phone.outline().items().size() > 6);
    CHECK(phone.rows().ends_with("Roll | Clear Quit"));

    // Roll as wide as both columns: its right handle, dragged past the second.
    phone.choose("rows[4][0]");
    {
        const Rectangle all = sq::gui::root_bounds(phone.view());
        const auto of = [&](std::string_view path) {
            for (std::size_t i = 0; i < phone.view().node_count(); ++i) {
                if (phone.the<sqide::EditorView>().path_of(i) == path) {
                    const Rectangle r = phone.view().bounds_of(i);
                    return Rectangle{all.x + r.x, all.y + r.y, r.width, r.height};
                }
            }
            return Rectangle{};
        };
        const Rectangle roll = of("rows[4][0]");
        const Rectangle quit = of("rows[5][1]");
        CHECK(roll.width > 0.0F && quit.width > 0.0F);
        const float y = roll.y + (roll.height * 0.5F);
        phone.drag({roll.x + roll.width + 12.0F, y}, {quit.x + quit.width + 60.0F, y}, 2);
    }
    // Written as it goes, and as a person would write it.
    for (int i = 0; i < 200 && !text_of(landing).contains("\"span\""); ++i) {
        phone.frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const std::string built = text_of(landing);
    CHECK(built.contains(R"("bind": "dice.count")") && built.contains(R"("bind": "dice.sides")") &&
          built.contains(R"("bind": "dice.result")") &&
          built.contains(R"("tap": "do dice.roll")") &&
          built.contains(R"("items": ["4", "6", "8", "20"])") && built.contains(R"("span": 2)"));
    CHECK(sq::data::parse_json(built).has_value());

    // ---- undo and redo ----------------------------------------------------------------------
    const std::string rows = phone.rows();
    int undone = 0;
    for (sq::gui::Button* undo = phone.the<sqide::EditorView>().button_of(Command::undo);
         undo->enabled(); ++undone) {
        phone.tap(*undo);
        CHECK(undone < 100);
        if (undone >= 100) {
            break;
        }
    }
    CHECK(phone.rows() == " Hello | Quit" || phone.rows() == "Hello | Quit");
    for (sq::gui::Button* redo = phone.the<sqide::EditorView>().button_of(Command::redo);
         redo->enabled();) {
        phone.tap(*redo);
    }
    CHECK(phone.rows() == rows);
    // Words typed are one step, not one a letter: the 23 edits above.
    CHECK(undone == 23);

    // ---- the commands, and their keys -------------------------------------------------------
    const auto undo_to = [&](const std::string& was) {
        for (int i = 0; i < 10 && phone.rows() != was; ++i) {
            phone.press(Command::undo);
        }
        CHECK(phone.rows() == was);
    };
    phone.choose("rows[0][1]");
    phone.press(Command::left);
    CHECK(phone.rows().contains("About Dice"));
    phone.press(Command::right);
    CHECK(phone.rows() == rows);
    phone.press(Command::down);
    CHECK(phone.rows() != rows);
    undo_to(rows);
    phone.choose("rows[1][0]");
    phone.press(Command::duplicate);
    CHECK(phone.rows().contains("How many How many"));
    undo_to(rows);
    phone.press(Command::wrap);
    phone.pick(1) /* a flow */;
    CHECK(phone.outline().bounds_of("rows[1][0].rows[0][0]").has_value());
    phone.press(Command::unwrap);
    CHECK(phone.rows() == rows);
    phone.choose("rows[1][0]");
    phone.press(Command::column);
    phone.pick(0) /* add one after it */;
    CHECK(phone.rows() != rows);
    undo_to(rows);
    phone.choose("rows[1][0]");
    phone.press(Command::column);
    phone.pick(1) /* delete it */;
    CHECK(!phone.rows().contains("How many"));
    undo_to(rows);
    phone.choose("rows[1][0]");
    phone.press(Command::remove);
    CHECK(!phone.rows().contains("How many"));
    phone.control("z");
    CHECK(phone.rows() == rows);
    phone.control("z", true);
    CHECK(!phone.rows().contains("How many"));
    phone.control("z");
    phone.choose("rows[1][0]");
    phone.key(sq::app::Key::right, {.alt = true});
    CHECK(phone.rows() != rows);
    phone.control("z");
    CHECK(phone.rows() == rows);
    // Tapped twice, its words take the keys; what is deleted gives them back.
    phone.choose("rows[1][0]");
    phone.tap(phone.place("rows[1][0]"));
    phone.type("How few");
    CHECK(phone.rows().contains("How few count"));
    phone.press(Command::remove);
    CHECK(!phone.rows().contains("How few"));
    phone.control("z");
    phone.control("z");
    CHECK(phone.rows() == rows);
    // A line is ended by a tap on the preview, which chooses what it is on.
    phone.choose("rows[1][0]");
    phone.fill_in("Words", "How few");
    {
        const Rectangle all = sq::gui::root_bounds(phone.view());
        const Rectangle dice = phone.view().bounds_of(0);
        phone.tap({all.x + dice.x, all.y + dice.y, dice.width, dice.height});
    }
    CHECK(phone.inspector().properties().front().value == "Dice");
    undo_to(rows);
    // A row, by its number: the commands act on all of it.
    phone.tap(phone.place("rows[1]", Kind::row));
    phone.press(Command::up);
    CHECK(phone.rows() != rows);
    undo_to(rows);
    // Held on the preview, then dragged: beside what the finger is on.
    {
        const Rectangle all = sq::gui::root_bounds(phone.view());
        const auto at = [&](std::size_t node) {
            const Rectangle r = phone.view().bounds_of(node);
            return std::pair{all.x + r.x + (r.width * 0.25F), all.y + r.y + (r.height * 0.5F)};
        };
        CHECK(phone.the<sqide::EditorView>().path_of(1) == "rows[0][1]");
        phone.drag(at(1), at(0), 45);
        CHECK(phone.rows().contains("About Dice"));
        undo_to(rows);
        // A finger that moves at once pans: nothing is moved by it.
        phone.drag(at(1), at(0), 1);
        CHECK(phone.rows() == rows);
        phone.view().set_camera({});
    }
    phone.choose("rows[1][0]");
    // A held tile's menu, and nothing done by opening it.
    {
        const auto [x, y] = phone.middle("rows[1][0]");
        phone.drag({x, y}, {x, y}, 60);
        CHECK(phone.ui().count() == 1 && phone.rows() == rows);
    }

    // ---- Back is one step -------------------------------------------------------------------
    phone.back();  // the menu
    CHECK(phone.ui().count() == 0 && phone.inspector().properties().size() > 3);
    phone.back();  // the widget, to its row
    phone.back();  // to the screen
    CHECK(phone.app.stage.depth() == depth &&
          !phone.the<sqide::EditorView>().button_of(Command::remove)->enabled());

    // ---- every entry Add has is one the build takes -----------------------------------------
    {
        std::vector<std::string> names;
        phone.press(Command::add);
        each<sq::gui::Button>(*phone.ui().top(),
                              [&](sq::gui::Button& b) { names.push_back(b.text()); });
        phone.back();
        CHECK(names.size() >= 14 && phone.ui().count() == 0);
        for (const std::string& name : names) {
            row(name);
            if (!phone.rows().starts_with(rows) || phone.rows() == rows) {
                std::fprintf(stderr, "%s was not added: %s\n", name.c_str(), phone.rows().c_str());
                ++failures;
            }
            undo_to(rows);
        }
    }

    // ---- what it refuses is said, and changes nothing ---------------------------------------
    phone.choose("rows[4][0]");
    phone.fill_in("Tap", "do dice.nothing");
    phone.key(sq::app::Key::enter);
    bool said = false;
    each<sq::gui::SelectableText>(phone.screen(), [&](sq::gui::SelectableText& t) {
        said = said || t.text().contains("dice.nothing");
    });
    CHECK(said && text_of(landing).contains("do dice.roll"));

    // ---- a frame with nothing new makes nothing ---------------------------------------------
    phone.choose("rows[3][0]");
    phone.frames(8);
    std::uint64_t made = 0;
    for (int i = 0; i < 10; ++i) {
        sq::dev::frame_begin();
        phone.window.frame(phone.app);
        made += sq::dev::frame_end().count;
    }
    CHECK(made == 0);

    // ---- an app with no screens yet, and one with a file that does not read -----------------
    const auto open = [&](const fs::path& dir) {
        while (phone.app.stage.depth() >= depth) {
            phone.back();
        }
        sqide::set_editor_workspace(dir.string());
        sqide::set_workspace_path(dir.string());
        sqide::go_editor(phone.app.stage);
        phone.frames(6);
        phone.remember_parts();
    };
    const fs::path empty = fresh("touch-empty");
    fs::create_directories(empty / "sq" / "build");
    open(empty);
    CHECK(phone.rows().empty());
    for (int c = 0; c <= static_cast<int>(Command::landing); ++c) {
        phone.the<sqide::EditorView>().run(static_cast<Command>(c));  // none ends the app
        phone.frames(2);
        while (phone.ui().count() > 0) {
            phone.back();
        }
    }
    phone.key(sq::app::Key::down);
    phone.key(sq::app::Key::delete_key);
    open(empty);  // the drawer it left open is closed again
    phone.press(Command::add);
    CHECK(phone.ui().count() == 1 &&
          dynamic_cast<sqide::NewLayoutSheet*>(phone.ui().top()) != nullptr);
    phone.back();

    const fs::path broken = fresh("touch-broken");
    write(broken / "sq" / "layouts" / "home.json", R"({"rows": [[{"type": "label")");
    write(broken / "sq" / "layouts" / "other.json", R"({"rows": [[{"type": "label", "text": "a"}]]})");
    open(broken);
    said = false;
    each<sq::gui::SelectableText>(phone.screen(), [&](sq::gui::SelectableText& t) {
        said = said || t.text().contains("home.json");
    });
    CHECK(said && phone.rows().contains("a"));

    if (failures != 0) {
        std::fprintf(stderr, "editor_touch_test: %d failed\n", failures);
        return 1;
    }
    std::printf("editor_touch_test: all passed\n");
    return 0;
}
