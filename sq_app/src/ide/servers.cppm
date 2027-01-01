// sqIDE: Servers, the model's part that starts a workspace's clangd for
// Code: a job (Telegraph::work), for it takes up to 174 ms (a fork, its
// reader, its first messages, the brace style read; Jesse's log,
// 2026-12-29). Code is given the running client whole.
//
// This file is sqIDE's own (sqterm has none of it).

export module sqide:servers;

import sqterm;
import :programs;
import sq.code;

export namespace sqide {

/// A workspace's clangd, asked for. `turn`: which asking, so one asked for
/// before a restart is known from the one after it.
struct ServerAsk {
    std::string workspace;
    std::uint64_t turn = 0;
};

struct ServerStarted {
    std::string workspace;
    std::uint64_t turn = 0;
    std::unique_ptr<sq::code::LspClient> lsp = {};  ///< none: not installed, or it did not start
    sq::code::BraceStyle braces = sq::code::BraceStyle::attach;
    std::string snippets_folder = {};
};

namespace addresses {
inline constexpr sq::messaging::ParcelKey<ServerAsk> server_ask{"server.start"};
inline constexpr sq::messaging::ParcelKey<ServerStarted> server_started{"server.started"};
}  // namespace addresses

/// The model's part.
class Servers final {
public:
    static constexpr auto takes = sq::messaging::names_of(addresses::server_ask);

    explicit Servers(sqterm::Places places) : places_(std::move(places)) {}

    void receive(sq::messaging::Telegraph& t, const sq::messaging::Received& received);

private:
    sqterm::Places places_;
    Jobs starting_;
};

}  // namespace sqide
