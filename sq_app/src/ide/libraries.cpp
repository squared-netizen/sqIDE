// sqIDE: the plugins' libraries, loaded (libraries.cppm says how).

module sqide;

import sq.data;
import sq.plugin;
import sq.settings;
import sq.stage;
import std;

namespace sqide {

namespace {

/// The marker's file and the list of those left off, in the app's own folder.
constexpr std::string_view marker_name = "sqplugin-loading";
constexpr std::string_view off_name = "sqplugin-off";
/// The starts in a row that did not start cleanly (StartStreak).
constexpr std::string_view starts_name = "sqide-starts";
/// Starts in a row that stopped before the offer of every plugin off.
constexpr int streak_offer = 2;

/// Why `error` kept a library from loading, as the status line says it.
std::string why_not(const sq::plugin::PluginError& error, std::string_view title,
                    std::string_view package, const std::string& detail) {
    using sq::plugin::PluginErrorCode;
    switch (error.code) {
        case PluginErrorCode::NotFound:
            return std::format("{}'s library is not installed (Packages has {}).", title, package);
        case PluginErrorCode::OtherInterface:
            return std::format(
                "{}'s library is built for plugin interface {}; this sqIDE speaks {}. "
                "Update it in Packages.",
                title, error.at, sq::plugin::interface_version);
        case PluginErrorCode::NotALibrary:
        case PluginErrorCode::MakeFailed:
            return detail.empty()
                       ? std::format("{}'s library: {}", title, error.what())
                       : std::format("{}'s library: {} ({})", title, error.what(), detail);
        case PluginErrorCode::NoEntry:
        case PluginErrorCode::None:
            break;
    }
    return std::format("{}'s library: {}", title, error.what());
}

}  // namespace

PluginLibraries& PluginLibraries::the() {
    static PluginLibraries libraries;
    return libraries;
}

std::filesystem::path PluginLibraries::path_of(const std::filesystem::path& prefix,
                                               std::string_view package) {
    return prefix / "lib" / "sqplugin" / std::format("lib{}.so", package);
}

void PluginLibraries::start(sq::Stage& stage, std::filesystem::path prefix,
                            std::filesystem::path folder) {
    stage_ = &stage;
    prefix_ = std::move(prefix);
    switches_.emplace(folder / off_name);
    streak_.emplace(folder / starts_name);
    marker_.emplace(folder / marker_name);
    // The last start crashed while this one's library loaded: off from now on.
    const std::string crashed = marker_->crashed();
    if (!crashed.empty()) {
        marker_->started();
        static_cast<void>(switches_->turn_off(crashed));
        say(
            std::format("The last start stopped while {}'s library loaded, so it is off. "
                        ":SqPluginOn {} turns it on.",
                        crashed, crashed));
    }
    if (switches_->all_off()) {
        say("Plugins are off. :SqPluginsOn turns them on.");
    } else if (streak_->failed() >= streak_offer && crashed.empty()) {
        say(std::format(
            "The last {} starts stopped before sqIDE was up. :SqPluginsOff starts it with every "
            "plugin off.",
            streak_->failed()));
    }
    // A clean start ends the streak once a frame is drawn.
    stage.after_next_frame(&PluginLibraries::drawn, this);
}

void PluginLibraries::load(const std::vector<sq::PluginName>& plugins) {
    if (!marker_ || !switches_) {
        return;  // start() not called: nowhere to keep the marker
    }
    // One whose library is loaded and whose plugin was removed: still in the app.
    for (const LoadedLibrary& one : loaded_) {
        const bool kept = std::ranges::any_of(
            plugins, [&](const sq::PluginName& plugin) { return plugin.id == one.id; });
        const bool was = std::ranges::any_of(
            plugins_, [&](const sq::PluginName& plugin) { return plugin.id == one.id; });
        if (!kept && was) {
            say(std::format("{}'s library stays in the app until sqIDE starts again.", one.title));
        }
    }
    plugins_ = plugins;
    bool any = false;
    for (const sq::PluginName& plugin : plugins) {
        const bool loaded = std::ranges::any_of(
            loaded_, [&](const LoadedLibrary& one) { return one.id == plugin.id; });
        if (plugin.library.empty() || loaded || switches_->off(plugin.id)) {
            continue;
        }
        any = load_one(plugin) || any;
    }
    if (!any) {
        marker_->started();  // nothing loaded: nothing to watch
    }
}

bool PluginLibraries::load_one(const sq::PluginName& plugin) {
    if (!marker_->loading(plugin.id)) {
        // No marker, no net: a crash now would crash every start after it.
        say(
            std::format("{}'s library is not loaded: the safe-start marker could not be "
                        "written.",
                        plugin.title));
        return false;
    }
    std::string detail;
    std::string warning;
    const sq::plugin::PluginResult<sq::plugin::Library*> got =
        sq::plugin::load(path_of(prefix_, plugin.library), &detail, &warning);
    if (!got.has_value()) {
        say(why_not(got.error(), plugin.title, plugin.library, detail));
        marker_->started();
        return false;
    }
    if (!warning.empty()) {
        // Loaded, but built from another squared (docs/plans/versions.md in
        // squared's repository: "Load with a warning").
        say(std::format("{}'s library: {}", plugin.title, warning));
    }
    loaded_.push_back(
        {.id = plugin.id, .title = plugin.title, .package = plugin.library, .library = *got});
    // Cleared once the app has drawn a frame with it in.
    if (stage_ != nullptr) {
        stage_->after_next_frame(&PluginLibraries::drawn, this);
    } else {
        marker_->started();
    }
    return true;
}

void PluginLibraries::drawn(void* context) noexcept {
    auto& self = *static_cast<PluginLibraries*>(context);
    if (self.marker_) {
        self.marker_->started();
    }
    if (self.streak_) {
        self.streak_->started();
    }
}

std::string PluginLibraries::turn_on(std::string_view id) {
    if (!switches_) {
        return "No plugin library is off.";
    }
    if (id.empty()) {
        if (switches_->ids().empty()) {
            return switches_->all_off() ? "Plugins are off: :SqPluginsOn turns them on."
                                        : "No plugin library is off.";
        }
        std::string list;
        for (const std::string& one : switches_->ids()) {
            list += (list.empty() ? "" : ", ") + one;
        }
        return std::format("Off: {}. :SqPluginOn <id> turns one on.", list);
    }
    if (!switches_->turn_on(id)) {
        return std::format("{}'s library is not off.", id);
    }
    if (switches_->all_off()) {
        return std::format("{} is on once plugins are: :SqPluginsOn.", id);
    }
    const auto plugin =
        std::ranges::find_if(plugins_, [&](const sq::PluginName& one) { return one.id == id; });
    if (plugin == plugins_.end() || plugin->library.empty()) {
        return std::format("{} is on. It loads its library once its plugin is imported.", id);
    }
    if (!load_one(*plugin)) {
        return take_news();
    }
    return std::format("{}'s library is on and loaded.", plugin->title);
}

std::string PluginLibraries::set_all_off(bool off) {
    if (!switches_) {
        return "Plugins cannot be turned off here.";
    }
    if (switches_->all_off() == off) {
        return off ? "Plugins are off already." : "Plugins are on already.";
    }
    if (!switches_->set_all_off(off)) {
        return "That could not be kept: sqIDE's own folder could not be written.";
    }
    if (off) {
        return loaded_.empty()
                   ? "Plugins are off: no plugin commands, and no library loads. "
                     ":SqPluginsOn turns them on."
                   : "Plugins are off: no plugin commands, and no library loads at the next "
                     "start (the ones loaded stay until then). :SqPluginsOn turns them on.";
    }
    return "Plugins are on.";
}

void PluginLibraries::removed(const sq::RemovedPlugin& plugin) {
    if (switches_) {
        static_cast<void>(switches_->turn_on(plugin.id));  // its off-list line, gone
    }
    if (plugin.library.empty()) {
        return;  // none, or another kept plugin still loads it
    }
    const std::string by_hand =
        std::format("pkg remove {} in the terminal removes it.", plugin.library);
    if (stage_ == nullptr) {
        say(std::format("{}'s library is still installed: {}", plugin.title, by_hand));
        return;
    }
    // The Runner runs one command at a time: a build running keeps it.
    auto& t = stage_->telegraph();
    if (const auto shot = t.snapshot(addresses::output)) {
        const auto parsed = sq::data::parse_json(std::string_view(
            reinterpret_cast<const char*>(shot->bytes.data()), shot->bytes.size()));
        const sq::data::JsonValue* state = parsed.has_value() ? parsed->find("state") : nullptr;
        if (state != nullptr && state->string_if() != nullptr && *state->string_if() == "running") {
            say(std::format("{}'s library is still installed while a command runs: {}",
                            plugin.title, by_hand));
            return;
        }
    }
    const sq::data::JsonValue request(sq::data::JsonValue::Object{
        {"cwd", sq::data::JsonValue(prefix_.string())},
        {"argv",
         sq::data::JsonValue(sq::data::JsonValue::Array{sq::data::JsonValue(std::string("pkg")),
                                                        sq::data::JsonValue(std::string("remove")),
                                                        sq::data::JsonValue(plugin.library)})},
        {"title", sq::data::JsonValue(std::format("Remove {}", plugin.library))}});
    const sq::data::JsonWriteResult text = sq::data::write_json(request);
    if (!text.has_value() ||
        t.do_(addresses::run, std::string_view(*text)).result != sq::messaging::SendResult::sent) {
        say(std::format("{}'s library is still installed: {}", plugin.title, by_hand));
        return;
    }
    say(std::format("{} is removed, and pkg removes its library ({}).", plugin.title,
                    plugin.library));
}

std::string PluginLibraries::take_news() {
    return std::exchange(news_, {});
}

void PluginLibraries::say(std::string line) {
    news_ = news_.empty() ? std::move(line) : news_ + " " + line;
}

}  // namespace sqide
