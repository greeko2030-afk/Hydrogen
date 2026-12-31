#include "shader_service.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>

namespace hg::gl {
namespace {

struct Job { unsigned id; unsigned stage; std::string source; };

struct Service {
    std::mutex mutex;
    std::condition_variable wake, idle;
    std::deque<Job> queue;
    bool busy = false;
    bool started = false;
    std::string renderer = "unknown";  // guarded by mutex
    // Used by the worker thread only.
    std::string entries;
    unsigned ok = 0, cached = 0, failed = 0;
};

// Never destroyed: the detached worker may still be running while the process exits.
Service& service() {
    static Service* s = new Service;
    return *s;
}

std::string setting(const char* name, const char* fallback) {
    const char* value = std::getenv(name);
    return value ? value : fallback;
}

const char* stageName(unsigned stage) {
    switch (stage) {
        case 0x8B31: return "vertex";
        case 0x8B30: return "fragment";
        case 0x8DD9: return "geometry";
        case 0x91B9: return "compute";
        default: return "unsupported";
    }
}

// FNV-1a. Change the version text when translation settings change.
std::string cacheKey(const Job& job) {
    std::uint64_t hash = 14695981039346656037ull;
    for (const std::string& part : {std::string("v1:") + std::to_string(job.stage) + ":", job.source})
        for (unsigned char c : part) hash = (hash ^ c) * 1099511628211ull;
    char text[17];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(hash));
    return text;
}

bool validCacheFile(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::uint32_t magic = 0;
    in.read(reinterpret_cast<char*>(&magic), sizeof magic);
    std::error_code error;
    const auto size = std::filesystem::file_size(file, error);
    return in && magic == 0x07230203u && !error && size >= 20 && size % 4 == 0;
}

void process(Service& s, const Job& job) {
    const std::filesystem::path folder = setting("HG_SHADER_CACHE", "hg-shader-cache");
    std::error_code folderError;
    std::filesystem::create_directories(folder, folderError);
    const std::string key = cacheKey(job);
    const auto file = folder / (key + ".spv");
    std::string status, log;
    const auto begin = std::chrono::steady_clock::now();

    if (validCacheFile(file)) {
        status = "CACHED";
        ++s.cached;
    } else {
        std::vector<std::uint32_t> spirv;
        bool success = translate(job.stage, job.source, spirv, log);
        if (success) {
            auto temporary = file;
            temporary += ".tmp";
            std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(spirv.data()),
                      static_cast<std::streamsize>(spirv.size() * 4));
            out.close();
            std::error_code renameError;
            if (out) std::filesystem::rename(temporary, file, renameError);
            if (!out || renameError) {
                success = false;
                log = "could not write the cache file";
            }
        }
        status = success ? "OK" : "FAIL";
        ++(success ? s.ok : s.failed);
    }

    const auto micros = std::chrono::duration_cast<std::chrono::microseconds>(
                            std::chrono::steady_clock::now() - begin).count();
    char time[32];
    std::snprintf(time, sizeof time, "%.2f ms", static_cast<double>(micros) / 1000.0);

    s.entries += status + "  shader " + std::to_string(job.id) + "  " + stageName(job.stage) +
                 "  " + key + "  " + time + "\n";
    if (status == "FAIL") {
        // Keep the source next to the report so the error line can be checked.
        std::ofstream(folder / (key + ".glsl"), std::ios::binary) << job.source;
        s.entries += log + "\n";
    }

    std::ofstream report(setting("HG_SHADER_REPORT", "hydrogen_report.log"), std::ios::trunc);
    std::string renderer;
    {
        std::lock_guard lock(s.mutex);
        renderer = s.renderer;
    }
    report << "Hydrogen 1.0 shader report\n"
           << "renderer: " << renderer << "\n"
           << "translated: " << s.ok << "  from cache: " << s.cached << "  failed: " << s.failed
           << "\nEach stage is checked on its own. OK does not mean ready to render on Vulkan.\n\n"
           << s.entries;
}

void work() {
    Service& s = service();
    for (;;) {
        Job job;
        {
            std::unique_lock lock(s.mutex);
            s.wake.wait(lock, [&] { return !s.queue.empty(); });
            job = std::move(s.queue.front());
            s.queue.pop_front();
            s.busy = true;
        }
        try {
            process(s, job);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "[hydrogen_gl] shader %u: %s\n", job.id, e.what());
        }
        {
            std::lock_guard lock(s.mutex);
            s.busy = false;
        }
        s.idle.notify_all();
    }
}

} // namespace

void submit(unsigned shaderId, unsigned glStage, std::string source) {
    Service& s = service();
    {
        std::lock_guard lock(s.mutex);
        if (!s.started) {
#ifdef _WIN32
            // Unloading the DLL under a running thread would crash the game.
            HMODULE self = nullptr;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                               reinterpret_cast<LPCWSTR>(&work), &self);
#endif
            std::thread(work).detach();
            s.started = true;
        }
        s.queue.push_back({shaderId, glStage, std::move(source)});
    }
    s.wake.notify_one();
}

void setRenderer(const char* name) {
    Service& s = service();
    std::lock_guard lock(s.mutex);
    s.renderer = name;
}

void flush() {
    Service& s = service();
    std::unique_lock lock(s.mutex);
    s.idle.wait(lock, [&] { return s.queue.empty() && !s.busy; });
}

} // namespace hg::gl
