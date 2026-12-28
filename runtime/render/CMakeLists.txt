# PES6PORT — motor gráfico propio (primer hito 3D, docs/89-motor-3d.md).
# Objetivo independiente del GE y del juego recompilado: solo P6M/P6PAK + Vulkan 1.1.
cmake_minimum_required(VERSION 3.16)
project(pes6_render C)
find_package(Threads REQUIRED)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(PES6_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(COMMON "${PES6_ROOT}/runtime/common")

find_program(GLSLC glslc)
if(GLSLC)
    set(SPV_COMPILE "${GLSLC}" -O)
else()
    find_program(GLSLANG_VALIDATOR glslangValidator)
    if(NOT GLSLANG_VALIDATOR)
        message(FATAL_ERROR "render: neither glslc nor glslangValidator found")
    endif()
    set(SPV_COMPILE "${GLSLANG_VALIDATOR}" -V)
endif()
set(SPV_DIR "${CMAKE_CURRENT_BINARY_DIR}/spv")
file(MAKE_DIRECTORY "${SPV_DIR}")
add_custom_command(OUTPUT "${SPV_DIR}/render_spv.h"
    COMMAND ${SPV_COMPILE} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/mesh.vert" -o "${SPV_DIR}/mesh.vert.spv"
    COMMAND ${SPV_COMPILE} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/mesh.frag" -o "${SPV_DIR}/mesh.frag.spv"
    COMMAND ${SPV_COMPILE} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/quad.vert" -o "${SPV_DIR}/quad.vert.spv"
    COMMAND ${SPV_COMPILE} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/quad.frag" -o "${SPV_DIR}/quad.frag.spv"
    COMMAND ${SPV_COMPILE} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/overlay.vert" -o "${SPV_DIR}/overlay.vert.spv"
    COMMAND ${SPV_COMPILE} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/overlay.frag" -o "${SPV_DIR}/overlay.frag.spv"
    COMMAND ${SPV_COMPILE} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/p2d.vert" -o "${SPV_DIR}/p2d.vert.spv"
    COMMAND ${SPV_COMPILE} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/p2d.frag" -o "${SPV_DIR}/p2d.frag.spv"
    COMMAND python3 "${PES6_ROOT}/tools/spv2c_pairs.py" --out "${SPV_DIR}/render_spv.h"
            render_mesh_vert_spv=${SPV_DIR}/mesh.vert.spv
            render_mesh_frag_spv=${SPV_DIR}/mesh.frag.spv
            render_quad_vert_spv=${SPV_DIR}/quad.vert.spv
            render_quad_frag_spv=${SPV_DIR}/quad.frag.spv
            render_overlay_vert_spv=${SPV_DIR}/overlay.vert.spv
            render_overlay_frag_spv=${SPV_DIR}/overlay.frag.spv
            render_p2d_vert_spv=${SPV_DIR}/p2d.vert.spv
            render_p2d_frag_spv=${SPV_DIR}/p2d.frag.spv
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/mesh.vert" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/mesh.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/quad.vert" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/quad.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/overlay.vert" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/overlay.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/p2d.vert" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/p2d.frag"
            "${PES6_ROOT}/tools/spv2c_pairs.py"
    COMMENT "render shaders -> SPIR-V")
add_custom_target(render_shaders DEPENDS "${SPV_DIR}/render_spv.h")

add_executable(render_test
    "${PES6_ROOT}/tools/render_test/main.c"
    render.c
    asset.c
    "${COMMON}/p6m.c"
)
add_dependencies(render_test render_shaders)
target_include_directories(render_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${SPV_DIR}" "${COMMON}")
target_compile_options(render_test PRIVATE -O2 -Wall -Wextra)
target_link_libraries(render_test PRIVATE dl m z)

add_executable(render_scene_test
    "${PES6_ROOT}/tools/render_test/scene_test.c"
    render.c
    asset.c
    "${COMMON}/p6m.c"
)
add_dependencies(render_scene_test render_shaders)
target_include_directories(render_scene_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${SPV_DIR}" "${COMMON}")
target_compile_options(render_scene_test PRIVATE -O2 -Wall -Wextra)
target_link_libraries(render_scene_test PRIVATE dl m z)

add_executable(game_bridge_test
    "${PES6_ROOT}/tools/render_test/game_bridge_test.c"
    render.c
    asset.c
    "${COMMON}/p6m.c"
    "${COMMON}/assets.c"
    "${COMMON}/p6mesh.c"
    "${COMMON}/ps2vis.c"
    "${COMMON}/mesh.c"
    "${COMMON}/playerlist.c"
    "${COMMON}/confdir.c"
    "${COMMON}/inner.c"
    "${COMMON}/p6mcloth.c"
    "${COMMON}/render_bridge.c"
    "${PES6_ROOT}/third_party/psprecomp/src/mem.c"
)
add_dependencies(game_bridge_test render_shaders)
target_include_directories(game_bridge_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${SPV_DIR}" "${COMMON}"
    "${PES6_ROOT}/third_party/psprecomp/include")
target_compile_options(game_bridge_test PRIVATE -O2 -Wall -Wextra)
target_link_libraries(game_bridge_test PRIVATE dl m z Threads::Threads)
