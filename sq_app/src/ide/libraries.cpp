// sqIDE: the plugins' libraries, loaded (libraries.cppm says how).

module sqide;

import sq.plugin;
import sq.settings;
import sq.stage;
import std;

namespace sqide {

namespace {

/// The marker's file and the list of those left off, in the app's own folder.
constexpr std::string_view marker_name = "sqplugin-loading";
constexpr std::string_view off_name = "sqplugin-off";

/// The ids in `file`, one a line; none when it is not there.
std::vector<std::string> read_ids(const std::filesystem::path& file) {
    std::vector<std::string> out;
    std::ifstream in(file);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty()) {
            out.push_back(std::move(line));
        }
    }
    return out;
}

bool contains(const std::vector<std::string>& ids, std::string_view id) {
    return std::ranges::find(ids, id) != ids.end();
}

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
    off_file_ = folder / off_name;
    marker_.emplace(folder / marker_name);
    off_ = read_ids(off_file_);
    // The last start crashed while this one's library loaded: off from now on.
    const std::string crashed = marker_->crashed();
    if (!crashed.empty()) {
        marker_->started();
        if (!contains(off_, crashed)) {
            off_.push_back(crashed);
            keep_off();
        }
        say(
            std::format("The last start stopped while {}'s library loaded, so it is off. "
                        ":SqPluginOn {} turns it on.",
                        crashed, crashed));
    }
}

void PluginLibraries::load(const std::vector<sq::PluginName>& plugins) {
    if (!marker_) {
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
        if (plugin.library.empty() || loaded || contains(off_, plugin.id)) {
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
    const sq::plugin::PluginResult<sq::plugin::Library*> got =
        sq::plugin::load(path_of(prefix_, plugin.library), &detail);
    if (!got.has_value()) {
        say(why_not(got.error(), plugin.title, plugin.library, detail));
        marker_->started();
        return false;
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
}

std::string PluginLibraries::turn_on(std::string_view id) {
    if (id.empty()) {
        if (off_.empty()) {
            return "No plugin library is off.";
        }
        std::string list;
        for (const std::string& one : off_) {
            list += (list.empty() ? "" : ", ") + one;
        }
        return std::format("Off: {}. :SqPluginOn <id> turns one on.", list);
    }
    const auto at = std::ranges::find(off_, id);
    if (at == off_.end()) {
        return std::format("{}'s library is not off.", id);
    }
    off_.erase(at);
    keep_off();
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

std::string PluginLibraries::take_news() {
    return std::exchange(news_, {});
}

void PluginLibraries::keep_off() const {
    std::error_code error;
    if (off_.empty()) {
        std::filesystem::remove(off_file_, error);
        return;
    }
    std::ofstream out(off_file_, std::ios::trunc);
    for (const std::string& id : off_) {
        out << id << '\n';
    }
}

void PluginLibraries::say(std::string line) {
    news_ = news_.empty() ? std::move(line) : news_ + " " + line;
}

}  // namespace sqide
