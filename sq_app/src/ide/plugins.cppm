// sqIDE: the plugins the person imported (Settings, Plugins: Import a
// plugin...), and what each offers. A plugin is a cartridge that names a
// program on PATH (squared's sq.settings keeps it); the program is an SDK
// tool run (`call`) as sqedit is, through squared's sq.tool. What it offers
// is what its cartridge declares (`consumers.squared.declares`), merged by
// squared's sq.declare: read, not asked, so no plugin's program starts at
// launch. Each of its commands is an Ex command of sqIDE's (`map.open` of
// sqgame is :SqgameMapOpen), in the Commands sheet under the plugin's
// title, after ':' in the code and in a pin alike.
//
// A workspace's own plugins (`plugins/<id>/` at its top, each a cartridge's
// folder with its SQ-INF/manifest.json) come after the installed ones: one
// by an installed plugin's id patches it. They must declare what they add.
//
// A plugin whose cartridge declares nothing is asked what it offers
// (`describe`) once, by the model (sqide:plugin_calls), and the answer kept
// beside its cartridge (Settings::keep_described): later launches read it.
// It comes as a parcel, whatever screen is shown; one no longer wanted is
// known by its round and dropped. All of this is the UI thread's.
//
// This file is sqIDE's own (sqterm has none of it).

export module sqide:plugins;

import std;
import sq.data;
import sq.messaging;
import sq.settings;
import sq.stage;
import sq.tool;

export namespace sqide {

/// One command a plugin offers, as sqIDE runs it.
struct PluginCommand {
    /// Its Ex name (`SqgameMapOpen`): the tool's and the command's words, each capitalised.
    std::string ex;
    /// The tool's own name for it (`map.open`), and its line for people.
    std::string command;
    std::string summary;
    /// In the order a line gives them: the required first, then the rest, each by name.
    std::vector<sq::tool::ToolArgument> arguments;
    /// The program called, and the plugin's title (its section in the Commands sheet).
    std::string program;
    std::string plugin;
    /// The plugin's id: its settings are kept under `plugin.<id>.`.
    std::string id;
    /// The program versions its cartridge was made for (`>=0.2 <0.3`); empty: any.
    std::string versions;
    /// Where it runs: empty, the program (a `call`); `play`, the game in the
    /// play window, sent over its editor link as one line (sqgame's game
    /// commands, sqgame-plugin.md section 3).
    std::string runs_in;
    /// A `play` command's name in the game's console (`time_set`), and its
    /// form there (`time_set <turns:int>`).
    std::string console;
    std::string form;
    /// The Home card it is a button on (`run`), with `label` on the button
    /// ("Play window"); empty: Commands only. A command that needs an
    /// argument is never on a card (a tap cannot give one).
    std::string home;
    std::string label;
};

/// Plugins that declare nothing, asked what they offer: each its id and its
/// program. `round`: which asking.
struct DescribeAsk {
    std::uint64_t round = 0;
    std::vector<std::pair<std::string, std::string>> plugins = {};
};
/// What they said, by id, and why some could not.
struct Described {
    std::uint64_t round = 0;
    std::vector<std::pair<std::string, sq::data::JsonValue>> declares = {};
    std::vector<std::pair<std::string, sq::tool::ToolError>> failed = {};
};

namespace addresses {
inline constexpr sq::messaging::ParcelKey<DescribeAsk> describe_ask{"plugin.describe"};
inline constexpr sq::messaging::ParcelKey<Described> described_plugins{"plugin.described"};
}  // namespace addresses

/// What the imported plugins offer.
class PluginCatalog {
public:
    /// The one for the app.
    [[nodiscard]] static PluginCatalog& the();

    PluginCatalog() = default;
    ~PluginCatalog() = default;
    PluginCatalog(const PluginCatalog&) = delete;
    PluginCatalog& operator=(const PluginCatalog&) = delete;
    PluginCatalog(PluginCatalog&&) = delete;
    PluginCatalog& operator=(PluginCatalog&&) = delete;

    /// Read again whenever `settings`' plugins change, and now. In
    /// squared_main, whose `stage` asks the model and hears it.
    void watch(sq::Settings& settings, sq::Stage& stage);

    /// The imported plugins asked again, and their libraries loaded; none
    /// while every plugin is off (:SqPluginsOff). What a change in Settings'
    /// plugins does, and :SqPluginsOn.
    void reload();

    /// What `plugins` declare, in place of the last answer (one still being
    /// asked for is dropped when it comes); those that declare nothing are
    /// asked once, and their answers kept.
    void ask(std::vector<sq::PluginName> plugins);

    /// The workspace shown: its own plugins (`plugins/<id>/SQ-INF/manifest.json`)
    /// and those of each workspace that holds it, nearest first, merged after
    /// the installed ones, read again when it changes.
    void set_workspace(std::string_view root);

    /// The plugins set_workspace reads for `root` (what cannot be read in
    /// `failures`); for tests.
    [[nodiscard]] static std::vector<sq::PluginName> workspace_plugins_for(
        const std::string& root, std::vector<std::string>& failures);
    /// The commands `plugins` declare, as an answer's are taken; for tests.
    [[nodiscard]] static std::vector<PluginCommand> commands_of(
        const std::vector<sq::PluginName>& plugins, std::vector<std::string>& failures);

    /// Moves each time a new answer is taken.
    [[nodiscard]] std::uint64_t version() const noexcept { return version_; }
    /// Whether an answer is still being asked for.
    [[nodiscard]] bool asking() const noexcept { return pending_.has_value(); }

    /// The commands of the last answer, by plugin then by name.
    [[nodiscard]] std::vector<PluginCommand> commands() const;
    /// Why a plugin offers nothing ("sqgame: no such tool..."), one line each.
    [[nodiscard]] std::vector<std::string> failures() const;
    /// The command whose Ex name is `ex`, or none.
    [[nodiscard]] std::optional<PluginCommand> find(std::string_view ex) const;
    /// The plugins of the last answer, the workspace's own after the installed.
    [[nodiscard]] const std::vector<sq::PluginName>& plugins() const noexcept { return plugins_; }
    /// Plugin `id`'s declared settings as their values, by their own names
    /// (without `plugin.<id>.`), for a call's `context`. UI thread.
    [[nodiscard]] sq::data::JsonValue settings_of(std::string_view id) const;
    /// Plugin `id`'s own folder (Settings::plugin_data), a Local path the
    /// file system resolves: named in a call's `context` as `data`. Remove
    /// deletes it. Empty before watch(), or for an id no folder can have.
    [[nodiscard]] std::string data_of(std::string_view id) const;
    /// What opening `path` should say when a removed plugin made files of
    /// its kind (Settings::removed_kind): which plugin, and how to bring it
    /// back; empty otherwise.
    [[nodiscard]] std::string made_by(std::string_view path) const;

private:
    /// An answer being put together: all there but what was asked for.
    struct Answer {
        std::vector<sq::PluginName> plugins;
        std::vector<std::string> failures;
    };
    void take(Described said);

    sq::Settings* settings_ = nullptr;
    sq::Stage* stage_ = nullptr;
    std::string workspace_;
    std::vector<PluginCommand> commands_;
    std::vector<sq::PluginName> plugins_;
    std::vector<std::string> failures_;
    std::uint64_t version_ = 0;
    std::optional<Answer> pending_;
    std::uint64_t round_ = 0;  ///< which asking pending_ is
    /// Plugins that declared nothing and could not describe themselves
    /// (a program that timed out), and why: not asked again until the
    /// plugins change (reload), so opening another workspace reads at once
    /// instead of waiting out each one again.
    std::vector<std::pair<std::string, std::string>> describe_failed_;
};

/// `tool` and `command`'s Ex name: each word capitalised, what is not a
/// letter or a digit dropped (`sqgame`, `map.open`: `SqgameMapOpen`).
[[nodiscard]] std::string plugin_ex_name(std::string_view tool, std::string_view command);

/// A line's words as `command`'s arguments, in its order (the required
/// first), each read as its type says (a number, true or false, or the word
/// as text); empty, with `why` said, when a required one is missing or a
/// word does not read.
[[nodiscard]] std::optional<sq::data::JsonValue> plugin_arguments(const PluginCommand& command,
                                                                  std::string_view line,
                                                                  std::string& why);

/// A command's answer as text to show: a string as it is, anything else as JSON.
[[nodiscard]] std::string plugin_answer_text(const sq::data::JsonValue& result);

/// A plugin command's entry for its quickref: its line, summary and arguments.
[[nodiscard]] std::string plugin_quickref(const PluginCommand& command);

}  // namespace sqide
