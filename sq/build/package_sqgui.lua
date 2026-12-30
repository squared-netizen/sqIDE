-- sq/build/package_sqgui.lua: the modules sqgui edits layouts with, for the
-- GUI editor (tools/vendor_sqgui.sh copies them). sq/build/template.lua reads
-- every package_*.lua here and builds what it returns with the app.
return {id = "sqgui", srcs = {"third_party/sqgui/edit.cppm", "third_party/sqgui/structure.cppm",
                              "third_party/sqgui/history.cppm"}}
