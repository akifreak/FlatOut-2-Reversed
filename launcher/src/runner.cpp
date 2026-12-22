#include "fo2/runner.h"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_properties.h>

#include <filesystem>
#include <fstream>

namespace fo2 {

using Clock = std::chrono::steady_clock;

const char *state_name(State state) {
    switch (state) {
    case State::Idle: return "idle";
    case State::Checking: return "checking";
    case State::Building: return "building";
    case State::Cancelling: return "cancelling";
    case State::Done: return "done";
    case State::Failed: return "failed";
    }
    return "?";
}

std::string format_line(const Line &line) {
    if (line.kind == Kind::Other) return line.message;
    std::string text = "[fo2build] " + line.stage + " ";
    text += line.percent < 0 ? "-" : std::to_string(line.percent);
    if (!line.message.empty()) text += " " + line.message;
    return text;
}

struct Runner::Child {
    SDL_Process *process = nullptr;
    std::thread reader;
    std::mutex mutex;
    std::vector<Line> queue;
    std::atomic<bool> finished{false};
    std::atomic<int> exit_code{-1};
};

Runner::Runner() = default;

Runner::~Runner() {
    if (child_) {
        if (!child_->finished) SDL_KillProcess(child_->process, true);
        if (child_->reader.joinable()) child_->reader.join();
        SDL_DestroyProcess(child_->process);
    }
}

void Runner::reset_run() {
    result_ = Result{};
    stage_.clear();
    message_.clear();
    failed_message_.clear();
    done_message_.clear();
    percent_ = -1;
    heartbeat_ = -1;
    stages_.clear();
    log_.clear();
    forced_ = saw_done_ = saw_failed_ = false;
}

bool Runner::start(const std::vector<std::string> &argv, bool check, const std::string &stderr_log, std::string &error) {
    if (running()) {
        error = "a run is already active";
        return false;
    }
    if (argv.empty()) {
        error = "no program to run";
        return false;
    }
    reset_run();
    stop_file_ = next_stop_file_;  // belongs to this run only
    next_stop_file_.clear();
    if (check) check_ = Result{};
    state_ = State::Idle;
    started_ = last_news_ = Clock::now();

    std::vector<const char *> args;
    for (const std::string &arg : argv) args.push_back(arg.c_str());
    args.push_back(nullptr);

    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args.data());
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_IOStream *log = nullptr;
    if (!stderr_log.empty()) log = SDL_IOFromFile(stderr_log.c_str(), "ab");
    if (log) {
        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_POINTER, log);
        SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_REDIRECT);
    } else {
        SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
    }
    SDL_Process *process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (log) SDL_CloseIO(log);
    if (!process) {
        error = std::string("cannot start ") + argv[0] + ": " + SDL_GetError();
        result_.outcome = Outcome::Unexpected;
        result_.message = error;
        if (check) check_ = result_;
        else state_ = State::Failed;
        return false;
    }

    if (child_) {  // the previous, finished run
        if (child_->reader.joinable()) child_->reader.join();
        SDL_DestroyProcess(child_->process);
    }
    child_ = std::make_unique<Child>();
    child_->process = process;
    Child *child = child_.get();
    child->reader = std::thread([child]() {
        LineParser parser([child](const Line &line) {
            std::lock_guard<std::mutex> lock(child->mutex);
            child->queue.push_back(line);
        });
        if (SDL_IOStream *out = SDL_GetProcessOutput(child->process)) {
            char buffer[4096];
            for (;;) {  // always drained, so a full pipe never stalls the builder
                size_t got = SDL_ReadIO(out, buffer, sizeof buffer);
                if (got == 0) {
                    // The process pipe is non-blocking: "no data yet" is NOT_READY, anything else is the end.
                    if (SDL_GetIOStatus(out) != SDL_IO_STATUS_NOT_READY) break;
                    SDL_Delay(5);
                    continue;
                }
                parser.feed(std::string_view(buffer, got));
            }
        }
        parser.finish();
        int code = -1;
        SDL_WaitProcess(child->process, true, &code);
        child->exit_code = code;
        child->finished = true;
    });
    checking_ = check;
    state_ = check ? State::Checking : State::Building;
    return true;
}

void Runner::cancel() {
    if (!child_ || !running()) return;
    if (state_ == State::Cancelling) {
        if (!forced_ && !child_->finished) {
            forced_ = true;
            SDL_KillProcess(child_->process, true);
        }
        return;
    }
    state_ = State::Cancelling;
    cancel_at_ = Clock::now();
    if (child_->finished) return;
    bool asked = false;
    if (!stop_file_.empty()) {
        // The builder polls for this file (docs/launcher.md). Creating it is the whole request.
        std::ofstream stop(std::filesystem::u8path(stop_file_), std::ios::binary | std::ios::trunc);
        asked = bool(stop);
        if (asked) stop << "stop\n";
        asked = asked && bool(stop);
    }
    if (asked) return;
#ifdef _WIN32
    // No stop file (a --check-game run, or the file cannot be written). SDL's soft stop on Windows is a console
    // control event that has never been verified there and may reach other processes sharing the console, so this
    // path ends the run for good: those runs are short and write nothing.
    forced_ = true;
    SDL_KillProcess(child_->process, true);
#else
    SDL_KillProcess(child_->process, false);  // SIGTERM
#endif
}

void Runner::apply(const Line &line) {
    log_.push_back(format_line(line));
    last_news_ = Clock::now();
    switch (line.kind) {
    case Kind::Other: return;
    case Kind::Heartbeat:
        heartbeat_ = line.heartbeat_seconds;
        return;
    case Kind::Done:
        saw_done_ = true;
        stage_ = line.stage;
        if (line.percent >= 0) percent_ = line.percent;
        done_message_ = line.message;
        message_ = line.message;
        return;
    case Kind::Failed:
        saw_failed_ = true;
        failed_message_ = line.message;
        message_ = line.message;
        return;
    case Kind::Info:
    case Kind::Progress: break;
    }
    // A stage seen for the first time ends the one before it.
    StageInfo *info = nullptr;
    for (StageInfo &s : stages_) if (s.name == line.stage) info = &s;
    if (!info) {
        for (StageInfo &s : stages_) s.finished = true;
        stages_.push_back({line.stage, -1, false});
        info = &stages_.back();
    }
    stage_ = line.stage;
    if (line.percent >= 0) {
        info->percent = line.percent;
        percent_ = line.percent;
    } else if (line.kind == Kind::Info && percent_ >= 0 && info->percent < 0) {
        percent_ = -1;
    }
    if (!line.message.empty()) message_ = line.message;
}

void Runner::update() {
    if (!child_ || !running()) return;
    for (;;) {
        std::vector<Line> lines;
        {
            std::lock_guard<std::mutex> lock(child_->mutex);
            lines.swap(child_->queue);
        }
        for (const Line &line : lines) apply(line);
        if (!child_->finished) break;
        // finished is set after the last line was queued: one more drain, then done
        std::lock_guard<std::mutex> lock(child_->mutex);
        if (child_->queue.empty()) {
            finish_run();
            return;
        }
    }
    if (state_ == State::Cancelling && !forced_ &&
        Clock::now() - cancel_at_ > std::chrono::milliseconds(cancel_timeout_ms_)) {
        forced_ = true;
        SDL_KillProcess(child_->process, true);
    }
}

void Runner::finish_run() {
    if (child_->reader.joinable()) child_->reader.join();
    ended_ = Clock::now();
    if (!stop_file_.empty()) {  // ours: the builder never deletes it, and the next run gets a new name
        std::error_code ec;
        std::filesystem::remove(std::filesystem::u8path(stop_file_), ec);
        stop_file_.clear();
    }
    Result r;
    r.exit_code = child_->exit_code;
    r.saw_done = saw_done_;
    r.saw_failed = saw_failed_;
    const bool cancelled = state_ == State::Cancelling;
    if (forced_) {
        r.outcome = Outcome::Forced;
        r.message = "Stopped without a clean exit";
    } else if (r.exit_code == 0) {
        r.outcome = Outcome::Success;
        r.message = done_message_.empty() ? "finished" : done_message_;
    } else if (r.exit_code == 1 && saw_failed_) {
        r.outcome = Outcome::Problem;
        r.message = failed_message_;
    } else if (r.exit_code == 130 && (saw_failed_ || cancelled)) {
        r.outcome = Outcome::Interrupted;
        r.message = saw_failed_ ? failed_message_ : "interrupted; run again to resume";
    } else {
        r.outcome = Outcome::Unexpected;
        r.message = "The builder stopped unexpectedly (exit code " + std::to_string(r.exit_code) + ")";
    }
    if (checking_) {
        // a check keeps its own verdict; `validate` lines are the message when it passed
        check_ = r;
        if (r.outcome == Outcome::Success) check_.message = message_;
        state_ = State::Idle;
    } else {
        result_ = r;
        state_ = r.outcome == Outcome::Success ? State::Done : State::Failed;
    }
}

double Runner::elapsed_seconds() const {
    if (!child_) return 0;
    auto end = running() ? Clock::now() : ended_;
    return std::chrono::duration<double>(end - started_).count();
}

double Runner::seconds_since_news() const {
    if (!running()) return 0;
    return std::chrono::duration<double>(Clock::now() - last_news_).count();
}

}  // namespace fo2
