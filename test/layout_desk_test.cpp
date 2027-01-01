// The GUI editor's files in memory (layout_desk.cppm): an edit shows with no
// program started and no other file read, a refused one changes nothing,
// undo and redo go back and forward, the file is written whole, and one
// changed elsewhere is never written over.

#include <stdio.h>

import sqide;
import sqgui.structure;
import sqgui.history;

import std;

namespace {

int failures = 0;

#define CHECK(...)                                                                        \
    do {                                                                                  \
        if (!(__VA_ARGS__)) {                                                             \
            std::fprintf(stderr, "layout_desk_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (false)

namespace fs = std::filesystem;
using How = sqide::LayoutSaved::How;

fs::path fresh(std::string_view name) {
    const fs::path dir = fs::temp_directory_path() / "sqide-test" / name;
    std::error_code error;
    fs::remove_all(dir, error);
    fs::create_directories(dir);
    return dir;
}

void write(const fs::path& file, std::string_view text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/// The files given to be written, and not yet.
sqide::LayoutSaves waiting;

/// The desk's edits given to the model's part: whether there were.
bool give(sqide::LayoutDesk& desk) {
    std::vector<sqide::LayoutSave> given = desk.save();
    const bool any = !given.empty();
    for (sqide::LayoutSave& one : given) {
        waiting.put(std::move(one));
    }
    return any;
}

/// The model's part, as it is on the phone: every waiting file written, each answered.
std::vector<sqide::LayoutDesk::News> deliver(sqide::LayoutDesk& desk,
                                             std::map<std::string, std::uint64_t>& written) {
    std::vector<sqide::LayoutDesk::News> news;
    while (const auto one = waiting.take()) {
        const auto last = written.find(one->path);
        const auto how = sqide::write_layout(
            *one, last != written.end() ? std::optional(last->second) : std::nullopt);
        const std::uint64_t mark = sqide::text_mark(one->text);
        if (how.how == How::written) {
            written[one->path] = mark;
        }
        news.push_back(desk.saved(one->path, how.how, how.why, mark));
    }
    return news;
}

constexpr std::string_view home =
    "{\n  \"rows\": [\n    [{\"type\": \"label\", \"text\": \"Hello\"}],\n"
    "    [{\"type\": \"button\", \"text\": \"Quit\", \"tap\": \"quit\"}]\n  ]\n}\n";

}  // namespace

int main() {
    const fs::path app = fresh("desk-app");
    const fs::path file = app / "sq" / "layouts" / "home.json";
    write(file, home);
    write(app / "sq" / "layouts" / "other.json", R"({"rows": [[{"type": "space"}]]})");
    std::map<std::string, std::uint64_t> written;

    sqide::LayoutDesk& desk = sqide::LayoutDesk::on(app.string());
    const std::size_t i = desk.book().index_of("home").value();
    CHECK(desk.text(i) == home);

    // An edit: in the text and in the book, before anything is written.
    auto made = desk.apply(i, sqgui::duplicate(desk.text(i), "rows[1][0]"), "rows[1][0]");
    CHECK(made && made->select == "rows[1][1]");
    CHECK(desk.book().compile(i)->nodes().size() == 3);
    CHECK(read(file) == home);
    CHECK(give(desk));
    CHECK(!give(desk));  // given once
    for (const auto& n : deliver(desk, written)) {
        CHECK(n.said.empty());
    }
    CHECK(read(file) == desk.text(i));
    CHECK(!fs::exists(file.string() + ".sqide~"));

    // Refused by the build: nothing changes, and it says why.
    const std::string kept = desk.text(i);
    made = desk.apply(i, sqgui::set_key(kept, "rows[1][0]", "tap", "\"do no.such\""), "");
    CHECK(!made && made.error().contains("no.such"));
    CHECK(desk.text(i) == kept && desk.book().compile(i).has_value());
    CHECK(!give(desk));

    // Undo and redo, each saved; letters typed in one run are one step.
    CHECK(desk.undo(i).has_value() && desk.text(i) == home);
    CHECK(!desk.undo(i).has_value());
    CHECK(desk.redo(i).has_value() && desk.text(i) == kept);
    for (const std::string_view w : {"\"H\"", "\"Hi\"", "\"Hi!\""}) {
        CHECK(desk.apply(i, sqgui::set_key(desk.text(i), "rows[0][0]", "text", w), "", "text"));
    }
    CHECK(desk.undo(i).has_value() && desk.text(i) == kept);
    CHECK(desk.redo(i).has_value());

    // Two edits given before the first is written: one write, the last text.
    CHECK(give(desk));
    CHECK(desk.apply(i, sqgui::nudge(desk.text(i), "rows[1][1]", sqgui::Direction::down), ""));
    CHECK(give(desk));
    CHECK(deliver(desk, written).size() == 1);
    CHECK(read(file) == desk.text(i));

    // Read again with an edit still on its way: the edit stays.
    CHECK(desk.apply(i, sqgui::remove_at(desk.text(i), "rows[0][0]"), ""));
    const std::string mine = desk.text(i);
    desk.read();
    CHECK(desk.text(i) == mine);
    CHECK(give(desk));
    desk.read();
    CHECK(desk.text(i) == mine && desk.book().compile(i)->nodes().size() == 2);
    static_cast<void>(deliver(desk, written));
    CHECK(read(file) == mine);

    // Changed elsewhere before a write: left as it is, shown, and undone.
    const std::string theirs = R"({"rows": [[{"type": "label", "text": "Theirs"}]]})";
    write(file, theirs);
    CHECK(desk.apply(i, sqgui::duplicate(desk.text(i), "rows[0][0]"), ""));
    const std::string over = desk.text(i);
    CHECK(give(desk));
    const auto news = deliver(desk, written);
    CHECK(news.size() == 1 && news[0].bad && news[0].reread == i);
    CHECK(read(file) == theirs && desk.text(i) == theirs);
    CHECK(desk.undo(i).has_value() && desk.text(i) == over);
    CHECK(give(desk));
    static_cast<void>(deliver(desk, written));
    CHECK(read(file) == over);

    // Changed elsewhere while the editor was away: the same, on reading.
    write(file, theirs);
    desk.read();
    CHECK(desk.text(i) == theirs && desk.history(i).undoes() > 0);

    // The same desk when the screen is made again.
    CHECK(&sqide::LayoutDesk::on(app.string()) == &desk);

    // How long an edit takes, compiled as the build does.
    std::string big = "{\"rows\": [";
    for (int r = 0; r < 60; ++r) {
        big += std::format(R"({}[{{"type": "label", "text": "Row {}"}}, {{"type": "button", "text": "B"}}])",
                           r > 0 ? ",\n" : "", r);
    }
    big += "]}";
    write(file, big);
    desk.read();
    const auto begin = std::chrono::steady_clock::now();
    constexpr int rounds = 50;
    for (int k = 0; k < rounds; ++k) {
        CHECK(desk.apply(i, sqgui::nudge(desk.text(i), "rows[30]",
                                         k % 2 == 0 ? sqgui::Direction::up : sqgui::Direction::down),
                         ""));
        if (k % 2 == 0) {
            CHECK(desk.undo(i).has_value() && desk.redo(i).has_value());
        }
    }
    const double each =
        std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - begin)
            .count() / rounds;
    std::printf("layout_desk_test: an edit of 120 widgets takes %.0f us\n", each);
    CHECK(each < 16000.0);

    // Kept for the next start, when it is asked for: another desk, as another
    // run of the app has, takes back what this one did; not for another text.
    const fs::path steps = app / "build" / ".undo" / "other.undo";
    const std::size_t other = desk.book().index_of("other").value();
    const std::string first = desk.text(other);
    CHECK(desk.apply(other, sqgui::duplicate(first, "rows[0][0]"), "").has_value() && give(desk));
    static_cast<void>(deliver(desk, written));
    CHECK(!fs::exists(steps));
    desk.keep_undo(true);
    CHECK(desk.apply(other, sqgui::duplicate(desk.text(other), "rows[0][0]"), "").has_value() &&
          give(desk));
    static_cast<void>(deliver(desk, written));
    CHECK(fs::exists(steps));
    {
        sqide::LayoutDesk later(app.string());
        later.keep_undo(true);
        later.read();
        CHECK(later.text(other) == desk.text(other));
        CHECK(later.undo(other).has_value() && later.undo(other).has_value());
        CHECK(later.text(other) == first && !later.undo(other).has_value());
    }
    write(app / "sq" / "layouts" / "other.json", R"({"rows": [[{"type": "separator"}]]})");
    {
        sqide::LayoutDesk later(app.string());
        later.keep_undo(true);
        later.read();
        CHECK(later.history(other).undoes() == 0);
    }

    if (failures != 0) {
        std::fprintf(stderr, "layout_desk_test: %d failed\n", failures);
        return 1;
    }
    std::printf("layout_desk_test: all passed\n");
    return 0;
}
