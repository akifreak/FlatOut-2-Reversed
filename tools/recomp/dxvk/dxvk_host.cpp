// Host glue of the DXVK (Vulkan) build, in place of d3d9_gles.cpp: the symbols the rest of the runtime
// took from that file. The D3D9 device itself is DXVK's (Direct3DCreate9 comes from libdxvk_d3d9).
//
// - dxvkAndroid*: upstream's Android fork of DXVK had these to hand over the window. DXVK's SDL WSI takes
//   the SDL_Window* as the HWND.
// - the pacing / wait counters are the render thread's bookkeeping (WAIT lines); kept as plain counters.
// - the GLES-only shortcuts decline, so the bridge takes its general path (LockRect uploads, one draw per
//   instance).
#include <SDL3/SDL.h>
#include <d3d9.h>
#include "presentation.h"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
#include <map>
#include <mutex>
#include <thread>
#if !defined(_WIN32)
#include <unistd.h>
#include <sys/syscall.h>
#endif
#include "vkbd.h"   // main.cpp's on-screen keyboard state (header only; vkbd::layout is inline)

extern "C" unsigned long long g_nfs_call_count = 0;   // lifted calls (guest objects built with -DNFS_COUNT_CALLS)
uint32_t g_nfsScreenRotation = 0;                     // handheld panel rotation: unused on a desktop

thread_local bool g_glesDeferBufferGL = false;
thread_local bool g_glesDeferTextureGL = false;

namespace {
// DXVK native needs to be told which window system it sits on; this build only has the SDL3 one.
// The texture filtering: 16x anisotropic on every linearly filtered sampler and a mip LOD bias of -0.5 (the
// game's 2006 settings have neither; with the HD texture pack they keep the 4x textures sharp at a distance).
// Alpha to coverage (tools/recomp/dxvk-patches/0002) in place of the alpha test when the game draws multisampled
// (8 samples by default, guest_runtime.cpp): fences, foliage and grids get smooth edges instead of stair steps.
// Put in front of a DXVK_CONFIG of the user's own, whose settings then win.
struct DxvkEnvironment {
    DxvkEnvironment() {
        std::string config = "d3d9.samplerAnisotropy = 16; d3d9.samplerLodBias = -0.5; d3d9.alphaToCoverage = True";
        if (const char* own = std::getenv("DXVK_CONFIG"); own && *own) config += std::string("; ") + own;
#if defined(_WIN32)
        _putenv_s("DXVK_CONFIG", config.c_str());   // the process environment, where DXVK's d3d9.dll reads it
#else
        setenv("DXVK_CONFIG", config.c_str(), 1);
        setenv("DXVK_WSI_DRIVER", "SDL3", 0);
#endif
    }
} g_dxvkEnvironment;
std::atomic<HWND> g_window{nullptr};
std::atomic<uint64_t> g_windowPixels{0};
std::atomic<long> g_gameTid{0};
std::atomic<uint64_t> g_waitNs[14];
std::mutex g_csWaitMutex;
std::map<uint32_t, uint64_t> g_csWait;
}

// The back buffer size the game asks for (device creation, Reset). The bridge reports it from the render
// thread; the main loop takes it once per change and fits the window to its aspect.
namespace { std::atomic<uint64_t> g_backBuffer{0}, g_backBufferSeen{0}; }
extern "C" void dxvkHostBackBufferSize(unsigned w, unsigned h) { g_backBuffer = (uint64_t(w) << 32) | h; }
extern "C" bool dxvkHostTakeBackBufferSize(unsigned* w, unsigned* h) {
    const uint64_t now = g_backBuffer.load();
    if (!now || now == g_backBufferSeen.load()) return false;
    g_backBufferSeen = now;
    *w = unsigned(now >> 32); *h = unsigned(now & 0xffffffffu);
    return true;
}

// SDL window queries belong to the main thread. Publish both dimensions
// together so the render thread sees one complete resize event.
extern "C" void dxvkHostSetWindowPixels(int w, int h) {
    g_windowPixels = w > 0 && h > 0 ? (uint64_t(w) << 32) | unsigned(h) : 0;
}

extern "C" void dxvkAndroidSetWindow(void* window) {
    auto* sdl = static_cast<SDL_Window*>(window);
    int w = 0, h = 0;
    if (sdl) SDL_GetWindowSizeInPixels(sdl, &w, &h);
    dxvkHostSetWindowPixels(w, h);
#if defined(_WIN32)
    g_window = sdl ? static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(sdl),
                            SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr)) : nullptr;
#else
    g_window = static_cast<HWND>(window);
#endif
}

const RECT* dxvkHostPresentRect(RECT& rect) {
    const uint64_t buffer = g_backBuffer.load();
    const uint64_t window = g_windowPixels.load();
    Fo2PresentRect fit;
    if (!fo2_present_rect(unsigned(buffer >> 32), unsigned(buffer),
                          unsigned(window >> 32), unsigned(window), &fit))
        return nullptr;
    rect = {LONG(fit.left), LONG(fit.top), LONG(fit.right), LONG(fit.bottom)};
    return &rect;
}

extern "C" HWND dxvkAndroidGetWindowHandle() { return g_window.load(); }

#if defined(_WIN32)
// DXVK's d3d9.dll, loaded from the exe's own folder by full path: the system has a d3d9.dll of its own, and
// this build wants DXVK's whatever the search order says. dxgi.dll next to it resolves to DXVK's too.
extern "C" IDirect3D9* WINAPI Direct3DCreate9(UINT sdk) {
    static auto create = []() -> IDirect3D9* (WINAPI*)(UINT) {
        char path[MAX_PATH];
        DWORD n = GetModuleFileNameA(nullptr, path, MAX_PATH);
        while (n && path[n - 1] != '\\' && path[n - 1] != '/') --n;
        std::snprintf(path + n, sizeof(path) - n, "d3d9.dll");
        HMODULE dll = LoadLibraryExA(path, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!dll) { std::fprintf(stderr, "[FO2] cannot load %s (error %lu): DXVK's d3d9.dll has to sit next to the exe\n", path, GetLastError()); return nullptr; }
        return reinterpret_cast<IDirect3D9*(WINAPI*)(UINT)>(GetProcAddress(dll, "Direct3DCreate9"));
    }();
    return create ? create(sdk) : nullptr;
}
#endif
extern "C" void dxvkAndroidSetRenderSize(uint32_t, uint32_t) {}   // the swap chain takes the game's back buffer size

#if defined(_WIN32)
static long hostThreadId() { return static_cast<long>(GetCurrentThreadId()); }
#else
static long hostThreadId() { return static_cast<long>(syscall(SYS_gettid)); }
#endif
extern "C" void d3d9NoteGameThread() {
    if (g_gameTid.load()) return;
    g_gameTid = hostThreadId();
}
extern "C" bool nfsIsGameThread() {
    static thread_local long tid = hostThreadId();
    return tid == g_gameTid.load(std::memory_order_relaxed);
}
extern "C" void nfsWaitAdd(int kind, uint64_t ns) { g_waitNs[kind].fetch_add(ns, std::memory_order_relaxed); }
extern "C" uint64_t nfsWaitTotal(int kind) { return g_waitNs[kind].load(std::memory_order_relaxed); }   // perf_overlay.cpp
extern "C" void nfsCsWait(uint32_t address, uint64_t ns) {
    std::lock_guard<std::mutex> l(g_csWaitMutex);
    g_csWait[address] += ns;
}
extern "C" void nfsSetPaceOnGameThread(bool) {}
extern "C" void nfsEmulatePace() {}   // the handheld speed model has no use here

// The frame counter (F3) is the performance overlay (perf_overlay.cpp); a screenshot is a PNG of the back buffer in
// screenshots/, written by the render thread at the next present (dxvkMaybeDumpFrame).
namespace { std::atomic<bool> g_shotPending{false}; }
extern "C" void fo2PerfBeforePresent(IDirect3DDevice9* device);   // perf_overlay.cpp
void requestD3D9Screenshot() { g_shotPending = true; }
extern "C" void d3d9AddNotice(const char* text, uint32_t, int) { if (text) std::printf("[FO2] %s\n", text); }

bool glesUploadDecodedLevel(IDirect3DTexture9*, uint32_t, const uint8_t*, const uint8_t*) { return false; }
bool glesDrawIndexedInstanced(IDirect3DDevice9*, const uint32_t*, const uint16_t*, uint32_t, uint32_t, const float*) { return false; }

// FO2_DUMP_FRAMES=<first>[,<every>[,<count>]]: from present <first> on, write the back buffer as
// frames/frame_<n>.ppm every <every> presents (default 600), <count> times (default 8). Diagnostics for
// comparing renderers: the compositor cannot be screenshotted reliably, this reads what the game drew.
// The back buffer, read back into system memory: <fn> gets the locked X8R8G8B8 rows. A multisampled one is
// resolved into a plain render target first (GetRenderTargetData takes no multisampled source).
template <class Fn> static void readBackBuffer(IDirect3DDevice9* device, Fn fn) {
    IDirect3DSurface9* back = nullptr;
    IDirect3DSurface9* resolved = nullptr;
    IDirect3DSurface9* sys = nullptr;
    D3DSURFACE_DESC desc{};
    if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back)) || !back) return;
    back->GetDesc(&desc);
    IDirect3DSurface9* source = back;
    if (desc.MultiSampleType != D3DMULTISAMPLE_NONE) {
        if (FAILED(device->CreateRenderTarget(desc.Width, desc.Height, desc.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &resolved, nullptr)) ||
            FAILED(device->StretchRect(back, nullptr, resolved, nullptr, D3DTEXF_NONE))) {
            if (resolved) resolved->Release();
            back->Release();
            return;
        }
        source = resolved;
    }
    if (SUCCEEDED(device->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &sys, nullptr)) &&
        SUCCEEDED(device->GetRenderTargetData(source, sys))) {
        D3DLOCKED_RECT lr{};
        if (SUCCEEDED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
            fn(desc, lr);
            sys->UnlockRect();
        }
    }
    if (sys) sys->Release();
    if (resolved) resolved->Release();
    back->Release();
}

static void makeDir(const char* name) {
#if defined(_WIN32)
    CreateDirectoryA(name, nullptr);
#else
    std::string cmd = std::string("mkdir -p ") + name;
    if (std::system(cmd.c_str())) {}
#endif
}

void dxvkMaybeDumpFrame(IDirect3DDevice9* device, uint32_t frame) {
    fo2PerfBeforePresent(device);   // the overlay first: screenshots and dumps show it when it is on
    if (g_shotPending.exchange(false)) {
        readBackBuffer(device, [&](const D3DSURFACE_DESC& desc, const D3DLOCKED_RECT& lr) {
            makeDir("screenshots");
            char name[96];
            const std::time_t t = std::time(nullptr);
            std::tm tmv{};
#if defined(_WIN32)
            localtime_s(&tmv, &t);
#else
            localtime_r(&t, &tmv);
#endif
            std::snprintf(name, sizeof name, "screenshots/FlatOut2_%04d%02d%02d_%02d%02d%02d_%u.png", tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                          tmv.tm_hour, tmv.tm_min, tmv.tm_sec, frame);
            SDL_Surface* surface = SDL_CreateSurfaceFrom(int(desc.Width), int(desc.Height), SDL_PIXELFORMAT_XRGB8888, lr.pBits, lr.Pitch);
            const bool ok = surface && SDL_SavePNG(surface, name);
            std::printf("[FO2] screenshot %s: %s\n", name, ok ? "written" : SDL_GetError());
            if (surface) SDL_DestroySurface(surface);
        });
    }
    static const struct Spec { long first = -1, every = 600, count = 8; } spec = [] {
        Spec s;
        if (const char* e = std::getenv("FO2_DUMP_FRAMES")) std::sscanf(e, "%ld,%ld,%ld", &s.first, &s.every, &s.count);
        return s;
    }();
    static long written = 0;
    if (spec.first < 0 || written >= spec.count || long(frame) < spec.first || (long(frame) - spec.first) % spec.every) return;
    readBackBuffer(device, [&](const D3DSURFACE_DESC& desc, const D3DLOCKED_RECT& lr) {
        char name[64];
        std::snprintf(name, sizeof name, "frames/frame_%06u.ppm", frame);
        makeDir("frames");
        if (FILE* f = std::fopen(name, "wb")) {
            std::fprintf(f, "P6\n%u %u\n255\n", desc.Width, desc.Height);
            for (UINT y = 0; y < desc.Height; ++y) {
                const uint8_t* row = static_cast<const uint8_t*>(lr.pBits) + size_t(y) * lr.Pitch;
                for (UINT x = 0; x < desc.Width; ++x) { const uint8_t px[3] = {row[x * 4 + 2], row[x * 4 + 1], row[x * 4]}; std::fwrite(px, 1, 3, f); }
            }
            std::fclose(f);
            std::printf("[FO2] wrote %s (%ux%u, format %u)\n", name, desc.Width, desc.Height, unsigned(desc.Format));
            ++written;
        }
    });
}
