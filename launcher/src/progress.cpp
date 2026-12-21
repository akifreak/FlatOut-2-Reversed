#include "fo2/progress.h"

#include <cctype>

namespace fo2 {

namespace {

constexpr std::string_view kPrefix = "[fo2build] ";
// A child tool must never make the launcher buffer without bound.
constexpr size_t kMaxLine = 1 << 20;

bool is_stage_char(char c, bool first) {
    if (c >= 'a' && c <= 'z') return true;
    return !first && ((c >= '0' && c <= '9') || c == '-');
}

// "... (running, 42 s)" at the end of the message.
int heartbeat_seconds(std::string_view message) {
    constexpr std::string_view marker = "(running, ";
    constexpr std::string_view tail = " s)";
    if (message.size() < marker.size() + 1 + tail.size()) return -1;
    if (message.substr(message.size() - tail.size()) != tail) return -1;
    std::string_view head = message.substr(0, message.size() - tail.size());
    size_t digits = 0;
    while (digits < head.size() && std::isdigit(static_cast<unsigned char>(head[head.size() - 1 - digits]))) ++digits;
    if (digits == 0 || digits > 9) return -1;
    std::string_view number = head.substr(head.size() - digits);
    head = head.substr(0, head.size() - digits);
    if (head.size() < marker.size() || head.substr(head.size() - marker.size()) != marker) return -1;
    int value = 0;
    for (char c : number) value = value * 10 + (c - '0');
    return value;
}

Line other(std::string_view text) {
    Line line;
    line.message = std::string(text);
    return line;
}

}  // namespace

Line parse_line(std::string_view text) {
    if (!text.empty() && text.back() == '\r') text.remove_suffix(1);
    if (text.substr(0, kPrefix.size()) != kPrefix) return other(text);
    std::string_view rest = text.substr(kPrefix.size());

    size_t i = 0;
    while (i < rest.size() && is_stage_char(rest[i], i == 0)) ++i;
    if (i == 0 || i >= rest.size() || rest[i] != ' ') return other(text);
    std::string stage(rest.substr(0, i));
    rest.remove_prefix(i + 1);

    // percent: "-" or 1..3 digits, then a space or the end of the line
    size_t j = 0;
    if (!rest.empty() && rest[0] == '-') {
        j = 1;
    } else {
        while (j < rest.size() && std::isdigit(static_cast<unsigned char>(rest[j]))) ++j;
        if (j == 0 || j > 3) return other(text);
    }
    if (j < rest.size() && rest[j] != ' ') return other(text);
    std::string_view field = rest.substr(0, j);
    std::string_view message = j < rest.size() ? rest.substr(j + 1) : std::string_view();

    Line line;
    line.stage = std::move(stage);
    line.message = std::string(message);
    if (field != "-") {
        int value = 0;
        for (char c : field) value = value * 10 + (c - '0');
        if (value > 100) return other(text);
        line.percent = value;
    }
    if (line.stage == "failed") {
        line.kind = Kind::Failed;
    } else if (line.stage == "done") {
        line.kind = Kind::Done;
    } else if (line.percent >= 0) {
        line.kind = Kind::Progress;
    } else {
        line.heartbeat_seconds = heartbeat_seconds(message);
        line.kind = line.heartbeat_seconds >= 0 ? Kind::Heartbeat : Kind::Info;
    }
    return line;
}

void LineParser::emit(std::string_view text) { sink_(parse_line(text)); }

void LineParser::feed(std::string_view chunk) {
    while (!chunk.empty()) {
        size_t newline = chunk.find('\n');
        if (newline == std::string_view::npos) {
            if (pending_.size() + chunk.size() > kMaxLine) {
                // an endless line is not ours: hand it over as garbage and start again
                pending_.append(chunk.substr(0, kMaxLine > pending_.size() ? kMaxLine - pending_.size() : 0));
                emit(pending_);
                pending_.clear();
            } else {
                pending_.append(chunk);
            }
            return;
        }
        if (pending_.empty()) {
            emit(chunk.substr(0, newline));
        } else {
            pending_.append(chunk.substr(0, newline));
            emit(pending_);
            pending_.clear();
        }
        chunk.remove_prefix(newline + 1);
    }
}

void LineParser::finish() {
    if (pending_.empty()) return;
    std::string last = std::move(pending_);
    pending_.clear();
    emit(last);
}

}  // namespace fo2
