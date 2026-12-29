#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

template <class Fn>
static Fn symbol(void* library, const char* name) {
    return reinterpret_cast<Fn>(dlsym(library, name));
}

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    setenv("HG_REAL_GL", argv[2], 1);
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

    std::printf(failures ? "%d failure(s)\n" : "all tests passed\n", failures);
    return failures ? 1 : 0;
}
