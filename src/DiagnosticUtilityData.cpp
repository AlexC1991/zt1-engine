#include "DiagnosticUtilityData.hpp"
#include <iostream>
#include <sstream>
#include <iomanip>

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#include <dxgi1_4.h>
#pragma comment(lib, "psapi.lib")
#endif

DiagnosticUtilityData::DiagnosticUtilityData() {
    SDL_Log("--- [DIAG] Upgrading Diagnostic Utility ---");
    last_tick = SDL_GetTicks();
    frame_count = 0;
    last_stat_update = 0;
    
    current_fps = 0.0f;
    frame_time_ms = 0.0f;
    memory_usage_mb = 0;
    cpu_usage_percent = 0.0;
    renderer_info = "Unknown";
    resolution_info = "Unknown";

    debug_font = nullptr;

    // Font Loading Strategy
    if (!TTF_WasInit()) TTF_Init();
    
    const char* fonts[] = {
        "C:\\Windows\\Fonts\\consola.ttf", // Monospaced is best for stats
        "C:\\Windows\\Fonts\\arial.ttf",
        "ui/font.ttf"
    };

    for (const char* fontPath : fonts) {
        debug_font = TTF_OpenFont(fontPath, 14); // Slightly smaller for more data
        if (debug_font) break;
    }

    initCPU();
}

DiagnosticUtilityData::~DiagnosticUtilityData() {
    logToFile();
    if (debug_font) TTF_CloseFont(debug_font);
}

void DiagnosticUtilityData::initCPU() {
#ifdef _WIN32
    SYSTEM_INFO sysInfo;
    GetSystemInfo(&sysInfo);
    num_processors = sysInfo.dwNumberOfProcessors;
    self_handle = GetCurrentProcess();

    FILETIME ftime, fsys, fuser;
    FILETIME sysIdle, sysKernel, sysUser;

    GetSystemTimeAsFileTime(&ftime);
    memcpy(&last_sys_cpu, &ftime, sizeof(FILETIME));

    GetProcessTimes(self_handle, &ftime, &ftime, &fsys, &fuser);
    memcpy(&last_proc_cpu, &fsys, sizeof(FILETIME));
    last_proc_cpu.QuadPart += ((ULARGE_INTEGER*)&fuser)->QuadPart;
#endif
}

void DiagnosticUtilityData::update() {
    uint32_t current_tick = SDL_GetTicks();
    frame_count++;

    // Update stats every 500ms for responsiveness
    if (current_tick - last_stat_update >= 500) {
        float interval = (current_tick - last_stat_update) / 1000.0f;
        current_fps = frame_count / interval;
        frame_time_ms = 1000.0f / (current_fps > 0 ? current_fps : 60.0f);
        
        frame_count = 0;
        last_stat_update = current_tick;
        
        // We pass NULL here because we can't easily get renderer in update()
        // We will grab renderer info inside draw() once instead
        updateSystemStats(nullptr);
    }
}

void DiagnosticUtilityData::updateSystemStats(SDL_Renderer* renderer) {
#ifdef _WIN32
    // 1. Memory
    PROCESS_MEMORY_COUNTERS pmc;
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        memory_usage_mb = pmc.WorkingSetSize / 1024 / 1024;
    }

    // 2. CPU Calculation
    FILETIME ftime, fsys, fuser;
    ULARGE_INTEGER now, sys, user;
    double percent = 0.0;

    GetSystemTimeAsFileTime(&ftime);
    memcpy(&now, &ftime, sizeof(FILETIME));

    GetProcessTimes(self_handle, &ftime, &ftime, &fsys, &fuser);
    memcpy(&sys, &fsys, sizeof(FILETIME));
    memcpy(&user, &fuser, sizeof(FILETIME));
    sys.QuadPart += user.QuadPart;

    if (num_processors > 0) {
        percent = (sys.QuadPart - last_proc_cpu.QuadPart) * 100.0 / 
                  (now.QuadPart - last_sys_cpu.QuadPart) / num_processors;
        
        // Simple smoothing
        cpu_usage_percent = (cpu_usage_percent * 0.7) + (percent * 0.3);
    }
    
    last_sys_cpu = now;
    last_proc_cpu = sys;
#endif

    // 3. Renderer Info (One time fetch)
    if (renderer && renderer_info == "Unknown") {
        ZT_RendererInfo info;
        if (ZT_GetRendererInfo(renderer, &info) == 0) {
            renderer_info = info.name;
        }
        
        int w, h;
        if (SDL_GetCurrentRenderOutputSize(renderer, &w, &h)) {
            std::stringstream ss;
            ss << w << "x" << h;
            resolution_info = ss.str();
        }
    }
}

void DiagnosticUtilityData::draw(SDL_Renderer* renderer) {
    if (!renderer) return;
    
    // Ensure we have renderer info
    if (renderer_info == "Unknown") updateSystemStats(renderer);

    // Resolution follows the window (it can be resized)
    int out_w, out_h;
    if (SDL_GetCurrentRenderOutputSize(renderer, &out_w, &out_h)) {
        resolution_info = std::to_string(out_w) + "x" + std::to_string(out_h);
    }

    // RESET VIEWPORT (Fixes "Invisible Box" bug)
    SDL_SetRenderScale(renderer, 1.0f, 1.0f);
    SDL_SetRenderViewport(renderer, NULL);
    
    // Background Box (Darker, slightly transparent)
    SDL_Rect box = { 10, 10, 260, 110 }; // Taller for more data
    SDL_SetRenderDrawColor(renderer, 10, 10, 10, 220); // Nearly Black
    ZT_RenderFillRect(renderer, &box);
    
    // Border (Green if good FPS, Red if bad)
    if (current_fps < 30) SDL_SetRenderDrawColor(renderer, 255, 0, 0, 255);
    else SDL_SetRenderDrawColor(renderer, 0, 255, 0, 255);
    ZT_RenderDrawRect(renderer, &box);

    if (debug_font) {
        std::stringstream ss;
        SDL_Color white = {255, 255, 255, 255};
        SDL_Color gray = {200, 200, 200, 255};
        SDL_Color yellow = {255, 255, 0, 255};
        
        // Line 1: FPS & FrameTime
        ss << "FPS: " << std::fixed << std::setprecision(1) << current_fps 
           << " (" << std::setprecision(1) << frame_time_ms << "ms)";
        renderText(renderer, ss.str(), 20, 15, white);

        // Line 2: RAM
        ss.str("");
        ss << "RAM: " << memory_usage_mb << " MB";
        renderText(renderer, ss.str(), 20, 35, gray);
        
        // Line 3: CPU
        ss.str("");
        ss << "CPU: " << std::fixed << std::setprecision(1) << cpu_usage_percent << "%";
        renderText(renderer, ss.str(), 20, 55, gray);
        
        // Line 4: Renderer
        ss.str("");
        ss << "GPU: " << renderer_info;
        renderText(renderer, ss.str(), 20, 75, yellow);

        // Line 5: Res
        ss.str("");
        ss << "RES: " << resolution_info;
        renderText(renderer, ss.str(), 20, 95, gray);
    }
}

void DiagnosticUtilityData::renderText(SDL_Renderer* renderer, std::string text, int x, int y, SDL_Color color) {
    SDL_Surface* surface = TTF_RenderText_Solid(debug_font, text.c_str(), 0, color);
    if (surface) {
        SDL_Texture* texture = SDL_CreateTextureFromSurface(renderer, surface);
        if (texture) {
            SDL_Rect dest = { x, y, surface->w, surface->h };
            ZT_RenderCopy(renderer, texture, NULL, &dest);
            SDL_DestroyTexture(texture);
        }
        SDL_DestroySurface(surface);
    }
}

void DiagnosticUtilityData::logToFile() {
    std::ofstream outfile("diagnostics_log.txt", std::ios::app);
    if (outfile.is_open()) {
        auto now = std::time(nullptr);
        outfile << "Session End: " << std::put_time(std::localtime(&now), "%Y-%m-%d %H:%M:%S") << "\n";
        outfile << "Final FPS: " << current_fps << "\n";
        outfile << "Peak RAM: " << memory_usage_mb << " MB\n";
        outfile << "Final CPU: " << cpu_usage_percent << " %\n";
        outfile << "Renderer: " << renderer_info << "\n";
        outfile << "--------------------------------\n";
        outfile.close();
    }
}

// ours: the process's working set in MB, for the soak check (ZT_SOAK in main.cpp)
double processWorkingSetMb() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc;
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)))
        return static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
#endif
    return 0.0;
}

// ours: and what it has reserved in all, the graphics driver's own copies
// among it (the soak check)
double processCommitMb() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX pmc;
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&pmc), sizeof(pmc)))
        return static_cast<double>(pmc.PrivateUsage) / (1024.0 * 1024.0);
#endif
    return 0.0;
}

// ours: where the memory is, in MB, for the soak's trace: the process's main
// heap (the game's own, and what a graphics driver takes from it: OpenGL's
// share shows against a Direct3D 11 run of the same zoo) and how much of that
// is in use (the rest: gaps it keeps for the next); its other heaps; and
// what Windows counts as its graphics memory, on the card and shared with the
// PC's own - for OpenGL as well as Direct3D
void processMemoryParts(double &own, double &others, double &card, double &shared, double &used) {
    own = others = card = shared = used = 0.0;
#ifdef _WIN32
    struct Summary { DWORD cb; SIZE_T allocated, committed, reserved, most; };
    using HeapSummaryFn = BOOL(WINAPI *)(HANDLE, DWORD, Summary *);
    static const auto summary = reinterpret_cast<HeapSummaryFn>(GetProcAddress(GetModuleHandleA("kernel32.dll"), "HeapSummary"));
    HANDLE heaps[256];
    const DWORD n = GetProcessHeaps(256, heaps);
    for (DWORD i = 0; summary && i < n && i < 256; i++) {
        Summary s{};
        s.cb = sizeof s;
        if (summary(heaps[i], 0, &s)) {
            (heaps[i] == GetProcessHeap() ? own : others) += static_cast<double>(s.committed) / (1024.0 * 1024.0);
            if (heaps[i] == GetProcessHeap())
                used = static_cast<double>(s.allocated) / (1024.0 * 1024.0);
        }
    }
    static IDXGIAdapter3 *const adapter = [] {
        IDXGIAdapter3 *found = nullptr;
        using MakeFn = HRESULT(WINAPI *)(REFIID, void **);
        HMODULE lib = LoadLibraryA("dxgi.dll");
        const auto make = lib ? reinterpret_cast<MakeFn>(GetProcAddress(lib, "CreateDXGIFactory1")) : nullptr;
        IDXGIFactory1 *factory = nullptr;
        if (make && SUCCEEDED(make(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory)))) {
            IDXGIAdapter1 *first = nullptr;
            if (SUCCEEDED(factory->EnumAdapters1(0, &first))) {
                first->QueryInterface(__uuidof(IDXGIAdapter3), reinterpret_cast<void **>(&found));
                first->Release();
            }
            factory->Release();
        }
        return found;
    }();
    if (adapter) {
        DXGI_QUERY_VIDEO_MEMORY_INFO v{};
        if (SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &v)))
            card = static_cast<double>(v.CurrentUsage) / (1024.0 * 1024.0);
        if (SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &v)))
            shared = static_cast<double>(v.CurrentUsage) / (1024.0 * 1024.0);
    }
#endif
}
