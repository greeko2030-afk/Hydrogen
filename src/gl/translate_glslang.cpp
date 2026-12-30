#include "shader_service.hpp"

#include <SPIRV/GlslangToSpv.h>
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>

namespace hg::gl {

bool translate(unsigned glStage, const std::string& source, std::vector<std::uint32_t>& spirv,
               std::string& log) {
    EShLanguage stage;
    switch (glStage) {
        case 0x8B31: stage = EShLangVertex; break;
        case 0x8B30: stage = EShLangFragment; break;
        case 0x8DD9: stage = EShLangGeometry; break;
        case 0x91B9: stage = EShLangCompute; break;
        default: log = "unsupported or unknown shader stage"; return false;
    }
    static const bool initialized = glslang::InitializeProcess();
    if (!initialized) {
        log = "glslang did not initialize";
        return false;
    }

    glslang::TShader shader(stage);
    const char* text = source.c_str();
    shader.setStrings(&text, 1);
    shader.setEnvInput(glslang::EShSourceGlsl, stage, glslang::EShClientVulkan, 100);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
    shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);
    // Accept OpenGL-style loose uniforms and missing locations and bindings.
    shader.setEnvInputVulkanRulesRelaxed();
    shader.setAutoMapLocations(true);
    shader.setAutoMapBindings(true);
    shader.setGlobalUniformSet(0);
    shader.setGlobalUniformBinding(0);

    const auto messages = static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules);
    if (!shader.parse(GetDefaultResources(), 110, false, messages)) {
        log = shader.getInfoLog();
        return false;
    }
    glslang::TProgram program;
    program.addShader(&shader);
    if (!program.link(messages) || !program.mapIO()) {
        log = program.getInfoLog();
        return false;
    }
    glslang::GlslangToSpv(*program.getIntermediate(stage), spirv);
    if (spirv.empty()) {
        log = "no SPIR-V was produced";
        return false;
    }
    return true;
}

} // namespace hg::gl
