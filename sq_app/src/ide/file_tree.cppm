// sqIDE: the open workspace's files, as Code's left drawer and the Files
// tab show them: squared's file widget, sq::FilesView (sqFiles), the same one
// every squared app's file dialog is (squared's docs/programmer/dialogs.md),
// with its own acts: a card held, or its More…, has New file, New folder,
// Import, Copy path, Rename and Delete; the header's More… has them for the
// workspace. New file is squared's dialog, with sqIDE's kinds (`file_kinds`).
// Settings' "Compact file list" shows each card as its name alone until
// chosen.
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
    /// Settings' Compact file list, when the preferences change: the view made again.
    void follow_settings();
    /// squared's file widget for the workspace, the open folders kept.
    void make_view();
    static void opened(void* context, sq::FilesView& view, std::string_view path) noexcept;
    static void moved(void* context, sq::FilesView& view, std::string_view from,
                      std::string_view to) noexcept;

    sq::Stage& stage_;
    std::string root_;
    Open open_;
    Moved moved_;
    sq::FilesView* view_ = nullptr;
    bool compact_ = false;  ///< Settings' Compact file list
    std::uint64_t settings_generation_ = ~std::uint64_t{0};
    bool remake_ = false;  ///< the view made again at the next act
};

/// What New offers in a workspace, besides Any file and Folder: C++ in
/// squared's style, Lua, Markdown.
[[nodiscard]] std::vector<sq::FileKind> file_kinds();

/// New, in squared's file dialog, from a button that is no file tree's (the +
/// after Code's tabs): in `folder`; `open` told of the file made.
void ask_new_file(sq::Stage& stage, std::string_view folder, FileTree::Open open);

}  // namespace sqide
