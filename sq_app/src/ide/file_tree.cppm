// sqIDE: the open workspace's files, as Code's left drawer shows them: a
// tree of cards (nvim-tree's, as cards), a folder's opened with a tap (kept
// open for the process), each with its type's icon, its name top left and
// ls -l's line under it (permissions, size, when it changed). A file's card
// tapped grows its buttons (Open, Copy path, Rename, more), and tapped again
// opens the file in Code. The i at a card's top right shows what the file
// is: its full path, its type from its first bytes (squared's sniff, read
// only then), its magic number and its extension. Settings' "Compact file
// list" shows each card as its name alone until tapped. Held, a card opens
// squared's context menu where the finger is: New file, New folder,
// Import… (a file from anywhere the app may read, copied in), Copy path,
// Rename and Delete. A tap away closes it.
//
// What the reference's file tree does (the Code screen's reference), in a
// drawer: left is where, right is what.
//
// This file is sqIDE's own (sqterm has none of it).

export module sqide:file_tree;

import sqterm;
import :ui;
import :scroller;

export namespace sqide {

/// Files' cards as their names alone until tapped (off: each with its ls -l line).
inline constexpr auto code_files_compact =
    sq::SettingEntry::toggle("code.files_compact", "Compact file list (names alone)", false);

/// A button that, held still for half a second, does `held` instead of its
/// tap: told where the finger is, in the root's units (the screen's), for a
/// context menu to open there.
template <typename Base>
class Held final : public Base {
public:
    using Action = std::function<void(float root_x, float root_y)>;

    template <typename... Args>
    explicit Held(Action held, Args&&... args)
        : Base(std::forward<Args>(args)...), held_(std::move(held)) {}

    bool pointer_event(const sq::gui::PointerEvent& event) override {
        switch (event.action) {
            case sq::gui::PointerAction::down:
                down_ = true;
                fired_ = false;
                held_for_ = 0.0;
                x_ = event.x;
                y_ = event.y;
                break;
            case sq::gui::PointerAction::move:
                if (std::abs(event.x - x_) > slop || std::abs(event.y - y_) > slop) {
                    down_ = false;
                }
                break;
            case sq::gui::PointerAction::up:
                down_ = false;
                if (fired_) {
                    // Held: not a tap as well.
                    sq::gui::PointerEvent cancel = event;
                    cancel.action = sq::gui::PointerAction::cancel;
                    static_cast<void>(Base::pointer_event(cancel));
                    return true;
                }
                break;
            case sq::gui::PointerAction::cancel:
                down_ = false;
                break;
        }
        return Base::pointer_event(event);
    }

    void act(double delta_seconds) override {
        Base::act(delta_seconds);
        if (down_ && !fired_) {
            held_for_ += delta_seconds;
            if (held_for_ >= hold_seconds) {
                fired_ = true;
                if (held_) {
                    const sq::gui::Rectangle at = sq::gui::root_bounds(*this);
                    held_(at.x + x_, at.y + y_);
                }
            } else {
                // Held still, nothing moves: a frame when it is a long press.
                this->request_frame_in(hold_seconds - held_for_);
            }
        }
    }

private:
    static constexpr double hold_seconds = 0.5;
    static constexpr float slop = 12.0F;
    Action held_;
    double held_for_ = 0.0;
    float x_ = 0.0F;
    float y_ = 0.0F;
    bool down_ = false;
    bool fired_ = false;
};

/// The tree of `root`'s files.
class FileTree final : public sq::gui::Widget {
public:
    /// A file tapped: its path.
    using Open = std::function<void(const std::string& path)>;
    /// A file or folder renamed or deleted: its old path, and its new (empty: deleted).
    using Moved = std::function<void(const std::string& from, const std::string& to)>;

    FileTree(sq::Stage& stage, std::string root, Open open, Moved moved);
    ~FileTree() override;
    FileTree(const FileTree&) = delete;
    FileTree& operator=(const FileTree&) = delete;
    FileTree(FileTree&&) = delete;
    FileTree& operator=(FileTree&&) = delete;

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void act(double delta_seconds) override;

private:
    /// What the context menu offers.
    enum Choice : std::uint32_t {
        new_file,
        new_folder,
        import_file,
        copy_path,
        rename_it,
        delete_it,  ///< asks first: another menu, Delete alone
        delete_now  ///< Delete, as that menu asks
    };
    /// The rows made again from the folders (in act: never from inside a row's tap).
    void fill();
    void add_rows(sq::gui::Table& rows, const std::string& folder, int depth);
    /// `entry`'s card: its name (`open`: a folder opened), its line, its i,
    /// and its buttons when it is the file tapped.
    [[nodiscard]] std::unique_ptr<sq::gui::Widget> card(
        const std::filesystem::directory_entry& entry, bool folder, bool open);
    /// A small button, its icon alone, that does `tap`.
    [[nodiscard]] std::unique_ptr<sq::gui::Button> small(std::string_view icon,
                                                         std::function<void()> tap);
    /// Settings' Compact file list, when the preferences change: the cards made again.
    void follow_settings();
    /// What to do with `path`: held at (`root_x`, `root_y`), the menu opened there.
    void ask(const std::string& path, bool folder, float root_x, float root_y);
    /// `menu` opened where the row was held.
    void open_menu(std::unique_ptr<sq::gui::ContextMenu> menu);
    /// A menu item chosen: kept, and done in act (what it opens, a sheet or
    /// another menu, would close with the menu if opened during its tap).
    static void chosen(void* context, std::uint32_t id);
    /// The item chosen, done for `held_path_`.
    void choose(std::uint32_t id);
    /// A name for something new in, or for, `path`: `then` with it.
    void ask_name(std::string title, std::string start,
                  std::function<void(const std::string& name)> then);
    /// The name sheet's OK (or Enter): `name_then_` with a name that is one.
    static void named(void* context, sq::gui::Sheet& sheet, std::uint32_t id);

    sq::Stage& stage_;
    std::string root_;
    Open open_;
    Moved moved_;
    Scroller* scroller_ = nullptr;
    sq::gui::SheetSlot sheets_;  ///< the name sheet, while open
    /// What the name sheet open does with the name.
    std::function<void(const std::string& name)> name_then_;
    sq::gui::ContextMenu* menu_ = nullptr;  ///< the context menu, while open
    std::string held_path_;                 ///< what the menu is for
    bool held_folder_ = false;
    float held_x_ = 0.0F;  ///< where it was held, in the tree's units
    float held_y_ = 0.0F;
    std::uint32_t chosen_ = sq::gui::ContextMenu::none;  ///< done in act
    std::string expanded_;  ///< the file tapped: its card shows its buttons
    std::string info_;      ///< whose i is open: its card shows what it is
    bool compact_ = false;  ///< Settings' Compact file list
    std::uint64_t settings_generation_ = ~std::uint64_t{0};
    bool dirty_ = true;
    std::uint64_t seen_changes_ = 0;  ///< an import's, from outside the tree
    std::string said_;                ///< what went wrong last, shown atop the tree
};

}  // namespace sqide
