// sqIDE: the open workspace's files, as Code's left drawer and the Files
// tab show them: squared's file widget, sq::FilesView (sqFiles), the same one
// every squared app's file dialog is (squared's docs/plans/search-and-files.md):
// a tree of cards, each with its type's icon, its name at the left and ls -l's
// line under it; a header that shows the folder of the top card and follows
// the scroll; squared's search bar over the workspace. A folder's card opens
// in place; a file's card tapped is chosen (its path and its type show, and
// its buttons: Open, Copy path, Rename, More…), tapped again it opens in
// Code. A chosen folder's buttons: New file, New folder, Import…, More…. More…
// opens squared's context menu (New file, New folder, Import…, Copy path,
// Rename, Delete), as holding the workspace's own button does. The card tapped
// stays where it was on the screen. Settings' "Compact file list" shows each
// card as its name alone until chosen.
//
// This file is sqIDE's own (sqterm has none of it).

export module sqide:file_tree;

import sqterm;
import :ui;
import :scroller;
import sq.dialogs;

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
    /// Settings' Compact file list, when the preferences change: the view made again.
    void follow_settings();
    /// squared's file widget for the workspace, the open folders kept.
    void make_view();
    /// A chosen card's button: `index` in its file's or folder's buttons.
    static void action(void* context, sq::FilesView& view, std::string_view path,
                       std::size_t index) noexcept;
    static void opened(void* context, sq::FilesView& view, std::string_view path) noexcept;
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
    /// What went wrong last, said in the search bar's quiet line (it keeps its room).
    void say(std::string said);

    sq::Stage& stage_;
    std::string root_;
    Open open_;
    Moved moved_;
    sq::gui::LinearLayout* column_ = nullptr;  ///< the workspace's button, then the view
    sq::FilesView* view_ = nullptr;
    sq::gui::SheetSlot sheets_;  ///< the name sheet, while open
    /// What the name sheet open does with the name.
    std::function<void(const std::string& name)> name_then_;
    sq::gui::ContextMenu* menu_ = nullptr;  ///< the context menu, while open
    std::string held_path_;                 ///< what the menu is for
    bool held_folder_ = false;
    float held_x_ = 0.0F;  ///< where it was held, in the tree's units
    float held_y_ = 0.0F;
    std::uint32_t chosen_ = sq::gui::ContextMenu::none;  ///< done in act
    bool compact_ = false;  ///< Settings' Compact file list
    std::uint64_t settings_generation_ = ~std::uint64_t{0};
    bool remake_ = false;             ///< the view made again at the next act
    std::string reveal_;              ///< shown and chosen once the view is read again
    std::uint64_t seen_changes_ = 0;  ///< an import's, from outside the tree
};

}  // namespace sqide
