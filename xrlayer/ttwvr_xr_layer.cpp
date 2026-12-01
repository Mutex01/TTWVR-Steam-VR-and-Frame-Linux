// ttwvr_xr_layer.cpp - 32-bit Windows OpenXR API layer for TTWVR 1.1.9 under Proton (Linux).
//
// Purpose: give TTWVR shareable D3D11 swapchain images so its 64-bit helper (ttwvr_dlss_host.exe)
// can open them - TTWVR's Frame Gen ("Fill") only starts when the headset images of both eyes can
// be shared (>= 3 per eye). Under Proton, wineopenxr wraps SteamVR's Vulkan images as D3D11 textures
// with MiscFlags 0, so IDXGIResource::GetSharedHandle returns a NULL handle and TTWVR gives up.
// For every colour swapchain we create our own textures with D3D11_RESOURCE_MISC_SHARED (same
// description otherwise), hand those to the app in xrEnumerateSwapchainImages, and copy
// ours[k] -> runtime[k] on the app's immediate context right BEFORE forwarding
// xrReleaseSwapchainImage. wineopenxr's release then flushes that copy together with the app's work.
// TTWVR waits (GPU, ID3D11DeviceContext4::Wait on the helper's fence) on that same immediate context
// before its own copy/release, so our copy is ordered after the helper's writes.
// If anything fails for a swapchain, that swapchain passes through unchanged (behaviour as without layer).
// Kill switch: environment variable DISABLE_TTWVR_SHARED_SWAPCHAIN (manifest disable_environment).
// Log: %USERPROFILE%\Documents\My Games\FalloutNV\TTWVR-xrlayer.log (rewritten each game start).
//
// Build (i686, see build.sh):
//   i686-w64-mingw32-g++ -std=c++17 -O2 -shared -static -static-libgcc -static-libstdc++
//     -I inc -DXR_USE_PLATFORM_WIN32 -DXR_USE_GRAPHICS_API_D3D11
//     -o ttwvr_xr_layer.dll ttwvr_xr_layer.cpp -ld3d11 -ldxgi -ldxguid -Wl,--kill-at
//
// ABI notes (32-bit):
//  * XRAPI_CALL/XRAPI_PTR == __stdcall on _WIN32. Every function handed to the loader/app must be
//    XRAPI_CALL. The static_cast<PFN_...> in HOOK() makes the compiler reject a mismatch.
//  * xrNegotiateLoaderApiLayerInterface is __stdcall with 12 bytes of args -> MinGW would export it
//    as "xrNegotiateLoaderApiLayerInterface@12". The loader does GetProcAddress(h,
//    "xrNegotiateLoaderApiLayerInterface") (undecorated) -> link with -Wl,--kill-at (or a .def).
//  * Handles (XrInstance, XrSession, XrSwapchain) are uint64_t on 32-bit; all the same C++ type, so
//    no overloading on handle types.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>

#ifndef XR_USE_PLATFORM_WIN32
#define XR_USE_PLATFORM_WIN32
#endif
#ifndef XR_USE_GRAPHICS_API_D3D11
#define XR_USE_GRAPHICS_API_D3D11
#endif
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <openxr/openxr_loader_negotiation.h>

#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <vector>

// ---- layout checks against what TTWVR's embedded loader (Khronos 1.1.36..1.1.49, MSVC x86) uses ----
#if !defined(_WIN64)
static_assert(sizeof(void*) == 4, "build this layer as 32-bit (i686)");
static_assert(sizeof(XrNegotiateLoaderInfo) == 40, "loader passes structSize 0x28");
static_assert(offsetof(XrNegotiateLoaderInfo, minApiVersion) == 0x18, "uint64 must be 8-aligned (MS ABI)");
static_assert(sizeof(XrNegotiateApiLayerRequest) == 32, "loader passes structSize 0x20");
static_assert(offsetof(XrNegotiateApiLayerRequest, getInstanceProcAddr) == 0x18, "layout");
static_assert(sizeof(XrApiLayerNextInfo) == 0x118, "loader passes structSize 0x118");
static_assert(sizeof(XrApiLayerCreateInfo) == 0x214, "loader passes structSize 0x214");
static_assert(offsetof(XrApiLayerCreateInfo, nextInfo) == 0x210, "layout");
static_assert(sizeof(XrSwapchainCreateInfo) == 56, "MS x86 layout of XrSwapchainCreateInfo");
static_assert(sizeof(XrSwapchainImageD3D11KHR) == 12, "MS x86 layout");
#endif

static const char kLayerName[] = "XR_APILAYER_TTWVR_shared_swapchain";  // must equal manifest "name"

// ------------------------------------------------------------------------------------------------
// tiny infrastructure: lock + log
// ------------------------------------------------------------------------------------------------
namespace {

SRWLOCK g_lock = SRWLOCK_INIT;
struct Guard {
    Guard() { AcquireSRWLockExclusive(&g_lock); }
    ~Guard() { ReleaseSRWLockExclusive(&g_lock); }
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;
};

HMODULE g_self = nullptr;
SRWLOCK g_logLock = SRWLOCK_INIT;
FILE* g_log = nullptr;

void Log(const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    AcquireSRWLockExclusive(&g_logLock);
    static bool tried = false;
    if (!g_log && !tried) {
        // %USERPROFILE%\Documents\My Games\FalloutNV\TTWVR-xrlayer.log - next to TTWVR.log, outside the
        // game's Data folder (the mod manager would treat a new file there as foreign). Rewritten per start.
        tried = true;
        char base[MAX_PATH] = {};
        DWORD n = GetEnvironmentVariableA("USERPROFILE", base, MAX_PATH);
        if (n > 0 && n < MAX_PATH - 64) {
            char path[MAX_PATH];
            snprintf(path, sizeof(path), "%s\\Documents\\My Games\\FalloutNV\\TTWVR-xrlayer.log", base);
            g_log = fopen(path, "w");
        }
    }
    if (g_log) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        fprintf(g_log, "%02u:%02u:%02u.%03u [%lu] %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
                (unsigned long)GetCurrentThreadId(), buf);
        fflush(g_log);
    }
    OutputDebugStringA(buf);
    ReleaseSRWLockExclusive(&g_logLock);
}

// ------------------------------------------------------------------------------------------------
// state
// ------------------------------------------------------------------------------------------------
struct InstanceState {
    XrInstance handle = XR_NULL_HANDLE;
    PFN_xrGetInstanceProcAddr nextGetInstanceProcAddr = nullptr;
    PFN_xrDestroyInstance DestroyInstance = nullptr;
    PFN_xrCreateSession CreateSession = nullptr;
    PFN_xrDestroySession DestroySession = nullptr;
    PFN_xrCreateSwapchain CreateSwapchain = nullptr;
    PFN_xrDestroySwapchain DestroySwapchain = nullptr;
    PFN_xrEnumerateSwapchainImages EnumerateSwapchainImages = nullptr;
    PFN_xrAcquireSwapchainImage AcquireSwapchainImage = nullptr;
    PFN_xrReleaseSwapchainImage ReleaseSwapchainImage = nullptr;
};

struct SessionState {
    XrSession handle = XR_NULL_HANDLE;
    InstanceState* inst = nullptr;
    ID3D11Device* device = nullptr;          // AddRef'd; null if the session is not D3D11
    ID3D11DeviceContext* context = nullptr;  // immediate context, AddRef'd
};

struct SwapchainState {
    XrSwapchain handle = XR_NULL_HANDLE;
    SessionState* sess = nullptr;
    XrSwapchainCreateInfo ci{};
    bool wrap = false;                        // candidate / active substitution
    std::vector<ID3D11Texture2D*> runtimeTex; // not owned (runtime owns them)
    std::vector<ID3D11Texture2D*> ourTex;     // owned, MISC_SHARED
    std::vector<HANDLE> sharedHandle;         // legacy (non-NT) handles, informational
    std::deque<uint32_t> acquired;            // FIFO: release always releases the oldest acquired image
    unsigned long long copies = 0;            // ours -> runtime copies done (statistics)
    unsigned long long releases = 0;
};

DWORD g_lastStats = 0;  // GetTickCount of the last statistics line (under g_lock)

std::map<XrInstance, InstanceState*> g_instances;
std::map<XrSession, SessionState*> g_sessions;
std::map<XrSwapchain, SwapchainState*> g_swapchains;
InstanceState* g_lastInstance = nullptr;  // the Khronos loader allows only one live XrInstance

template <typename T>
T* Find(std::map<uint64_t, T*>& m, uint64_t h) {
    auto it = m.find(h);
    return it == m.end() ? nullptr : it->second;
}

template <typename PFN>
bool Resolve(InstanceState& st, const char* name, PFN& out) {
    PFN_xrVoidFunction fn = nullptr;
    XrResult r = st.nextGetInstanceProcAddr(st.handle, name, &fn);
    out = XR_SUCCEEDED(r) ? reinterpret_cast<PFN>(fn) : nullptr;
    if (!out) Log("resolve %s failed (%d)", name, (int)r);
    return out != nullptr;
}

bool IsDepthFormat(DXGI_FORMAT f) {
    switch (f) {
        case DXGI_FORMAT_D16_UNORM:
        case DXGI_FORMAT_D24_UNORM_S8_UINT:
        case DXGI_FORMAT_D32_FLOAT:
        case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
        case DXGI_FORMAT_R24G8_TYPELESS:
        case DXGI_FORMAT_R32G8X24_TYPELESS:
            return true;
        default:
            return false;
    }
}

void FreeOurTextures(SwapchainState* sc) {
    for (ID3D11Texture2D* t : sc->ourTex)
        if (t) t->Release();
    sc->ourTex.clear();
    sc->sharedHandle.clear();
    sc->runtimeTex.clear();
}

void ReleaseAll(std::vector<ID3D11Texture2D*>& v) {
    for (ID3D11Texture2D* t : v)
        if (t) t->Release();
    v.clear();
}

// Create one shareable twin per runtime image into `ours`/`handles`. Called WITHOUT g_lock held
// (no layer lock while calling into D3D11). On failure everything created here is released.
bool CreateTwins(XrSwapchain handle, ID3D11Device* dev, const std::vector<ID3D11Texture2D*>& runtimeTex,
                 std::vector<ID3D11Texture2D*>& ours, std::vector<HANDLE>& handles) {
    for (size_t k = 0; k < runtimeTex.size(); ++k) {
        D3D11_TEXTURE2D_DESC d{};
        if (!runtimeTex[k]) {
            Log("swapchain %llu: runtime image %u is NULL - pass-through", (unsigned long long)handle, (unsigned)k);
            ReleaseAll(ours);
            handles.clear();
            return false;
        }
        runtimeTex[k]->GetDesc(&d);
        if (d.SampleDesc.Count != 1 || IsDepthFormat(d.Format)) {
            Log("swapchain %llu: image %u not shareable (samples %u, format %d) - pass-through",
                (unsigned long long)handle, (unsigned)k, d.SampleDesc.Count, (int)d.Format);
            ReleaseAll(ours);
            handles.clear();
            return false;
        }
        d.Usage = D3D11_USAGE_DEFAULT;
        d.CPUAccessFlags = 0;
        d.MiscFlags &= ~(UINT)(D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX | D3D11_RESOURCE_MISC_SHARED_NTHANDLE |
                               D3D11_RESOURCE_MISC_GDI_COMPATIBLE | D3D11_RESOURCE_MISC_TEXTURECUBE);
        d.MiscFlags |= D3D11_RESOURCE_MISC_SHARED;
        d.BindFlags |= D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        ID3D11Texture2D* tex = nullptr;
        HRESULT hr = dev->CreateTexture2D(&d, nullptr, &tex);
        if (FAILED(hr) || !tex) {
            Log("swapchain %llu: CreateTexture2D(MISC_SHARED, %ux%u fmt %d bind 0x%x misc 0x%x) failed 0x%08lx",
                (unsigned long long)handle, d.Width, d.Height, (int)d.Format, d.BindFlags, d.MiscFlags,
                (unsigned long)hr);
            ReleaseAll(ours);
            handles.clear();
            return false;
        }
        HANDLE h = nullptr;
        IDXGIResource* res = nullptr;
        if (SUCCEEDED(tex->QueryInterface(__uuidof(IDXGIResource), reinterpret_cast<void**>(&res)))) {
            if (FAILED(res->GetSharedHandle(&h))) h = nullptr;
            res->Release();
        }
        if (!h) {
            Log("swapchain %llu: image %u created but GetSharedHandle failed - pass-through",
                (unsigned long long)handle, (unsigned)k);
            tex->Release();
            ReleaseAll(ours);
            handles.clear();
            return false;
        }
        ours.push_back(tex);
        handles.push_back(h);
        Log("swapchain %llu: image %u runtime %p -> ours %p (%ux%u fmt %d bind 0x%x misc 0x%x, shared handle %p)",
            (unsigned long long)handle, (unsigned)k, (void*)runtimeTex[k], (void*)tex, d.Width, d.Height,
            (int)d.Format, d.BindFlags, d.MiscFlags, h);
    }
    return true;
}

// ------------------------------------------------------------------------------------------------
// intercepted functions (all XRAPI_CALL == __stdcall on Win32)
// ------------------------------------------------------------------------------------------------
XrResult XRAPI_CALL Layer_xrGetInstanceProcAddr(XrInstance instance, const char* name, PFN_xrVoidFunction* function);

XrResult XRAPI_CALL Layer_xrDestroyInstance(XrInstance instance) {
    InstanceState* inst;
    {
        Guard g;
        inst = Find(g_instances, instance);
    }
    if (!inst || !inst->DestroyInstance) return XR_ERROR_HANDLE_INVALID;
    XrResult r = inst->DestroyInstance(instance);
    {
        Guard g;
        // drop everything that belonged to this instance
        for (auto it = g_swapchains.begin(); it != g_swapchains.end();) {
            if (it->second->sess->inst == inst) {
                FreeOurTextures(it->second);
                delete it->second;
                it = g_swapchains.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = g_sessions.begin(); it != g_sessions.end();) {
            if (it->second->inst == inst) {
                if (it->second->context) it->second->context->Release();
                if (it->second->device) it->second->device->Release();
                delete it->second;
                it = g_sessions.erase(it);
            } else {
                ++it;
            }
        }
        g_instances.erase(instance);
        if (g_lastInstance == inst) g_lastInstance = nullptr;
        delete inst;
    }
    Log("xrDestroyInstance -> %d", (int)r);
    return r;
}

XrResult XRAPI_CALL Layer_xrCreateSession(XrInstance instance, const XrSessionCreateInfo* createInfo,
                                          XrSession* session) {
    InstanceState* inst;
    {
        Guard g;
        inst = Find(g_instances, instance);
    }
    if (!inst) return XR_ERROR_HANDLE_INVALID;
    XrResult r = inst->CreateSession(instance, createInfo, session);
    if (XR_FAILED(r) || !createInfo || !session) return r;

    ID3D11Device* dev = nullptr;
    for (auto* p = reinterpret_cast<const XrBaseInStructure*>(createInfo->next); p; p = p->next) {
        if (p->type == XR_TYPE_GRAPHICS_BINDING_D3D11_KHR) {
            dev = reinterpret_cast<const XrGraphicsBindingD3D11KHR*>(p)->device;
            break;
        }
    }
    auto* s = new SessionState;
    s->handle = *session;
    s->inst = inst;
    if (dev) {
        dev->AddRef();
        dev->GetImmediateContext(&s->context);  // AddRef'd by the call
        s->device = dev;
    }
    {
        Guard g;
        g_sessions[*session] = s;
    }
    Log("xrCreateSession -> %d, session %llu, D3D11 device %p", (int)r, (unsigned long long)*session, (void*)dev);
    return r;
}

XrResult XRAPI_CALL Layer_xrDestroySession(XrSession session) {
    SessionState* s;
    {
        Guard g;
        s = Find(g_sessions, session);
    }
    if (!s) return XR_ERROR_HANDLE_INVALID;
    XrResult r = s->inst->DestroySession(session);  // destroys the runtime's swapchains too
    {
        Guard g;
        for (auto it = g_swapchains.begin(); it != g_swapchains.end();) {
            if (it->second->sess == s) {
                FreeOurTextures(it->second);
                delete it->second;
                it = g_swapchains.erase(it);
            } else {
                ++it;
            }
        }
        g_sessions.erase(session);
    }
    if (s->context) s->context->Release();
    if (s->device) s->device->Release();
    delete s;
    Log("xrDestroySession -> %d", (int)r);
    return r;
}

XrResult XRAPI_CALL Layer_xrCreateSwapchain(XrSession session, const XrSwapchainCreateInfo* createInfo,
                                            XrSwapchain* swapchain) {
    SessionState* s;
    {
        Guard g;
        s = Find(g_sessions, session);
    }
    if (!s) return XR_ERROR_HANDLE_INVALID;
    XrResult r = s->inst->CreateSwapchain(session, createInfo, swapchain);
    if (XR_FAILED(r) || !createInfo || !swapchain) return r;

    auto* sc = new SwapchainState;
    sc->handle = *swapchain;
    sc->sess = s;
    sc->ci = *createInfo;
    sc->ci.next = nullptr;
    sc->wrap = s->device != nullptr && createInfo->sampleCount == 1 && createInfo->faceCount == 1 &&
               (createInfo->usageFlags & XR_SWAPCHAIN_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) == 0 &&
               !IsDepthFormat(static_cast<DXGI_FORMAT>(createInfo->format));
    {
        Guard g;
        g_swapchains[*swapchain] = sc;
    }
    Log("xrCreateSwapchain -> %d, swapchain %llu %ux%u fmt %lld usage 0x%llx array %u mips %u wrap=%d", (int)r,
        (unsigned long long)*swapchain, createInfo->width, createInfo->height, (long long)createInfo->format,
        (unsigned long long)createInfo->usageFlags, createInfo->arraySize, createInfo->mipCount, (int)sc->wrap);
    return r;
}

XrResult XRAPI_CALL Layer_xrDestroySwapchain(XrSwapchain swapchain) {
    SwapchainState* sc;
    {
        Guard g;
        sc = Find(g_swapchains, swapchain);
    }
    if (!sc) return XR_ERROR_HANDLE_INVALID;
    XrResult r = sc->sess->inst->DestroySwapchain(swapchain);
    {
        Guard g;
        g_swapchains.erase(swapchain);
        FreeOurTextures(sc);
    }
    delete sc;
    Log("xrDestroySwapchain %llu -> %d", (unsigned long long)swapchain, (int)r);
    return r;
}

XrResult XRAPI_CALL Layer_xrEnumerateSwapchainImages(XrSwapchain swapchain, uint32_t imageCapacityInput,
                                                     uint32_t* imageCountOutput, XrSwapchainImageBaseHeader* images) {
    SwapchainState* sc;
    ID3D11Device* dev;
    {
        Guard g;
        sc = Find(g_swapchains, swapchain);
        dev = sc ? sc->sess->device : nullptr;
    }
    if (!sc) return XR_ERROR_HANDLE_INVALID;

    // Decide BEFORE the down-call. wineopenxr memcpy's whole 12-byte entries from its malloc'ed cache (type/next
    // never initialised) over the caller's array, so the array must neither be handed down nor inspected afterwards.
    const bool d3d11 = dev != nullptr && imageCapacityInput > 0 && images && imageCountOutput &&
                       images[0].type == XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR;
    if (!d3d11) {
        if (dev && imageCapacityInput > 0 && images)
            Log("swapchain %llu: enumerate with element type %d (not D3D11) - pass-through",
                (unsigned long long)swapchain, (int)images[0].type);
        return sc->sess->inst->EnumerateSwapchainImages(swapchain, imageCapacityInput, imageCountOutput, images);
    }

    std::vector<XrSwapchainImageD3D11KHR> scratch(imageCapacityInput);
    for (auto& e : scratch) {
        e.type = XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR;
        e.next = nullptr;
        e.texture = nullptr;
    }
    XrResult r = sc->sess->inst->EnumerateSwapchainImages(swapchain, imageCapacityInput, imageCountOutput,
                                                           reinterpret_cast<XrSwapchainImageBaseHeader*>(scratch.data()));
    if (XR_FAILED(r)) return r;

    auto* d3d = reinterpret_cast<XrSwapchainImageD3D11KHR*>(images);  // stride = sizeof(XrSwapchainImageD3D11KHR)
    const uint32_t total = *imageCountOutput;
    const uint32_t n = (total < imageCapacityInput) ? total : imageCapacityInput;
    for (uint32_t i = 0; i < n; ++i) d3d[i].texture = scratch[i].texture;  // only .texture; app's type/next untouched
    if (n == 0) return r;

    // First complete call: build the twins outside the layer lock, then install them.
    bool needTwins;
    {
        Guard g;
        needTwins = sc->wrap && sc->ourTex.empty();
    }
    if (needTwins && n != total) {
        Log("swapchain %llu: partial enumerate (%u of %u) - no substitution on this call", (unsigned long long)swapchain,
            n, total);
        needTwins = false;
    }
    if (needTwins) {
        std::vector<ID3D11Texture2D*> rt(n, nullptr), ours;
        std::vector<HANDLE> handles;
        for (uint32_t i = 0; i < n; ++i) rt[i] = scratch[i].texture;
        bool ok = n <= 8 && CreateTwins(swapchain, dev, rt, ours, handles);
        Guard g;
        if (!ok) {
            if (sc->ourTex.empty()) {
                sc->wrap = false;  // runtime images stay; TTWVR behaves as without the layer
                Log("swapchain %llu: NOT substituted (runtime images stay)", (unsigned long long)swapchain);
            }
        } else if (sc->ourTex.empty()) {
            sc->runtimeTex = rt;
            sc->ourTex = ours;
            sc->sharedHandle = handles;
            Log("swapchain %llu: %u shareable images in place of the runtime's", (unsigned long long)swapchain, n);
        } else {
            ReleaseAll(ours);  // another thread installed twins meanwhile
        }
    }

    Guard g;
    if (!sc->wrap || sc->ourTex.empty()) return r;
    if (sc->ourTex.size() != n) {
        Log("swapchain %llu: image count changed %u -> %u, pass-through", (unsigned long long)swapchain,
            (unsigned)sc->ourTex.size(), n);
        return r;
    }
    for (uint32_t i = 0; i < n; ++i) {
        if (scratch[i].texture != sc->runtimeTex[i]) sc->runtimeTex[i] = scratch[i].texture;  // runtime re-reported
        d3d[i].texture = sc->ourTex[i];
    }
    return r;
}

XrResult XRAPI_CALL Layer_xrAcquireSwapchainImage(XrSwapchain swapchain, const XrSwapchainImageAcquireInfo* acquireInfo,
                                                  uint32_t* index) {
    SwapchainState* sc;
    {
        Guard g;
        sc = Find(g_swapchains, swapchain);
    }
    if (!sc) return XR_ERROR_HANDLE_INVALID;
    XrResult r = sc->sess->inst->AcquireSwapchainImage(swapchain, acquireInfo, index);
    if (XR_SUCCEEDED(r) && index) {
        Guard g;
        sc->acquired.push_back(*index);
    }
    return r;
}

XrResult XRAPI_CALL Layer_xrReleaseSwapchainImage(XrSwapchain swapchain, const XrSwapchainImageReleaseInfo* releaseInfo) {
    SwapchainState* sc;
    ID3D11DeviceContext* ctx = nullptr;
    ID3D11Texture2D* src = nullptr;
    ID3D11Texture2D* dst = nullptr;
    {
        Guard g;
        sc = Find(g_swapchains, swapchain);
        if (!sc) return XR_ERROR_HANDLE_INVALID;
        if (!sc->acquired.empty()) {
            const uint32_t k = sc->acquired.front();
            sc->acquired.pop_front();
            if (sc->wrap && k < sc->ourTex.size() && k < sc->runtimeTex.size()) {
                src = sc->ourTex[k];
                dst = sc->runtimeTex[k];
                ctx = sc->sess->context;
            }
        }
        ++sc->releases;
        if (ctx && src && dst) ++sc->copies;
        const DWORD now = GetTickCount();
        if (now - g_lastStats > 10000) {
            g_lastStats = now;
            for (auto& kv : g_swapchains) {
                SwapchainState* s = kv.second;
                if (!s->releases) continue;
                Log("stats: swapchain %llu %ux%u wrap=%d images=%u releases=%llu copies=%llu",
                    (unsigned long long)kv.first, s->ci.width, s->ci.height, (int)s->wrap,
                    (unsigned)s->ourTex.size(), s->releases, s->copies);
            }
        }
    }
    // Same thread and same immediate context the app is using for this swapchain; the runtime's own
    // release/xrEndFrame submits after this. (If the app renders on several threads, enable
    // ID3D11Multithread protection on the device.)
    if (ctx && src && dst) ctx->CopyResource(dst, src);
    return sc->sess->inst->ReleaseSwapchainImage(swapchain, releaseInfo);
}

#define HOOK(fn)                                                                        \
    if (std::strcmp(name, #fn) == 0) {                                                  \
        *function = reinterpret_cast<PFN_xrVoidFunction>(static_cast<PFN_##fn>(Layer_##fn)); \
        return XR_SUCCESS;                                                              \
    }

XrResult XRAPI_CALL Layer_xrGetInstanceProcAddr(XrInstance instance, const char* name, PFN_xrVoidFunction* function) {
    if (!name || !function) return XR_ERROR_VALIDATION_FAILURE;
    *function = nullptr;
    HOOK(xrGetInstanceProcAddr)
    HOOK(xrDestroyInstance)
    HOOK(xrCreateSession)
    HOOK(xrDestroySession)
    HOOK(xrCreateSwapchain)
    HOOK(xrDestroySwapchain)
    HOOK(xrEnumerateSwapchainImages)
    HOOK(xrAcquireSwapchainImage)
    HOOK(xrReleaseSwapchainImage)

    PFN_xrGetInstanceProcAddr next = nullptr;
    {
        Guard g;
        InstanceState* inst = Find(g_instances, instance);
        if (!inst) inst = g_lastInstance;  // XR_NULL_HANDLE queries; loader has a single instance
        if (inst) next = inst->nextGetInstanceProcAddr;
    }
    if (!next) return XR_ERROR_HANDLE_INVALID;
    return next(instance, name, function);
}
#undef HOOK

XrResult XRAPI_CALL Layer_xrCreateApiLayerInstance(const XrInstanceCreateInfo* info, const XrApiLayerCreateInfo* layerInfo,
                                                   XrInstance* instance) {
    if (!info || !instance || !layerInfo || layerInfo->structType != XR_LOADER_INTERFACE_STRUCT_API_LAYER_CREATE_INFO ||
        layerInfo->structVersion != XR_API_LAYER_CREATE_INFO_STRUCT_VERSION ||
        layerInfo->structSize != sizeof(XrApiLayerCreateInfo) || !layerInfo->nextInfo) {
        Log("xrCreateApiLayerInstance: bad XrApiLayerCreateInfo");
        return XR_ERROR_INITIALIZATION_FAILED;
    }
    XrApiLayerNextInfo* ni = layerInfo->nextInfo;
    if (ni->structType != XR_LOADER_INTERFACE_STRUCT_API_LAYER_NEXT_INFO ||
        ni->structVersion != XR_API_LAYER_NEXT_INFO_STRUCT_VERSION || ni->structSize != sizeof(XrApiLayerNextInfo) ||
        !ni->nextGetInstanceProcAddr || !ni->nextCreateApiLayerInstance) {
        Log("xrCreateApiLayerInstance: bad XrApiLayerNextInfo");
        return XR_ERROR_INITIALIZATION_FAILED;
    }
    if (std::strcmp(ni->layerName, kLayerName) != 0)
        Log("xrCreateApiLayerInstance: nextInfo->layerName '%s' != '%s' (continuing)", ni->layerName, kLayerName);

    // The same DLL listed twice (two registry spellings of the manifest): the next layer is this very
    // code. Pass straight through so only the inner copy keeps state - otherwise our state's "next"
    // would point back at ourselves and every call would recurse endlessly.
    if (ni->nextCreateApiLayerInstance == static_cast<PFN_xrCreateApiLayerInstance>(Layer_xrCreateApiLayerInstance)) {
        Log("xrCreateApiLayerInstance: this layer is listed twice - the outer copy passes through");
        XrApiLayerCreateInfo innerInfo = *layerInfo;
        innerInfo.nextInfo = ni->next;
        return ni->nextCreateApiLayerInstance(info, &innerInfo, instance);
    }

    // Pass the chain on: same create info, nextInfo advanced by one.
    XrApiLayerCreateInfo nextLayerInfo = *layerInfo;
    nextLayerInfo.nextInfo = ni->next;
    XrResult r = ni->nextCreateApiLayerInstance(info, &nextLayerInfo, instance);
    if (XR_FAILED(r)) {
        Log("next xrCreateApiLayerInstance failed %d", (int)r);
        return r;
    }

    auto* st = new InstanceState;
    st->handle = *instance;
    st->nextGetInstanceProcAddr = ni->nextGetInstanceProcAddr;
    bool ok = Resolve(*st, "xrDestroyInstance", st->DestroyInstance) &&
              Resolve(*st, "xrCreateSession", st->CreateSession) &&
              Resolve(*st, "xrDestroySession", st->DestroySession) &&
              Resolve(*st, "xrCreateSwapchain", st->CreateSwapchain) &&
              Resolve(*st, "xrDestroySwapchain", st->DestroySwapchain) &&
              Resolve(*st, "xrEnumerateSwapchainImages", st->EnumerateSwapchainImages) &&
              Resolve(*st, "xrAcquireSwapchainImage", st->AcquireSwapchainImage) &&
              Resolve(*st, "xrReleaseSwapchainImage", st->ReleaseSwapchainImage);
    if (!ok) {
        // Core functions must exist; if not, undo so the app sees a clean failure.
        if (st->DestroyInstance) st->DestroyInstance(*instance);
        *instance = XR_NULL_HANDLE;
        delete st;
        return XR_ERROR_INITIALIZATION_FAILED;
    }
    {
        Guard g;
        g_instances[*instance] = st;
        g_lastInstance = st;
    }
    Log("xrCreateApiLayerInstance ok: instance %llu, app '%s', apiVersion 0x%016llx", (unsigned long long)*instance,
        info->applicationInfo.applicationName, (unsigned long long)info->applicationInfo.apiVersion);
    return r;
}

}  // namespace

// ------------------------------------------------------------------------------------------------
// the one export the loader looks up (GetProcAddress, undecorated name)
// ------------------------------------------------------------------------------------------------
extern "C" __declspec(dllexport) XrResult XRAPI_CALL xrNegotiateLoaderApiLayerInterface(
    const XrNegotiateLoaderInfo* loaderInfo, const char* layerName, XrNegotiateApiLayerRequest* apiLayerRequest) {
    Log("xrNegotiateLoaderApiLayerInterface(layer '%s')", layerName ? layerName : "(null)");
    if (!loaderInfo || !apiLayerRequest || loaderInfo->structType != XR_LOADER_INTERFACE_STRUCT_LOADER_INFO ||
        loaderInfo->structVersion != XR_LOADER_INFO_STRUCT_VERSION ||
        loaderInfo->structSize != sizeof(XrNegotiateLoaderInfo) ||
        apiLayerRequest->structType != XR_LOADER_INTERFACE_STRUCT_API_LAYER_REQUEST ||
        apiLayerRequest->structVersion != XR_API_LAYER_INFO_STRUCT_VERSION ||
        apiLayerRequest->structSize != sizeof(XrNegotiateApiLayerRequest)) {
        Log("negotiate: struct mismatch");
        return XR_ERROR_INITIALIZATION_FAILED;
    }
    if (loaderInfo->minInterfaceVersion > XR_CURRENT_LOADER_API_LAYER_VERSION ||
        loaderInfo->maxInterfaceVersion < XR_CURRENT_LOADER_API_LAYER_VERSION) {
        Log("negotiate: interface version %u..%u unsupported", loaderInfo->minInterfaceVersion,
            loaderInfo->maxInterfaceVersion);
        return XR_ERROR_INITIALIZATION_FAILED;
    }
    XrVersion v = XR_API_VERSION_1_0;  // what we were written against; loader only range-checks/logs it
    if (v > loaderInfo->maxApiVersion) v = loaderInfo->maxApiVersion;
    if (v < loaderInfo->minApiVersion) return XR_ERROR_INITIALIZATION_FAILED;

    apiLayerRequest->layerInterfaceVersion = XR_CURRENT_LOADER_API_LAYER_VERSION;
    apiLayerRequest->layerApiVersion = v;
    apiLayerRequest->getInstanceProcAddr = static_cast<PFN_xrGetInstanceProcAddr>(Layer_xrGetInstanceProcAddr);
    apiLayerRequest->createApiLayerInstance = static_cast<PFN_xrCreateApiLayerInstance>(Layer_xrCreateApiLayerInstance);
    return XR_SUCCESS;
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = hinst;
        DisableThreadLibraryCalls(hinst);
    }
    return TRUE;
}
