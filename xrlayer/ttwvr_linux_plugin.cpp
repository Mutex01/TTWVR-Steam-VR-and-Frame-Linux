// ttwvr_linux_plugin.cpp - small 32-bit xNVSE plugin of the Linux mod, built as NVSE/Plugins/00_TTWVR_Linux.dll.
//
// It does two things inside the game, so the user needs no files in the game folder and no registry edits:
//
// 1. Loads the mod's own DLLs early, by full path (no game-folder copies, no Amethyst "Root" ticks):
//      NVSE/Plugins/TTWVR/linux/dxgi.dll            DXVK dxgi matching the patched NVSE/Plugins/d3d11.dll
//      NVSE/Plugins/d3d11.dll                       ethanfel's patched DXVK d3d11 (shared fences)
//      NVSE/Plugins/TTWVR/linux/d3dcompiler_47.dll  Microsoft's compiler (Wine's builtin crashed on save-load)
//    Once a module with that name is loaded, every later load by name (TTWVR.dll's imports, its
//    LoadLibraryA("d3dcompiler_47.dll"), DXVK d3d11's dxgi import) gets it - Windows and Wine both reuse
//    an already-loaded module with the same base name. dxgi must win before anything else loads one:
//    xNVSE's steam loader calls NVSEPlugin_Preload of plugins in case-insensitive alphabetical order before
//    the game starts, and CrashLogger.dll (a common preload plugin) imports dxgi.dll - hence the "00_" name.
//    NVSEPlugin_Query (first plugin checked) repeats it in case the preload did not run.
//    The linux/ subfolder keeps these 32-bit files away from the 64-bit helpers in NVSE/Plugins/TTWVR,
//    which search their own folder first.
//
// 2. Registers the TTWVR OpenXR API layer (Frame Gen needs it). TTWVR's built-in OpenXR loader finds
//    implicit layers only in the registry (HKLM, 32-bit view):
//      HKLM\SOFTWARE\Khronos\OpenXR\1\ApiLayers\Implicit   "<manifest path>" = REG_DWORD 0
//    (under Wine XR_API_LAYER_PATH is ignored and Proton drops XR_* variables). Written from inside the
//    game it goes through Wine's own registry server, so nothing outside the game edits the prefix.
//     * manifest = <folder of this DLL>\TTWVR\xrlayer\XR_APILAYER_TTWVR_shared_swapchain.json
//       (only if the manifest and ttwvr_xr_layer.dll exist - otherwise nothing changes)
//     * removes every OTHER value in that key ending in \XR_APILAYER_TTWVR_shared_swapchain.json (older
//       path spellings, e.g. from xrlayer/register_layer.py): the Khronos loader does not merge duplicates.
//     * adds the manifest with 0 (= enabled). An existing value keeps its data; a non-zero value of a
//       removed duplicate is carried over, so a deliberate 1 (= disabled) stays disabled.
//
// Log: %USERPROFILE%\Documents\My Games\FalloutNV\TTWVR-linux.log (rewritten each game start).
// Kill switch for the layer itself: launch option DISABLE_TTWVR_SHARED_SWAPCHAIN=1 (unchanged).
//
// Build (i686, see build_mod.py):
//   i686-w64-mingw32-g++ -std=c++17 -O2 -shared -static -static-libgcc -static-libstdc++
//     -o 00_TTWVR_Linux.dll ttwvr_linux_plugin.cpp -ladvapi32 -s
// Exports NVSEPlugin_Preload / NVSEPlugin_Query / NVSEPlugin_Load (cdecl, undecorated), like xNVSE plugins.
#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

namespace {

HMODULE g_self = nullptr;
FILE* g_log = nullptr;
bool g_logStarted = false;  // first open truncates, later ones (after Load closed it) append

void Log(const char* fmt, ...) {
    if (!g_log) {
        char base[MAX_PATH] = {};
        DWORD n = GetEnvironmentVariableA("USERPROFILE", base, MAX_PATH);
        if (n == 0 || n >= MAX_PATH - 64) return;
        char path[MAX_PATH];
        snprintf(path, sizeof(path), "%s\\Documents\\My Games\\FalloutNV\\TTWVR-linux.log", base);
        g_log = fopen(path, g_logStarted ? "a" : "w");
        if (!g_log) return;
        g_logStarted = true;
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(g_log, "%02u:%02u:%02u.%03u ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

std::string Narrow(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, nullptr, nullptr);
    return s;
}

bool IsFile(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool EndsWithI(const std::wstring& s, const wchar_t* suffix) {
    size_t n = wcslen(suffix);
    return s.size() >= n && _wcsicmp(s.c_str() + (s.size() - n), suffix) == 0;
}

std::wstring ModulePath(HMODULE m) {
    std::vector<wchar_t> buf(32768);
    DWORD len = GetModuleFileNameW(m, buf.data(), (DWORD)buf.size());
    if (len == 0 || len >= buf.size()) return std::wstring();
    return std::wstring(buf.data(), len);
}

// Folder of this DLL (NVSE\Plugins), or empty.
std::wstring OwnDir() {
    std::wstring dir = ModulePath(g_self);
    size_t slash = dir.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return std::wstring();
    dir.resize(slash);
    return dir;
}

// ---- 1. early loading of the mod's DLLs ----------------------------------------------------------

struct EarlyDll { const wchar_t* rel; const wchar_t* base; };
// Order matters: dxgi before d3d11 (d3d11 imports dxgi by name).
const EarlyDll kEarly[] = {
    {L"TTWVR\\linux\\dxgi.dll", L"dxgi.dll"},
    {L"d3d11.dll", L"d3d11.dll"},
    {L"TTWVR\\linux\\d3dcompiler_47.dll", L"d3dcompiler_47.dll"},
};

void LoadEarly(const char* when, size_t count) {
    static bool done[sizeof(kEarly) / sizeof(kEarly[0])] = {};
    const std::wstring dir = OwnDir();
    if (dir.empty()) { Log("%s: own path unknown - nothing loaded", when); return; }
    for (size_t i = 0; i < count; ++i) {
        if (done[i]) continue;
        done[i] = true;
        const std::wstring want = dir + L"\\" + kEarly[i].rel;
        HMODULE m = GetModuleHandleW(kEarly[i].base);
        if (m) {
            const std::wstring have = ModulePath(m);
            Log("%s: %s was already loaded from %s%s", when, Narrow(kEarly[i].base).c_str(), Narrow(have).c_str(),
                _wcsicmp(have.c_str(), want.c_str()) == 0 ? "" : " - NOT the mod's copy (another mod loaded it first)");
            continue;
        }
        if (!IsFile(want)) { Log("%s: %s missing - Wine/Proton's own is used", when, Narrow(want).c_str()); continue; }
        m = LoadLibraryW(want.c_str());
        if (m) Log("%s: loaded %s", when, Narrow(ModulePath(m)).c_str());
        else Log("%s: LoadLibrary %s failed (%lu)", when, Narrow(want).c_str(), GetLastError());
    }
}

// ---- 2. OpenXR layer registration ----------------------------------------------------------------

const wchar_t kKey[] = L"SOFTWARE\\Khronos\\OpenXR\\1\\ApiLayers\\Implicit";
const wchar_t kSuffix[] = L"\\XR_APILAYER_TTWVR_shared_swapchain.json";

void Register() {
    const std::wstring dir = OwnDir();
    if (dir.empty()) { Log("layer: own path unknown (%lu) - nothing done", GetLastError()); return; }
    const std::wstring manifest = dir + L"\\TTWVR\\xrlayer" + kSuffix;
    const std::wstring layer = dir + L"\\TTWVR\\xrlayer\\ttwvr_xr_layer.dll";
    Log("layer manifest: %s", Narrow(manifest).c_str());
    if (!IsFile(manifest) || !IsFile(layer)) { Log("layer: manifest or ttwvr_xr_layer.dll missing - nothing done"); return; }

    HKEY key = nullptr;
    LONG rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, kKey, 0, nullptr, REG_OPTION_NON_VOLATILE,
                              KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_WOW64_32KEY, nullptr, &key, nullptr);
    if (rc != ERROR_SUCCESS) { Log("layer: RegCreateKeyExW failed %ld - nothing done", rc); return; }

    // Collect matching values first, change the key only after the enumeration.
    DWORD maxName = 0;
    RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &maxName, nullptr, nullptr, nullptr);
    std::vector<wchar_t> name(maxName + 2);
    bool exact = false;
    DWORD carried = 0;
    std::vector<std::wstring> others;
    for (DWORD i = 0;; ++i) {
        DWORD nameLen = (DWORD)name.size(), type = 0, data = 0, dataLen = sizeof(data);
        rc = RegEnumValueW(key, i, name.data(), &nameLen, nullptr, &type, reinterpret_cast<BYTE*>(&data), &dataLen);
        if (rc == ERROR_NO_MORE_ITEMS) break;
        if (rc != ERROR_SUCCESS && rc != ERROR_MORE_DATA) { Log("layer: RegEnumValueW failed %ld", rc); break; }
        std::wstring n(name.data(), nameLen);
        if (!EndsWithI(n, kSuffix)) continue;
        if (_wcsicmp(n.c_str(), manifest.c_str()) == 0) { exact = true; continue; }
        others.push_back(n);
        if (rc == ERROR_SUCCESS && type == REG_DWORD && dataLen == sizeof(DWORD) && data != 0) carried = data;
    }
    for (const auto& n : others) {
        rc = RegDeleteValueW(key, n.c_str());
        Log("layer: other entry %s: %s", Narrow(n).c_str(), rc == ERROR_SUCCESS ? "removed" : "could not be removed");
    }
    if (exact) {
        Log("layer: already registered");
    } else {
        rc = RegSetValueExW(key, manifest.c_str(), 0, REG_DWORD, reinterpret_cast<const BYTE*>(&carried), sizeof(carried));
        Log(rc == ERROR_SUCCESS ? "layer: registered (value %lu)" : "layer: RegSetValueExW failed (value %lu)", carried);
    }
    RegCloseKey(key);
}

}  // namespace

// xNVSE plugin interface (only the fields used here).
struct NVSEInterface { UINT32 nvseVersion, runtimeVersion, editorVersion, isEditor; };
struct PluginInfo { UINT32 infoVersion; const char* name; UINT32 version; };

// Called by xNVSE's steam loader before the game starts (plugins in alphabetical order).
extern "C" __declspec(dllexport) bool NVSEPlugin_Preload() {
    LoadEarly("preload", 1);  // only dxgi this early; the rest follows in Query
    return true;
}

extern "C" __declspec(dllexport) bool NVSEPlugin_Query(const NVSEInterface* nvse, PluginInfo* info) {
    info->infoVersion = 1;
    info->name = "TTWVR Linux";
    info->version = 2;
    if (!nvse || nvse->isEditor) return false;
    LoadEarly("query", sizeof(kEarly) / sizeof(kEarly[0]));
    return true;
}

extern "C" __declspec(dllexport) bool NVSEPlugin_Load(const NVSEInterface*) {
    Register();
    if (g_log) { fclose(g_log); g_log = nullptr; }
    return true;
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = hinst;
        DisableThreadLibraryCalls(hinst);
    }
    return TRUE;
}
