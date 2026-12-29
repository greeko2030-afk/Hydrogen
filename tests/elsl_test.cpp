#include "hydrogen/arena.hpp"
#include "hydrogen/elsl.hpp"

#include <cstdio>
#include <string>

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

// Walks the instruction stream and checks that word counts add up.
static bool wellFormed(const std::vector<std::uint32_t>& w) {
    if (w.size() < 5 || w[0] != 0x07230203u) return false;
    std::size_t i = 5;
    while (i < w.size()) {
        const std::size_t n = w[i] >> 16;
        if (n == 0) return false;
        i += n;
    }
    return i == w.size();
}

int main() {
    using namespace hg::elsl;
    const auto v = compile("in vec2 p : 0; void main() { Position = vec4(p, 0.0, 1.0); }", Stage::Vertex);
    CHECK(v.ok() && wellFormed(v.spirv));
    const auto f = compile("in vec3 c : 0; out vec4 o : 0;\n"
                           "void main() { vec3 t = -c * 0.5 + vec3(1.0); o = vec4(t, 1.0); }",
                           Stage::Fragment);
    CHECK(f.ok() && wellFormed(f.spirv));

    const char* bad[] = {
        "void main() { x = 1.0; }",
        "out vec4 o : 0; void main() { o = 1.0; }",
        "in vec4 i : 0; void main() { i = vec4(1.0); }",
        "out vec4 o : 0; void main() { o = vec4(1.0, 2.0); }",
        "out vec4 o : 0; void main() { o = vec4(1.2.3); }",
        "in vec2 a : 0; in vec2 b : 0; void main() { }",
        "void main() {",
        ""};
    for (const char* source : bad) CHECK(!compile(source, Stage::Fragment).ok());
    const std::string deep = "out float o : 0; void main() { o = " + std::string(10000, '(') + "1.0; }";
    CHECK(!compile(deep, Stage::Fragment).ok());

    hg::Arena arena(64);
    CHECK(arena.allocate<int>(4) != nullptr);
    bool threw = false;
    try { arena.allocate<int>(100); } catch (const std::bad_alloc&) { threw = true; }
    CHECK(threw);

    std::printf(failures ? "%d failure(s)\n" : "all tests passed\n", failures);
    return failures ? 1 : 0;
}
