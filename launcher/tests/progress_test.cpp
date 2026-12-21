#include <cstdio>
#include <string>
#include <vector>

#include "fo2/progress.h"

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

using fo2::Kind;
using fo2::Line;

static std::vector<Line> run(const std::vector<std::string> &chunks, bool finish = true) {
    std::vector<Line> out;
    fo2::LineParser parser([&](const Line &l) { out.push_back(l); });
    for (const auto &c : chunks) parser.feed(c);
    if (finish) parser.finish();
    return out;
}

static void valid_lines() {
    Line l = fo2::parse_line("[fo2build] validate 0 checking /games/FlatOut2");
    CHECK(l.kind == Kind::Progress && l.stage == "validate" && l.percent == 0);
    CHECK(l.message == "checking /games/FlatOut2");
    l = fo2::parse_line("[fo2build] lift 100 done");
    CHECK(l.kind == Kind::Progress && l.percent == 100);
    l = fo2::parse_line("[fo2build] compile 42 compiling 12/30");
    CHECK(l.kind == Kind::Progress && l.stage == "compile" && l.percent == 42);
    l = fo2::parse_line("[fo2build] plan - validate: reads the game");
    CHECK(l.kind == Kind::Info && l.percent == -1 && l.message == "validate: reads the game");
    l = fo2::parse_line("[fo2build] done 100 finished in 12 s; run /out/fo2.x86_64");
    CHECK(l.kind == Kind::Done && l.percent == 100);
    l = fo2::parse_line("[fo2build] lift 7 ");  // empty message, as emit() can print
    CHECK(l.kind == Kind::Progress && l.message.empty());
    l = fo2::parse_line("[fo2build] lift 7");  // trailing space lost
    CHECK(l.kind == Kind::Progress && l.message.empty());
    l = fo2::parse_line("[fo2build] dll-lift 50 step");  // stage with a hyphen
    CHECK(l.kind == Kind::Progress && l.stage == "dll-lift");
}

static void heartbeats() {
    Line l = fo2::parse_line("[fo2build] lift - lifting the exe (running, 30 s)");
    CHECK(l.kind == Kind::Heartbeat && l.heartbeat_seconds == 30 && l.percent == -1);
    l = fo2::parse_line("[fo2build] compile - building (running, 3600 s)");
    CHECK(l.kind == Kind::Heartbeat && l.heartbeat_seconds == 3600);
    l = fo2::parse_line("[fo2build] lift - (running, 5 s) is not at the end");
    CHECK(l.kind == Kind::Info);
    l = fo2::parse_line("[fo2build] lift - waiting (running, x s)");
    CHECK(l.kind == Kind::Info && l.heartbeat_seconds == -1);
}

static void failed() {
    Line l = fo2::parse_line("[fo2build] failed - FlatOut2.exe is not version 2.1.0.9");
    CHECK(l.kind == Kind::Failed && l.stage == "failed" && l.percent == -1);
    CHECK(l.message == "FlatOut2.exe is not version 2.1.0.9");
    l = fo2::parse_line("[fo2build] failed - interrupted; run again to resume");
    CHECK(l.kind == Kind::Failed);
}

static void garbage() {
    const char *bad[] = {
        "",
        "hello",
        "[fo2build]",
        "[fo2build] ",
        "[fo2build] lift",
        "[fo2build] lift 50x text",
        "[fo2build] lift 1000 text",
        "[fo2build] lift 101 text",
        "[fo2build] lift abc text",
        "[fo2build] Lift 5 text",
        "[fo2build]  lift 5 text",
        " [fo2build] lift 5 text",
        "[fo2build] 1lift 5 text",
        "[fo2build] lift -5 text",
        "[fo2build] lift --  text",
        "[FO2BUILD] lift 5 text",
        "ninja: [12/30] Building C object x.o",
    };
    for (const char *text : bad) {
        Line l = fo2::parse_line(text);
        CHECK(l.kind == Kind::Other);
        CHECK(l.message == text);
        CHECK(l.percent == -1 && l.stage.empty());
    }
    std::string binary("[fo2build] lift 5 a\0b", 21);  // NUL inside a message must not crash
    CHECK(fo2::parse_line(binary).kind == Kind::Progress);
    CHECK(fo2::parse_line("[fo2build] lift 5 \xff\xfe bytes").kind == Kind::Progress);
}

static void split_reads() {
    const std::string text = "[fo2build] lift 10 one\n[fo2build] lift - two (running, 30 s)\n[fo2build] failed - three\n";
    // every possible split point, and one byte at a time
    for (size_t cut = 0; cut <= text.size(); ++cut) {
        auto out = run({text.substr(0, cut), text.substr(cut)});
        CHECK(out.size() == 3);
        if (out.size() != 3) continue;
        CHECK(out[0].kind == Kind::Progress && out[0].message == "one");
        CHECK(out[1].kind == Kind::Heartbeat && out[1].heartbeat_seconds == 30);
        CHECK(out[2].kind == Kind::Failed && out[2].message == "three");
    }
    std::vector<std::string> bytes;
    for (char c : text) bytes.emplace_back(1, c);
    CHECK(run(bytes).size() == 3);
    // a line must not be delivered before its newline arrives
    auto early = run({"[fo2build] lift 10 one"}, false);
    CHECK(early.empty());
    // several lines in one read, and empty reads
    auto many = run({"", "a\n\nb\n", ""});
    CHECK(many.size() == 3 && many[1].message.empty() && many[1].kind == Kind::Other);
}

static void crlf() {
    auto out = run({"[fo2build] lift 10 one\r\n[fo2build] lift 20 two\r", "\n", "plain\r\n"});
    CHECK(out.size() == 3);
    if (out.size() != 3) return;
    CHECK(out[0].kind == Kind::Progress && out[0].message == "one");
    CHECK(out[1].kind == Kind::Progress && out[1].message == "two" && out[1].percent == 20);
    CHECK(out[2].kind == Kind::Other && out[2].message == "plain");
    // CR then LF split across reads, and a final line ending in CR without LF
    auto last = run({"[fo2build] done 100 ok\r"});
    CHECK(last.size() == 1 && last[0].kind == Kind::Done && last[0].message == "ok");
}

static void missing_final_newline() {
    auto out = run({"[fo2build] lift 10 one\n[fo2build] failed - the end"});
    CHECK(out.size() == 2);
    if (out.size() == 2) CHECK(out[1].kind == Kind::Failed && out[1].message == "the end");
    // finish() twice delivers once; an empty tail delivers nothing
    std::vector<Line> seen;
    fo2::LineParser parser([&](const Line &l) { seen.push_back(l); });
    parser.feed("[fo2build] done 100 x");
    parser.finish();
    parser.finish();
    CHECK(seen.size() == 1);
    CHECK(run({"[fo2build] lift 1 a\n"}).size() == 1);
}

static void endless_line() {
    std::vector<Line> out;
    fo2::LineParser parser([&](const Line &l) { out.push_back(l); });
    std::string chunk(1 << 16, 'x');
    for (int i = 0; i < 40; ++i) parser.feed(chunk);  // 2.5 MB without a newline
    CHECK(!out.empty());
    for (const auto &l : out) CHECK(l.kind == Kind::Other);
    parser.feed("\n[fo2build] lift 5 ok\n");
    CHECK(out.back().kind == Kind::Progress);
}

int main() {
    valid_lines();
    heartbeats();
    failed();
    garbage();
    split_reads();
    crlf();
    missing_final_newline();
    endless_line();
    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::puts("progress parser: ok");
    return 0;
}
