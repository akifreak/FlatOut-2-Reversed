// The launcher's state machine against a fake builder (tests/fake_builder.py), started through the same code path as
// the real one: interpreter, -I, script, arguments; no shell, no window.
#include <SDL3/SDL_stdinc.h>


#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>

#include "fo2/paths.h"
#include "fo2/runner.h"

#ifndef FO2_TEST_PYTHON
#error FO2_TEST_PYTHON must name the interpreter
#endif

namespace fs = std::filesystem;
static int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

static void scenario(const char *name) {
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "FO2_FAKE_SCENARIO", name, true);
}

static fo2::Settings settings() {
    fo2::Settings s;
    s.interpreter = FO2_TEST_PYTHON;
    s.builder = FO2_TEST_FAKE;
    s.game = "game dir";
    s.out = "out dir";
    s.work = "work dir";
    return s;
}

static bool pump(fo2::Runner &runner, int ms = 20000) {
    auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (runner.running()) {
        runner.update();
        if (std::chrono::steady_clock::now() > end) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return true;
}

static bool start(fo2::Runner &runner, bool check) {
    fo2::Settings s = settings();
    std::string error;
    bool ok = runner.start(fo2::builder_argv(s, check ? fo2::check_args(s) : fo2::build_args(s)), check, "", error);
    if (!ok) std::fprintf(stderr, "start: %s\n", error.c_str());
    return ok;
}

static bool log_has(const fo2::Runner &runner, const std::string &text) {
    for (const std::string &l : runner.log()) if (l == text) return true;
    return false;
}

static void test_ok() {
    scenario("ok");
    fo2::Runner runner;
    CHECK(runner.state() == fo2::State::Idle);
    CHECK(start(runner, false));
    CHECK(runner.state() == fo2::State::Building);
    CHECK(pump(runner));
    CHECK(runner.state() == fo2::State::Done);
    CHECK(runner.result().outcome == fo2::Outcome::Success);
    CHECK(runner.result().exit_code == 0);
    CHECK(runner.result().saw_done);
    CHECK(runner.stages().size() == 5);  // validate lift compile archive install
    CHECK(runner.last_heartbeat_seconds() == 30);
    CHECK(runner.result().message.find("finished") == 0);
}

static void test_check() {
    scenario("ok");
    fo2::Runner runner;
    CHECK(start(runner, true));
    CHECK(runner.state() == fo2::State::Checking);
    CHECK(pump(runner));
    CHECK(runner.state() == fo2::State::Idle);
    CHECK(runner.check_done());
    CHECK(runner.check_result().outcome == fo2::Outcome::Success);
    CHECK(runner.check_result().message.find("2.1.0.9") != std::string::npos);

    scenario("fail");
    CHECK(start(runner, true));
    CHECK(pump(runner));
    CHECK(runner.state() == fo2::State::Idle);
    CHECK(runner.check_result().outcome == fo2::Outcome::Problem);
    CHECK(runner.check_result().message == "FlatOut2.exe is not version 2.1.0.9");  // the builder's words, unchanged
}

static void test_fail_and_crash() {
    scenario("fail");
    fo2::Runner runner;
    CHECK(start(runner, false));
    CHECK(pump(runner));
    CHECK(runner.state() == fo2::State::Failed);
    CHECK(runner.result().outcome == fo2::Outcome::Problem);
    CHECK(runner.result().exit_code == 1);

    scenario("crash");
    CHECK(start(runner, false));  // a finished run can be replaced
    CHECK(pump(runner));
    CHECK(runner.state() == fo2::State::Failed);
    CHECK(runner.result().outcome == fo2::Outcome::Unexpected);
    CHECK(runner.result().exit_code == 3);
    CHECK(runner.result().message.find("unexpectedly") != std::string::npos);
}

static void test_noisy() {
    scenario("noisy");
    fo2::Runner runner;
    CHECK(start(runner, false));
    CHECK(pump(runner));
    CHECK(runner.state() == fo2::State::Done);
    CHECK(log_has(runner, "some tool noise"));                             // garbage is kept
    CHECK(log_has(runner, "[fo2build] lift banana not a percent"));        // malformed percent is garbage too
    CHECK(runner.result().saw_done);                                       // last line without a newline
    CHECK(runner.percent() == 100);
}

static void test_cancel() {
    scenario("slow");
    fo2::Runner runner;
    CHECK(start(runner, false));
    for (int i = 0; i < 2000 && runner.stage() != "lift"; ++i) {
        runner.update();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(runner.stage() == "lift");
    runner.cancel();
    CHECK(runner.state() == fo2::State::Cancelling);
    CHECK(pump(runner));
    CHECK(runner.state() == fo2::State::Failed);
#ifdef _WIN32
    // A soft stop of a console child on Windows is unverified (docs/launcher.md): clean or forced are both a stop.
    CHECK(runner.result().outcome == fo2::Outcome::Interrupted || runner.result().outcome == fo2::Outcome::Forced);
#else
    CHECK(runner.result().outcome == fo2::Outcome::Interrupted);
    CHECK(runner.result().exit_code == 130);
    CHECK(runner.result().message == "interrupted; run again to resume");
#endif
}

static void test_forced() {
    scenario("stubborn");
    fo2::Runner runner;
    runner.set_cancel_timeout_ms(300);
    CHECK(start(runner, false));
    for (int i = 0; i < 2000 && runner.stage() != "lift"; ++i) {
        runner.update();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    runner.cancel();
    CHECK(pump(runner));
    CHECK(runner.state() == fo2::State::Failed);
    CHECK(runner.result().outcome == fo2::Outcome::Forced);
    CHECK(runner.result().message == "Stopped without a clean exit");

    // A second cancel kills at once
    CHECK(start(runner, false));
    for (int i = 0; i < 2000 && runner.stage() != "lift"; ++i) {
        runner.update();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    runner.cancel();
    runner.cancel();
    CHECK(pump(runner, 5000));
    CHECK(runner.result().outcome == fo2::Outcome::Forced);
}

static void test_spawn_failure() {
    fo2::Runner runner;
    std::string error;
    CHECK(!runner.start({"/nonexistent/definitely-not-a-program"}, false, "", error));
    CHECK(!error.empty());
    CHECK(runner.state() == fo2::State::Failed);
    CHECK(runner.result().outcome == fo2::Outcome::Unexpected);
}

static void test_argv() {
    // Spaces and non-ASCII characters reach the child as single arguments (no shell, no quoting).
    scenario("ok");
    fs::path file = fs::temp_directory_path() / "fo2_launcher_args_test.txt";
    fs::remove(file);
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "FO2_FAKE_ARGS", file.string().c_str(), true);
    fo2::Settings s = settings();
    s.game = "C:/Spiele mit Leerzeichen/Fl\xC3\xB6" "ut 2";
    s.out = "out";
    s.work = "work";
    s.jobs = 3;
    fo2::Runner runner;
    std::string error;
    CHECK(runner.start(fo2::builder_argv(s, fo2::build_args(s)), false, "", error));
    CHECK(pump(runner));
    std::ifstream in(file, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(text == "--game\n" + s.game + "\n--out\nout\n--work\nwork\n--jobs\n3\n");
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "FO2_FAKE_ARGS");
    fs::remove(file);
}

static void test_paths() {
    fo2::Settings s = settings();
    auto argv = fo2::builder_argv(s, {"--dry-run"});
    CHECK(argv.size() == 4 && argv[1] == "-I" && argv[3] == "--dry-run");
    CHECK(fo2::paths_overlap("/a/b", "/a/b/c"));
    CHECK(fo2::paths_overlap("/a/b/", "/a/b"));
    CHECK(!fo2::paths_overlap("/a/b", "/a/bc"));
    CHECK(fo2::kit_of_builder("/k/tools/release/fo2build.py") == "/k");
    CHECK(fo2::kit_of_builder("/k/other/fo2build.py").empty());
    CHECK(!fo2::game_folder_plausible("/nonexistent"));
}

int main() {
    test_paths();
    test_ok();
    test_check();
    test_fail_and_crash();
    test_noisy();
    test_cancel();
    test_forced();
    test_spawn_failure();
    test_argv();
    if (failures) std::fprintf(stderr, "%d check(s) failed\n", failures);
    else std::puts("runner tests passed");
    return failures ? 1 : 0;
}
