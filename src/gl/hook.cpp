// hydrogen_gl: observes selected OpenGL calls and forwards every call to the system driver.
// It does not translate or draw anything itself.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#define HG_APIENTRY __stdcall
#define HG_EXPORT extern "C"   // exported through hydrogen_gl.def
#else
#include <dlfcn.h>
#define HG_APIENTRY
#define HG_EXPORT extern "C" __attribute__((visibility("default")))
#endif

#include "shader_service.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>

namespace {

struct Stats {
    std::atomic<std::uint64_t> drawElements{0}, drawArrays{0}, bufferData{0}, bufferBytes{0},
        bindTexture{0}, shaderSource{0}, viewport{0};

    void report() const {
        std::fprintf(stderr,
                     "[hydrogen_gl] drawElements=%llu drawArrays=%llu bufferData=%llu "
                     "bufferBytes=%llu bindTexture=%llu shaderSource=%llu viewport=%llu\n",
                     static_cast<unsigned long long>(drawElements.load()),
                     static_cast<unsigned long long>(drawArrays.load()),
                     static_cast<unsigned long long>(bufferData.load()),
                     static_cast<unsigned long long>(bufferBytes.load()),
                     static_cast<unsigned long long>(bindTexture.load()),
                     static_cast<unsigned long long>(shaderSource.load()),
                     static_cast<unsigned long long>(viewport.load()));
    }
    ~Stats() { report(); }
} stats;

void countDraw(std::atomic<std::uint64_t>& counter) {
    const auto n = counter.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n % 100000 == 0) stats.report();
}

// ---- access to the system driver ----

#ifdef _WIN32
HMODULE systemGL() {
    // Default search order, the same one the game uses: a Mesa opengl32.dll placed next to
    // javaw.exe wins over the system one, so hook and context stay on one driver.
    static HMODULE module = LoadLibraryA("opengl32.dll");
    return module;
}

void* librarySymbol(const char* name) {
    return systemGL() ? reinterpret_cast<void*>(GetProcAddress(systemGL(), name)) : nullptr;
}

using WglGetProc = void*(HG_APIENTRY*)(const char*);

void* driverProc(const char* name) {
    static const auto get = reinterpret_cast<WglGetProc>(librarySymbol("wglGetProcAddress"));
    void* p = get ? get(name) : nullptr;
    const auto value = reinterpret_cast<std::intptr_t>(p);
    return (value >= -1 && value <= 3) ? nullptr : p;  // documented failure values
}

void* resolve(const char* name) {
    if (void* p = driverProc(name)) return p;
    return librarySymbol(name);
}
#else
void* openLibrary(const char* variable, const char* fallback) {
    const char* path = std::getenv(variable);
    void* handle = dlopen(path ? path : fallback, RTLD_LAZY | RTLD_LOCAL);
    if (!handle) std::fprintf(stderr, "[hydrogen_gl] cannot open system library: %s\n", dlerror());
    return handle;
}

void* systemGL() {
    static void* handle = openLibrary("HG_REAL_GL", "libGL.so.1");
    return handle;
}

void* systemEGL() {
    static void* handle = openLibrary("HG_REAL_EGL", "libEGL.so.1");
    return handle;
}

void* librarySymbol(const char* name) {
    return systemGL() ? dlsym(systemGL(), name) : nullptr;
}

using GetProc = void* (*)(const char*);

void* glxProc(const char* name) {
    static const auto get = [] {
        void* p = librarySymbol("glXGetProcAddressARB");
        if (!p) p = librarySymbol("glXGetProcAddress");
        return reinterpret_cast<GetProc>(p);
    }();
    return get ? get(name) : librarySymbol(name);
}

void* eglProc(const char* name) {
    static const auto get = reinterpret_cast<GetProc>(
        systemEGL() ? dlsym(systemEGL(), "eglGetProcAddress") : nullptr);
    return get ? get(name) : nullptr;
}

// Used when an exported symbol is called before any loader lookup (LD_PRELOAD).
void* resolve(const char* name) {
    if (void* p = librarySymbol(name)) return p;
    return glxProc(name);
}
#endif

template <class Fn>
Fn real(std::atomic<void*>& slot, const char* name) {
    void* p = slot.load(std::memory_order_acquire);
    if (!p) {
        p = resolve(name);
        slot.store(p, std::memory_order_release);
    }
    return reinterpret_cast<Fn>(p);
}

std::atomic<void*> slotDrawElements, slotDrawArrays, slotBufferData, slotBindTexture,
    slotShaderSource, slotViewport, slotCreateShader;

std::atomic<void*> slotGetString;
std::once_flag rendererOnce;

// Runs on the game's GL thread, where the context is current.
void noteRenderer() noexcept {
    try {
        std::call_once(rendererOnce, [] {
            using Fn = const unsigned char*(HG_APIENTRY*)(unsigned);
            const auto get = real<Fn>(slotGetString, "glGetString");
            const unsigned char* name = get ? get(0x1F01) : nullptr;  // GL_RENDERER
            if (!name) return;
            const auto* text = reinterpret_cast<const char*>(name);
            std::fprintf(stderr, "[hydrogen_gl] renderer: %s\n", text);
            hg::gl::setRenderer(text);
        });
    } catch (...) {
    }
}

std::mutex stageMutex;
std::map<unsigned, unsigned> shaderStages;  // shader id -> GL stage

// Copies the source and hands it to the background translator.
void queueTranslation(unsigned shader, int count, const char* const* strings, const int* lengths) noexcept {
    if (!strings || count <= 0) return;
    try {
        std::string source;
        for (int i = 0; i < count; ++i) {
            if (!strings[i]) return;
            if (lengths && lengths[i] >= 0) source.append(strings[i], static_cast<std::size_t>(lengths[i]));
            else source.append(strings[i]);
        }
        unsigned stage = 0;
        {
            std::lock_guard lock(stageMutex);
            if (const auto found = shaderStages.find(shader); found != shaderStages.end())
                stage = found->second;
        }
        hg::gl::submit(shader, stage, std::move(source));
    } catch (...) {
        // Translation is optional and must never break the game.
    }
}

// Set HG_GL_DUMP_SHADERS=<folder> to save the game's GLSL for later translation work.
void dumpShader(unsigned shader, int count, const char* const* strings, const int* lengths) noexcept {
    const char* folder = std::getenv("HG_GL_DUMP_SHADERS");
    if (!folder || !strings || count <= 0) return;
    try {
        static std::atomic<unsigned> sequence{0};
        std::filesystem::create_directories(folder);
        const auto file = std::filesystem::path(folder) /
                          ("shader-" + std::to_string(sequence++) + "-" + std::to_string(shader) + ".glsl");
        std::ofstream out(file, std::ios::binary);
        for (int i = 0; i < count; ++i) {
            if (!strings[i]) continue;
            const std::size_t n = (lengths && lengths[i] >= 0) ? static_cast<std::size_t>(lengths[i])
                                                               : std::strlen(strings[i]);
            out.write(strings[i], static_cast<std::streamsize>(n));
        }
    } catch (...) {
        // Dumping is optional and must never break the game.
    }
}

} // namespace

// ---- hooked functions ----

HG_EXPORT void HG_APIENTRY glDrawElements(unsigned mode, int count, unsigned type, const void* indices) {
    countDraw(stats.drawElements);
    using Fn = void(HG_APIENTRY*)(unsigned, int, unsigned, const void*);
    if (auto f = real<Fn>(slotDrawElements, "glDrawElements")) f(mode, count, type, indices);
}

HG_EXPORT void HG_APIENTRY glDrawArrays(unsigned mode, int first, int count) {
    countDraw(stats.drawArrays);
    using Fn = void(HG_APIENTRY*)(unsigned, int, int);
    if (auto f = real<Fn>(slotDrawArrays, "glDrawArrays")) f(mode, first, count);
}

HG_EXPORT void HG_APIENTRY glBufferData(unsigned target, std::ptrdiff_t size, const void* data,
                                        unsigned usage) {
    stats.bufferData.fetch_add(1, std::memory_order_relaxed);
    if (size > 0) stats.bufferBytes.fetch_add(static_cast<std::uint64_t>(size), std::memory_order_relaxed);
    using Fn = void(HG_APIENTRY*)(unsigned, std::ptrdiff_t, const void*, unsigned);
    if (auto f = real<Fn>(slotBufferData, "glBufferData")) f(target, size, data, usage);
}

HG_EXPORT void HG_APIENTRY glBindTexture(unsigned target, unsigned texture) {
    stats.bindTexture.fetch_add(1, std::memory_order_relaxed);
    using Fn = void(HG_APIENTRY*)(unsigned, unsigned);
    if (auto f = real<Fn>(slotBindTexture, "glBindTexture")) f(target, texture);
}

HG_EXPORT void HG_APIENTRY glShaderSource(unsigned shader, int count, const char* const* strings,
                                          const int* lengths) {
    stats.shaderSource.fetch_add(1, std::memory_order_relaxed);
    dumpShader(shader, count, strings, lengths);
    noteRenderer();
    queueTranslation(shader, count, strings, lengths);
    using Fn = void(HG_APIENTRY*)(unsigned, int, const char* const*, const int*);
    if (auto f = real<Fn>(slotShaderSource, "glShaderSource")) f(shader, count, strings, lengths);
}

HG_EXPORT void HG_APIENTRY glViewport(int x, int y, int width, int height) {
    stats.viewport.fetch_add(1, std::memory_order_relaxed);
    using Fn = void(HG_APIENTRY*)(int, int, int, int);
    if (auto f = real<Fn>(slotViewport, "glViewport")) f(x, y, width, height);
}

HG_EXPORT unsigned HG_APIENTRY glCreateShader(unsigned type) {
    using Fn = unsigned(HG_APIENTRY*)(unsigned);
    const auto f = real<Fn>(slotCreateShader, "glCreateShader");
    const unsigned id = f ? f(type) : 0;
    if (id != 0) {
        try {
            std::lock_guard lock(stageMutex);
            shaderStages[id] = type;
        } catch (...) {
        }
    }
    return id;
}

#ifndef _WIN32
HG_EXPORT void hydrogen_gl_flush() { hg::gl::flush(); }
#endif

// ---- loader entry points ----

namespace {

struct Hook { const char* name; void* function; std::atomic<void*>* slot; };

// Returns our hook for a hooked name, otherwise the driver's pointer unchanged.
void* intercept(const char* name, void* driver) {
    static const Hook hooks[] = {
        {"glDrawElements", reinterpret_cast<void*>(&glDrawElements), &slotDrawElements},
        {"glDrawArrays", reinterpret_cast<void*>(&glDrawArrays), &slotDrawArrays},
        {"glBufferData", reinterpret_cast<void*>(&glBufferData), &slotBufferData},
        {"glBindTexture", reinterpret_cast<void*>(&glBindTexture), &slotBindTexture},
        {"glShaderSource", reinterpret_cast<void*>(&glShaderSource), &slotShaderSource},
        {"glViewport", reinterpret_cast<void*>(&glViewport), &slotViewport},
        {"glCreateShader", reinterpret_cast<void*>(&glCreateShader), &slotCreateShader}};
    if (!driver) return nullptr;
    for (const Hook& h : hooks) {
        if (std::strcmp(name, h.name) != 0) continue;
        if (driver != h.function) h.slot->store(driver, std::memory_order_release);
        return h.function;
    }
    return driver;
}

} // namespace

#ifdef _WIN32
HG_EXPORT void* HG_APIENTRY hg_wglGetProcAddress(const char* name) {
    if (!name) return nullptr;
    // resolve() also covers OpenGL 1.1 functions, which the driver lookup does not return.
    return intercept(name, resolve(name));
}
#else
HG_EXPORT void* glXGetProcAddress(const char* name) {
    return name ? intercept(name, glxProc(name)) : nullptr;
}

HG_EXPORT void* glXGetProcAddressARB(const char* name) {
    return name ? intercept(name, glxProc(name)) : nullptr;
}

HG_EXPORT void* eglGetProcAddress(const char* name) {
    return name ? intercept(name, eglProc(name)) : nullptr;
}
#endif
