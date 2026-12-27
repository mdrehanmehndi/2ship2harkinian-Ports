cmake_minimum_required(VERSION 3.22)
project(mm_overhaul LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)

set(ABI_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../libultraship/include/overhaul")

add_library(mm_overhaul SHARED
    src/plugin_main.cpp
    src/collision_injector.cpp
    src/asset_loaders.cpp
    src/renderer.cpp
)

target_include_directories(mm_overhaul PRIVATE
    "${ABI_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party"
)

target_compile_options(mm_overhaul PRIVATE
    -Wall -Wextra -Wno-unused-function -fvisibility=hidden -fno-rtti -fno-exceptions
)

if(ANDROID)
    target_link_libraries(mm_overhaul PRIVATE
        log
        EGL
        GLESv3
    )
    target_link_options(mm_overhaul PRIVATE
        -Wl,--exclude-libs,ALL
    )
endif()
