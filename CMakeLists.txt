cmake_minimum_required(VERSION 3.16)
project(MicroQuadFpvArena LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(QUAD_PI_BUILD "Enable Raspberry Pi / ARM Cortex-A53 tuning flags" OFF)

add_executable(quad_game
    src/main.cpp
    src/game/game_world.cpp
    src/engine/physics_engine.cpp
    src/engine/control_engine.cpp
    src/engine/comm_engine.cpp
    src/engine/model_loader.cpp
    src/engine/prop_animator.cpp
    src/engine/render_engine.cpp
    src/engine/audio_engine.cpp
    src/engine/ui_engine.cpp
    src/engine/world_streamer.cpp
)

target_include_directories(quad_game PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/r3d/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/r3d/external/raylib/src"
)

target_link_directories(quad_game PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/r3d/build/lib"
)

target_compile_options(quad_game PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wno-missing-field-initializers>
    $<$<AND:$<CONFIG:Release>,$<CXX_COMPILER_ID:GNU,Clang>>:$<IF:$<BOOL:${QUAD_PI_BUILD}>,-O2,-O3>>
)

if(QUAD_PI_BUILD)
    target_compile_definitions(quad_game PRIVATE QUAD_PI_TARGET=1)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
        target_compile_options(quad_game PRIVATE -mcpu=cortex-a53)
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "arm")
        target_compile_options(quad_game PRIVATE -mcpu=cortex-a53 -mfpu=neon-fp-armv8 -mfloat-abi=hard)
    endif()
endif()

target_link_libraries(quad_game PRIVATE
    r3d
    raylib
    assimp
)

if(WIN32)
    target_link_libraries(quad_game PRIVATE ws2_32)
else()
    target_link_libraries(quad_game PRIVATE m pthread dl)
endif()

set_target_properties(quad_game PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/r3d/build/bin"
)
