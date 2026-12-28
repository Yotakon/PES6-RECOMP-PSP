# PES6PORT — Android native library (libpes6.so) for a NativeActivity.
# Configure with the NDK toolchain; tools/android_build.sh does it all:
#   cmake -S runtime/android -B runtime/android/build \
#         -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
#         -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26
cmake_minimum_required(VERSION 3.16)
project(pes6port_android C CXX)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(PES6_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(PSPRECOMP "${PES6_ROOT}/third_party/psprecomp")
set(GEN       "${PES6_ROOT}/build/gen")
set(GEN_OVL   "${PES6_ROOT}/build/gen_ovl")
set(COMMON    "${PES6_ROOT}/runtime/common")
# The NDK's copy when there is an NDK; the vendored AOSP one (Apache-2.0, third_party) otherwise
# (Termux builds without an NDK).
if(EXISTS "${PES6_ROOT}/third_party/android_native_app_glue/android_native_app_glue.c")
    set(GLUE "${PES6_ROOT}/third_party/android_native_app_glue")
else()
    set(GLUE "${ANDROID_NDK}/sources/android/native_app_glue")
endif()

if(NOT EXISTS "${GEN}/pes6_funcs.c" OR NOT EXISTS "${GEN_OVL}/overlays_registry.c")
    message(FATAL_ERROR "generate the recompiled sources first (see AGENTS.md, quick commands)")
endif()
file(GLOB OVL_SOURCES CONFIGURE_DEPENDS "${GEN_OVL}/ovl_*_funcs_part*.c")

# Same flags as the desktop host: the generated code is compiled unoptimised
# (it is ~150 MB of C) but with sibling calls, which its tail transfers need.
# PES6_GEN_OPT: optimisation of the generated code. -O1 halves the CPU time
# of -O0 with identical frames (docs/18) and builds in ~3 min; -fwrapv and
# -fno-strict-aliasing keep the compiler from exploiting UB that the MIPS
# semantics do not have.
set(PES6_GEN_OPT "-O2" CACHE STRING "optimisation level of the generated code")
add_compile_options(-w ${PES6_GEN_OPT} -foptimize-sibling-calls -fwrapv -fno-strict-aliasing)
# PSP_MEM_FAST (docs/18 §6, docs/32): guest memory as one host reservation, accessors inlined
# into the generated code (mask and add, no call). On the desktop since iteration 35.
add_compile_definitions(PSP_MEM_FAST)

set(CMAKE_POSITION_INDEPENDENT_CODE ON)
# Everything except main.c and ge.c (the two that depend on the graphics engine) is compiled once
# into pes6_core and linked into both engine libraries (libpes6_gl.so, libpes6_vk.so).
add_library(pes6_core OBJECT
    "${PES6_ROOT}/runtime/desktop/overlays.c"
    "${PES6_ROOT}/runtime/desktop/input.c"
    "${PES6_ROOT}/runtime/desktop/bot.c"
    "${PES6_ROOT}/runtime/desktop/rbprobe.c"
    "${COMMON}/mpeg.c" "${COMMON}/atrac.c" "${COMMON}/h264.c"
    "${COMMON}/version.c" "${COMMON}/afs_mods.c" "${COMMON}/logos.c" "${COMMON}/patch.c" "${COMMON}/pcof.c" "${COMMON}/launcher.c" "${COMMON}/pcface.c" "${COMMON}/pcball.c" "${COMMON}/pes2021face.c" "${COMMON}/pes2021_fmdl.c" "${COMMON}/pes2021_ftex.c" "${COMMON}/assetconv.c" "${COMMON}/assets.c" "${COMMON}/p6mesh.c" "${COMMON}/p6m_view.c" "${COMMON}/p6m_import.c" "${COMMON}/p6mbody.c" "${COMMON}/p6mcloth.c" "${COMMON}/ps2shadows.c" "${COMMON}/p6m.c"
    "${COMMON}/at3.c" "${COMMON}/audio.c" "${COMMON}/comm/voice.c" "${COMMON}/comm/bank.c" "${COMMON}/comm/adx.c" "${COMMON}/comm/director.c" "${COMMON}/comm/game.c" "${COMMON}/comm/ps2tree.c" "${COMMON}/comm/roots_r1.c" "${COMMON}/comm/roots_r2.c" "${COMMON}/comm/roots_r3.c" "${COMMON}/comm/roots_r4.c" "${COMMON}/comm/roots_r5.c" "${COMMON}/comm/matchlog.c" "${COMMON}/widescreen.c" "${COMMON}/net.c" "${COMMON}/online.c" "${COMMON}/osk.c" "${COMMON}/confdir.c" "${COMMON}/settings.c" "${COMMON}/lang.c"
    "${COMMON}/tuning.c" "${COMMON}/rules.c" "${COMMON}/referee.c" "${COMMON}/flow.c" "${COMMON}/faces.c" "${COMMON}/kits.c" "${COMMON}/png.c" "${COMMON}/kserv.c" "${COMMON}/iso_eboot.c" "${COMMON}/inner.c" "${COMMON}/balls.c" "${COMMON}/boots.c" "${COMMON}/boots_import.c" "${COMMON}/stadiums.c" "${COMMON}/weather.c" "${COMMON}/balltex.c" "${COMMON}/ball3d.c" "${COMMON}/minikit.c" "${COMMON}/playerlist.c" "${COMMON}/crash.c"
    "${COMMON}/ml_dev.c" "${COMMON}/ml_dev_game.c" "${COMMON}/savemenu.c" "${COMMON}/ml_drawer.c" "${COMMON}/ml_drawer_game.c"
    # the EBOOT of the player's ISO decrypted on the phone (docs/35): pspdecrypt, GPL-3
    "${PES6_ROOT}/third_party/pspdecrypt/PrxDecrypter.cpp" "${PES6_ROOT}/third_party/pspdecrypt/pspdecrypt_shim.cpp"
    "${PES6_ROOT}/third_party/pspdecrypt/libkirk/kirk_engine.c" "${PES6_ROOT}/third_party/pspdecrypt/libkirk/AES.c"
    "${PES6_ROOT}/third_party/pspdecrypt/libkirk/SHA1.c" "${PES6_ROOT}/third_party/pspdecrypt/libkirk/bn.c"
    "${PES6_ROOT}/third_party/pspdecrypt/libkirk/ec.c"
    "${GLUE}/android_native_app_glue.c"
    "${GEN}/pes6_funcs.c" "${GEN}/pes6_imports.c" "${GEN_OVL}/overlays_registry.c"
    ${OVL_SOURCES}
    # The toolkit runtime, compiled in directly (its own CMake also builds
    # host tools and tests, which make no sense for the device).
    "${PSPRECOMP}/src/cpu.c" "${PSPRECOMP}/src/mem.c" "${PSPRECOMP}/src/dispatch.c"
    "${PSPRECOMP}/src/ctors.c" "${PSPRECOMP}/src/render.c" "${PSPRECOMP}/src/vfpu.c"
    "${PSPRECOMP}/src/hle/hle.c" "${PSPRECOMP}/src/hle/sysmem.c" "${PSPRECOMP}/src/hle/threadman.c"
    "${PSPRECOMP}/src/hle/display.c" "${PSPRECOMP}/src/hle/ge.c" "${PSPRECOMP}/src/hle/sascore.c"
    "${PSPRECOMP}/src/hle/iofilemgr.c" "${PSPRECOMP}/src/hle/misc.c"
)
target_include_directories(pes6_core PRIVATE "${GEN}" "${GEN_OVL}" "${PSPRECOMP}/include" "${COMMON}"
    "${PES6_ROOT}/runtime/desktop" "${GLUE}")
target_compile_definitions(pes6_core PRIVATE PES6_HAVE_GL=1)

# The EBOOT this build was recompiled from (tools/android_build.sh, from build/EBOOT.elf): a
# decrypted ISO must give exactly it (iso_eboot.c). 0 = no check.
set(PES6_EBOOT_SIZE "0" CACHE STRING "size of build/EBOOT.elf")
set(PES6_EBOOT_FNV "0" CACHE STRING "FNV-1a 64 of build/EBOOT.elf (0x...ull)")
set_source_files_properties("${COMMON}/iso_eboot.c" PROPERTIES COMPILE_DEFINITIONS
    "PES6_EBOOT_SIZE=${PES6_EBOOT_SIZE};PES6_EBOOT_FNV=${PES6_EBOOT_FNV}")
set_source_files_properties("${PES6_ROOT}/third_party/pspdecrypt/PrxDecrypter.cpp"
    "${PES6_ROOT}/third_party/pspdecrypt/pspdecrypt_shim.cpp" PROPERTIES COMPILE_OPTIONS "-std=c++17;-O2")

# The product (runtime/common/product.h): empty since 7/11 (docs/38), the original plus every patch;
# a mods/<id> here makes the app play only that one (the old "only the Chilean patch", docs/29).
set(PES6_PRODUCT_VERSION "" CACHE STRING "mods/<id> the app plays alone; empty for every patch")
# Only the files that read it: the generated code does not recompile when it changes.
set_source_files_properties(main.c "${COMMON}/version.c" "${COMMON}/launcher.c"
    PROPERTIES COMPILE_DEFINITIONS "PES6_PRODUCT_VERSION=\"${PES6_PRODUCT_VERSION}\"")
# The online lobby server built in (docs/41): host:port, empty for none (PES6_LOBBY at run time overrides it).
set(PES6_LOBBY_SERVER "" CACHE STRING "online lobby server host:port")
set_property(SOURCE "${COMMON}/online.c" APPEND PROPERTY COMPILE_DEFINITIONS "PES6_LOBBY_SERVER=\"${PES6_LOBBY_SERVER}\"")

# Movie and music decoding: the static FFmpeg built by tools/android_ffmpeg.sh.
# Without it the intro is black and there is no music.
set(FFMPEG "${PES6_ROOT}/vendor/ffmpeg-android")
set(PES6_FFMPEG_LIBS "")
if(EXISTS "${FFMPEG}/lib/libavcodec.a")
    target_include_directories(pes6_core PRIVATE "${FFMPEG}/include")
    target_compile_definitions(pes6_core PRIVATE PES6_HAVE_FFMPEG=1)
    set(PES6_FFMPEG_LIBS "${FFMPEG}/lib/libavcodec.a" "${FFMPEG}/lib/libswscale.a" "${FFMPEG}/lib/libavutil.a")
    message(STATUS "pes6: FFmpeg found, movie and music decoding enabled")
else()
    message(STATUS "pes6: no vendor/ffmpeg-android (run tools/android_ffmpeg.sh): no movie, no music")
endif()
# The hand-written runtime is what runs per pixel and per instruction helper.
set_source_files_properties(
    "${COMMON}/ge.c" "${COMMON}/audio.c" "${PSPRECOMP}/src/vfpu.c" "${PSPRECOMP}/src/mem.c"
    "${PSPRECOMP}/src/dispatch.c" "${PSPRECOMP}/src/hle/sascore.c"
    PROPERTIES COMPILE_OPTIONS "-O2;-g")   # -g: line numbers for simpleperf; stripped from the APK
# P6VK (motor 3D propio, docs/89/docs/92): shaders de runtime/render, compilados una vez.
set(RENDER_SPV_DIR "${CMAKE_CURRENT_BINARY_DIR}/render_spv")
file(MAKE_DIRECTORY "${RENDER_SPV_DIR}")
file(GLOB _PES6_GLSLC_DIRS LIST_DIRECTORIES true "${ANDROID_NDK}/shader-tools/*")
find_program(PES6_RENDER_GLSLC glslc HINTS ${_PES6_GLSLC_DIRS})
if(PES6_RENDER_GLSLC)
    set(PES6_RENDER_SPV_COMPILE "${PES6_RENDER_GLSLC}" -O)
else()
    find_program(PES6_RENDER_GLSLANG glslangValidator)
    if(NOT PES6_RENDER_GLSLANG)
        message(FATAL_ERROR "P6VK: neither glslc nor glslangValidator found")
    endif()
    set(PES6_RENDER_SPV_COMPILE "${PES6_RENDER_GLSLANG}" -V)
endif()
add_custom_command(OUTPUT "${RENDER_SPV_DIR}/render_spv.h"
    COMMAND ${PES6_RENDER_SPV_COMPILE} "${PES6_ROOT}/runtime/render/shaders/mesh.vert" -o "${RENDER_SPV_DIR}/mesh.vert.spv"
    COMMAND ${PES6_RENDER_SPV_COMPILE} "${PES6_ROOT}/runtime/render/shaders/mesh.frag" -o "${RENDER_SPV_DIR}/mesh.frag.spv"
    COMMAND ${PES6_RENDER_SPV_COMPILE} "${PES6_ROOT}/runtime/render/shaders/quad.vert" -o "${RENDER_SPV_DIR}/quad.vert.spv"
    COMMAND ${PES6_RENDER_SPV_COMPILE} "${PES6_ROOT}/runtime/render/shaders/quad.frag" -o "${RENDER_SPV_DIR}/quad.frag.spv"
    COMMAND ${PES6_RENDER_SPV_COMPILE} "${PES6_ROOT}/runtime/render/shaders/overlay.vert" -o "${RENDER_SPV_DIR}/overlay.vert.spv"
    COMMAND ${PES6_RENDER_SPV_COMPILE} "${PES6_ROOT}/runtime/render/shaders/overlay.frag" -o "${RENDER_SPV_DIR}/overlay.frag.spv"
    COMMAND ${PES6_RENDER_SPV_COMPILE} "${PES6_ROOT}/runtime/render/shaders/p2d.vert" -o "${RENDER_SPV_DIR}/p2d.vert.spv"
    COMMAND ${PES6_RENDER_SPV_COMPILE} "${PES6_ROOT}/runtime/render/shaders/p2d.frag" -o "${RENDER_SPV_DIR}/p2d.frag.spv"
    COMMAND python3 "${PES6_ROOT}/tools/spv2c_pairs.py" --out "${RENDER_SPV_DIR}/render_spv.h"
            render_mesh_vert_spv=${RENDER_SPV_DIR}/mesh.vert.spv
            render_mesh_frag_spv=${RENDER_SPV_DIR}/mesh.frag.spv
            render_quad_vert_spv=${RENDER_SPV_DIR}/quad.vert.spv
            render_quad_frag_spv=${RENDER_SPV_DIR}/quad.frag.spv
            render_overlay_vert_spv=${RENDER_SPV_DIR}/overlay.vert.spv
            render_overlay_frag_spv=${RENDER_SPV_DIR}/overlay.frag.spv
            render_p2d_vert_spv=${RENDER_SPV_DIR}/p2d.vert.spv
            render_p2d_frag_spv=${RENDER_SPV_DIR}/p2d.frag.spv
    DEPENDS "${PES6_ROOT}/runtime/render/shaders/mesh.vert" "${PES6_ROOT}/runtime/render/shaders/mesh.frag"
            "${PES6_ROOT}/runtime/render/shaders/quad.vert" "${PES6_ROOT}/runtime/render/shaders/quad.frag"
            "${PES6_ROOT}/runtime/render/shaders/overlay.vert" "${PES6_ROOT}/runtime/render/shaders/overlay.frag" "${PES6_ROOT}/runtime/render/shaders/p2d.vert" "${PES6_ROOT}/runtime/render/shaders/p2d.frag"
            "${PES6_ROOT}/tools/spv2c_pairs.py"
    COMMENT "P6VK shaders -> SPIR-V")
add_custom_target(render_shaders DEPENDS "${RENDER_SPV_DIR}/render_spv.h")

# The two engine libraries (docs/43-vulkan.md): the same game, ge.c with
# ge_gl.c (OpenGL ES) or with ge_vk.c (Vulkan, shaders compiled by the NDK's glslc into a header,
# tools/spv2c.py). libpes6.so (loader.c) chooses between them when the app starts.
option(PES6_VULKAN "also build the Vulkan engine (libpes6_vk.so)" OFF)
function(pes6_engine name vulkan)
    add_library(${name} SHARED main.c "${COMMON}/ge.c" "${COMMON}/dbgmem.c" "${COMMON}/mesh.c" "${COMMON}/ps2vis.c"
        "${COMMON}/render_bridge.c" "${COMMON}/p6vk3d.c" "${COMMON}/p6vk2d.c"
        "${PES6_ROOT}/runtime/render/render.c" "${PES6_ROOT}/runtime/render/asset.c"
        $<TARGET_OBJECTS:pes6_core>)
    add_dependencies(${name} render_shaders)
    target_include_directories(${name} PRIVATE "${GEN}" "${GEN_OVL}" "${PSPRECOMP}/include" "${COMMON}"
        "${PES6_ROOT}/runtime/desktop" "${GLUE}" "${PES6_ROOT}/runtime/render" "${RENDER_SPV_DIR}")
    target_compile_definitions(${name} PRIVATE PES6_HAVE_GL=1)
    if(PES6_FFMPEG_LIBS)
        target_include_directories(${name} PRIVATE "${FFMPEG}/include")
        target_compile_definitions(${name} PRIVATE PES6_HAVE_FFMPEG=1)
        target_link_libraries(${name} PRIVATE ${PES6_FFMPEG_LIBS})
        # FFmpeg's AArch64 assembly refers to its own tables non-PIC; binding the
        # library's symbols to itself lets it link into a shared object.
        target_link_options(${name} PRIVATE -Wl,-Bsymbolic)
    endif()
    if(vulkan)
        file(GLOB GLSLC_DIRS LIST_DIRECTORIES true "${ANDROID_NDK}/shader-tools/*")
        find_program(GLSLC glslc HINTS ${GLSLC_DIRS})
        if(GLSLC)
            set(SPV_COMPILE "${GLSLC}" -O)
        else()
            # Termux has no NDK glslc: the glslang package does the same (-V = Vulkan SPIR-V).
            find_program(GLSLANG_VALIDATOR glslangValidator)
            if(NOT GLSLANG_VALIDATOR)
                message(FATAL_ERROR "PES6_VULKAN: neither glslc (NDK shader-tools) nor glslangValidator found")
            endif()
            set(SPV_COMPILE "${GLSLANG_VALIDATOR}" -V)
        endif()
        set(SPV_DIR "${CMAKE_CURRENT_BINARY_DIR}/spv")
        file(MAKE_DIRECTORY "${SPV_DIR}")
        add_custom_command(OUTPUT "${SPV_DIR}/ge_vk_spv.h"
            COMMAND ${SPV_COMPILE} "${COMMON}/shaders/ge.vert" -o "${SPV_DIR}/ge.vert.spv"
            COMMAND ${SPV_COMPILE} "${COMMON}/shaders/ge.frag" -o "${SPV_DIR}/ge.frag.spv"
            COMMAND ${SPV_COMPILE} "${COMMON}/shaders/ov.vert" -o "${SPV_DIR}/ov.vert.spv"
            COMMAND ${SPV_COMPILE} "${COMMON}/shaders/ov.frag" -o "${SPV_DIR}/ov.frag.spv"
            COMMAND ${SPV_COMPILE} "${COMMON}/shaders/cloth.comp" -o "${SPV_DIR}/cloth.comp.spv"
            COMMAND python3 "${PES6_ROOT}/tools/spv2c.py" "${SPV_DIR}/ge.vert.spv" "${SPV_DIR}/ge.frag.spv"
                    "${SPV_DIR}/ov.vert.spv" "${SPV_DIR}/ov.frag.spv" "${SPV_DIR}/cloth.comp.spv"
                    "${SPV_DIR}/ge_vk_spv.h"
            DEPENDS "${COMMON}/shaders/ge.vert" "${COMMON}/shaders/ge.frag" "${COMMON}/shaders/ov.vert" "${COMMON}/shaders/ov.frag"
                    "${COMMON}/shaders/cloth.comp" "${PES6_ROOT}/tools/spv2c.py"
            COMMENT "GE shaders -> SPIR-V")
        add_custom_target(ge_shaders DEPENDS "${SPV_DIR}/ge_vk_spv.h")
        add_dependencies(${name} ge_shaders)
        target_include_directories(${name} PRIVATE "${SPV_DIR}")
        target_compile_definitions(${name} PRIVATE PES6_USE_VK=1)
        target_link_libraries(${name} PRIVATE dl)
    endif()
    target_link_libraries(${name} PRIVATE android log EGL GLESv3 aaudio m z dl)
    # NativeActivity looks this symbol up (through loader.c); nothing in the library references it.
    target_link_options(${name} PRIVATE -u ANativeActivity_onCreate)
endfunction()
pes6_engine(pes6_gl OFF)
if(PES6_VULKAN)
    pes6_engine(pes6_vk ON)
    message(STATUS "pes6: Vulkan engine too (libpes6_vk.so)")
endif()
# libpes6.so: what the manifest names; only chooses the engine.
add_library(pes6 SHARED loader.c)
target_link_libraries(pes6 PRIVATE android log dl)
add_dependencies(pes6 pes6_gl)
if(PES6_VULKAN)
    add_dependencies(pes6 pes6_vk)
endif()
