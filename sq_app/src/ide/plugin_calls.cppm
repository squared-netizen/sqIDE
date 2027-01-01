// sqIDE: PluginCalls, the model's part that calls the plugins' programs: a
// command run from Code or a Home button, each plugin's `health`, and what
// one that declares nothing says it offers (`describe`). Each call is a job
// (Telegraph::work), side by side with the others, and its answer a parcel:
// one that comes while Android makes the window again waits for it.
//
// A `play` answer goes to the Play window's part (sqide:play) from here:
// the game starts whatever screen is shown by then.
//
// This file is sqIDE's own (sqterm has none of it).

export module sqide:plugin_calls;

import sqterm;
import :play;
import :plugins;
import :programs;
import :refactors;
import sq.data;
import sq.tool;

export namespace sqide {

/// A plugin's command, run.
struct PluginCall {
    PluginCommand command;
    sq::data::JsonValue args{};
    sq::data::JsonValue context{};
    std::string root = {};        ///< the workspace it was run in
    std::uint16_t link_port = 0;  ///< the plugin's own setting, for a game; 0: any
    bool from_home = false;       ///< a Home button's: what fails is said there
};

/// What came of it, for the screen that waits for it: every command's, once (a
/// game's start and stop says nothing there; the Play window's model does).
struct PluginAnswer {
    std::string title = {};  ///< `:SqgameMapOpen`
    std::string root = {};
    bool from_home = false;
    bool ok = false;
    std::string text = {};  ///< why not, when not ok
    sq::tool::ToolAnswer answer{};
    ReplacePlan plan{};  ///< an `edits` answer's
};

/// The plugins' programs asked `health`. `round`: which asking.
struct HealthAsk {
    std::uint64_t round = 0;
    struct One {
        std::string id;
        std::string program;
        sq::data::JsonValue context{};
    };
    std::vector<One> plugins = {};
};
struct HealthAnswer {
    std::uint64_t round = 0;
    std::string id = {};
    bool found = true;  ///< the program is there
    std::string version = {};
    std::string failure = {};
    std::vector<sq::tool::HealthLine> lines = {};
};

namespace addresses {
inline constexpr sq::messaging::ParcelKey<PluginCall> plugin_call{"plugin.call"};
inline constexpr sq::messaging::ParcelKey<PluginAnswer> plugin_answered{"plugin.answered"};
/// Each command running stopped (:SqPluginStop).
inline constexpr sq::messaging::Key<void, sq::messaging::do_> plugin_stop{"plugin.stop"};
inline constexpr sq::messaging::ParcelKey<HealthAsk> health_ask{"plugin.health"};
inline constexpr sq::messaging::ParcelKey<HealthAnswer> health_answered{"plugin.healthy"};
}  // namespace addresses

/// The model's part.
class PluginCalls final {
public:
    static constexpr auto takes =
        sq::messaging::names_of(addresses::plugin_call, addresses::plugin_stop,
                                addresses::health_ask, addresses::describe_ask);

    void receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received);

private:
    void call(sq::messaging::Telegraph& t, PluginCall asked);
    void stop(sq::messaging::Telegraph& t);

    struct Running {
        PluginAnswer stopped;  ///< what is said of it if it is
        sq::messaging::Job job;
    };
    std::vector<Running> running_;
    std::vector<sq::messaging::Job> health_;  ///< the last round's
    sq::messaging::Job describing_;
};

}  // namespace sqide
