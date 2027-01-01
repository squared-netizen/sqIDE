// sqIDE: the layout files the GUI editor has open: their text, their undo and
// redo, the edits made on them and what the build would say of each, in
// memory (sqgui's docs/plans/gui-editor.md, Sprints 1 and 2).
//
// This file is sqIDE's own (sqterm has none of it).
//
//   An edit is one of sqgui's commands (sqgui.structure), given the file's
//   text: the new text is compiled as the build compiles it (squared's
//   LayoutBook), and is the file's from then on, or the old one stays and
//   the reason is said. No program is started and no other file is read.
//   The file is written after, by the model's part (Editor, on its thread):
//   whole, under another name, then renamed into place. One changed
//   elsewhere since it was read (saved in Code) is never written over: it is
//   read again, one more step in its history, so that can be undone too.
//
// One desk for the process, kept while sqIDE runs: a screen made again (a
// turn, another look) or left and come back to finds the same files, undo
// and place. The UI thread's.

export module sqide:layout_desk;

import sqterm;
import std;
import sqgui.history;
import sqgui.structure;

export namespace sqide {

/// A text's mark: whether a file is still what was last read or written.
[[nodiscard]] std::uint64_t text_mark(std::string_view text) noexcept;

/// A file to write: its new text, and the mark of what it should hold now.
struct LayoutSave {
    std::string path;
    std::uint64_t base = 0;
    std::string text;
    /// Its steps, and the file they are kept in; none when they are not kept.
    std::string undo = {};
    std::string undo_path = {};
};

/// The files waiting to be written, as the model's part keeps them. A file
/// put in again before it was written is written once.
class LayoutSaves final {
public:
    void put(LayoutSave save);
    [[nodiscard]] std::optional<LayoutSave> take();

private:
    std::vector<LayoutSave> waiting_;
};

/// How a save went.
struct LayoutSaved {
    enum class How : std::uint8_t {
        written,
        changed,  ///< the file is not what it was: left as it is
        failed,   ///< `why`
    };
    How how = How::failed;
    std::string why;
};
/// One written, or not: what the desk is told.
struct LayoutWritten {
    std::string path;
    LayoutSaved saved;
    std::uint64_t mark = 0;  ///< the text's
};
/// `save` written, unless its file holds something else than `base`, than
/// `last` (what was last written there) or than the text itself.
[[nodiscard]] LayoutSaved write_layout(const LayoutSave& save, std::optional<std::uint64_t> last);

class LayoutDesk final {
public:
    /// The desk on `workspace`: the one there is, or a new one when it was on
    /// another. Its files read again (`read`).
    static LayoutDesk& on(const std::string& workspace);

    explicit LayoutDesk(std::string workspace) : workspace_(std::move(workspace)) {}

    [[nodiscard]] const std::string& workspace() const noexcept { return workspace_; }

    /// Every file read again. One with edits not written yet keeps them; one
    /// changed elsewhere is as it is now, a step in its history.
    void read();
    [[nodiscard]] sq::gui::LayoutBook& book() noexcept { return book_; }
    [[nodiscard]] const sq::gui::LayoutBook& book() const noexcept { return book_; }

    /// File `i`'s text.
    [[nodiscard]] const std::string& text(std::size_t i) { return document(i).text; }

    /// An edit of file `i`: made, or why not (the command's reason, or the
    /// first thing the build would say). `run`: edits with the same one,
    /// made one after another, are one step (a word's letters).
    [[nodiscard]] std::expected<sqgui::Change, std::string> apply(std::size_t i,
                                                                  sqgui::Changed made,
                                                                  std::string_view selected,
                                                                  std::string_view run = {});
    [[nodiscard]] std::optional<sqgui::History::Turn> undo(std::size_t i);
    [[nodiscard]] std::optional<sqgui::History::Turn> redo(std::size_t i);
    /// The next edit of file `i` (if there is one) is a step of its own.
    void end_run(std::size_t i) {
        if (i < book_.size()) {
            document(i).history.end_run();
        }
    }
    [[nodiscard]] const sqgui::History& history(std::size_t i) { return document(i).history; }

    /// The edits not written yet, for the model's part (ed.save): each given once.
    [[nodiscard]] std::vector<LayoutSave> save();
    /// A save's answer: `mark`, the text's. What to say, when it is news; the
    /// file whose text is another now, when it is (changed elsewhere).
    struct News {
        std::string said;
        bool bad = false;
        std::optional<std::size_t> reread;
    };
    [[nodiscard]] News saved(std::string_view path, LayoutSaved::How how, std::string_view why,
                             std::uint64_t mark);

    /// Whether undo is kept for sqIDE's next start (a setting): each file's
    /// steps in the workspace's build/.undo/, beside nvim's socket, written
    /// with the layout and read when it is opened, if it is the text they
    /// were for.
    void keep_undo(bool keep) noexcept { keep_undo_ = keep; }

    /// Where the screen was: the file open, what was selected in it.
    std::string open_name;
    std::string selected;

    /// Where file `i` is.
    [[nodiscard]] std::string path_of(std::size_t i) const;

private:
    struct Document {
        std::string name;
        std::string text;
        std::uint64_t disk = 0;           ///< what the file held when last known
        std::vector<std::uint64_t> sent;  ///< what has been given to be written since
        bool waiting = false;             ///< edited since the last save()
        sqgui::History history;
    };
    [[nodiscard]] Document& document(std::size_t i);
    [[nodiscard]] Document* named(std::string_view name) noexcept;
    /// `d`'s text set to what the file holds, a step in its history.
    void take_outside(Document& d, std::string text);
    /// `text` shown as file `i` in the book; why not when the build refuses it.
    [[nodiscard]] std::optional<std::string> refused(std::size_t i, std::string_view text);

    [[nodiscard]] std::string undo_path_of(std::string_view name) const;

    std::string workspace_;
    bool keep_undo_ = false;
    sq::gui::LayoutBook book_;
    /// The files opened since sqIDE started: held, so a reference stays.
    std::vector<std::unique_ptr<Document>> documents_;
};

}  // namespace sqide
