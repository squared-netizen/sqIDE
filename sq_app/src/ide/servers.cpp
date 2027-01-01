// sqIDE: Servers (servers.cppm says what it is).
//
// This file is sqIDE's own (sqterm has none of it).

module sqide;

import sqterm;
import sq.code;

namespace sqide {

namespace {

/// clangd, from the packages' prefix (llvm-tools), started on `ask`'s workspace.
[[nodiscard]] ServerStarted start_server(ServerAsk ask, const sqterm::Places& places) {
    ServerStarted started{.workspace = std::move(ask.workspace), .turn = ask.turn};
    const std::string clangd = places.prefix + "/bin/clangd";
    std::error_code error;
    if (!std::filesystem::exists(clangd, error)) {
        return started;  // llvm-tools is not installed
    }
    auto lsp = std::make_unique<sq::code::LspClient>();
    sq::code::LspClient::Options options;
    options.program = clangd;
    options.root = started.workspace;
    options.environment = environment(places);
    // compile_commands.json is the build's (sqmake's, or square intel's).
    options.arguments = {"--compile-commands-dir=build", "--header-insertion=never"};
    // Forms (a for loop, a call's arguments) as snippets, with their stops.
    options.snippets = true;
    if (!lsp->start(options).has_value()) {
        return started;
    }
    // The project's brace style, for the forms put in (Settings may override).
    if (std::ifstream in(std::filesystem::path(started.workspace) / ".clang-format",
                         std::ios::binary);
        in) {
        const std::string text{std::istreambuf_iterator<char>(in),
                               std::istreambuf_iterator<char>()};
        started.braces = sq::code::brace_style_of(text);
    }
    started.snippets_folder = places.home + "/.config/sqide/snippets";
    started.lsp = std::move(lsp);
    return started;
}

}  // namespace

void Servers::receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received) {
    if (auto ask = unpack(received, addresses::server_ask)) {
        starting_.keep(t.work(
            *this,
            [ask = std::move(*ask), places = places_]() mutable {
                return start_server(std::move(ask), places);
            },
            [](Servers& /*me*/, sq::messaging::Telegraph& tt, ServerStarted started) {
                static_cast<void>(tt.send(addresses::server_started, std::move(started)));
            }));
    }
}

}  // namespace sqide
