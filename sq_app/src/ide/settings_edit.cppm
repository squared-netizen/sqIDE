// sqIDE: the GUI editor's Settings, an app's settings.json edited.
//
// This file is sqIDE's own (sqterm has none of it).
//
// The app's Settings screen is squared's (sq::start_settings): its cards are
// the app's sq_app/assets/settings.json (sq::SettingsFile). Here they are laid
// out as that screen lays them out (squared's settings cards plan, Sprint 4):
// a card a purpose, a tap opens it in place, one at a time. Inside the open
// card, a tap on a setting edits it in a sheet; + Widget offers the entry
// types and suggests the key from the card and the label (code.tab_width);
// Edit card renames, moves or removes it; + Card asks for a title and an icon
// and makes the id from the title. Each change is checked as the app will
// read it (SettingsFile::parse: a key twice, a plugin's prefix) and written
// at once, or not at all. Preview shows the real screen made from the file (a
// preview Settings over a scratch preferences store: sqIDE's own Settings
// stays its own).

export module sqide:settings_edit;

import sqterm;
import :ui;
import :scroller;

export namespace sqide {

class SettingsEditView final : public sq::gui::Widget {
public:
    explicit SettingsEditView(sq::Stage& stage);

    [[nodiscard]] sq::gui::Size preferred_size(sq::gui::Painter& painter,
                                               const sq::gui::Skin& skin) const override;
    void layout(sq::gui::Painter& painter, const sq::gui::Skin& skin) override;
    void act(double delta_seconds) override;
    void paint(sq::gui::Painter& painter, const sq::gui::Skin& skin, float stage_x,
               float stage_y) const override;
    [[nodiscard]] bool focusable() const noexcept override { return true; }

    /// Where an app keeps its settings.json in `workspace`: sq_app/assets,
    /// or sq_android/assets in a workspace of the older shape that has it.
    [[nodiscard]] static std::filesystem::path file_in(const std::filesystem::path& workspace);

private:
    /// An entry as the file has it, each value as text to edit.
    struct Entry {
        std::string type = "toggle";
        std::string key;
        std::string label;
        std::string fallback;  ///< the default
        std::string least = "0";
        std::string most = "10";
        std::string step = "1";
        std::string choices;   ///< comma-separated
        std::string describe;  ///< one line, shown in a search and behind ?
        std::string keywords;  ///< comma-separated, for search only
        std::string shown_when;  ///< a toggle's key: shown while it is on
        bool advanced = false;   ///< under the card's Advanced fold
        /// Its key is the one suggested from the card and the label, so a
        /// new label suggests a new one; a key typed in stays.
        bool key_suggested = false;
    };
    struct Section {
        std::string title;
        std::vector<Entry> entries;
        std::string id;    ///< made from the title until typed
        std::string icon;  ///< an icon's name (sq.icons)
        std::string plugin;  ///< a plugin's card: its keys under plugin.<id>.
    };

    void read();
    /// The cards as the file's JSON (sq.data), under "cards".
    [[nodiscard]] std::string json() const;
    /// Checked as the app reads it, then written; false (said) when not.
    bool save();
    void show() noexcept { show_soon_ = true; }
    void rebuild();
    void edit_entry(std::size_t section, std::size_t entry);
    void edit_section(std::size_t section);
    /// + Widget: the entry types, one picked added to `section`.
    void offer_widgets(std::size_t section);
    void add_widget(std::size_t section, std::string_view type);
    /// The key suggested for `label` in `section`: its id, a dot, the label's words.
    [[nodiscard]] std::string suggested_key(const Section& section, std::string_view label) const;
    /// What the open sheet's fields hold, kept in the entry or section it edits.
    void keep_fields();
    /// `sheet` opened (the last one closes), its fields in Entry's order.
    void show_sheet(std::unique_ptr<sq::gui::Sheet> sheet, std::vector<sq::gui::TextField*> fields);
    enum SheetAction : std::uint32_t {
        done_action = 1,
        up_action,
        down_action,
        remove_action,
        toggle_widget,  ///< + Widget's palette, in types' order
        number_widget,
        choice_widget,
        text_widget,
    };
    static void sheet_ran(void* context, sq::gui::Sheet& sheet, std::uint32_t id);
    void make_preview();

    sq::Stage& stage_;
    Drawers drawers_;
    sq::gui::Label* title_ = nullptr;
    Scroller* scroll_ = nullptr;
    std::filesystem::path file_;
    std::vector<Section> sections_;
    std::string message_;
    bool message_is_error_ = false;
    bool previewing_ = false;
    bool show_soon_ = false;
    sq::gui::SheetSlot sheets_;                 ///< an entry's or a section's sheet
    std::vector<sq::gui::TextField*> fields_;   ///< the open sheet's, in Entry's order
    std::size_t editing_section_ = 0;           ///< what the open sheet edits
    std::optional<std::size_t> open_;           ///< the card open in place
    bool offering_ = false;                     ///< the open sheet is + Widget's
    std::optional<std::size_t> editing_entry_;  ///< none: the section itself
    std::optional<sq::preferences::Preferences> scratch_;
    std::optional<sq::SettingsFile> preview_file_;
    std::optional<sq::Settings> preview_;
};

struct SettingsEditScreen {
    static constexpr std::string_view name = "settings_edit";
    static void build(sq::gui::LayoutWriter& root);
};

std::unique_ptr<sq::gui::Widget> make_settings_edit(sq::Stage& stage);

}  // namespace sqide
