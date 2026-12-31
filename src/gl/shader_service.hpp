#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace hg::gl {

// Implemented with glslang in translate_glslang.cpp.
bool translate(unsigned glStage, const std::string& source, std::vector<std::uint32_t>& spirv,
               std::string& log);

// Queues a shader for the background thread. Never blocks on compilation.
void submit(unsigned shaderId, unsigned glStage, std::string source);

// Records the GL_RENDERER string in the report.
void setRenderer(const char* name);

// Blocks until the queue is empty. Used by tests.
void flush();

} // namespace hg::gl
