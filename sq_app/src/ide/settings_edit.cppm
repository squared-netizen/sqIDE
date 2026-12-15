// sqIDE: the GUI editor's Settings, an app's settings.json edited.
//
// This file is sqIDE's own (sqterm has none of it).
//
// The app's Settings screen is squared's (sq::start_settings): its sections
// are the app's sq_app/assets/settings.json (sq::SettingsFile). Here they
// are listed, a card an entry: a tap edits one in a sheet (its type, key,
// label, default, and a number's range or a choice's choices), moves it or
// removes it; + Entry and + Section add. Each change is checked as the app
// will read it (SettingsFile::parse) and written at once, or not at all.
// Preview shows the real screen made from the file (a preview Settings over
// a scratch preferences store: sqIDE's own Settings stays its own).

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
    };
    struct Section {
        std::string title;
        std::vector<Entry> entries;
    };

    void read();
    /// The sections as the file's JSON (sq.data).
    [[nodiscard]] std::string json() const;
    /// Checked as the app reads it, then written; false (said) when not.
    bool save();
    void show() noexcept { show_soon_ = true; }
    void rebuild();
    void edit_entry(std::size_t section, std::size_t entry);
    void edit_section(std::size_t section);
    /// What the open sheet's fields hold, kept in the entry or section it edits.
    void keep_fields();
    /// `sheet` opened (the last one closes), its fields in Entry's order.
    void show_sheet(std::unique_ptr<sq::gui::Sheet> sheet, std::vector<sq::gui::TextField*> fields);
    enum SheetAction : std::uint32_t { done_action = 1, up_action, down_action, remove_action };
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
