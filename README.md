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

## Not included yet

Window/swapchain, OpenGL/GLES fallback, SIMD culling, Android app packaging.
