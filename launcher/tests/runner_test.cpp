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

// The interpreter and the fake builder: FO2_TEST_PYTHON / FO2_TEST_FAKE in the environment win (the Windows binaries
// are built on Linux and run on another machine), the build-time paths are the default.
#ifndef FO2_TEST_PYTHON
#error FO2_TEST_PYTHON must name the interpreter
#endif
#ifndef FO2_TEST_FAKE
#error FO2_TEST_FAKE must name the fake builder
#endif
static std::string test_python() {
    const char *value = SDL_getenv("FO2_TEST_PYTHON");
    return value && *value ? value : FO2_TEST_PYTHON;
}
static std::string test_fake() {
    const char *value = SDL_getenv("FO2_TEST_FAKE");
    return value && *value ? value : FO2_TEST_FAKE;
}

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
    s.interpreter = test_python();
    s.builder = test_fake();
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

static fs::path scratch_dir(const char *name) {
    fs::path dir = fs::temp_directory_path() / (std::string("fo2_launcher_test_") + name);
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

// A build with a stop file under `work` (what the GUI does); the path comes back in `stop`.
static bool start_with_stop_file(fo2::Runner &runner, const fs::path &work, std::string &stop) {
    fo2::Settings s = settings();
    s.work = work.generic_string();
    std::string error;
    stop = fo2::new_stop_file(s.work, error);
    if (stop.empty()) std::fprintf(stderr, "stop file: %s\n", error.c_str());
    s.stop_file = stop;
    runner.set_stop_file(stop);
    bool ok = runner.start(fo2::builder_argv(s, fo2::build_args(s)), false, "", error);
    if (!ok) std::fprintf(stderr, "start: %s\n", error.c_str());
    return ok;
}

static bool wait_for_lift(fo2::Runner &runner) {
    for (int i = 0; i < 2000 && runner.stage() != "lift"; ++i) {
        runner.update();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return runner.stage() == "lift";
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
    // Without a stop file the soft stop of a console child on Windows is unverified (docs/launcher.md); builds always
    // have one (test_stop_file). Whatever happened, the run ended and is a failure state; the outcome is only shown.
    std::fprintf(stderr, "note: soft stop without a stop file: outcome=%d exit=%d\n", (int)runner.result().outcome,
                 runner.result().exit_code);
#else
    CHECK(runner.result().outcome == fo2::Outcome::Interrupted);
    CHECK(runner.result().exit_code == 130);
    CHECK(runner.result().message == "interrupted; run again to resume");
#endif
}

static void test_stop_file() {
    // Cancel writes the stop file and nothing else: `polite` ignores every signal (as a Windows console child
    // would not get one), so only the file can end it, with the builder's own words and exit code 130.
    fs::path work = scratch_dir("stop");
    scenario("polite");
    fo2::Runner runner;
    std::string stop;
    CHECK(start_with_stop_file(runner, work, stop));
    CHECK(stop.find("stop-") != std::string::npos);
    CHECK(fs::path(stop).parent_path() == work / "state");
    CHECK(!fs::exists(stop));  // chosen, not yet created
    CHECK(wait_for_lift(runner));
    runner.cancel();
    CHECK(runner.state() == fo2::State::Cancelling);
    CHECK(pump(runner, 10000));
    CHECK(runner.state() == fo2::State::Failed);
    CHECK(runner.result().outcome == fo2::Outcome::Interrupted);
    CHECK(runner.result().exit_code == 130);
    CHECK(runner.result().message == "interrupted; run again to resume");
    CHECK(!fs::exists(stop));  // the launcher removes its own file after the exit

    // Each invocation gets a different name.
    std::string error;
    std::string again = fo2::new_stop_file(work.generic_string(), error);
    CHECK(!again.empty() && again != stop);

    // The slow scenario takes the same road (and SIGTERM was not needed).
    scenario("slow");
    CHECK(start_with_stop_file(runner, work, stop));
    CHECK(wait_for_lift(runner));
    runner.cancel();
    CHECK(pump(runner, 10000));
    CHECK(runner.result().outcome == fo2::Outcome::Interrupted);
    CHECK(runner.result().exit_code == 130);

    // A stubborn builder ignores the file too: the timeout kills it.
    scenario("stubborn");
    runner.set_cancel_timeout_ms(400);
    CHECK(start_with_stop_file(runner, work, stop));
    CHECK(wait_for_lift(runner));
    runner.cancel();
    CHECK(pump(runner, 10000));
    CHECK(runner.result().outcome == fo2::Outcome::Forced);
    std::error_code ec;
    fs::remove_all(work, ec);
}

static void test_stop_file_exists_at_start() {
    // A file that is already there: the builder stops at once with 130 (so a request cannot be lost in a race).
    fs::path work = scratch_dir("stop_early");
    scenario("slow");
    fo2::Runner runner;
    fo2::Settings s = settings();
    s.work = work.generic_string();
    std::string error;
    s.stop_file = fo2::new_stop_file(s.work, error);
    { std::ofstream(s.stop_file) << "stop\n"; }
    runner.set_stop_file(s.stop_file);
    CHECK(runner.start(fo2::builder_argv(s, fo2::build_args(s)), false, "", error));
    CHECK(pump(runner, 10000));
    CHECK(runner.result().outcome == fo2::Outcome::Interrupted);
    CHECK(runner.result().exit_code == 130);
    std::error_code ec;
    fs::remove_all(work, ec);
}

static void test_args_stop_file() {
    fo2::Settings s = settings();
    CHECK(fo2::build_args(s).size() == 6);  // no stop file: unchanged
    s.stop_file = "w/state/stop-1-2";
    auto args = fo2::build_args(s);
    CHECK(args.size() == 8 && args[6] == "--stop-file" && args[7] == "w/state/stop-1-2");
    CHECK(fo2::check_args(s).size() == 3);  // a game check is too short to need one
}

static void test_play() {
    std::string error;
    fs::path out = scratch_dir("play");
    CHECK(!fo2::launch_game(out.generic_string(), error));  // nothing installed
    CHECK(error.find("not installed") != std::string::npos);
    CHECK(fo2::game_exe_path("x").find(fo2::game_exe_name()) != std::string::npos);
#ifndef _WIN32
    // The "game" is a script that records its working directory and its arguments.
    fs::path exe = out / "fake-game.sh";
    {
        std::ofstream sh(exe, std::ios::binary);
        sh << "#!/bin/sh\n{ pwd; echo \"args=$#\"; } > record.txt\n";
    }
    fs::permissions(exe, fs::perms::owner_all);
    CHECK(fo2::launch_game(out.generic_string(), error, "fake-game.sh"));
    fs::path record = out / "record.txt";
    for (int i = 0; i < 400 && !fs::exists(record); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    std::string cwd, argc;
    {
        std::ifstream in(record);
        std::getline(in, cwd);
        std::getline(in, argc);
    }
    CHECK(fs::equivalent(cwd, out));
    CHECK(argc == "args=0");
#endif
    std::error_code ec;
    fs::remove_all(out, ec);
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
#ifndef _WIN32  // on Windows the soft stop ends even an interpreter that ignores signals; see test_cancel
    CHECK(runner.result().outcome == fo2::Outcome::Forced);
    CHECK(runner.result().message == "Stopped without a clean exit");
#endif

    // A second cancel kills at once
    CHECK(start(runner, false));
    for (int i = 0; i < 2000 && runner.stage() != "lift"; ++i) {
        runner.update();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    runner.cancel();
    runner.cancel();
    CHECK(pump(runner, 5000));
#ifndef _WIN32  // a Windows soft stop may already have ended it before the second call
    CHECK(runner.result().outcome == fo2::Outcome::Forced);
#endif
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
    std::string text;
    {
        std::ifstream in(file, std::ios::binary);
        text.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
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
    test_stop_file();
    test_stop_file_exists_at_start();
    test_args_stop_file();
    test_play();
    test_spawn_failure();
    test_argv();
    if (failures) std::fprintf(stderr, "%d check(s) failed\n", failures);
    else std::puts("runner tests passed");
    return failures ? 1 : 0;
}
