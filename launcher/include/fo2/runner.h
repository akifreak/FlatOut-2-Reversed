// The builder as a child process, and the launcher's state machine. No window code in here: the GUI only reads the
// state and calls start()/cancel()/update(); tests drive it with a fake builder script (docs/launcher.md).
//
//   Idle -> Checking -> Idle            (--check-game; the verdict is in check_result())
//   Idle -> Building -> Done | Failed   (exit code 0 | anything else)
//   Building/Checking -> Cancelling -> Failed   (the stop file, then a forced kill after cancel_timeout_ms; a run
//                                                 without a stop file gets SIGTERM instead)
//
// start() spawns the process through SDL_CreateProcessWithProperties (an argv array, never a shell), stdout is a
// pipe that a reader thread drains at all times and feeds to fo2::LineParser; stderr goes to a log file. The UI thread
// calls update() once per frame to take over what the reader has collected.
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "fo2/progress.h"

namespace fo2 {

enum class State { Idle, Checking, Building, Cancelling, Done, Failed };

const char *state_name(State state);

enum class Outcome {
    None,         // nothing has finished yet
    Success,      // exit code 0
    Problem,      // exit code 1: the `failed` line carries the reason
    Interrupted,  // exit code 130: the builder stopped cleanly on request
    Forced,       // had to be killed after the timeout; no clean exit
    Unexpected,   // any other exit, or a spawn error (crash, kill from outside)
};

struct Result {
    Outcome outcome = Outcome::None;
    int exit_code = -1;
    bool saw_done = false;
    bool saw_failed = false;
    std::string message;  // the builder's own words (failed/done line) or the launcher's description
};

struct StageInfo {
    std::string name;
    int percent = -1;  // last percent seen, -1 none
    bool finished = false;
};

class Runner {
public:
    Runner();
    ~Runner();
    Runner(const Runner &) = delete;
    Runner &operator=(const Runner &) = delete;

    // How long a cooperative cancel may take before the process is killed for good.
    void set_cancel_timeout_ms(int ms) { cancel_timeout_ms_ = ms; }

    // The stop file of the NEXT start() (fo2::new_stop_file; the same path is in the builder's --stop-file). cancel()
    // creates it and waits for the builder to notice; the launcher never deletes it before the run has ended, and
    // removes it afterwards. Empty: cancel() asks with SIGTERM (SDL's soft stop) instead.
    void set_stop_file(const std::string &path) { next_stop_file_ = path; }

    // Start a child: argv[0] is the program. `check` selects the Checking state (a --check-game run), otherwise it is
    // a Building run. stderr_log may be empty (stderr discarded). False with `error` set if it cannot start or if a
    // run is active. A finished run (Done/Failed) is forgotten.
    bool start(const std::vector<std::string> &argv, bool check, const std::string &stderr_log, std::string &error);
    // Ask the builder to stop: write the stop file (SIGTERM without one). A second call, or the timeout, kills it.
    void cancel();
    // UI thread, once per frame: collect lines, notice the exit, apply the cancel timeout.
    void update();

    State state() const { return state_; }
    bool running() const { return state_ == State::Checking || state_ == State::Building || state_ == State::Cancelling; }
    const Result &result() const { return result_; }       // of the last finished build
    const Result &check_result() const { return check_; }  // of the last finished check
    bool check_done() const { return check_.outcome != Outcome::None; }

    const std::string &stage() const { return stage_; }          // current stage, empty before the first line
    int percent() const { return percent_; }                     // of the current stage, -1 unknown
    const std::string &last_message() const { return message_; }  // last non-heartbeat progress message
    const std::vector<StageInfo> &stages() const { return stages_; }
    const std::vector<std::string> &log() const { return log_; }  // every line, garbage included
    double elapsed_seconds() const;
    double seconds_since_news() const;  // since the last line of any kind
    int last_heartbeat_seconds() const { return heartbeat_; }  // N of the last "(running, N s)", -1 none

private:
    struct Child;
    void reset_run();
    void apply(const Line &line);
    void finish_run();

    State state_ = State::Idle;
    bool checking_ = false;
    int cancel_timeout_ms_ = 20000;
    std::unique_ptr<Child> child_;
    std::string next_stop_file_, stop_file_;

    Result result_, check_;
    std::string stage_, message_, failed_message_, done_message_;
    int percent_ = -1;
    int heartbeat_ = -1;
    std::vector<StageInfo> stages_;
    std::vector<std::string> log_;
    std::chrono::steady_clock::time_point started_, last_news_, cancel_at_, ended_;
    bool forced_ = false, saw_done_ = false, saw_failed_ = false;
};

// Text of a line the way the builder printed it (the parser does not keep the raw text).
std::string format_line(const Line &line);

}  // namespace fo2
