-- test/device/sqconsole.lua: the Console's client for this machine, which
-- device.lua reads the screen through:
--
--   sqmake -f test/device/sqconsole.lua     build/sqconsole/sqconsole

toolchain.cxxflags = {"-std=c++23", "-stdlib=libc++", "-O2"}
toolchain.ldflags = {"-stdlib=libc++", "-pthread"}
toolchain.build = "build/sqconsole"
squared_settings = {root = "squared", platform = "host", graphics = "null"}
local squared = include("squared/build/squared.lua")
return exe{name = "sqconsole", srcs = {"squared/console/client/sqconsole.cpp"}, deps = {squared.console}}
