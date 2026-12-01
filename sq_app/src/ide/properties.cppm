// sqIDE: the GUI editor's properties sheet, of squared's own widgets: each of
// the selected widget's keys a row, with the control that suits it.
//
//   pad, span, min, max, step   a NumberField (stepped, dragged, typed)
//   grow, fill, align           a Choice of what they can be
//   icon                        a button that opens the icon picker
//   anything else               a TextField, and beside one that has them, a
//                               Choice of suggestions (bind's addresses,
//                               tap's screens and telegrams, ...)
//
// Shown as a popup at the top of the editor (the soft keyboard covers the
// bottom); Save hands the values back, Cancel or a tap outside leaves them.
//
// This file is sqIDE's own (sqterm has none of it).

module;

#include "../sqterm.hpp"

export module sqide:properties;

import std;

export namespace sqide {

/// One of the properties: its key in the file, what it was, what it is now.
/// A cell's (pad, span, grow, fill, align) is read and written as words.
struct PropertyField {
    std::string key;
    std::string value;
    std::string was;
    bool cell = false;
};

class PropertiesSheet final : public sq::gui::Widget {
public:
    /// What the editor gives: what is done on Save and on Cancel, the
    /// suggestions for a key, and the icon picker for an icon field.
    struct Hooks {
        void* context = nullptr;
        void (*save)(void* context, const std::vector<PropertyField>& fields) = nullptr;
        void (*cancel)(void* context) = nullptr;
        std::vector<std::string> (*suggest)(void* context, std::string_view key) = nullptr;
        void (*pick_icon)(void* context, std::size_t field) = nullptr;
    };

    /// A sheet for `fields`, titled `title`, `size` (the editor's width, and
    /// most of its height) big.
    PropertiesSheet(std::string title, std::vector<PropertyField> fields, Hooks hooks,
                    sq::gui::Size size);

    /// The fields as their controls now say.
    [[nodiscard]] std::vector<PropertyField> values() const;

    /// Field `i`'s value, set from outside (the icon picker).
    void set_value(std::size_t i, std::string value);

    /// A line under the fields: why Save did not, or what it did.
    void say(std::string_view message, bool bad);

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float x,
               float y) const override;
    /// A tap between its controls stays on the sheet.
    bool pointer_event(const sq::gui::PointerEvent& event) override;

private:
    /// What edits field i: one of these.
    struct Control {
        sq::gui::TextField* text = nullptr;
        sq::gui::NumberField* number = nullptr;
        sq::gui::Choice* choice = nullptr;
        sq::gui::Button* button = nullptr;  ///< the icon's
        sq::gui::Label* label = nullptr;    ///< its key, "(changed)" after
    };
    [[nodiscard]] std::string value_of(std::size_t i) const;
    static void suggestion_chosen(void* context, sq::gui::Choice& choice,
                                  std::size_t index) noexcept;

    std::vector<PropertyField> fields_;
    std::vector<Control> controls_;
    /// Each suggestions Choice, with the field it fills.
    std::vector<std::pair<sq::gui::Choice*, std::size_t>> suggesters_;
    Hooks hooks_;
    sq::gui::Size size_;
    sq::gui::Table* root_ = nullptr;
    sq::gui::Label* status_ = nullptr;
};

}  // namespace sqide
