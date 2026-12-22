-- packages/sqplugin-hello/build.lua: the hello plugin library, for sqmake,
-- from the repository's root: packages/sqplugin-hello/recipe.sh runs it
-- (packages/sqmake.sh's sq_android_build, which names the build folder,
-- std.cppm and the compilers). A plugin library as its author writes one:
-- plain C++ in its own module (hello.cppm), and squared's plugin_library
-- writes the one exported C function, sq_plugin_entry, that calls
-- sqplugin_hello::make. It links its own squared (sq.plugin) and libc++.

toolchain.cxxflags = {"-std=c++23", "-stdlib=libc++", "-O2"}
toolchain.cflags = {"-O2"}
toolchain.ldflags = {"-stdlib=libc++"}

squared_settings = {root = "squared", platform = "host", graphics = "null"}
local squared = include("squared/build/squared.lua")

squared.plugin_library{name = "sqplugin-hello", srcs = {"packages/sqplugin-hello/hello.cppm"},
                       plugin = "sqplugin_hello::make"}
