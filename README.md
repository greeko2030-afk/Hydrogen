# Hydrogen

C++20 renderer core with ELSL (Extreme Level Shading Language), on Vulkan.

## Architecture

- `elsl`: ELSL source -> SPIR-V 1.0 (no external dependency)
- `Context` / `Buffer`: device, queue, host-visible memory
- `PipelineCache`: `VkPipelineCache` saved per device and driver in `hg-cache/`
- `PipelineManager`: fallback pipeline, background compile, atomic pointer swap at
  frame start, delayed destruction after the frame fence
- `Recorder`: one command pool per thread per frame slot, one arena per thread
- `Renderer`: offscreen triangle with 2 frames in flight

The driver still compiles SPIR-V to GPU code. The disk cache can shorten that work.

## ELSL

    in vec2 position : 0;          // the number is the location
    void main() { Position = vec4(position, 0.0, 1.0); }

Supported: `float`, `vec2/3/4`, `in`, `out`, locals, `+ - *`, unary minus, constructors,
`//` comments, `Position` (vertex output).
Not yet: uniforms, textures, swizzles, `/`, control flow, user functions.

## Build

CachyOS / Arch:

    sudo pacman -S cmake gcc vulkan-headers vulkan-icd-loader spirv-tools
    cmake -S . -B build && cmake --build build -j && ctest --test-dir build --output-on-failure

(Your GPU's Vulkan driver must be installed too.)

Ubuntu: `sudo apt install cmake g++ libvulkan-dev mesa-vulkan-drivers spirv-tools`

Windows: install the Vulkan SDK and Visual Studio 2022, then

    cmake -S . -B build
    cmake --build build --config Release
    ctest --test-dir build -C Release

Android (library only, no APK): see the `android` job in `.github/workflows/build.yml`.

Run `build/triangle` to render `triangle.ppm`. Set `HG_VALIDATION=1` for validation messages.

## hydrogen_gl (Phase 2, step 1)

Observes six OpenGL calls (`glDrawElements`, `glDrawArrays`, `glBufferData`, `glBindTexture`,
`glShaderSource`, `glViewport`) and forwards all of them to the system driver.
Nothing is translated to Vulkan yet, so there is no speed gain.

Use it with LWJGL 3 by adding a JVM argument (Linux and Windows):

    -Dorg.lwjgl.opengl.libname=/full/path/libhydrogen_gl.so
    -Dorg.lwjgl.opengl.libname=C:\\full\\path\\hydrogen_gl.dll

Do not rename the DLL to `opengl32.dll`: it does not export the full OpenGL/WGL API.
`LD_PRELOAD=/full/path/libhydrogen_gl.so` only affects programs that link OpenGL directly;
LWJGL looks functions up in the library it opens.

Optional: `HG_GL_DUMP_SHADERS=/folder` saves the GLSL the game submits.
Call counts are printed to stderr. Select the OpenGL renderer in the game's video settings.

## Shader translation report (Phase 3, step A)

Rendering stays on OpenGL. Each captured shader is translated to SPIR-V by glslang 15.4.0
on a background thread.

- `hydrogen_shader_report.txt`: totals, one line per shader, and errors (`HG_SHADER_REPORT`)
- `hg-shader-cache/`: `.spv` files, plus `.glsl` sources of failures (`HG_SHADER_CACHE`)

Both default to the game's working directory. This gives no FPS change.
Minecraft 1.8.9 uses LWJGL 2, which this loading method is not expected to hook.

## Not included yet

Window/swapchain, OpenGL/GLES fallback, SIMD culling, Android app packaging.
