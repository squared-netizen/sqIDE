// Home's reading of a run's output (OutputLines, sq_app/src/ide/home.cppm):
// sqmake's step lines, the errors and warnings counted, and the lines its
// error and warning buttons show (Jesse, 2026-12-24: "a simple line
// progress bar and dumped warnings and errors").

#include <stdio.h>

import sqide;

import std;

namespace {

int failures = 0;

#define CHECK(...)                                                                    \
    do {                                                                              \
        if (!(__VA_ARGS__)) {                                                         \
            std::fprintf(stderr, "output_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
            ++failures;                                                               \
        }                                                                             \
    } while (false)

constexpr std::string_view run =
    "[1/4] module sq.errors squared/errors/module.cppm\n"
    "src/a.cpp:3:5: warning: unused variable 'x' [-Wunused-variable]\n"
    "    3 |     int x;\n"
    "      |         ^\n"
    "[2/4] cxx src/b.cpp\n"
    "src/b.cpp:9:1: error: expected ';' after class\n"
    "    9 | }\n"
    "src/b.cpp:2:7: note: class defined here\n"
    "[3/4] cxx src/c.cpp\n"
    "src/c.cpp:1:1: warning: unused function 'f' [-Wunused-function]\n"
    "ld.lld: error: undefined symbol: g\n";

}  // namespace

int main() {
    sqide::OutputLines lines;
    lines.set(run);
    CHECK(lines.step() == 3 && lines.steps() == 4);
    CHECK(lines.errors() == 2);  // the linker's own counted too, though it has no place
    CHECK(lines.warnings() == 2);
    CHECK(lines.problem_count() == 3);  // the ones a tap opens: with a file and line

    const std::string errors = sqide::OutputLines::only(run, 1);
    CHECK(errors.starts_with("src/b.cpp:9:1: error:"));
    CHECK(errors.find("note: class defined here") != std::string::npos);  // its note with it
    CHECK(errors.find("warning") == std::string::npos);
    CHECK(errors.find("[3/4]") == std::string::npos);
    CHECK(errors.find("ld.lld: error: undefined symbol: g") != std::string::npos);

    const std::string warnings = sqide::OutputLines::only(run, 2);
    CHECK(warnings.find("src/a.cpp:3:5") != std::string::npos);
    CHECK(warnings.find("    3 |     int x;") != std::string::npos);  // its code with it
    CHECK(warnings.find("src/c.cpp:1:1") != std::string::npos);
    CHECK(warnings.find("error") == std::string::npos);

    // Not step lines: brackets without a count, or more done than there are.
    sqide::OutputLines odd;
    odd.set("[ok] fine\n[5/4] no\n[a/b] no\n");
    CHECK(odd.step() == 0 && odd.steps() == 0);

    if (failures != 0) {
        std::fprintf(stderr, "output_test: %d failed\n", failures);
        return 1;
    }
    std::printf("output_test: all passed\n");
    return 0;
}
