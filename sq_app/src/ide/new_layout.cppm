// sqIDE: the GUI editor's New sheet, of squared's own widgets: a layout's
// name, its kind (a screen, pushed; a pane, opened over one) and its first
// shape (empty, a list, a form; a pane's sheet at the bottom or confirm, a
// question with No and Yes). Make hands them back
// for `sqgui new`; Cancel or a tap outside leaves it.
//
// Shown as a popup at the top of the editor, as the properties sheet is:
// the soft keyboard covers the bottom.
//
// This file is sqIDE's own (sqterm has none of it).

module;

#include "../sqterm.hpp"

export module sqide:new_layout;

import std;

export namespace sqide {

class NewLayoutSheet final : public sq::gui::Widget {
public:
    /// What Make and Cancel do: `context` is the editor.
    struct Hooks {
        void* context = nullptr;
        /// The name typed, "screen" or "pane", and "empty", "list", "form",
        /// "sheet" or "confirm".
        void (*make)(void* context, std::string name, std::string_view kind,
                     std::string_view shape) = nullptr;
        void (*cancel)(void* context) = nullptr;
    };

    NewLayoutSheet(Hooks hooks, sq::gui::Size size);
    ~NewLayoutSheet() override;

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x,
               float y) const override;
    /// A tap between its controls stays on it.
    bool pointer_event(const sq::gui::PointerEvent& /*event*/) override { return true; }

    /// The name field, to be focused when it opens (the keyboard comes up).
    [[nodiscard]] sq::gui::TextField& name_field() noexcept { return *name_; }

private:
    void make();

    Hooks hooks_;
    sq::gui::Size size_;
    sq::gui::Table* body_ = nullptr;
    sq::gui::TextField* name_ = nullptr;
    std::unique_ptr<sq::gui::ButtonGroup> kinds_;
    std::unique_ptr<sq::gui::ButtonGroup> shapes_;
    std::vector<sq::gui::ToggleButton*> kind_buttons_;
    std::vector<sq::gui::ToggleButton*> shape_buttons_;
};

/// A name typed for one thing (Rename): its title, the field (filled with
/// what it is now), Cancel and the action's button. A popup at the top, as
/// the New sheet.
class NameSheet final : public sq::gui::Widget {
public:
    struct Hooks {
        void* context = nullptr;
        void (*done)(void* context, std::string name) = nullptr;
        void (*cancel)(void* context) = nullptr;
    };

    NameSheet(std::string title, std::string now, std::string action, Hooks hooks,
              sq::gui::Size size);

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x,
               float y) const override;
    bool pointer_event(const sq::gui::PointerEvent& /*event*/) override { return true; }

private:
    Hooks hooks_;
    sq::gui::Size size_;
    sq::gui::Table* body_ = nullptr;
    sq::gui::TextField* name_ = nullptr;
};

}  // namespace sqide
