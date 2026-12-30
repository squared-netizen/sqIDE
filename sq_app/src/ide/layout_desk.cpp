// sqIDE: the layout files the GUI editor has open (layout_desk.cppm says what
// is here).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import std;
import sqgui.history;
import sqgui.structure;

namespace sqide {

namespace fs = std::filesystem;

namespace {

[[nodiscard]] std::optional<std::string> file_text(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    return std::string{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

}  // namespace

std::uint64_t text_mark(std::string_view text) noexcept {
    std::uint64_t mark = 14695981039346656037ULL;
    for (const char c : text) {
        mark ^= static_cast<unsigned char>(c);
        mark *= 1099511628211ULL;
    }
    return mark;
}

// ---- to the model's thread ----------------------------------------------------------------------

LayoutSaves& layout_saves() noexcept {
    static LayoutSaves saves;
    return saves;
}

void LayoutSaves::put(LayoutSave save) {
    const std::scoped_lock held(lock_);
    for (LayoutSave& waiting : waiting_) {
        if (waiting.path == save.path) {
            waiting.text = std::move(save.text);  // its base stays: what the file holds now
            waiting.undo = std::move(save.undo);
            waiting.undo_path = std::move(save.undo_path);
            return;
        }
    }
    waiting_.push_back(std::move(save));
}

std::optional<LayoutSave> LayoutSaves::take() {
    const std::scoped_lock held(lock_);
    if (waiting_.empty()) {
        return std::nullopt;
    }
    LayoutSave first = std::move(waiting_.front());
    waiting_.erase(waiting_.begin());
    return first;
}

namespace {

LayoutSaved write_text(const LayoutSave& save, std::optional<std::uint64_t> last) {
    using How = LayoutSaved::How;
    std::error_code error;
    // A link's own file, so the link stays.
    fs::path to = fs::weakly_canonical(save.path, error);
    if (error) {
        to = save.path;
    }
    const std::optional<std::string> now = file_text(to);
    if (!now) {
        return {How::changed, "it is gone"};
    }
    const std::uint64_t held = text_mark(*now);
    if (*now == save.text) {
        return {How::written, {}};
    }
    if (held != save.base && held != last) {
        return {How::changed, {}};
    }
    fs::path beside = to;
    beside += ".sqide~";
    {
        std::ofstream out(beside, std::ios::binary | std::ios::trunc);
        out.write(save.text.data(), static_cast<std::streamsize>(save.text.size()));
        out.close();
        if (!out) {
            fs::remove(beside, error);
            return {How::failed, "no room, or the folder cannot be written"};
        }
    }
    if (const fs::file_status was = fs::status(to, error); !error) {
        fs::permissions(beside, was.permissions(), error);
    }
    fs::rename(beside, to, error);
    if (error) {
        const std::string why = error.message();
        fs::remove(beside, error);
        return {How::failed, why};
    }
    return {How::written, {}};
}

}  // namespace

LayoutSaved write_layout(const LayoutSave& save, std::optional<std::uint64_t> last) {
    LayoutSaved how = write_text(save, last);
    if (how.how == LayoutSaved::How::written && !save.undo_path.empty()) {
        // Its steps beside it. One cut short is no text's, and is not read.
        std::error_code error;
        fs::create_directories(fs::path(save.undo_path).parent_path(), error);
        std::ofstream out(save.undo_path, std::ios::binary | std::ios::trunc);
        out.write(save.undo.data(), static_cast<std::streamsize>(save.undo.size()));
    }
    return how;
}

// ---- the desk -----------------------------------------------------------------------------------

LayoutDesk& LayoutDesk::on(const std::string& workspace) {
    static std::unique_ptr<LayoutDesk> desk;
    if (desk == nullptr || desk->workspace() != workspace) {
        desk = std::make_unique<LayoutDesk>(workspace);
    }
    desk->read();
    return *desk;
}

std::string LayoutDesk::path_of(std::size_t i) const {
    return (book_.place().layouts / (book_.name(i) + ".json")).string();
}

LayoutDesk::Document* LayoutDesk::named(std::string_view name) noexcept {
    for (const std::unique_ptr<Document>& d : documents_) {
        if (d->name == name) {
            return d.get();
        }
    }
    return nullptr;
}

std::string LayoutDesk::undo_path_of(std::string_view name) const {
    return (fs::path(workspace_) / "build" / ".undo" / (std::string(name) + ".undo")).string();
}

LayoutDesk::Document& LayoutDesk::document(std::size_t i) {
    if (Document* found = named(book_.name(i))) {
        return *found;
    }
    auto made = std::make_unique<Document>();
    made->name = book_.name(i);
    made->text = file_text(path_of(i)).value_or("");
    made->disk = text_mark(made->text);
    if (keep_undo_) {
        if (const auto kept = file_text(undo_path_of(made->name))) {
            static_cast<void>(made->history.restored(*kept, made->text));
        }
    }
    documents_.push_back(std::move(made));
    return *documents_.back();
}

void LayoutDesk::take_outside(Document& d, std::string text) {
    d.history.record(d.text, text, "Changed outside the editor");
    d.history.end_run();
    d.text = std::move(text);
    d.disk = text_mark(d.text);
    d.sent.clear();
    d.waiting = false;
}

void LayoutDesk::read() {
    book_.read(sq::gui::LayoutBook::place_of(workspace_));
    for (const std::unique_ptr<Document>& d : documents_) {
        const std::optional<std::size_t> i = book_.index_of(d->name);
        std::optional<std::string> now = i ? file_text(path_of(*i)) : std::nullopt;
        if (!now) {
            continue;  // renamed or gone: kept, for one of that name again
        }
        if (*now == d->text) {
            d->disk = text_mark(*now);
            d->sent.clear();
            d->waiting = false;
            continue;
        }
        const std::uint64_t mark = text_mark(*now);
        if ((d->waiting || !d->sent.empty()) &&
            (mark == d->disk || std::ranges::contains(d->sent, mark))) {
            static_cast<void>(book_.replace(*i, d->text));  // ours, still on its way
            continue;
        }
        take_outside(*d, std::move(*now));
    }
}

std::optional<std::string> LayoutDesk::refused(std::size_t i, std::string_view text) {
    if (book_.replace(i, text) && book_.compile(i)) {
        return std::nullopt;
    }
    // Reading's problems are there before the edit: the first after them.
    const auto& problems = book_.problems();
    const std::size_t before = book_.read_problems().size();
    if (before >= problems.size()) {
        return "the build would refuse it";
    }
    // Its place without the file's name: the file is the one shown.
    std::string where = problems[before].where;
    if (const std::string file = book_.name(i) + ".json"; where.starts_with(file)) {
        where.erase(0, file.size());
        while (!where.empty() && (where.front() == ':' || where.front() == ' ')) {
            where.erase(0, 1);
        }
    }
    return (where.empty() ? "" : where + ": ") + problems[before].what;
}

std::expected<sqgui::Change, std::string> LayoutDesk::apply(std::size_t i, sqgui::Changed made,
                                                            std::string_view selected,
                                                            std::string_view run) {
    if (!made) {
        return std::unexpected(std::move(made.error()));
    }
    Document& d = document(i);
    if (made->text == d.text) {
        return std::move(*made);
    }
    if (std::optional<std::string> why = refused(i, made->text)) {
        static_cast<void>(book_.replace(i, d.text));
        return std::unexpected(std::move(*why));
    }
    d.history.record(d.text, made->text, made->did, selected, made->select, run);
    d.text = made->text;
    d.waiting = true;
    return std::move(*made);
}

std::optional<sqgui::History::Turn> LayoutDesk::undo(std::size_t i) {
    Document& d = document(i);
    auto turn = d.history.undo(d.text);
    if (turn) {
        // Not refused when the build would: it is what the file was.
        static_cast<void>(book_.replace(i, turn->text));
        d.text = turn->text;
        d.waiting = true;
    }
    return turn;
}

std::optional<sqgui::History::Turn> LayoutDesk::redo(std::size_t i) {
    Document& d = document(i);
    auto turn = d.history.redo(d.text);
    if (turn) {
        static_cast<void>(book_.replace(i, turn->text));
        d.text = turn->text;
        d.waiting = true;
    }
    return turn;
}

bool LayoutDesk::save() {
    bool any = false;
    for (const std::unique_ptr<Document>& d : documents_) {
        const std::optional<std::size_t> i = book_.index_of(d->name);
        if (!d->waiting || !i) {
            continue;
        }
        d->waiting = false;
        d->sent.push_back(text_mark(d->text));
        LayoutSave one{path_of(*i), d->disk, d->text};
        if (keep_undo_) {
            one.undo = d->history.saved(d->text);
            one.undo_path = undo_path_of(d->name);
        }
        layout_saves().put(std::move(one));
        any = true;
    }
    return any;
}

LayoutDesk::News LayoutDesk::saved(std::string_view path, LayoutSaved::How how,
                                   std::string_view why, std::uint64_t mark) {
    const std::string name = fs::path(path).stem().string();
    Document* d = named(name);
    const std::optional<std::size_t> i = book_.index_of(name);
    if (d == nullptr || !i || path != path_of(*i)) {
        return {};
    }
    switch (how) {
        case LayoutSaved::How::written: {
            d->disk = mark;
            const auto upto = std::ranges::find(d->sent, mark);
            d->sent.erase(d->sent.begin(), upto == d->sent.end() ? upto : upto + 1);
            return {};
        }
        case LayoutSaved::How::changed: {
            std::optional<std::string> now = file_text(path);
            if (!now) {
                d->waiting = true;
                return {name + ".json is gone: not saved", true, {}};
            }
            take_outside(*d, std::move(*now));
            static_cast<void>(book_.replace(*i, d->text));
            return {
                name + ".json was changed elsewhere: shown as it is now. Undo brings yours back",
                true, i};
        }
        case LayoutSaved::How::failed:
            d->sent.clear();
            d->waiting = true;  // tried again with the next edit
            return {name + ".json was not saved: " + std::string(why), true, {}};
    }
    return {};
}

}  // namespace sqide
