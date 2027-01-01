// sqIDE: a program from the prefix, run to its end (programs.cppm says what
// is here).
//
// This file is sqIDE's own (sqterm has none of it).

module;

#include <unistd.h>

module sqide;

import sqterm;
import sq.term;

namespace sqide {

std::vector<std::string> environment(const sqterm::Places& places) {
    const std::string bin = places.prefix.empty() ? std::string() : places.prefix + "/bin:";
    // As the Shell's (shell.cpp), but no terminal: TERM=dumb, so a tool
    // that colours for a terminal does not.
    const char* certificates = ::access("/apex/com.android.conscrypt/cacerts", R_OK) == 0
                                   ? "/apex/com.android.conscrypt/cacerts"
                                   : "/system/etc/security/cacerts";
    return {
        "TERM=dumb",
        "LANG=en_US.UTF-8",
        "HOME=" + places.home,
        "TMPDIR=" + places.tmp,
        "PREFIX=" + places.prefix,
        "PATH=" + bin + "/system/bin:/system/xbin",
        "SQTERM=1",
        "ANDROID_DATA=/data",
        "ANDROID_ROOT=/system",
        std::string("SSL_CERT_DIR=") + certificates,
    };
}

ProgramRan run_program(const sqterm::Places& places, const Program& program,
                       const std::stop_token& stop) {
    std::vector<std::string> settings = environment(places);
    settings.insert(settings.end(), program.also.begin(), program.also.end());
    const std::vector<std::string_view> names(settings.begin(), settings.end());
    const std::vector<std::string_view> arguments(program.arguments.begin(),
                                                  program.arguments.end());
    // By its whole path, which is its argv[0] too: a program that looks for
    // itself there finds it (the emulator's arm64 translator does; the
    // device test caught it).
    std::string path = places.prefix + "/bin/" + std::string(program.name);
    if (::access(path.c_str(), X_OK) != 0) {
        path = program.name;  // on PATH, or not there: said so
    }
    ProgramRan ran;
    auto result = sq::term::run_to_end(
        {.program = path,
         .arguments = arguments,
         .environment = names,
         .directory = program.directory},
        {.timeout_ms = program.most_ms, .most_bytes = program.most_bytes}, stop);
    if (!result.has_value()) {
        ran.errors =
            std::string(program.name) + " could not be started: " + result.error().what() + "\n";
        return ran;
    }
    ran.status = result->exit.signal != 0 ? 128 + result->exit.signal : result->exit.code;
    ran.output = std::move(result->output);
    ran.errors = std::move(result->errors);
    ran.cut_short = result->cut_short;
    return ran;
}

void publish_text(sq::messaging::Telegraph& t, const sq::messaging::SnapshotKey& key,
                  std::string_view text) {
    const std::span<std::byte> room = t.snapshot(key, text.size());
    if (room.size() < text.size()) {
        return;
    }
    std::memcpy(room.data(), text.data(), text.size());
    static_cast<void>(t.publish(key, text.size()));
}

}  // namespace sqide
