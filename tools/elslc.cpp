#include "hydrogen/elsl.hpp"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

int main(int argc, char** argv) {
    const std::string stage = argc == 4 ? argv[1] : "";
    if (stage != "vert" && stage != "frag") {
        std::fprintf(stderr, "usage: elslc vert|frag input.elsl output.spv\n");
        return 2;
    }
    std::ifstream in(argv[2], std::ios::binary);
    if (!in) {
        std::fprintf(stderr, "cannot open %s\n", argv[2]);
        return 1;
    }
    const std::string source{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    const auto result = hg::elsl::compile(
        source, stage == "vert" ? hg::elsl::Stage::Vertex : hg::elsl::Stage::Fragment);
    if (!result.ok()) {
        std::fprintf(stderr, "%s: %s\n", argv[2], result.error.c_str());
        return 1;
    }
    std::ofstream out(argv[3], std::ios::binary);
    out.write(reinterpret_cast<const char*>(result.spirv.data()),
              static_cast<std::streamsize>(result.spirv.size() * 4));
    out.close();
    return out ? 0 : 1;
}
