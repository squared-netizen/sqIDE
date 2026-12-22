// sqplugin-hello: the smallest plugin library (squared's plugin plan,
// Sprint 3, step 1). It checks one thing on a phone: that an app built on
// sqterm (sqIDE) may load a library pkg installed in its own files folder.
// sqIDE's :SqPluginTryLoad loads lib/sqplugin/libsqplugin-hello.so and
// shows what sq_plugin_hello answers. Not the plugin interface: that is
// squared's sq.plugin, which comes after this check.
//
// Built as every plugin library will be: -fvisibility=hidden, libc++ linked
// in, one exported C function.

#include <format>
#include <string>

namespace {

/// Uses the library's own libc++ (std::format, std::string), so a load that
/// answers shows the C++ runtime came with it.
const std::string& answer()
{
    static const std::string text = std::format("hello from a library, built for plugin step {}", 1);
    return text;
}

}  // namespace

extern "C" [[gnu::visibility("default")]] const char* sq_plugin_hello() noexcept
{
    return answer().c_str();
}
