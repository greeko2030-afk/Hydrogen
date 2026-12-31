// Stand-in for the system libGL, so the hook can be tested without a display.
#include <cstring>

#define API extern "C" __attribute__((visibility("default")))

namespace {
int calls[3];
void drawArrays(unsigned, int, int count) { calls[0] += count; }
void viewport(int, int, int width, int) { calls[1] += width; }
void clear(unsigned) { ++calls[2]; }
unsigned createShader(unsigned) { static unsigned next = 0; return ++next; }
void shaderSource(unsigned, int, const char* const*, const int*) {}
}

API const unsigned char* glGetString(unsigned) {
    return reinterpret_cast<const unsigned char*>("fake renderer");
}
API int fakeCalls(int i) { return calls[i]; }
API void glViewport(int x, int y, int w, int h) { viewport(x, y, w, h); }
API void* glXGetProcAddressARB(const char* name) {
    if (std::strcmp(name, "glDrawArrays") == 0) return reinterpret_cast<void*>(&drawArrays);
    if (std::strcmp(name, "glClear") == 0) return reinterpret_cast<void*>(&clear);
    if (std::strcmp(name, "glCreateShader") == 0) return reinterpret_cast<void*>(&createShader);
    if (std::strcmp(name, "glShaderSource") == 0) return reinterpret_cast<void*>(&shaderSource);
    return nullptr;
}
