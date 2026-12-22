cmake_minimum_required(VERSION 3.21)

# Use Debug mode if no build type is specified
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

project(imgui-webgpu-sdl3-wasm-vscodium-cpp LANGUAGES CXX)

# Use C++20
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Paths to your libraries
set(SDL3_PATH  "C:/libs/sdl3-3.5.2-wasm")
set(IMGUI_PATH "C:/libs/imgui-1.93.1")

# OFF = normal mode (app.js + app.wasm for web hosting)
# ON  = single-file mode (app.js only, works offline via file:// double-click)
set(WASM_SINGLE_FILE ON)

# Find SDL3 inside the specified folder
find_package(SDL3 REQUIRED CONFIG
    PATHS "${SDL3_PATH}/lib/cmake/SDL3"
    NO_DEFAULT_PATH
    NO_CMAKE_FIND_ROOT_PATH
)

# Static Dear ImGui library (SDL3 + WebGPU Dawn/emdawnwebgpu backends)
add_library(imgui STATIC
    "${IMGUI_PATH}/imgui.cpp"
    "${IMGUI_PATH}/imgui_demo.cpp"
    "${IMGUI_PATH}/imgui_draw.cpp"
    "${IMGUI_PATH}/imgui_tables.cpp"
    "${IMGUI_PATH}/imgui_widgets.cpp"
    "${IMGUI_PATH}/backends/imgui_impl_sdl3.cpp"
    "${IMGUI_PATH}/backends/imgui_impl_wgpu.cpp"
)

target_include_directories(imgui SYSTEM PUBLIC
    "${IMGUI_PATH}"
    "${IMGUI_PATH}/backends"
)

# Expose cached emdawnwebgpu headers so clangd resolves <webgpu/webgpu.h>
set(EMDAWNWEBGPU_INCLUDE_DIR
    "${EMSCRIPTEN_ROOT_PATH}/cache/ports/emdawnwebgpu/emdawnwebgpu_pkg/webgpu/include"
)
if(EXISTS "${EMDAWNWEBGPU_INCLUDE_DIR}")
    target_include_directories(imgui SYSTEM PUBLIC "${EMDAWNWEBGPU_INCLUDE_DIR}")
endif()

# Select the Dawn/emdawnwebgpu API variant in imgui_impl_wgpu
target_compile_definitions(imgui PUBLIC
    IMGUI_IMPL_WEBGPU_BACKEND_DAWN
)

# Propagate emdawnwebgpu compile flag to imgui and targets linking against it
target_compile_options(imgui PUBLIC
    --use-port=emdawnwebgpu
)

target_link_libraries(imgui PUBLIC
    SDL3::SDL3-static
)

# Create the executable from src/main.cpp
add_executable(app src/main.cpp)
set_target_properties(app PROPERTIES SUFFIX ".js")

target_link_libraries(app PRIVATE
    imgui
    SDL3::SDL3-static
)

# Enable emdawnwebgpu JS glue and dynamic heap growth in Emscripten
target_link_options(app PRIVATE
    --use-port=emdawnwebgpu
    -sALLOW_MEMORY_GROWTH=1
)

# Optimize size in Release mode
if(NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
    target_compile_options(app PRIVATE -Os)
    target_link_options(app PRIVATE -Os)
endif()

# Copy build output to public/js/
if(WASM_SINGLE_FILE)
    target_link_options(app PRIVATE -sSINGLE_FILE=1)

    add_custom_command(TARGET app POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_SOURCE_DIR}/public/js"
        COMMAND ${CMAKE_COMMAND} -E rm -f "${CMAKE_CURRENT_SOURCE_DIR}/public/js/app.wasm"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE_DIR:app>/app.js"
            "${CMAKE_CURRENT_SOURCE_DIR}/public/js/"
    )
else()
    add_custom_command(TARGET app POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_SOURCE_DIR}/public/js"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE_DIR:app>/app.js"
            "$<TARGET_FILE_DIR:app>/app.wasm"
            "${CMAKE_CURRENT_SOURCE_DIR}/public/js/"
    )
endif()