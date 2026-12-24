// sqIDE: the compiled libraries plugins carry, loaded into the app (Plugin
// Sprint 3, squared's sq.plugin). A plugin's cartridge names its library by
// package (`consumers.squared.plugin.library: "sqtile"`, sq.settings'
// PluginName::library); Packages installs that package's file as
// `lib/sqplugin/lib<package>.so` in the prefix, the one place looked. Only
// the plugins the person imported load one: a workspace's own (its
// plugins/ folder) never runs code in the app.
//
// A library loaded stays until the app exits (sq.plugin never unloads), so
// removing its plugin takes effect at the next start.
//
// Safe start: before each load the marker names the plugin, and the frame
// drawn after the loads clears it (Stage::after_next_frame). A start that
// finds it knows the last one crashed while that library loaded, leaves it
// off, and says so in Code's status line; :SqPluginOn turns it back on.
// Which are off is squared's PluginSwitches (an id a line, or every one:
// :SqPluginsOff), and two starts in a row that did not start cleanly
// (squared's StartStreak) offer :SqPluginsOff.
//
// All of it is the UI thread's.

export module sqide:libraries;

import std;
import sq.plugin;
import sq.settings;
import sq.stage;

export namespace sqide {

/// A plugin's library, loaded.
struct LoadedLibrary {
    /// The plugin's id and title, and the package its library came from.
    std::string id;
    std::string title;
    std::string package;
    /// Kept until the app exits.
    sq::plugin::Library* library = nullptr;
};

/// The plugins' libraries in the app, and the safe-start net under them.
class PluginLibraries {
public:
    /// The one for the app.
    [[nodiscard]] static PluginLibraries& the();

    PluginLibraries() = default;
    ~PluginLibraries() = default;
    PluginLibraries(const PluginLibraries&) = delete;
    PluginLibraries& operator=(const PluginLibraries&) = delete;
    PluginLibraries(PluginLibraries&&) = delete;
    PluginLibraries& operator=(PluginLibraries&&) = delete;

    /// Where libraries are (`prefix`/lib/sqplugin/) and where the marker and
    /// the list of those left off are kept (`folder`, the app's own), and
    /// the Stage whose next frame clears the marker. Reads what the last
    /// start left: a library it crashed in is off from now on. Once, first.
    void start(sq::Stage& stage, std::filesystem::path prefix, std::filesystem::path folder);

    /// Loads the library of each of `plugins` that names one and is neither
    /// loaded nor off; one no longer among them stays loaded, and is said.
    void load(const std::vector<sq::PluginName>& plugins);

    /// Remove took `plugin` (Settings' set_plugin_removed): its line in the
    /// off list cleared, and its library's package removed with pkg through
    /// the Runner when no kept plugin names it. What happened is said.
    void removed(const sq::RemovedPlugin& plugin);

    /// :SqPluginOn `id`: back on, and loaded now if its plugin names a
    /// library. What happened, for the status line.
    [[nodiscard]] std::string turn_on(std::string_view id);

    /// What the status line should say once (a library left off, one that
    /// did not load, one removed but still loaded); empty when nothing.
    /// Taken: the next call is empty until there is more to say.
    [[nodiscard]] std::string take_news();

    /// The libraries loaded, in the order they were.
    [[nodiscard]] const std::vector<LoadedLibrary>& loaded() const noexcept { return loaded_; }
    /// The plugins whose libraries are off by themselves, by id.
    [[nodiscard]] const std::vector<std::string>& off() const noexcept {
        static const std::vector<std::string> none;
        return switches_ ? switches_->ids() : none;
    }
    /// Whether every plugin is off (:SqPluginsOff): no commands, no library.
    [[nodiscard]] bool all_off() const noexcept { return switches_ && switches_->all_off(); }
    /// :SqPluginsOff and :SqPluginsOn: kept for the next start. What
    /// happened, for the status line.
    [[nodiscard]] std::string set_all_off(bool off);

    /// Where a package's library is: `prefix`/lib/sqplugin/lib`package`.so.
    [[nodiscard]] static std::filesystem::path path_of(const std::filesystem::path& prefix,
                                                       std::string_view package);

private:
    /// Loads `plugin`'s library; false, with the news said, when it did not.
    bool load_one(const sq::PluginName& plugin);
    /// The marker cleared once the frame after the loads is drawn.
    static void drawn(void* context) noexcept;
    void say(std::string line);

    sq::Stage* stage_ = nullptr;
    std::filesystem::path prefix_;
    std::optional<sq::plugin::SafeStart> marker_;
    std::vector<LoadedLibrary> loaded_;
    std::optional<sq::plugin::PluginSwitches> switches_;
    std::optional<sq::plugin::StartStreak> streak_;
    /// The plugins seen last, for turn_on and for one removed.
    std::vector<sq::PluginName> plugins_;
    std::string news_;
};

}  // namespace sqide
