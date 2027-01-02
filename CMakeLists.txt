cmake_minimum_required(VERSION 3.22)
project(Hydrogen VERSION 1.0.4 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(APPLE)
    message(FATAL_ERROR "Hydrogen supports Windows, Linux and Android only")
endif()

# glslang is downloaded before our warning flags are set. Desktop only.
if(NOT ANDROID)
    include(FetchContent)
    set(BUILD_SHARED_LIBS OFF)
    set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
    set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
    set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
    set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(glslang
        GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git
        GIT_TAG 15.4.0
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(glslang)
endif()

if(MSVC)
    add_compile_options(/W4 /permissive- /utf-8)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_library(hydrogen_elsl STATIC src/elsl/compiler.cpp)
target_include_directories(hydrogen_elsl PUBLIC include)

option(HG_VULKAN "Build the Vulkan backend" ON)
if(HG_VULKAN)
    find_package(Threads REQUIRED)
    add_library(hydrogen_vulkan STATIC
        src/vulkan/baked_commands.cpp
        src/vulkan/bindless.cpp
        src/vulkan/context.cpp
        src/vulkan/pipeline.cpp
        src/vulkan/recorder.cpp
        src/vulkan/renderer.cpp)
    target_include_directories(hydrogen_vulkan PUBLIC include)
    target_link_libraries(hydrogen_vulkan PUBLIC Threads::Threads)
    if(ANDROID)
        # The NDK ships the Vulkan headers and loader (API 24 or newer).
        find_library(HG_VULKAN_LIB vulkan REQUIRED)
        target_link_libraries(hydrogen_vulkan PUBLIC ${HG_VULKAN_LIB})
    else()
        find_package(Vulkan REQUIRED)
        target_link_libraries(hydrogen_vulkan PUBLIC Vulkan::Vulkan)
    endif()
endif()

if(NOT ANDROID)
    # OpenGL interception library. It loads the system driver at run time.
    add_library(hydrogen_gl SHARED
        src/gl/hook.cpp
        src/gl/shader_service.cpp
        src/gl/translate_glslang.cpp)
    find_package(Threads REQUIRED)
    target_link_libraries(hydrogen_gl PRIVATE
        Threads::Threads glslang SPIRV glslang-default-resource-limits)
    set_target_properties(hydrogen_gl PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    if(WIN32)
        target_sources(hydrogen_gl PRIVATE src/gl/hydrogen_gl.def)
    else()
        target_sources(hydrogen_gl PRIVATE src/gl/zink.cpp)
        target_link_libraries(hydrogen_gl PRIVATE ${CMAKE_DL_LIBS})
        target_link_options(hydrogen_gl PRIVATE -Wl,-Bsymbolic-functions -static-libstdc++ -static-libgcc
            -Wl,--exclude-libs,ALL -Wl,-z,nodelete)
    endif()

    add_executable(elslc tools/elslc.cpp)
    target_link_libraries(elslc PRIVATE hydrogen_elsl)

    enable_testing()
    add_executable(elsl_test tests/elsl_test.cpp)
    target_link_libraries(elsl_test PRIVATE hydrogen_elsl)
    add_test(NAME elsl COMMAND elsl_test)

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_library(fake_gl SHARED tests/fake_gl.cpp)
        add_executable(gl_hook_test tests/gl_hook_test.cpp)
        target_link_libraries(gl_hook_test PRIVATE ${CMAKE_DL_LIBS})
        add_test(NAME gl_hook
            COMMAND gl_hook_test $<TARGET_FILE:hydrogen_gl> $<TARGET_FILE:fake_gl>)
    endif()

    # Validate real compiler output when spirv-val is available.
    find_program(SPIRV_VAL spirv-val HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin")
    if(SPIRV_VAL)
        foreach(shader triangle.vert triangle.frag fallback.frag)
            string(REGEX REPLACE ".*\\." "" stage ${shader})
            add_test(NAME compile_${shader}
                COMMAND elslc ${stage} ${CMAKE_SOURCE_DIR}/shaders/${shader}.elsl ${shader}.spv)
            add_test(NAME validate_${shader}
                COMMAND ${SPIRV_VAL} --target-env vulkan1.0 ${shader}.spv)
            set_tests_properties(compile_${shader} PROPERTIES FIXTURES_SETUP spv_${shader})
            set_tests_properties(validate_${shader} PROPERTIES FIXTURES_REQUIRED spv_${shader})
        endforeach()
    endif()

    if(HG_VULKAN)
        add_executable(triangle samples/triangle.cpp)
        target_link_libraries(triangle PRIVATE hydrogen_elsl hydrogen_vulkan)
        target_compile_definitions(triangle PRIVATE HG_SHADER_DIR="${CMAKE_SOURCE_DIR}/shaders")
        add_test(NAME render COMMAND triangle)
        add_test(NAME render_rerecord COMMAND triangle)
        set_tests_properties(render_rerecord PROPERTIES ENVIRONMENT "HG_DISABLE_BAKING=1"
            LABELS gpu SKIP_RETURN_CODE 77 TIMEOUT 120)
        add_executable(hg_probe tools/hg_probe.cpp)
        target_link_libraries(hg_probe PRIVATE hydrogen_vulkan)
        add_executable(bindless_test tests/bindless_test.cpp)
        target_link_libraries(bindless_test PRIVATE hydrogen_vulkan)
        add_test(NAME bindless COMMAND bindless_test)
        add_test(NAME bindless_fallback COMMAND bindless_test)
        set_tests_properties(bindless_fallback PROPERTIES ENVIRONMENT "HG_DISABLE_BINDLESS=1")
        set_tests_properties(render bindless bindless_fallback
            PROPERTIES LABELS gpu SKIP_RETURN_CODE 77 TIMEOUT 120)
    endif()
endif()

if(ANDROID AND HG_VULKAN)
    # ELSL and the Vulkan backend as one shared library. It does not hook Minecraft.
    add_library(hydrogen SHARED src/android/hydrogen_android.cpp)
    target_link_libraries(hydrogen PRIVATE
        -Wl,--whole-archive hydrogen_elsl hydrogen_vulkan -Wl,--no-whole-archive)
endif()
