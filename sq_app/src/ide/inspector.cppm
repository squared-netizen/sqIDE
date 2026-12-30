// sqIDE: the GUI editor's inspector: what is chosen, and each thing about it
// with the control that suits it, beside the preview (sqgui's
// docs/plans/gui-editor-decisions.md, D4 and D8).
//
// This file is sqIDE's own (sqterm has none of it).
//
//   There is no Save. A control's change is told as it is made: words at
//   each letter (the edits of one go being one step of Undo), a choice or a
//   step at once, an address on Enter or when the field is left. What the
//   editor cannot take it says in its message line; the field keeps what was
//   typed, to be put right.
//
//   The soft keyboard covers the lower part of the screen, so a field that
//   takes the focus goes to the top of the inspector.

export module sqide:inspector;

import sqterm;
import std;

export namespace sqide {

/// One thing about what is chosen.
struct Property {
    enum class Kind : std::uint8_t {
        words,     ///< a line of text, told at each letter
        line,      ///< a line told when it is done; with suggestions when it has any
        number,    ///< stepped, dragged or typed
        pick,      ///< one of `options`, in a list
        segments,  ///< one of `options`, side by side
        icon,      ///< a button that opens the icon picker
        note,      ///< words that say something; nothing to change
    };
    std::string key;    ///< what the editor knows it by
    std::string label;  ///< what is shown
    Kind kind = Kind::line;
    std::string value;
    std::vector<std::string> options{};  ///< values; a line's suggestions
    std::vector<std::string> shown{};    ///< their words, where those differ
    double low = 0.0;
    double high = 100.0;
    double step = 0.0;   ///< 0: any
    bool warns = false;  ///< a note that something is to be looked at

    /// Made with the same controls: its values are set in place.
    [[nodiscard]] bool same_control(const Property& other) const noexcept;
};

class Inspector final : public sq::gui::Widget {
public:
    struct Hooks {
        void* context = nullptr;
        /// `key` is now `value`; `typing`: words at a letter, more may come.
        void (*changed)(void* context, const std::string& key, const std::string& value,
                        bool typing) = nullptr;
        void (*pick_icon)(void* context, const std::string& key) = nullptr;
    };

    explicit Inspector(Hooks hooks);

    /// What is chosen: its icon, its words, and what there is to change.
    /// The same controls as before keep their place, scroll and focus: only
    /// what they say changes (`subject`: which thing; another's are new).
    void show(std::string subject, sq::gui::DrawablePtr icon, std::string title,
              std::vector<Property> properties);
    /// A line typed and not told yet, told now (before a command acts).
    void commit();
    /// The first words field, focused, its words chosen. False: none.
    bool edit_words();
    /// Whether one of its fields has the focus.
    [[nodiscard]] bool typing() const noexcept;
    /// The field `key`'s value set from outside (the icon picker), and told.
    void set_value(const std::string& key, const std::string& value);
    [[nodiscard]] const std::vector<Property>& properties() const noexcept { return properties_; }

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void act(double delta_seconds) override;

private:
    struct Control {
        sq::gui::TextField* text = nullptr;
        sq::gui::Choice* suggestions = nullptr;
        sq::gui::NumberField* number = nullptr;
        sq::gui::Choice* pick = nullptr;
        sq::gui::Button* icon = nullptr;
        sq::gui::Label* note = nullptr;
        std::vector<sq::gui::ToggleButton*> segments;
        std::unique_ptr<sq::gui::ButtonGroup> group;
    };
    void build();
    void fill();
    void tell(std::size_t i, std::string value, bool typing);
    static void field_done(void* context, sq::gui::TextField& field);
    static void suggested(void* context, sq::gui::Choice& choice, std::size_t index);
    static void picked(void* context, sq::gui::Choice& choice, std::size_t index);
    static void stepped(void* context, sq::gui::NumberField& field, double value);

    Hooks hooks_;
    std::string subject_;
    std::vector<Property> properties_;
    std::vector<Control> controls_;
    bool filling_ = false;                 ///< values being set: not the person's
    std::optional<std::size_t> focused_;   ///< the field last seen with the focus
    std::optional<float> pending_scroll_;  ///< once the room under the rows is laid out

    sq::gui::Button* title_ = nullptr;  ///< never pressed: an icon and words
    sq::gui::ScrollPane* pane_ = nullptr;
    sq::gui::Table* rows_ = nullptr;
    sq::gui::Widget* room_ = nullptr;  ///< under the rows, so the last can go to the top
};

}  // namespace sqide
