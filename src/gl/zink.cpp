// Turns on Mesa Zink (OpenGL on Vulkan) when the library loads, if it looks safe.
// Use LD_PRELOAD so this runs before the game creates its OpenGL context.
#include <dirent.h>
#include <dlfcn.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

char marker[4096];
bool ownsMarker = false;

bool hasZink() {
    if (const char* dir = std::getenv("HG_DRI_DIR")) {
        char path[4096];
        std::snprintf(path, sizeof path, "%s/zink_dri.so", dir);
        return access(path, R_OK) == 0;
    }
    return access("/usr/lib/dri/zink_dri.so", R_OK) == 0 ||
           access("/usr/lib64/dri/zink_dri.so", R_OK) == 0 ||
           access("/usr/lib/x86_64-linux-gnu/dri/zink_dri.so", R_OK) == 0;
}

// A hardware Vulkan driver: any ICD other than lavapipe (CPU rendering).
bool hasIcdIn(const char* directory) {
    DIR* dir = opendir(directory);
    if (!dir) return false;
    bool found = false;
    while (const dirent* entry = readdir(dir))
        if (std::strstr(entry->d_name, ".json") && std::strncmp(entry->d_name, "lvp", 3) != 0)
            found = true;
    closedir(dir);
    return found;
}

bool hasVulkan() {
    void* loader = dlopen("libvulkan.so.1", RTLD_LAZY | RTLD_LOCAL);
    if (!loader) return false;
    dlclose(loader);
    if (const char* dir = std::getenv("HG_ICD_DIR")) return hasIcdIn(dir);
    return hasIcdIn("/usr/share/vulkan/icd.d") || hasIcdIn("/etc/vulkan/icd.d");
}

void say(const char* text) { std::fprintf(stderr, "[hydrogen_gl] Zink: %s\n", text); }

// Launcher shells and helper tools inherit LD_PRELOAD; only the game's JVM should act.
bool isJava() {
    char name[32] = {};
    FILE* f = std::fopen("/proc/self/comm", "r");
    if (!f) return false;
    const bool read = std::fgets(name, sizeof name, f) != nullptr;
    std::fclose(f);
    return read && std::strncmp(name, "java", 4) == 0;
}

__attribute__((constructor)) void enableZink() {
    if (!isJava()) return;
    const char* disabled = std::getenv("HG_DISABLE_ZINK");
    if (disabled && std::strcmp(disabled, "0") != 0) return say("disabled by HG_DISABLE_ZINK");
    if (std::getenv("MESA_LOADER_DRIVER_OVERRIDE") || std::getenv("GALLIUM_DRIVER"))
        return;  // respect the user's choice
    if (access("/proc/driver/nvidia", F_OK) == 0)
        return say("not enabled: NVIDIA proprietary driver detected");
    if (!hasZink() || !hasVulkan()) return say("not enabled: Zink or a Vulkan GPU driver not found");

    // The marker stays behind if this run ends without a normal exit.
    const char* file = std::getenv("HG_ZINK_MARKER");
    std::snprintf(marker, sizeof marker, "%s", file ? file : "hydrogen_zink.running");
    if (access(marker, F_OK) == 0)
        return say("not enabled: the last run did not exit cleanly (delete hydrogen_zink.running to retry)");
    FILE* f = std::fopen(marker, "w");
    if (!f) return say("not enabled: cannot write the safety marker");
    std::fclose(f);
    ownsMarker = true;

    setenv("MESA_LOADER_DRIVER_OVERRIDE", "zink", 1);
    setenv("GALLIUM_DRIVER", "zink", 1);
    setenv("__GLX_VENDOR_LIBRARY_NAME", "mesa", 0);
    say("requested");
}

__attribute__((destructor)) void removeMarker() {
    if (ownsMarker) unlink(marker);
}

} // namespace
