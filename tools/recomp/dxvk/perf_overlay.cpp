// Performance overlay: frame rate and where the frame time goes, drawn into the back buffer just before Present
// (render thread, the D3D9 device of DXVK). F3 (or Select + R3 / L2 + R2 on the pad) cycles off -> frame rate ->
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
// A frame time graph follows (bars green up to 1.5x the average, yellow to 3x, red beyond: the stutters).
//
// The text is DXVK's HUD font (Source Code Pro as a signed distance field, external/dxvk/src/dxvk/hud), drawn with
// the fixed-function pipeline: an alpha test at the glyph edge, a lower one in black for the outline. The game's
// device state is kept in a D3DSBT_ALL state block, created before and applied after.
#include <d3d9.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

// in a namespace of its own: libdxvk_d3d9 has the same symbols
namespace fo2perf {
#include "dxvk_hud_font.cpp"
}

extern "C" uint64_t nfsWaitTotal(int kind);   // dxvk_host.cpp: the wait counters (nfsWaitAdd)
extern "C" uint32_t g_fo2PerfDraws = 0;       // draw calls, counted by the render thread (d3d9_render_thread.inc)

namespace {
using Clock = std::chrono::steady_clock;
using fo2perf::dxvk::hud::g_hudFont;
using fo2perf::dxvk::hud::HudGlyph;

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
    if (setting >= 0 && setting != g_settingSeen.load()) {
        if (g_settingSeen.load() < 0 && std::getenv("FO2_PERF")) fo2SettingSet(4, mode);   // FO2_PERF wins at the start
        else g_mode = mode = std::clamp(setting, 0, 2);
        g_settingSeen = fo2SettingGet(4);
    }
    return mode;
}

double ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }

// frame history (render thread only)
constexpr int kHistory = 1024;
double g_frameMs[kHistory];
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
bool g_windowOpen = false;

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
struct QuerySlot { IDirect3DQuery9* begin = nullptr; IDirect3DQuery9* end = nullptr; bool begun = false, ended = false; };
QuerySlot g_queries[kQuerySlots];
IDirect3DQuery9* g_freqQuery = nullptr;
uint64_t g_frequency = 0;
uint32_t g_querySerial = 0;

IDirect3DDevice9* g_device = nullptr;
IDirect3DTexture9* g_font = nullptr;
bool g_failed = false;
const HudGlyph* g_glyph[128];

void releaseAll() {
    for (auto& q : g_queries) { if (q.begin) q.begin->Release(); if (q.end) q.end->Release(); q = QuerySlot{}; }
    if (g_freqQuery) g_freqQuery->Release();
    if (g_font) g_font->Release();
    g_freqQuery = nullptr; g_font = nullptr; g_frequency = 0;
}

bool ensureDevice(IDirect3DDevice9* d) {
    if (d == g_device) return !g_failed;
    releaseAll();
    g_device = d; g_failed = false;
    for (uint32_t i = 0; i < g_hudFont.charCount; ++i) {
        const HudGlyph& g = g_hudFont.glyphs[i];
        if (g.codePoint < 128) g_glyph[g.codePoint] = &g;
    }
    for (auto& q : g_queries)
        if (FAILED(d->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &q.begin)) || FAILED(d->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &q.end))) break;
    if (SUCCEEDED(d->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ, &g_freqQuery))) g_freqQuery->Issue(D3DISSUE_END);
    return true;
}

bool ensureDrawResources(IDirect3DDevice9* d) {
    if (g_font) return true;
    if (g_failed) return false;
    const UINT tw = 512, th = 176;   // the atlas is 510x172
    if (FAILED(d->CreateTexture(tw, th, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_font, nullptr))) {
        std::printf("[FO2] performance overlay: no font texture\n");
        g_failed = true; releaseAll(); return false;
    }
    D3DLOCKED_RECT lr{};
    if (SUCCEEDED(g_font->LockRect(0, &lr, nullptr, 0))) {
        for (UINT y = 0; y < th; ++y) {
            uint32_t* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(lr.pBits) + size_t(y) * lr.Pitch);
            for (UINT x = 0; x < tw; ++x) {
                const uint32_t a = (x < g_hudFont.width && y < g_hudFont.height) ? g_hudFont.texture[y * g_hudFont.width + x] : 0;
                row[x] = (a << 24) | 0xFFFFFFu;
            }
        }
        g_font->UnlockRect(0);
    }
    return true;
}

// ---- GPU time ----
void queryBegin() {
    if (!g_device) return;
    QuerySlot& q = g_queries[g_querySerial % kQuerySlots];
    if (!q.begin || !q.end) return;
    q.begun = true; q.ended = false;   // a slot nobody read in time is simply reused
    q.begin->Issue(D3DISSUE_END);
}
void queryEnd() {
    QuerySlot& q = g_queries[g_querySerial % kQuerySlots];
    if (q.begun && q.end) { q.end->Issue(D3DISSUE_END); q.ended = true; }
    ++g_querySerial;
    if (!g_frequency && g_freqQuery) { UINT64 f = 0; if (g_freqQuery->GetData(&f, sizeof f, 0) == S_OK) g_frequency = f; }
    if (!g_frequency) return;
    for (auto& slot : g_queries) {
        if (!slot.ended) continue;
        UINT64 a = 0, b = 0;
        if (slot.begin->GetData(&a, sizeof a, 0) != S_OK || slot.end->GetData(&b, sizeof b, 0) != S_OK) continue;
        slot.begun = slot.ended = false;
        if (b > a) { g_window.gpuMs += double(b - a) * 1000.0 / double(g_frequency); ++g_window.gpuFrames; }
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
    g_windowOpen = true;
}

// ---- drawing ----
struct Vertex { float x, y, z, rhw; D3DCOLOR color; float u, v; };
constexpr DWORD kFvf = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;
std::vector<Vertex> g_solid, g_text;

void quad(std::vector<Vertex>& out, float x0, float y0, float x1, float y1, D3DCOLOR c, float u0 = 0, float v0 = 0, float u1 = 0, float v1 = 0) {
    x0 -= 0.5f; y0 -= 0.5f; x1 -= 0.5f; y1 -= 0.5f;   // D3D9 pixel centres
    const Vertex a{x0, y0, 0, 1, c, u0, v0}, b{x1, y0, 0, 1, c, u1, v0}, cc{x1, y1, 0, 1, c, u1, v1}, d{x0, y1, 0, 1, c, u0, v1};
    out.insert(out.end(), {a, b, cc, a, cc, d});
}

struct Layout { float size, scale, advance, line, pad, x, y; };
void text(const Layout& l, float col, float row, const char* s, D3DCOLOR color) {
    float pen = l.x + l.pad + col * l.advance;
    const float baseline = l.y + l.pad + row * l.line + 28.0f * l.scale;
    for (; *s; ++s, pen += l.advance) {
        const unsigned ch = static_cast<unsigned char>(*s);
        const HudGlyph* g = ch < 128 ? g_glyph[ch] : nullptr;
        if (!g || ch == ' ') continue;
        const float x0 = pen - g->originX * l.scale, y0 = baseline - g->originY * l.scale;
        quad(g_text, x0, y0, x0 + g->w * l.scale, y0 + g->h * l.scale, color, g->x / 512.0f, g->y / 176.0f, (g->x + g->w) / 512.0f,
             (g->y + g->h) / 176.0f);
    }
}

void draw(IDirect3DDevice9* d, int mode) {
    const Stats& s = g_stats;
    const unsigned W = s.width, H = s.height;
    if (!W || !H || !ensureDrawResources(d)) return;
    Layout l{};
    l.size = std::clamp(std::round(H * 0.0175f), 12.0f, 64.0f);
    l.scale = l.size / float(g_hudFont.size);
    l.advance = g_hudFont.advance * l.scale;
    l.line = l.size * 1.2f;
    l.pad = l.size * 0.45f;
    g_solid.clear(); g_text.clear();
    const D3DCOLOR white = 0xFFFFFFFF, grey = 0xFFA8B0B8;
    const D3DCOLOR rate = s.fps >= 57 ? 0xFF7CE07C : s.fps >= 29 ? 0xFFF0D060 : 0xFFF07060;
    char b[64];
    if (mode == 1) {
        std::snprintf(b, sizeof b, "%4.0f FPS %5.1f ms", s.fps, s.frameMs);
        const float cols = float(std::strlen(b));
        const float pw = cols * l.advance + 2 * l.pad, ph = l.line + 2 * l.pad;
        l.x = W - pw - l.size * 0.6f; l.y = l.size * 0.6f;
        quad(g_solid, l.x, l.y, l.x + pw, l.y + ph, 0x90000000);
        text(l, 0, 0, b, rate);
    } else {
        const int cols = 22;
        const int rows = 7;
        const float graphH = l.line * 3;
        const float pw = cols * l.advance + 2 * l.pad, ph = rows * l.line + graphH + 3 * l.pad;
        l.x = W - pw - l.size * 0.6f; l.y = l.size * 0.6f;
        quad(g_solid, l.x, l.y, l.x + pw, l.y + ph, 0x90000000);
        std::snprintf(b, sizeof b, "%5.1f FPS  %6.2f ms", s.fps, s.frameMs);
        text(l, 0, 0, b, rate);
        std::snprintf(b, sizeof b, "%5.0f", s.lowFps); text(l, 0, 1, "1% low", grey); text(l, 7, 1, b, white);
        std::snprintf(b, sizeof b, "%6.1f", s.maxMs); text(l, 13, 1, "max", grey); text(l, 16, 1, b, white);
        auto value = [&](int row, const char* label, double v) {
            text(l, 0, row, label, grey);
            if (v < 0) std::snprintf(b, sizeof b, "     -"); else std::snprintf(b, sizeof b, "%6.2f ms", v);
            text(l, 12, row, b, white);
        };
        value(2, "CPU game", s.gameMs);
        value(3, "CPU render", s.renderMs);
        value(4, "GPU", s.gpuMs);
        value(5, "wait", s.waitMs);
        std::snprintf(b, sizeof b, "%5.0f", s.draws); text(l, 0, 6, "draws", grey); text(l, 6, 6, b, white);
        std::snprintf(b, sizeof b, "%ux%u", W, H); text(l, float(cols - std::strlen(b)), 6, b, grey);
        // frame time graph: the newest frame on the right, scaled to a round time near twice the average
        const float gx0 = l.x + l.pad, gx1 = l.x + pw - l.pad, gy1 = l.y + ph - l.pad, gy0 = gy1 - graphH;
        quad(g_solid, gx0, gy0, gx1, gy1, 0x60000000);
        static const double scales[] = {4.0, 8.0, 1000.0 / 60, 1000.0 / 30, 1000.0 / 15, 1000.0 / 7.5, 250.0};
        double top = scales[6];
        for (double t : scales) if (t >= s.frameMs * 2) { top = t; break; }
        const int bars = std::min<int>(240, int(gx1 - gx0));
        const float bw = (gx1 - gx0) / bars;
        const uint32_t have = std::min<uint32_t>(g_frameCount, kHistory);
        for (int i = 0; i < bars && uint32_t(i) < have; ++i) {
            const double f = g_frameMs[(g_frameCount - 1 - i) % kHistory];
            const float h = float(std::min(f, top) / top) * graphH;
            const D3DCOLOR c = f <= s.frameMs * 1.5 ? 0xD07CE07C : f <= s.frameMs * 3 ? 0xE0F0D060 : 0xF0F07060;
            const float x1 = gx1 - i * bw;
            quad(g_solid, x1 - bw, gy1 - h, x1, gy1, c);
        }
        std::snprintf(b, sizeof b, "%.0f ms", top);
        Layout small = l;
        small.scale *= 0.7f; small.advance *= 0.7f; small.size *= 0.7f;
        small.x = gx0 - small.pad + 2; small.y = gy0 - small.pad - 2;
        text(small, 0, 0, b, grey);
    }

    // made for each frame: a state block is a losable resource, one kept alive would make the game's Reset fail
    IDirect3DStateBlock9* block = nullptr;
    if (FAILED(d->CreateStateBlock(D3DSBT_ALL, &block)) || !block) return;
    IDirect3DSurface9* rt = nullptr;
    IDirect3DSurface9* back = nullptr;
    d->GetRenderTarget(0, &rt);
    d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back);
    const bool retarget = back && rt != back;
    if (retarget) d->SetRenderTarget(0, back);
    D3DVIEWPORT9 vp{0, 0, W, H, 0.0f, 1.0f};
    d->SetViewport(&vp);
    const HRESULT scene = d->BeginScene();
    d->SetVertexShader(nullptr);
    d->SetPixelShader(nullptr);
    d->SetFVF(kFvf);
    const DWORD rs[][2] = {
        {D3DRS_ZENABLE, FALSE}, {D3DRS_ZWRITEENABLE, FALSE}, {D3DRS_STENCILENABLE, FALSE}, {D3DRS_CULLMODE, D3DCULL_NONE},
        {D3DRS_FILLMODE, D3DFILL_SOLID}, {D3DRS_LIGHTING, FALSE}, {D3DRS_FOGENABLE, FALSE}, {D3DRS_SCISSORTESTENABLE, FALSE},
        {D3DRS_CLIPPLANEENABLE, 0}, {D3DRS_COLORWRITEENABLE, 0xF}, {D3DRS_SRGBWRITEENABLE, FALSE}, {D3DRS_BLENDOP, D3DBLENDOP_ADD},
        {D3DRS_SEPARATEALPHABLENDENABLE, FALSE}, {D3DRS_SRCBLEND, D3DBLEND_SRCALPHA}, {D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA},
        {D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL}, {D3DRS_TEXTUREFACTOR, 0xFF000000}, {D3DRS_SHADEMODE, D3DSHADE_GOURAUD},
        {D3DRS_ANTIALIASEDLINEENABLE, FALSE}, {D3DRS_MULTISAMPLEMASK, 0xFFFFFFFF},
    };
    for (const auto& r : rs) d->SetRenderState(static_cast<D3DRENDERSTATETYPE>(r[0]), r[1]);
    d->SetTexture(0, g_font);
    for (DWORD i = 1; i < 8; ++i) d->SetTexture(i, nullptr);
    d->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
    d->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    d->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    d->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    d->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    d->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
    // panel and graph: the vertex colour, blended
    d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    if (!g_solid.empty()) d->DrawPrimitiveUP(D3DPT_TRIANGLELIST, UINT(g_solid.size() / 3), g_solid.data(), sizeof(Vertex));
    if (!g_text.empty()) {
        // glyphs: the distance field's alpha tested, unblended; first a black outline (lower threshold), then the text
        d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        d->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE);
        d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TFACTOR);
        d->SetRenderState(D3DRS_ALPHAREF, 0x50);
        d->DrawPrimitiveUP(D3DPT_TRIANGLELIST, UINT(g_text.size() / 3), g_text.data(), sizeof(Vertex));
        d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        d->SetRenderState(D3DRS_ALPHAREF, 0x80);
        d->DrawPrimitiveUP(D3DPT_TRIANGLELIST, UINT(g_text.size() / 3), g_text.data(), sizeof(Vertex));
    }
    if (SUCCEEDED(scene)) d->EndScene();
    if (retarget) d->SetRenderTarget(0, rt);
    block->Apply();
    block->Release();
    if (rt) rt->Release();
    if (back) back->Release();
}
}  // namespace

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
    if (!ensureDevice(d)) return;
    if (g_havePresent) g_frameMs[g_frameCount++ % kHistory] = ms(now - g_lastPresent);
    g_lastPresent = now; g_havePresent = true;
    if (!g_windowOpen) openWindow(now);
    ++g_window.frames;
    g_window.draws += g_fo2PerfDraws; g_fo2PerfDraws = 0;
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
    if (now - g_window.start >= std::chrono::milliseconds(500)) {
        IDirect3DSurface9* back = nullptr;
        if (SUCCEEDED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back)) && back) {
            D3DSURFACE_DESC desc{};
            back->GetDesc(&desc);
            g_stats.width = desc.Width; g_stats.height = desc.Height;
            back->Release();
        }
        closeWindow(now);
        openWindow(now);
    }
    (void)logging;
    const int mode = perfMode();
    if (mode) draw(d, mode);
    g_presentStart = Clock::now();
}

// Render thread, right after Present returned.
extern "C" void fo2PerfAfterPresent() {
    if (!g_havePresent) return;
    g_window.presentMs += ms(Clock::now() - g_presentStart);
    queryBegin();
}
