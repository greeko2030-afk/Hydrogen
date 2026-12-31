#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

template <class Fn>
static Fn symbol(void* library, const char* name) {
    return reinterpret_cast<Fn>(dlsym(library, name));
}

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    setenv("HG_REAL_GL", argv[2], 1);
    setenv("HG_DISABLE_ZINK", "1", 1);
    std::filesystem::remove_all("hg-test-cache");
    setenv("HG_SHADER_CACHE", "hg-test-cache", 1);
    setenv("HG_SHADER_REPORT", "hg-test-report.txt", 1);
    void* hook = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    void* fake = dlopen(argv[2], RTLD_NOW | RTLD_LOCAL);
    if (!hook || !fake) { std::printf("%s\n", dlerror()); return 1; }

    const auto calls = symbol<int (*)(int)>(fake, "fakeCalls");
    const auto get = symbol<void* (*)(const char*)>(hook, "glXGetProcAddressARB");
    const auto fakeGet = symbol<void* (*)(const char*)>(fake, "glXGetProcAddressARB");
    CHECK(calls && get && fakeGet);
    if (failures) return 1;

    // Hooked name: we get the hook, and it forwards to the driver.
    void* p = get("glDrawArrays");
    CHECK(p && p != fakeGet("glDrawArrays"));
    reinterpret_cast<void (*)(unsigned, int, int)>(p)(4, 0, 3);
    CHECK(calls(0) == 3);

    // Unhooked name: the driver pointer is returned unchanged.
    CHECK(get("glClear") == fakeGet("glClear"));
    // Unknown name stays null.
    CHECK(get("glDoesNotExist") == nullptr);
    CHECK(get("glBufferData") == nullptr);

    // Exported symbol called directly (the LD_PRELOAD path).
    symbol<void (*)(int, int, int, int)>(hook, "glViewport")(0, 0, 640, 480);
    CHECK(calls(1) == 640);

    // Shader capture: one good shader, one broken one, then the good one again.
    const auto create = reinterpret_cast<unsigned (*)(unsigned)>(get("glCreateShader"));
    const auto source = reinterpret_cast<void (*)(unsigned, int, const char* const*, const int*)>(
        get("glShaderSource"));
    CHECK(create && source);
    if (failures) return 1;
    const char* good = "#version 150\nuniform vec4 tint; out vec4 color; void main() { color = tint; }\n";
    const char* broken = "#version 150\nvoid main() { nonsense }\n";
    for (const char* text : {good, broken, good}) source(create(0x8B30), 1, &text, nullptr);
    symbol<void (*)()>(hook, "hydrogen_gl_flush")();

    std::ifstream in("hg-test-report.txt");
    const std::string report{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    CHECK(report.find("translated: 1  from cache: 1  failed: 1") != std::string::npos);
    CHECK(report.find("renderer: fake renderer") != std::string::npos);

    // An unusable cache folder must be reported, not silently dropped.
    std::ofstream("hg-test-blocker") << "x";
    setenv("HG_SHADER_CACHE", "hg-test-blocker", 1);
    source(create(0x8B30), 1, &good, nullptr);
    symbol<void (*)()>(hook, "hydrogen_gl_flush")();
    std::ifstream again("hg-test-report.txt");
    const std::string second{std::istreambuf_iterator<char>(again), std::istreambuf_iterator<char>()};
    CHECK(second.find("could not write the cache file") != std::string::npos);

    std::printf(failures ? "%d failure(s)\n" : "all tests passed\n", failures);
    return failures ? 1 : 0;
}
