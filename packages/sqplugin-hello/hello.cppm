// sqplugin-hello: the smallest plugin library (squared's plugin plan,
// Sprint 3). A plugin as its author writes one: plain C++ in its own module,
// its object made by make(), which build.lua names; squared's
// plugin_library writes the one exported C function that calls it.
//
// sqIDE's :SqPluginTryLoad loads lib/sqplugin/libsqplugin-hello.so through
// sq.plugin and shows what it answers: its id, and its greeting (a later
// interface, asked for by name and version, as Sprint 4's screens will be).

export module sqplugin_hello;

import sq.plugin;
import std;

export namespace sqplugin_hello
{

/// The greeting interface: one NUL-terminated text, kept by the library.
inline constexpr std::string_view greeting_interface = "sqplugin-hello.greeting";

class Hello final : public sq::plugin::Library
{
    public:
        [[nodiscard]] std::string_view id() const noexcept override { return "sqplugin-hello"; }

        [[nodiscard]] void *query( std::string_view interface_id,
                                   std::uint32_t version ) noexcept override
        {
            if( interface_id == greeting_interface && version == 1 ) {
                return greeting_.data();
            }
            return nullptr;
        }

    private:
        /// The library's own libc++ (std::format, std::string): an answer
        /// shows the C++ runtime came with it.
        std::string greeting_ = std::format( "hello from a plugin library, interface {}",
                                             sq::plugin::interface_version );
};

/// The library's object, made once (build.lua: plugin = "sqplugin_hello::make").
sq::plugin::Library &make()
{
    static Hello hello;
    return hello;
}

} // namespace sqplugin_hello
