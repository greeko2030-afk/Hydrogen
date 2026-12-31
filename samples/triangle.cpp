#include "hydrogen/elsl.hpp"
#include "hydrogen/renderer.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

namespace {

std::vector<std::uint32_t> load(const std::string& name, hg::elsl::Stage stage) {
    std::ifstream in(std::string(HG_SHADER_DIR) + "/" + name, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open shader " + name);
    const std::string source{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    auto result = hg::elsl::compile(source, stage);
    if (!result.ok()) throw std::runtime_error(name + ": " + result.error);
    return result.spirv;
}

const std::uint8_t* center(const std::uint8_t* pixels) {
    constexpr unsigned n = hg::Renderer::Size;
    return pixels + (n / 2 * n + n / 2) * 4;
}

} // namespace

int main() {
    try {
        using hg::elsl::Stage;
        const auto vertex = load("triangle.vert.elsl", Stage::Vertex);
        hg::Renderer renderer("hg-cache",
                              {vertex, load("fallback.frag.elsl", Stage::Fragment)});
        std::printf("pipeline cache loaded: %s\n", renderer.cacheLoaded() ? "yes" : "no");

        // Frame 1: fallback pipeline (grey).
        renderer.drawFrame();
        const std::uint8_t* c = center(renderer.pixels());
        if (!renderer.usingFallback() || c[0] < 120 || c[0] > 135 || c[0] != c[1])
            throw std::runtime_error("fallback triangle is wrong");

        // Swap to the real pipeline, then swap again so retirement runs.
        const hg::ShaderPair real{vertex, load("triangle.frag.elsl", Stage::Fragment)};
        for (int swap = 0; swap < 2; ++swap) {
            renderer.setShaders(real);
            renderer.waitForPipelines();
            for (int i = 0; i < 4; ++i) renderer.drawFrame();
        }

        // With no pipeline change, baked command buffers must be replayed, not recorded.
        const std::uint64_t bakes = renderer.bakeCount();
        for (int i = 0; i < 6; ++i) renderer.drawFrame();
        if (renderer.bakeCount() != bakes || (renderer.baking() && bakes < 3) ||
            (!renderer.baking() && bakes != 0))
            throw std::runtime_error("command buffer replay is wrong");

        const std::uint8_t* pixels = renderer.pixels();
        c = center(pixels);
        if (renderer.usingFallback() || (c[0] == c[1] && c[1] == c[2]))
            throw std::runtime_error("hot-swapped triangle is wrong");
        // Second indirect command: the small triangle near the top right.
        const std::uint8_t* small = pixels + (34 * hg::Renderer::Size + 230) * 4;
        if (small[0] == small[1] && small[1] == small[2])
            throw std::runtime_error("second indirect draw is missing");
        if (pixels[0] != 0 || pixels[1] != 0 || pixels[2] < 45 || pixels[2] > 57)
            throw std::runtime_error("background is wrong");

        std::ofstream image("triangle.ppm", std::ios::binary);
        image << "P6\n" << hg::Renderer::Size << ' ' << hg::Renderer::Size << "\n255\n";
        for (unsigned i = 0; i < hg::Renderer::Size * hg::Renderer::Size; ++i)
            image.write(reinterpret_cast<const char*>(pixels + i * 4), 3);
        std::printf("OK: wrote triangle.ppm\n");
        return 0;
    } catch (const hg::NoDeviceError& e) {
        std::fprintf(stderr, "skipped: %s\n", e.what());
        return std::getenv("HG_REQUIRE_GPU") ? 1 : 77;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
