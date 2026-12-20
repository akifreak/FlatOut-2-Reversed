// Performance overlay: frame rate and where the frame time goes, drawn into the back buffer just before Present
// (render thread, the D3D9 device of DXVK). F3 (or Select + R3 on the pad) cycles off -> frame rate ->
// everything; FO2_PERF=0/1/2 picks the mode at start, FO2_PERF_LOG=<file> writes the numbers as CSV (one row per
// half second, with the overlay on or off).
//
//   FPS, ms       presents per second, average frame time
//   1% low, max   over the last two seconds: the 99th percentile frame time as a frame rate, the longest frame
//   CPU game      the game thread's time per frame, less its waits for the render thread (Present, synchronous
//                 calls), Sleep and guest mutexes: the lifted game code, its D3D9 calls and file reads
//   CPU render    the render thread's time per frame (replaying the game's D3D9 calls into DXVK), less its idle
//                 time and the time Present blocks
//   GPU           timestamp queries at the start and the end of each frame. DXVK submits a frame's commands
//                 mostly at Present, so this is close to the GPU's work for the frame (it counts idle gaps
//                 when DXVK had to flush earlier)
//   wait          how long Present blocks the render thread: the GPU or the display (vsync) is the limit
//   draws         draw calls per frame
#include <d3d9.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "imgui.h"
#include "backends/imgui_impl_dx9.h"

extern "C" uint64_t nfsWaitTotal(int kind);   // dxvk_host.cpp: the wait counters (nfsWaitAdd)
extern "C" { uint32_t g_fo2PerfDraws = 0; }   // counted by d3d9_render_thread.inc

namespace {
using Clock = std::chrono::steady_clock;

std::atomic<int> g_mode{-1};   // 0 off, 1 frame rate, 2 everything; -1: FO2_PERF not read yet
std::atomic<int> g_settingSeen{-1};
}  // namespace
// Settings.Visual.PerformanceOverlay (the game's graphics options, guest_settings.inc: setting 4), -1 before the game's
// settings are there. A change made in the menu becomes the mode; F3 sets the setting (saved with the game's options).
extern "C" int fo2SettingGet(uint32_t setting);
extern "C" void fo2SettingSet(uint32_t setting, int value);
namespace {
int perfMode() {
    int mode = g_mode.load();
    if (mode < 0) {
        const char* e = std::getenv("FO2_PERF");
        int want = e ? std::clamp(std::atoi(e), 0, 2) : 0;
        g_mode.compare_exchange_strong(mode, want);
        mode = g_mode.load();
    }
    const int setting = fo2SettingGet(4);
    const int seen = g_settingSeen.load();
    if (setting >= 0 && setting != seen) {
        // The game rereads options.cfg on profile selection. Observe its saved value
        // without changing it so a reload doesn't undo a session-only FO2_PERF.
        if (seen >= 0 || !std::getenv("FO2_PERF")) g_mode = mode = std::clamp(setting, 0, 2);
        g_settingSeen = setting;
    }
    return mode;
}

double ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }

// frame history (render thread only)
constexpr int kHistory = 1024;
double g_frameMs[kHistory], g_gpuMs[kHistory];
uint32_t g_frameCount = 0;
bool g_havePresent = false;
Clock::time_point g_lastPresent, g_presentStart;
// game thread waits: 0 previous Present, 1 synchronous calls, 7 Sleep, 8 guest mutexes; render thread: 4 idle
constexpr int kGameWaits[] = {0, 1, 7, 8};

struct Window {
    Clock::time_point start;
    uint32_t frames = 0;
    double presentMs = 0, gpuMs = 0;
    uint32_t gpuFrames = 0;
    uint64_t draws = 0, gameWait = 0, renderIdle = 0;
} g_window;

struct Stats {
    double fps = 0, frameMs = 0, lowFps = 0, maxMs = 0, gameMs = 0, renderMs = 0, gpuMs = -1, waitMs = 0;
    double draws = 0;
    unsigned width = 0, height = 0;
} g_stats;

uint64_t gameWaitNs() { uint64_t s = 0; for (int k : kGameWaits) s += nfsWaitTotal(k); return s; }

FILE* g_log = nullptr;
Clock::time_point g_logStart;

// GPU timestamps: a ring of query pairs, read a few frames later without waiting
constexpr int kQuerySlots = 8;
struct QuerySlot {
    IDirect3DQuery9* begin = nullptr;
    IDirect3DQuery9* end = nullptr;
    uint32_t frame = 0;
    bool begun = false, ended = false;
};
QuerySlot g_queries[kQuerySlots];
IDirect3DQuery9* g_freqQuery = nullptr;
uint64_t g_frequency = 0;
uint32_t g_querySerial = 0;

IDirect3DDevice9* g_device = nullptr;
ImGuiContext* g_context = nullptr;

void releaseAll() {
    if (g_context) {
        ImGui_ImplDX9_Shutdown();
        ImGui::DestroyContext(g_context);
        g_context = nullptr;
    }
    for (auto& q : g_queries) {
        if (q.begin) q.begin->Release();
        if (q.end) q.end->Release();
        q = {};
    }
    if (g_freqQuery) g_freqQuery->Release();
    g_freqQuery = nullptr;
    g_device = nullptr;
    g_frequency = g_querySerial = g_frameCount = 0;
    g_havePresent = false;
    g_stats = {};
}

void ensureDevice(IDirect3DDevice9* d) {
    if (d == g_device) return;
    releaseAll();
    g_device = d;
    for (auto& q : g_queries)
        if (FAILED(d->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &q.begin)) || FAILED(d->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &q.end))) break;
    if (SUCCEEDED(d->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ, &g_freqQuery))) g_freqQuery->Issue(D3DISSUE_END);
}

// ---- GPU time ----
void queryBegin() {
    if (!g_device) return;
    QuerySlot& q = g_queries[g_querySerial % kQuerySlots];
    if (!q.begin || !q.end) return;
    q.ended = false; // reuse a slot nobody read in time
    q.begun = SUCCEEDED(q.begin->Issue(D3DISSUE_END));
}
void queryEnd() {
    QuerySlot& q = g_queries[g_querySerial % kQuerySlots];
    if (q.begun) {
        q.ended = SUCCEEDED(q.end->Issue(D3DISSUE_END));
        q.frame = g_frameCount - 1;
    }
    ++g_querySerial;
    if (!g_frequency && g_freqQuery) { UINT64 f = 0; if (g_freqQuery->GetData(&f, sizeof f, 0) == S_OK) g_frequency = f; }
    if (!g_frequency) return;
    for (auto& slot : g_queries) {
        if (!slot.ended) continue;
        UINT64 a = 0, b = 0;
        if (slot.begin->GetData(&a, sizeof a, 0) != S_OK || slot.end->GetData(&b, sizeof b, 0) != S_OK) continue;
        slot.begun = slot.ended = false;
        if (b > a) {
            const double elapsed = double(b - a) * 1000.0 / double(g_frequency);
            g_gpuMs[slot.frame % kHistory] = elapsed;
            g_window.gpuMs += elapsed;
            ++g_window.gpuFrames;
        }
    }
}

// ---- statistics ----
void closeWindow(Clock::time_point now) {
    Window& w = g_window;
    const double total = ms(now - w.start);
    if (!w.frames || total <= 0) return;
    Stats& s = g_stats;
    s.fps = w.frames * 1000.0 / total;
    s.frameMs = total / w.frames;
    const uint64_t gameWait = gameWaitNs() - w.gameWait, renderIdle = nfsWaitTotal(4) - w.renderIdle;
    s.gameMs = std::max(0.0, (total - gameWait / 1e6) / w.frames);
    s.renderMs = std::max(0.0, (total - renderIdle / 1e6 - w.presentMs) / w.frames);
    s.waitMs = w.presentMs / w.frames;
    s.gpuMs = w.gpuFrames ? w.gpuMs / w.gpuFrames : -1;
    s.draws = double(w.draws) / w.frames;
    // the last two seconds of frames: the longest, and the 99th percentile
    std::vector<double> recent;
    double sum = 0;
    const uint32_t have = std::min<uint32_t>(g_frameCount, kHistory);
    for (uint32_t i = 0; i < have && sum < 2000.0; ++i) {
        const double f = g_frameMs[(g_frameCount - 1 - i) % kHistory];
        recent.push_back(f); sum += f;
    }
    if (!recent.empty()) {
        std::sort(recent.begin(), recent.end());
        s.maxMs = recent.back();
        const double p99 = recent[std::min(recent.size() - 1, size_t(std::ceil(recent.size() * 0.99)) - 1)];
        s.lowFps = p99 > 0 ? 1000.0 / p99 : 0;
    }
    if (g_log) {
        std::fprintf(g_log, "%.2f,%.1f,%.2f,%.1f,%.2f,%.2f,%.2f,%.2f,%.2f,%.0f,%ux%u\n", ms(now - g_logStart) / 1000.0, s.fps, s.frameMs, s.lowFps,
                     s.maxMs, s.gameMs, s.renderMs, s.gpuMs, s.waitMs, s.draws, s.width, s.height);
        std::fflush(g_log);
    }
}
void openWindow(Clock::time_point now) {
    g_window = Window{};
    g_window.start = now;
    g_window.gameWait = gameWaitNs();
    g_window.renderIdle = nfsWaitTotal(4);
}

// The DX9 backend captures the device state before running draw callbacks.
// Clear the game's texture transforms and write masks inside that state block.
void setupOverlay(const ImDrawList*, const ImDrawCmd*) {
    g_device->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    g_device->SetRenderState(D3DRS_COLORWRITEENABLE, 0xf);
    g_device->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    g_device->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
    g_device->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
    g_device->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
}

constexpr ImU32 white = IM_COL32(248, 249, 246, 255);
constexpr ImU32 grey = IM_COL32(180, 193, 205, 255);
constexpr ImU32 amber = IM_COL32(255, 176, 65, 255);
constexpr ImU32 mint = IM_COL32(79, 228, 199, 255);

struct Panel {
    ImDrawList* list;
    float x, y, scale;

    ImVec2 at(float u, float v) const { return {x + scale * u, y + scale * v}; }

    void label(float u, float v, float size, ImU32 color, const char* text, bool right = false) const {
        ImFont* font = ImGui::GetFont();
        float pixels = std::round(size * scale);
        ImVec2 pos = at(u, v);
        if (right) pos.x -= font->CalcTextSizeA(pixels, FLT_MAX, 0, text).x;
        list->AddText(font, pixels, pos, color, text);
    }

    // One column per frame. Leave gaps for outstanding or missing GPU timestamps.
    void graph(float top, const double* samples, double average, ImU32 color) const {
        constexpr unsigned count = 224;
        const double ceiling = std::max(1.0, std::ceil(average * 2));
        list->AddRectFilled(at(12, top), at(236, top + 36), IM_COL32(0, 0, 0, 90));
        list->AddLine(at(12, top + 18), at(236, top + 18), IM_COL32(255, 255, 255, 38));
        for (unsigned i = 0; i < std::min(count, g_frameCount); ++i) {
            double sample = samples[(g_frameCount - 1 - i) % kHistory];
            if (sample < 0) continue;
            float u = 235.f - i;
            float v = top + 36.f * (1.f - float(std::min(1.0, sample / ceiling)));
            list->AddRectFilled(at(u, v), at(u + 1, top + 36), color & IM_COL32(255, 255, 255, 80));
            list->AddRectFilled(at(u, v), at(u + 1, v + 2), sample > ceiling ? IM_COL32(255, 95, 70, 255) : color);
        }
    }
};

void panel(int mode) {
    const Stats& s = g_stats;
    const bool full = mode == 2;
    const float w = full ? 248 : 164, h = full ? 278 : 39;
    const float scale = std::min({std::max(1.f, s.height / 840.f), s.width / (w + 24), s.height / (h + 60)});
    Panel p{ImGui::GetBackgroundDrawList(), s.width - scale * (w + 12), std::round(s.height * .15f), scale};
    p.list->AddCallback(setupOverlay, nullptr);
    p.list->AddRectFilled(p.at(0, 0), p.at(w, h), IM_COL32(13, 19, 27, 235), 8 * scale);
    p.list->AddRect(p.at(0, 0), p.at(w, h), IM_COL32(255, 255, 255, 47), 8 * scale);
    char buf[64];
    auto number = [&](float u, float v, float size, ImU32 color, const char* fmt, double value) {
        std::snprintf(buf, sizeof buf, fmt, value);
        p.label(u, v, size, color, s.fps && value >= 0 ? buf : "--", true);
    };
    if (!full) {
        number(60, 6, 26, white, "%.0f", s.fps);
        p.label(65, 13, 14, amber, "FPS");
        number(154, 13, 14, grey, "%.1f ms", s.frameMs);
        return;
    }
    for (int u : {14, 20, 26})
        p.list->AddLine(p.at(u, 21), p.at(u + 4, 11), amber, 3 * scale);
    p.label(38, 8, 15, white, "PERFORMANCE");
    std::snprintf(buf, sizeof buf, "%ux%u", s.width, s.height);
    p.label(236, 8, 15, grey, buf, true);
    number(85, 27, 34, white, "%.0f", s.fps);
    p.label(91, 40, 16, amber, "FPS");
    p.label(139, 41, 14, grey, "1% LOW");
    number(236, 36, 21, white, "%.0f", s.lowFps);
    p.label(12, 68, 15, amber, "FRAME");
    number(125, 68, 15, white, s.frameMs >= 100 ? "%.0f ms" : "%.2f ms", s.frameMs);
    number(236, 68, 15, grey, s.maxMs >= 100 ? "Max %.0f ms" : "Max %.1f ms", s.maxMs);
    p.graph(89, g_frameMs, s.frameMs, amber);
    p.label(12, 134, 15, mint, "GPU LOAD");
    number(140, 134, 15, white, "~%.0f%%", s.frameMs && s.gpuMs >= 0 ? std::min(100., 100 * s.gpuMs / s.frameMs) : -1);
    number(236, 134, 15, grey, "%.2f ms", s.gpuMs);
    p.graph(155, g_gpuMs, s.gpuMs, mint);
    p.label(12, 201, 15, grey, "CPU game");
    number(236, 201, 15, white, "%.2f ms", s.gameMs);
    p.label(12, 219, 15, grey, "CPU render");
    number(236, 219, 15, white, "%.2f ms", s.renderMs);
    p.label(12, 237, 15, grey, "Present wait");
    number(236, 237, 15, white, "%.2f ms", s.waitMs);
    p.label(12, 255, 15, grey, "Draw calls");
    number(236, 255, 15, white, "%.0f", s.draws);
}

void draw(IDirect3DDevice9* d, IDirect3DSurface9* back, int mode) {
    if (!g_context) {
        IMGUI_CHECKVERSION();
        g_context = ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = io.LogFilename = nullptr;
        io.Fonts->AddFontDefaultVector();
        ImGui_ImplDX9_Init(d);
    }
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(float(g_stats.width), float(g_stats.height));
    io.DeltaTime = g_frameCount ? std::max(.000001f, float(g_frameMs[(g_frameCount - 1) % kHistory] / 1000)) : 1.f / 60;
    ImGui_ImplDX9_NewFrame();
    ImGui::NewFrame();
    panel(mode);
    ImGui::Render();

    IDirect3DSurface9* rt = nullptr;
    if (FAILED(d->GetRenderTarget(0, &rt))) return;
    D3DVIEWPORT9 viewport{};
    RECT scissor{};
    if (rt != back) {
        d->GetViewport(&viewport);
        d->GetScissorRect(&scissor);
        if (FAILED(d->SetRenderTarget(0, back))) { rt->Release(); return; }
    }
    const HRESULT scene = d->BeginScene();
    ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
    if (SUCCEEDED(scene)) d->EndScene();
    if (rt != back) {
        d->SetRenderTarget(0, rt);
        d->SetViewport(&viewport);
        d->SetScissorRect(&scissor);
    }
    rt->Release();
}
}  // namespace

extern "C" void fo2PerfRelease() { releaseAll(); }

// F3 / the pad combination (main.cpp): off -> frame rate -> everything -> off
bool toggleD3D9FpsCounter() {
    const int next = (perfMode() + 1) % 3;
    g_mode = next;
    fo2SettingSet(4, next);
    g_settingSeen = next;
    std::printf("[FO2] performance overlay %s\n", next == 0 ? "off" : next == 1 ? "frame rate" : "full");
    return next != 0;
}

// Render thread, just before the device's Present (dxvk_host.cpp, dxvkMaybeDumpFrame).
extern "C" void fo2PerfBeforePresent(IDirect3DDevice9* d) {
    const auto now = Clock::now();
    ensureDevice(d);
    if (g_havePresent) {
        g_gpuMs[g_frameCount % kHistory] = -1; // filled when the corresponding timestamp pair arrives
        g_frameMs[g_frameCount++ % kHistory] = ms(now - g_lastPresent);
        ++g_window.frames;
        g_window.draws += g_fo2PerfDraws;
    } else {
        openWindow(now);
    }
    g_lastPresent = now; g_havePresent = true;
    g_fo2PerfDraws = 0;
    queryEnd();
    static const bool logging = [] {
        const char* path = std::getenv("FO2_PERF_LOG");
        if (path && *path) {
            g_log = std::fopen(path, "w");
            if (g_log) std::fprintf(g_log, "time_s,fps,frame_ms,low1_fps,max_ms,cpu_game_ms,cpu_render_ms,gpu_ms,wait_ms,draws,resolution\n");
            else std::printf("[FO2] FO2_PERF_LOG: cannot write %s\n", path);
            g_logStart = Clock::now();
        }
        return g_log != nullptr;
    }();
    const int mode = perfMode();
    const bool update = now - g_window.start >= std::chrono::milliseconds(500);
    IDirect3DSurface9* back = nullptr;
    if ((mode || (logging && update)) && SUCCEEDED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back))) {
        D3DSURFACE_DESC desc{};
        back->GetDesc(&desc);
        g_stats.width = desc.Width;
        g_stats.height = desc.Height;
    }
    if (update) {
        closeWindow(now);
        openWindow(now);
    }
    if (mode && back) draw(d, back, mode);
    if (back) back->Release();
    g_presentStart = Clock::now();
}

// Render thread, right after Present returned.
extern "C" void fo2PerfAfterPresent() {
    if (!g_havePresent) return;
    g_window.presentMs += ms(Clock::now() - g_presentStart);
    queryBegin();
}
