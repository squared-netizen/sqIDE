// sqIDE: its own code, as one module, on sqterm's (module sqterm, shared
// with sqterm as it is: each part imports it). Every screen of sqIDE's own
// is a part of it:
//
//   :ui          the navigation, the drawers
//   :workspaces  the Workspaces screen, and the model's part that knows them
//   :home        the open workspace's Home
//   :wizard      New: a template, its name and options, then sqpg new
//   :runner      the model's part that runs a build without holding it up
//   :git         the model's part that runs git for Code: status, diff, commit, log
//   :palette     the GUI editor's palette: squared's widgets and hand-made ones
//   :outline     the GUI editor's outline: rows and cells as tiles
//   :inspector   the GUI editor's inspector: what is chosen, each thing with its control
//   :add_panel   the GUI editor's Add: every widget, under where it will go
//   :scroller    a widget that scrolls another, dragged from anywhere in it
//   :completion_list  Code's completions to pick from, on a ground the code shows through
//   :new_layout  the GUI editor's New sheet: a name, a kind and a shape
//   :layout_desk the layout files the GUI editor has open: text, undo, saving
//   :editor      the GUI editor: a workspace's layouts, shown and edited by touch
//   :code_editor Code: the workspace's nvim, embedded, painted as the terminal is
//   :file_tree   the open workspace's files, in Code's left drawer
//   :commands    Code's commands: the Commands sheet, the right drawer's pins
//   :native_code Code without Vim keys: squared's own code view (sq.code)
//   :plugins     the plugins imported in Settings, and the commands each offers
//   :play        the play window: a plugin's game run in a process of its own
//   :plugin_calls, :refactors, :servers, :programs
//                the model's parts that call plugins and sqedit and start
//                clangd, and how a program of the prefix's is run by a job
//
// This file is sqIDE's own (sqterm has none of it).

export module sqide;

export import :ui;
export import :workspaces;
export import :home;
export import :wizard;
export import :runner;
export import :git;
export import :programs;
export import :palette;
export import :outline;
export import :inspector;
export import :add_panel;
export import :scroller;
export import :completion_list;
export import :new_layout;
export import :layout_desk;
export import :editor;
export import :file_tree;
export import :commands;
export import :plugins;
export import :plugin_calls;
export import :refactors;
export import :servers;
export import :play;
export import :libraries;
export import :native_code;
export import :code_editor;
export import :settings_edit;
