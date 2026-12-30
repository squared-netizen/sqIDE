// sqIDE: how the GUI editor shows what is the app's own (sqgui's
// docs/plans/gui-editor-on-the-go.md, D33 and D34): the app's look, and the
// widgets its C++ makes.
//
//   A custom node's C++ runs only in the app. The app takes its picture
//   (squared's Stage::picture_widgets; the Console's `widgets`), and here it
//   is drawn in its place, as big as it is there. One with no picture is a
//   box with its name, as big as widgets/NAME.json says.
//
// This file is sqIDE's own (sqterm has none of it).

export module sqide:own_widgets;

import sqterm;
import :palette;
import std;

export namespace sqide {

/// The open workspace's: its look and its widgets' pictures. UI thread.
class OwnWidgets final {
public:
    /// The one there is; its textures live with the drawing surface (`restore`).
    [[nodiscard]] static OwnWidgets& shared();

    /// What `palette` has of the app's, its pictures read again where a file
    /// is newer; the look `look` (a built-in one's id; empty: squared's own).
    void read(const std::string& workspace, const Palette& palette, const std::string& look);
    [[nodiscard]] const std::string& look() const noexcept { return look_; }
    /// The look's skin, made over `window`'s; the window's own when it cannot be.
    [[nodiscard]] const sq::gui::Skin& skin(const sq::gui::Skin& window);
    [[nodiscard]] sq::graphics::Color ground() const;

    /// The widget a custom node `name` is shown by; never null.
    [[nodiscard]] std::unique_ptr<sq::gui::Widget> make(std::string_view name) const;
    [[nodiscard]] bool has_picture(std::string_view name) const;
    /// How many of the app's widgets have no picture.
    [[nodiscard]] std::size_t without_picture() const;

    /// The drawing surface made again.
    void restore(sq::graphics::Context& graphics);

private:
    struct Own {
        sq::gui::Size size;
        std::unique_ptr<sq::graphics::Texture> picture;
        std::filesystem::file_time_type read;
    };
    std::string workspace_;
    std::string look_;
    std::unique_ptr<sq::gui::LookSkin> skin_;
    const sq::gui::Skin* over_ = nullptr;  ///< the window's skin `skin_` was made over
    std::map<std::string, Own, std::less<>> own_;
};

}  // namespace sqide
