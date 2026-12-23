// The launcher's window: SDL3 + Dear ImGui (SDL renderer). All process handling and state lives in fo2::Runner
// (src/runner.cpp); this file only draws and forwards clicks. Portable: SDL and std only (docs/launcher.md).
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>

#include "backends/imgui_impl_sdl3.h"
#include "backends/imgui_impl_sdlrenderer3.h"
#include "fo2/detect.h"
#include "fo2/paths.h"
#include "fo2/runner.h"
#include "fo2/space.h"
#include "imgui.h"

namespace {

constexpr size_t kBuf = 1024;

struct Field {
    char text[kBuf] = {};
    void set(const std::string &value) { std::snprintf(text, kBuf, "%s", value.c_str()); }
    std::string get() const { return text; }
};

// SDL_ShowOpenFolderDialog answers on another thread.
struct FolderPick {
    std::mutex mutex;
    std::string result;
    bool ready = false;
    int target = 0;
};
FolderPick g_pick;

void SDLCALL folder_done(void *, const char *const *list, int) {
    std::lock_guard<std::mutex> lock(g_pick.mutex);
    if (list && list[0]) g_pick.result = list[0];
    g_pick.ready = true;
}

struct Options {
    std::string builder, python, game, work, out, driver, autostart, shot, report;
    bool dry_run = false;
    int frames = -1;
};

bool parse_options(int argc, char **argv, Options &o) {
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto value = [&](std::string &into) {
            if (i + 1 >= argc) return false;
            into = argv[++i];
            return true;
        };
        std::string frames;
        if (a == "--builder") { if (!value(o.builder)) return false; }
        else if (a == "--python") { if (!value(o.python)) return false; }
        else if (a == "--game") { if (!value(o.game)) return false; }
        else if (a == "--work") { if (!value(o.work)) return false; }
        else if (a == "--out") { if (!value(o.out)) return false; }
        else if (a == "--driver") { if (!value(o.driver)) return false; }
        else if (a == "--screenshot") { if (!value(o.shot)) return false; }
        else if (a == "--report") { if (!value(o.report)) return false; }
        else if (a == "--autostart") { if (!value(o.autostart)) return false; }
        else if (a == "--frames") { if (!value(frames)) return false; o.frames = std::atoi(frames.c_str()); }
        else if (a == "--dry-run") o.dry_run = true;
        else return false;
    }
    return true;
}

const char *kStages[] = {"validate", "lift", "compile", "archive", "install"};

struct App {
    fo2::Settings settings;
    Field game, work, out, builder, interpreter;
    int jobs = 0;
    bool dry_run = false;
    fo2::Runner runner;
    std::string log_path;
    std::string checked_game;      // the game folder the last check was for
    bool check_ok = false;
    Uint64 edit_tick = 0;          // last edit of the game field; the check follows after a pause
    bool want_quit = false, quit_popup = false, quit_after_stop = false;
    bool log_follow = true;
    std::string start_error;
    std::string launch_error;
    std::unique_ptr<fo2::Registry> registry = fo2::make_system_registry();
    std::vector<fo2::Candidate> candidates;  // detected installs: they only fill the list, --check-game judges
    fo2::SpaceReport space;
    std::string space_key;
    Uint64 space_tick = 0;

    void detect() { candidates = fo2::detect_games(fo2::system_detect_env(registry.get())); }

    // Free space for the two folders, recomputed when they change and every few seconds while idle.
    void refresh_space(bool force) {
        const std::string key = work.get() + '\n' + out.get();
        const Uint64 now = SDL_GetTicks();
        if (!force && key == space_key && now - space_tick < 3000) return;
        space_key = key;
        space_tick = now;
        space = fo2::check_free_space(work.get(), out.get(), fo2::kProvisionalWorkBytes, fo2::kProvisionalInstallBytes);
    }

    void pull() {
        settings.game = game.get();
        settings.work = work.get();
        settings.out = out.get();
        settings.builder = builder.get();
        settings.interpreter = interpreter.get();
        settings.jobs = jobs;
    }

    bool start(bool check) {
        pull();
        std::string error;
        start_error.clear();
        std::vector<std::string> args;
        settings.stop_file.clear();
        if (dry_run && !check) {
            args = {"--dry-run"};
        } else if (check) {
            args = fo2::check_args(settings);
        } else {
            // One unique stop file per invocation; Cancel writes it (docs/launcher.md, "Cancellation").
            settings.stop_file = fo2::new_stop_file(settings.work, error);
            if (settings.stop_file.empty()) {
                start_error = error;
                return false;
            }
            runner.set_stop_file(settings.stop_file);
            args = fo2::build_args(settings);
        }
        if (!check) fo2::save_settings(settings);
        if (check) checked_game = settings.game;
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::u8path(fo2::config_dir()), ec);
        if (!runner.start(fo2::builder_argv(settings, args), check, log_path, error)) {
            start_error = error;
            return false;
        }
        return true;
    }

    void play() {
        launch_error.clear();
        fo2::launch_game(out.get(), launch_error);  // the install folder as working directory, no arguments
    }
};

void colored(const ImVec4 &color, const char *fmt, const std::string &text) {
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::TextWrapped(fmt, text.c_str());
    ImGui::PopStyleColor();
}

const ImVec4 kGreen(0.35f, 0.85f, 0.4f, 1), kRed(1.0f, 0.4f, 0.4f, 1), kYellow(1.0f, 0.85f, 0.3f, 1),
    kGrey(0.65f, 0.65f, 0.65f, 1);

void path_row(App &app, const char *label, Field &field, int id, SDL_Window *window, bool editable) {
    ImGui::PushID(id);
    if (label[0] != '#') ImGui::TextUnformatted(label);
    ImGui::SetNextItemWidth(-110);
    ImGuiInputTextFlags flags = editable ? 0 : ImGuiInputTextFlags_ReadOnly;
    if (ImGui::InputText("##field", field.text, kBuf, flags) && id == 0) app.edit_tick = SDL_GetTicks();
    ImGui::SameLine();
    if (ImGui::Button("Browse...") && editable) {
        g_pick.target = id;
        SDL_ShowOpenFolderDialog(folder_done, nullptr, window, field.text[0] ? field.text : nullptr, false);
    }
    ImGui::PopID();
}

void draw(App &app, SDL_Window *window) {
    fo2::Runner &r = app.runner;
    const bool busy = r.running();

    {   // result of a folder dialog
        std::lock_guard<std::mutex> lock(g_pick.mutex);
        if (g_pick.ready) {
            if (!g_pick.result.empty()) {
                Field &f = g_pick.target == 0 ? app.game : g_pick.target == 1 ? app.work : app.out;
                f.set(g_pick.result);
                if (g_pick.target == 0) app.edit_tick = SDL_GetTicks();
            }
            g_pick.ready = false;
            g_pick.result.clear();
        }
    }

    ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::Begin("FlatOut 2 Recomp", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    // --- game folder and its validity
    ImGui::TextUnformatted("1. Your FlatOut 2 folder");
    ImGui::BeginDisabled(busy);
    path_row(app, "##game", app.game, 0, window, true);
    ImGui::EndDisabled();
    app.pull();
    const std::string game = app.settings.game;
    const bool checked_this = app.checked_game == game;
    if (game.empty()) {
        colored(kGrey, "%s", "Pick the folder that contains FlatOut2.exe (version 2.1.0.9).");
    } else if (!fo2::game_folder_plausible(game)) {
        colored(kRed, "%s", "No FlatOut2.exe in this folder.");
    } else if (r.state() == fo2::State::Checking && checked_this) {
        colored(kYellow, "%s", "Checking...");
    } else if (checked_this && r.check_done()) {
        const fo2::Result &c = r.check_result();
        if (c.outcome == fo2::Outcome::Success) colored(kGreen, "OK: %s", c.message);
        else colored(kRed, "Not usable: %s", c.message);
        app.check_ok = c.outcome == fo2::Outcome::Success;
    } else {
        colored(kGrey, "%s", "Not checked yet.");
    }
    if (!(checked_this && r.check_done())) app.check_ok = false;
    ImGui::BeginDisabled(busy || !fo2::game_folder_plausible(game));
    if (ImGui::Button("Check again")) app.start(true);
    ImGui::EndDisabled();
    // debounce: check a plausible folder shortly after the last edit
    if (!busy && app.edit_tick && SDL_GetTicks() - app.edit_tick > 600) {
        app.edit_tick = 0;
        if (fo2::game_folder_plausible(game) && !checked_this) app.start(true);
    }

    if (ImGui::TreeNodeEx("Found on this PC", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (app.candidates.empty()) colored(kGrey, "%s", "Nothing found (Steam, GOG, Heroic, Lutris); use Browse.");
        ImGui::BeginDisabled(busy);
        for (size_t i = 0; i < app.candidates.size(); ++i) {
            const fo2::Candidate &c = app.candidates[i];
            ImGui::PushID((int)i);
            if (ImGui::Selectable((c.source + ": " + c.path).c_str(), c.path == game)) {
                app.game.set(c.path);
                app.edit_tick = SDL_GetTicks();
            }
            ImGui::PopID();
        }
        if (ImGui::SmallButton("Search again")) app.detect();
        ImGui::EndDisabled();
        ImGui::TreePop();
    }

    // --- folders
    ImGui::Separator();
    ImGui::TextUnformatted("2. Folders (outside the game folder)");
    ImGui::BeginDisabled(busy);
    path_row(app, "Work folder (several GB)", app.work, 1, window, true);
    path_row(app, "Install folder", app.out, 2, window, true);
    ImGui::EndDisabled();
    bool overlap = fo2::paths_overlap(app.settings.work, game) || fo2::paths_overlap(app.settings.out, game) ||
                   fo2::paths_overlap(app.settings.work, app.settings.out);
    if (overlap) colored(kRed, "%s", "The folders must not be the same or inside each other (the builder refuses this).");
    if (!busy) app.refresh_space(false);
    if (!app.space.message.empty()) colored(app.space.ok ? kGrey : kRed, "%s", app.space.message);
    if (ImGui::CollapsingHeader("Advanced")) {
        ImGui::BeginDisabled(busy);
        ImGui::TextUnformatted("Builder (fo2build.py)");
        ImGui::SetNextItemWidth(-110);
        ImGui::InputText("##builder", app.builder.text, kBuf);
        ImGui::TextUnformatted("Python interpreter");
        ImGui::SetNextItemWidth(-110);
        ImGui::InputText("##python", app.interpreter.text, kBuf);
        ImGui::SetNextItemWidth(120);
        ImGui::InputInt("Compile jobs (0 = auto)", &app.jobs);
        if (app.jobs < 0) app.jobs = 0;
        ImGui::EndDisabled();
        std::error_code ec;
        if (!std::filesystem::is_regular_file(std::filesystem::u8path(app.builder.get()), ec))
            colored(kRed, "Builder not found: %s", app.builder.get());
    }

    // --- build
    ImGui::Separator();
    ImGui::TextUnformatted("3. Build");
    const bool can_build = !busy && !overlap && (app.dry_run || (app.check_ok && app.space.ok));
    ImGui::BeginDisabled(!can_build);
    if (ImGui::Button(app.dry_run ? "Show plan (dry run)" : "Build", ImVec2(160, 0))) app.start(false);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!busy);
    if (ImGui::Button(r.state() == fo2::State::Cancelling ? "Kill now" : "Cancel", ImVec2(120, 0))) r.cancel();
    ImGui::EndDisabled();
    if (!app.start_error.empty()) colored(kRed, "%s", app.start_error);
    if (!busy && !app.check_ok && !app.dry_run) {
        ImGui::SameLine();
        colored(kGrey, "%s", "(needs a checked game folder)");
    }

    const bool show_progress = r.state() != fo2::State::Idle || !r.log().empty();
    if (show_progress) {
        // stage list
        for (const char *name : kStages) {
            const fo2::StageInfo *info = nullptr;
            for (const fo2::StageInfo &s : r.stages()) if (s.name == name) info = &s;
            const bool all_done = r.state() == fo2::State::Done;
            const char *mark = all_done || (info && info->finished) ? "[x]" : (info ? "[>]" : "[ ]");
            ImGui::Text("%s %s", mark, name);
            ImGui::SameLine(0, 24);
        }
        ImGui::NewLine();
        const float fraction = r.state() == fo2::State::Done ? 1.0f : r.percent() / 100.0f;
        char overlay[160];
        std::snprintf(overlay, sizeof overlay, "%s%s%s", r.stage().empty() ? "starting" : r.stage().c_str(),
                      r.percent() >= 0 ? "  " : "", r.percent() >= 0 ? (std::to_string(r.percent()) + " %").c_str() : "");
        ImGui::ProgressBar(r.percent() < 0 && busy ? -1.0f * (float)ImGui::GetTime() : fraction, ImVec2(-1, 0), overlay);
        if (!r.last_message().empty()) ImGui::TextWrapped("%s", r.last_message().c_str());

        if (busy) {
            ImGui::Text("running for %d s", (int)r.elapsed_seconds());
            ImGui::SameLine();
            const int quiet = (int)r.seconds_since_news();
            if (r.state() == fo2::State::Cancelling) colored(kYellow, "%s", "Stopping...");
            else if (quiet > 180) {
                ImGui::PushStyleColor(ImGuiCol_Text, kYellow);
                ImGui::Text("no news for %d s (long steps are quiet; still waiting)", quiet);
                ImGui::PopStyleColor();
            } else {
                ImGui::PushStyleColor(ImGuiCol_Text, kGreen);
                ImGui::TextUnformatted(r.last_heartbeat_seconds() >= 0 ? "alive" : "running");
                ImGui::PopStyleColor();
                if (r.last_heartbeat_seconds() >= 0) {
                    ImGui::SameLine();
                    ImGui::Text("(last heartbeat: step running %d s, %d s ago)", r.last_heartbeat_seconds(), quiet);
                }
            }
        }
    }

    // --- result
    if (r.state() == fo2::State::Done || r.state() == fo2::State::Failed) {
        ImGui::Separator();
        const fo2::Result &res = r.result();
        if (res.outcome == fo2::Outcome::Success) {
            colored(kGreen, "Done: %s", res.message);
            if (ImGui::Button("Play", ImVec2(160, 0))) app.play();
            if (!app.launch_error.empty()) colored(kRed, "%s", app.launch_error);
        } else if (res.outcome == fo2::Outcome::Interrupted) {
            colored(kYellow, "Stopped: %s", res.message);
        } else {
            colored(kRed, "Failed: %s", res.message);
            ImGui::Text("exit code %d. Details in the log below and in %s", res.exit_code, app.log_path.c_str());
        }
    }

    // --- log
    ImGui::Separator();
    ImGui::Text("Log (%d lines)", (int)r.log().size());
    ImGui::SameLine();
    ImGui::Checkbox("Follow", &app.log_follow);
    ImGui::BeginChild("log", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    ImGuiListClipper clipper;
    clipper.Begin((int)r.log().size());
    while (clipper.Step())
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) ImGui::TextUnformatted(r.log()[i].c_str());
    if (app.log_follow && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4.0f) ImGui::SetScrollHereY(1.0f);
    ImGui::EndChild();

    // --- closing during a build
    if (app.want_quit) {
        app.want_quit = false;
        if (busy) { app.quit_popup = true; ImGui::OpenPopup("Stop the build?"); }
        else app.quit_after_stop = true;
    }
    if (ImGui::BeginPopupModal("Stop the build?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Closing now cancels the build. It resumes where it stopped next time.");
        if (ImGui::Button("Stop and quit")) {
            r.cancel();
            app.quit_after_stop = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Keep building")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::End();
}

// The Windows exe has no console, so stderr is lost: with --report every failure also goes into the report file.
void report_text(const Options &opt, const std::string &text) {
    if (opt.report.empty()) return;
    if (std::FILE *file = std::fopen(opt.report.c_str(), "ab")) {
        std::fputs(text.c_str(), file);
        std::fclose(file);
    }
}

}  // namespace

int main(int argc, char **argv) {
    Options opt;
    if (!parse_options(argc, argv, opt)) {
        std::fprintf(stderr,
                     "usage: fo2_launcher [--builder fo2build.py] [--python interpreter] [--game dir] [--work dir]\n"
                     "                    [--out dir] [--dry-run] [--frames N] [--driver name] [--autostart check|build]\n                    [--screenshot file.bmp] [--report file]\n");
        return 2;
    }
    if (!opt.driver.empty()) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, opt.driver.c_str());
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        report_text(opt, std::string("SDL_Init failed: ") + SDL_GetError() + "\n");
        return 1;
    }
    SDL_Window *window = nullptr;
    SDL_Renderer *renderer = nullptr;
    if (!SDL_CreateWindowAndRenderer("FlatOut 2 Recomp", 900, 720, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY,
                                     &window, &renderer)) {
        std::fprintf(stderr, "window: %s\n", SDL_GetError());
        report_text(opt, std::string("window failed: ") + SDL_GetError() + "\n");
        SDL_Quit();
        return 1;
    }
    SDL_SetRenderVSync(renderer, 1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::StyleColorsDark();
    const float scale = SDL_GetWindowDisplayScale(window);
    if (scale > 0) {
        ImGui::GetStyle().ScaleAllSizes(scale);
        ImGui::GetStyle().FontScaleDpi = scale;
    }
    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);

    int status = 0;
    {
        App app;
        app.settings = fo2::default_settings(opt.builder);
        fo2::load_settings(app.settings);
        if (!opt.builder.empty()) app.settings.builder = opt.builder;
        if (!opt.python.empty()) app.settings.interpreter = opt.python;
        else if (!opt.builder.empty() && app.settings.interpreter.empty())
            app.settings.interpreter = fo2::default_interpreter(opt.builder);
        if (!opt.game.empty()) app.settings.game = opt.game;
        if (!opt.work.empty()) app.settings.work = opt.work;
        if (!opt.out.empty()) app.settings.out = opt.out;
        app.dry_run = opt.dry_run;
        app.game.set(app.settings.game);
        app.work.set(app.settings.work);
        app.out.set(app.settings.out);
        app.builder.set(app.settings.builder);
        app.interpreter.set(app.settings.interpreter);
        app.jobs = app.settings.jobs;
        app.log_path = (std::filesystem::u8path(fo2::config_dir()) / "builder-stderr.log").generic_u8string();
        app.edit_tick = app.game.text[0] ? SDL_GetTicks() : 0;
        app.detect();
        app.refresh_space(true);
        app.runner.set_cancel_timeout_ms(20000);

        bool running = true;
        int frame = 0;
        while (running) {
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                ImGui_ImplSDL3_ProcessEvent(&event);
                if (event.type == SDL_EVENT_QUIT ||
                    (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(window)))
                    app.want_quit = true;
            }
            app.runner.update();
            if (app.quit_after_stop && !app.runner.running()) running = false;

            if (frame == 1 && opt.autostart == "check") app.start(true);
            if (frame == 1 && opt.autostart == "build") {
                app.edit_tick = 0;
                app.check_ok = true;
                app.start(false);
            }

            ImGui_ImplSDLRenderer3_NewFrame();
            ImGui_ImplSDL3_NewFrame();
            ImGui::NewFrame();
            draw(app, window);
            ImGui::Render();
            SDL_SetRenderDrawColor(renderer, 24, 24, 28, 255);
            SDL_RenderClear(renderer);
            ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
            if (!opt.shot.empty() && opt.frames >= 0 && frame + 1 >= opt.frames) {  // last frame: save a BMP
                if (SDL_Surface *surface = SDL_RenderReadPixels(renderer, nullptr)) {
                    SDL_SaveBMP(surface, opt.shot.c_str());
                    SDL_DestroySurface(surface);
                }
            }
            SDL_RenderPresent(renderer);

            ++frame;
            // A smoke run that builds waits for the builder (Python starts slowly on Windows), up to ~25 s.
            const bool waiting = opt.autostart == "build" && app.runner.running() && frame < 3000;
            if (opt.frames >= 0 && frame >= opt.frames && !waiting) running = false;
            else SDL_Delay(8);
        }
        if (app.runner.running()) {
            app.runner.cancel();
            app.runner.cancel();  // leaving: no waiting for a polite stop
            for (int i = 0; i < 500 && app.runner.running(); ++i) {
                app.runner.update();
                SDL_Delay(10);
            }
        }
        if (opt.frames >= 0) {  // headless runs report what the builder did
            char text[160];
            std::snprintf(text, sizeof text, "state=%s outcome=%d exit=%d lines=%d\n", fo2::state_name(app.runner.state()),
                          (int)app.runner.result().outcome, app.runner.result().exit_code, (int)app.runner.log().size());
#ifdef _WIN32
            if (opt.report.empty())  // the Windows exe may have no console: a bad stdout must not matter
#endif
                std::fputs(text, stdout);
            // The Windows exe has no console: --report is how a test reads the result.
            if (!opt.report.empty()) {
                if (std::FILE *file = std::fopen(opt.report.c_str(), "wb")) {
                    std::fputs(text, file);
                    std::fclose(file);
                }
                // The tail of the builder's log says why a build did not finish.
                const auto &lines = app.runner.log();
                const size_t first = lines.size() > 12 ? lines.size() - 12 : 0;
                for (size_t i = first; i < lines.size(); ++i) report_text(opt, "log: " + lines[i] + "\n");
            }
            // A smoke run that was told to build must have built.
            if (opt.autostart == "build" && app.runner.state() != fo2::State::Done) status = 1;
        }
        if (!app.runner.running()) app.pull();
    }

    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return status;
}
