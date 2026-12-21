// Parser for the builder's progress lines (tools/release/fo2build.py, docs/release.md):
//
//     [fo2build] <stage> <percent|-> <message>
//
// The launcher reads the child's stdout in arbitrary chunks. LineParser reassembles lines (LF or CRLF, a last line
// without a newline is delivered by finish()) and parses each one. Anything that is not a progress line is reported
// as Kind::Other and is never an error: tools may print other things, and the protocol must not break on them.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace fo2 {

enum class Kind {
    Progress,   // a stage with a percentage 0..100
    Heartbeat,  // percent is "-" and the message ends in "(running, N s)"
    Info,       // percent is "-" without a heartbeat marker (plan lines, stage notes)
    Done,       // stage "done"
    Failed,     // stage "failed"
    Other,      // not a progress line (garbage, tool output, a malformed percentage)
};

struct Line {
    Kind kind = Kind::Other;
    std::string stage;    // empty for Other
    int percent = -1;     // -1 when the line has none
    std::string message;  // for Other: the raw line
    int heartbeat_seconds = -1;  // N of "(running, N s)", else -1
};

// Parse one line without its line terminator (a trailing CR is tolerated).
Line parse_line(std::string_view text);

class LineParser {
public:
    using Sink = std::function<void(const Line &)>;
    explicit LineParser(Sink sink) : sink_(std::move(sink)) {}

    // Feed bytes as read from the pipe. Complete lines go to the sink at once.
    void feed(std::string_view chunk);
    // The pipe closed: a last line without a newline is delivered. Safe to call twice.
    void finish();

private:
    void emit(std::string_view text);
    Sink sink_;
    std::string pending_;
};

}  // namespace fo2
