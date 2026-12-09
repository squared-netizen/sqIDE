// sqIDE: New, the wizard that makes a workspace (docs/design.md): the
// template, then its name and options, then Create, which runs `sqpg new`
// and opens what it made on its Home.
//
// This file is sqIDE's own (sqterm has none of it).
//
//   NewView    the widget, squared's widgets in a list that scrolls, in
//              three steps:
//                pick      the templates sqpg knows, each a button over
//                          quiet lines (yours too: what `sqmake install`
//                          put in your resources)
//                form      the name, then each of the template's
//                          parameters, each a TextField (a tap brings the
//                          keyboard); Enter goes on to the next field,
//                          and in the last one it is Create
//                creating  what sqpg is doing; its error back on the form
//                          (what was typed kept), or Home, the workspace open
//              The left drawer moves between screens, the right one has
//              this screen's: Templates (back to the cards), Refresh.
//   NewScreen  the screen, over Workspaces.
//
// The model does the work (Workspaces: ws.templates, ws.create); the
// "ran:" lines say what it ran, so the same can be typed in the terminal.

export module sqide:wizard;

import sqterm;
import :ui;
import :scroller;

export namespace sqide {

/// The wizard, as squared's widgets. UI thread only.
class NewView final : public sq::gui::Widget {
public:
    explicit NewView(sq::Stage& stage) noexcept;

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    /// Its widgets, then its drawers over the whole of it.
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void act(double delta_seconds) override;
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
               float stage_y) const override;
    /// Two fingers tapped: the keyboard (the drawers' Keyboard button too).
    /// Focusable and taking text, so the keyboard can be shown on it; it
    /// comes with a tap on a field, never with focus.
    [[nodiscard]] bool focusable() const noexcept override { return true; }
    [[nodiscard]] bool wants_text_input() const noexcept override { return true; }
    [[nodiscard]] bool keyboard_on_focus() const noexcept override { return false; }

private:
    /// A template, its fields, then the kits and packages to add (optional).
    enum class Step : std::uint8_t { pick, form, extras, creating };

    struct Field {
        std::string name;  ///< the parameter's ("" for the workspace's name)
        std::string label;
        std::string hint;
        bool required = false;
        std::string value;
    };
    struct Template {
        std::string id;
        std::string title;
        std::string version;
        std::string description;
        std::vector<Field> parameters;
    };

    /// A kit or package the workspace may have besides its template's.
    struct Extra {
        std::string id;
        std::string title;
        std::string version;
        std::string description;
        bool kit = true;  ///< else a package
        bool chosen = false;
    };

    void read_templates(std::string_view json);
    /// The form's fields checked, then the kits and packages (or Create, with none).
    void next();
    void read_created(std::string_view json);
    void choose(std::size_t i);
    void create();
    void to(Step step);
    /// The list made again for the step (what was typed kept): at the end
    /// of this frame's act, never from inside one of the list's own taps
    /// (the button tapped would go while its tap still runs).
    void show() noexcept { show_soon_ = true; }
    void rebuild();
    /// What the fields hold, into fields_.
    void keep_typed();
    static void committed(void* context, sq::gui::TextField& field) noexcept;

    sq::Stage& stage_;
    Drawers drawers_;
    sq::gui::Table* body_ = nullptr;
    sq::gui::Label* title_ = nullptr;
    Scroller* scroll_ = nullptr;  ///< dragged from anywhere, a card included
    std::vector<sq::gui::TextField*> boxes_;  ///< the form's fields, while shown

    Step step_ = Step::pick;
    std::uint64_t list_sequence_ = 0;
    bool have_list_ = false;
    std::uint64_t created_sequence_ = 0;
    bool have_created_ = false;
    std::vector<Template> templates_;
    std::optional<std::size_t> chosen_;
    std::vector<Field> fields_;  ///< the name, then the parameters
    std::vector<Extra> extras_;  ///< the kits, then the packages (sqpg list's)
    std::string message_;
    bool message_is_error_ = false;
    std::vector<std::string> ran_;
    bool next_soon_ = false;    ///< Enter in the last field: on after this event
    bool show_soon_ = false;    ///< the list to be made again (show)
    /// Enter in another field: the next one focused after this event.
    std::optional<std::size_t> focus_soon_;
};

/// The screen: New, over Workspaces.
struct NewScreen {
    static constexpr std::string_view name = "new";
    static void build(sq::gui::LayoutWriter& root);
};

/// The custom node's maker (Stage::custom).
std::unique_ptr<sq::gui::Widget> make_new(sq::Stage& stage);

}  // namespace sqide
