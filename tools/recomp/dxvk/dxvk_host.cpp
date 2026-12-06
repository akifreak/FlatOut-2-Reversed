// Host glue of the DXVK (Vulkan) build, in place of d3d9_gles.cpp: the symbols the rest of the runtime
// took from that file. The D3D9 device itself is DXVK's (Direct3DCreate9 comes from libdxvk_d3d9).
//
// - dxvkAndroid*: upstream's Android fork of DXVK had these to hand over the window. DXVK's SDL WSI takes
//   the SDL_Window* as the HWND.
// - the pacing / wait counters are the render thread's bookkeeping (WAIT lines); kept as plain counters.
// - the GLES-only shortcuts decline, so the bridge takes its general path (LockRect uploads, one draw per
//   instance).
#include <SDL2/SDL.h>
#include <d3d9.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <thread>
#include <unistd.h>
#include <sys/syscall.h>
#include "vkbd.h"   // main.cpp's on-screen keyboard state (header only; vkbd::layout is inline)

extern "C" unsigned long long g_nfs_call_count = 0;   // lifted calls (guest objects built with -DNFS_COUNT_CALLS)
uint32_t g_nfsScreenRotation = 0;                     // handheld panel rotation: unused on a desktop

thread_local bool g_glesDeferBufferGL = false;
thread_local bool g_glesDeferTextureGL = false;

namespace {
// DXVK native needs to be told which window system it sits on; this build only has the SDL2 one.
struct DxvkEnvironment {
    DxvkEnvironment() { setenv("DXVK_WSI_DRIVER", "SDL2", 0); }
} g_dxvkEnvironment;
std::atomic<void*> g_window{nullptr};
std::atomic<long> g_gameTid{0};
std::atomic<uint64_t> g_waitNs[14];
std::mutex g_csWaitMutex;
std::map<uint32_t, uint64_t> g_csWait;
}

extern "C" void dxvkAndroidSetWindow(void* window) { g_window = window; }
extern "C" HWND dxvkAndroidGetWindowHandle() { return static_cast<HWND>(g_window.load()); }
extern "C" void dxvkAndroidSetRenderSize(uint32_t, uint32_t) {}   // the swap chain takes the game's back buffer size

extern "C" void d3d9NoteGameThread() {
    if (g_gameTid.load()) return;
    g_gameTid = static_cast<long>(syscall(SYS_gettid));
}
extern "C" bool nfsIsGameThread() {
    static thread_local long tid = syscall(SYS_gettid);
    return tid == g_gameTid.load(std::memory_order_relaxed);
}
extern "C" void nfsWaitAdd(int kind, uint64_t ns) { g_waitNs[kind].fetch_add(ns, std::memory_order_relaxed); }
extern "C" void nfsCsWait(uint32_t address, uint64_t ns) {
    std::lock_guard<std::mutex> l(g_csWaitMutex);
    g_csWait[address] += ns;
}
extern "C" void nfsSetPaceOnGameThread(bool) {}
extern "C" void nfsEmulatePace() {}   // the handheld speed model has no use here

bool toggleD3D9FpsCounter() { std::puts("[FO2] the frame counter overlay is not part of the DXVK build"); return false; }
void requestD3D9Screenshot() { std::puts("[FO2] screenshots are not part of the DXVK build yet"); }
extern "C" void d3d9AddNotice(const char* text, uint32_t, int) { if (text) std::printf("[FO2] %s\n", text); }

bool glesUploadDecodedLevel(IDirect3DTexture9*, uint32_t, const uint8_t*, const uint8_t*) { return false; }
bool glesDrawIndexedInstanced(IDirect3DDevice9*, const uint32_t*, const uint16_t*, uint32_t, uint32_t, const float*) { return false; }

// FO2_DUMP_FRAMES=<first>[,<every>[,<count>]]: from present <first> on, write the back buffer as
// frames/frame_<n>.ppm every <every> presents (default 600), <count> times (default 8). Diagnostics for
// comparing renderers: the compositor cannot be screenshotted reliably, this reads what the game drew.
void dxvkMaybeDumpFrame(IDirect3DDevice9* device, uint32_t frame) {
    static const struct Spec { long first = -1, every = 600, count = 8; } spec = [] {
        Spec s;
        if (const char* e = std::getenv("FO2_DUMP_FRAMES")) std::sscanf(e, "%ld,%ld,%ld", &s.first, &s.every, &s.count);
        return s;
    }();
    static long written = 0;
    if (spec.first < 0 || written >= spec.count || long(frame) < spec.first || (long(frame) - spec.first) % spec.every) return;
    IDirect3DSurface9* back = nullptr;
    IDirect3DSurface9* sys = nullptr;
    D3DSURFACE_DESC desc{};
    if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back)) || !back) return;
    back->GetDesc(&desc);
    if (SUCCEEDED(device->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &sys, nullptr)) &&
        SUCCEEDED(device->GetRenderTargetData(back, sys))) {
        D3DLOCKED_RECT lr{};
        if (SUCCEEDED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
            char name[64];
            std::snprintf(name, sizeof name, "frames/frame_%06u.ppm", frame);
            std::system("mkdir -p frames");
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
            sys->UnlockRect();
        }
    }
    if (sys) sys->Release();
    back->Release();
}
