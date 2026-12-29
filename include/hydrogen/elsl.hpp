#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace hg::elsl {

enum class Stage { Vertex, Fragment };

struct Result {
    std::vector<std::uint32_t> spirv;
    std::string error;
    [[nodiscard]] bool ok() const { return error.empty(); }
};

// Compiles one ELSL stage to SPIR-V 1.0.
[[nodiscard]] Result compile(std::string_view source, Stage stage);

} // namespace hg::elsl
