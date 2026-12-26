# gtav - ReXGlue Recompiled Project
#
# SDK boilerplate lives in generated/rexglue.cmake.

cmake_minimum_required(VERSION 3.25)
project(gtav LANGUAGES CXX)

# Build id for bug reports: the source commit (git describe), or "unknown" outside a git checkout.
execute_process(COMMAND git describe --always --dirty --tags
                WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..
                OUTPUT_VARIABLE GTAV_BUILD_ID OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT GTAV_BUILD_ID)
    set(GTAV_BUILD_ID "unknown")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# GTAV_GAME_DLL: the release layout. The exe holds no recompiled game code; it loads gtav_game.dll,
# which the player's installer generates from their own discs and builds with the bundled clang
# (fs/gtav_pch.h). The exe then needs no generated sources at all.
option(GTAV_GAME_DLL "Build gtav_fast.exe against a separately built gtav_game.dll" OFF)

# iOS: the SDK installs runtime libraries only; the codegen tool is the Mac's (it only runs when
# the generated code is out of date, which a phone build never regenerates).
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(GTAV_IOS TRUE)
    find_package(rexglue 0.10.0 REQUIRED CONFIG)
    if(NOT TARGET rex::rexglue)
        set(GTAV_HOST_REXGLUE "${CMAKE_CURRENT_SOURCE_DIR}/../rexglue-sdk/out/install/mac-arm64/bin/rexglue"
            CACHE FILEPATH "Host (macOS) rexglue codegen tool")
        add_executable(rex::rexglue IMPORTED)
        set_target_properties(rex::rexglue PROPERTIES IMPORTED_LOCATION "${GTAV_HOST_REXGLUE}")
    endif()
endif()

if(GTAV_GAME_DLL)
    find_package(rexglue 0.10.0 REQUIRED CONFIG)
else()
    include(generated/rexglue.cmake)
endif()

# Sources
set(GTAV_SOURCES
    src/main.cpp
    src/crash_handler.cpp
    src/cutscene_audio_fix.cpp
    src/crash_guards.cpp
    src/script_timer_fix.cpp
    src/online_local.cpp
    src/online_bots.cpp
    src/online_bots_armwrestling.cpp
    src/online_bots_assault.cpp
    src/online_bots_capture.cpp
    src/online_bots_coop.cpp
    src/online_bots_crew.cpp
    src/online_bots_darts.cpp
    src/online_bots_errands.cpp
    src/online_bots_escort.cpp
    src/online_bots_fight.cpp
    src/online_bots_air.cpp
    src/online_bots_gang.cpp
    src/online_bots_golf.cpp
    src/online_bots_hands.cpp
    src/online_bots_jobs.cpp
    src/online_bots_heist.cpp
    src/online_bots_swap.cpp
    src/online_bots_impromptu.cpp
    src/online_bots_mission.cpp
    src/online_bots_move.cpp
    src/online_bots_parachute.cpp
    src/online_bots_people.cpp
    src/online_bots_pilot.cpp
    src/online_bots_life.cpp
    src/online_bots_lift.cpp
    src/online_bots_wayout.cpp
    src/online_bots_world.cpp
    src/online_bots_race.cpp
    src/online_bots_race_items.cpp
    src/online_bots_race_pairs.cpp
    src/online_bots_range.cpp
    src/online_bots_roam.cpp
    src/online_bots_sprint.cpp
    src/online_bots_playlist.cpp
    src/online_bots_survival.cpp
    src/online_bots_tennis.cpp
    src/online_bots_versus.cpp
    src/online_bots_work.cpp
    src/online_missing.cpp
    src/online_server.cpp
    src/touch_prompts.cpp
    src/touch_work.cpp
    src/pc_controls.cpp
    src/bug_report.cpp
    src/frame_limit.cpp
    src/wait_profile.cpp
    src/gpu_fence_wait.cpp
    src/guest_irq_lock.cpp
    src/native/stats.cpp
    src/native/capture.cpp
    src/native/d3d_probe.cpp
    src/native/d3d_hooks.cpp
    src/native/renderer.cpp
    src/native/shaders.cpp
    src/native/menu.cpp
    src/native/controls.cpp
    src/native/backend.cpp
    src/native/deferred_list.cpp
    src/native/textures.cpp
    src/native/write_watch.cpp
    src/native/draw_guard.cpp
    src/native/shader_compiler.cpp
    src/native/metal_shaders.cpp
    src/native/touch_controls.cpp
    src/native/hud.cpp
)

add_executable(gtav ${GTAV_SOURCES})

if(GTAV_GAME_DLL)
    target_sources(gtav PRIVATE src/game_bridge.cpp)
    target_compile_definitions(gtav PRIVATE GTAV_GAME_DLL=1)
    target_include_directories(gtav PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(gtav PRIVATE rex::runtime)
    rexglue_configure_target(gtav)
    # Pre-link: list the hooks and the game functions the exe calls (names only), build the import
    # library the game library links against.
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(GTAV_INTERFACE_DIR ${CMAKE_BINARY_DIR}/game_interface)
    if(APPLE)
        # macOS: link against a stub gtav_game.dylib (@rpath = the exe folder); -export_dynamic
        # keeps the hooks and the bridge, which only the game library calls, in the export trie.
        find_program(GTAV_LLVM_NM NAMES llvm-nm nm REQUIRED)
        get_filename_component(GTAV_LLVM_BIN "${GTAV_LLVM_NM}" DIRECTORY)
        add_custom_command(TARGET gtav PRE_LINK
            COMMAND ${CMAKE_COMMAND} -E env GTAV_STUB_SDK=$<IF:$<BOOL:${GTAV_IOS}>,iphoneos,macosx>
                    ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../tools/game_dll/gen_interface.py
                    ${GTAV_LLVM_BIN} ${CMAKE_BINARY_DIR}/CMakeFiles/gtav.dir ${GTAV_INTERFACE_DIR}
                    $<TARGET_FILE:rex::runtime> ${CMAKE_CXX_COMPILER}
            VERBATIM)
        target_link_options(gtav PRIVATE "${GTAV_INTERFACE_DIR}/stub/gtav_game.dylib"
                            "LINKER:-export_dynamic")
        set_target_properties(gtav PROPERTIES OUTPUT_NAME gtav_fast)
    endif()
else()
    rexglue_setup_target(gtav)
endif()

# The call-count probes hook all 2,888 functions of the D3D runtime (src/native/d3d_probe.cpp, a
# tool for naming them). With a separately built game library every one of those calls then leaves
# the library and comes back (two PLT jumps and the probe's test). The iPhone builds without them;
# -DGTAV_D3D_PROBES=ON brings the tool back.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    option(GTAV_D3D_PROBES "Hook every D3D runtime function for --gtav_d3d_probe" ON)
else()
    option(GTAV_D3D_PROBES "Hook every D3D runtime function for --gtav_d3d_probe" OFF)
endif()
if(GTAV_D3D_PROBES)
    target_compile_definitions(gtav PRIVATE GTAV_D3D_PROBES=1)
endif()

# The SDK exports REXGLUE_ENABLE_PROFILING / _PERF_COUNTERS to every non-Release build: each
# indirect guest call then does an atomic add on one shared counter in rexruntime (~3% of every
# game thread, plus cache-line traffic between them). Off for play.
option(GTAV_SDK_COUNTERS "Keep the SDK's guest call counters in the game code" OFF)
if(NOT GTAV_SDK_COUNTERS)
    foreach(_gtav_target gtav gtav_recomp)
        if(TARGET ${_gtav_target})
            target_compile_options(${_gtav_target} PRIVATE -UREXGLUE_ENABLE_PROFILING -UREXGLUE_ENABLE_PERF_COUNTERS)
        endif()
    endforeach()
endif()

# The generated registration function (one call per game function, ~100k) takes clang's arm64
# backend hours (-O3, and GlobalISel at -O0); it runs once at startup: unoptimized, SelectionDAG.
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/generated/default/gtav_register.cpp
                            PROPERTIES COMPILE_OPTIONS "-O0;-fno-global-isel" SKIP_PRECOMPILE_HEADERS ON)

# Profile-guided optimization of the recompiled game code (clang): GTAV_PGO=GENERATE builds an
# instrumented game (writes LLVM_PROFILE_FILE when it exits normally or on the profile flush); merge
# the .profraw files with llvm-profdata into GTAV_PGO_PROFILE and build with GTAV_PGO=USE.
set(GTAV_PGO "OFF" CACHE STRING "Profile-guided optimization of the game code: OFF | GENERATE | USE")
set(GTAV_PGO_PROFILE "" CACHE FILEPATH "Merged .profdata for GTAV_PGO=USE")
if(GTAV_PGO STREQUAL "GENERATE")
    target_compile_options(gtav_recomp PRIVATE -fprofile-instr-generate)
    target_link_options(gtav PRIVATE -fprofile-instr-generate)
    target_sources(gtav PRIVATE src/pgo_dump.cpp)
elseif(GTAV_PGO STREQUAL "USE")
    if(NOT EXISTS "${GTAV_PGO_PROFILE}")
        message(FATAL_ERROR "GTAV_PGO=USE needs GTAV_PGO_PROFILE (a merged .profdata)")
    endif()
    target_compile_options(gtav_recomp PRIVATE "-fprofile-instr-use=${GTAV_PGO_PROFILE}"
                           -Wno-profile-instr-unprofiled -Wno-profile-instr-out-of-date)
endif()

# Native renderer: Plume (Vulkan, SDL3 surface). SDL3 itself comes from librexruntime, which
# exports it, so only the headers are needed here.
find_package(SDL3 REQUIRED CONFIG COMPONENTS Headers)
set(PLUME_SDL3_VULKAN_ENABLED ON CACHE BOOL "" FORCE)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../thirdparty/plume ${CMAKE_BINARY_DIR}/plume EXCLUDE_FROM_ALL)
set_target_properties(plume PROPERTIES POSITION_INDEPENDENT_CODE ON)
option(GTAV_NATIVE_VALIDATION "Enable the Vulkan validation layer on the native renderer's instance" OFF)
if(GTAV_NATIVE_VALIDATION)
    target_compile_definitions(plume PRIVATE VULKAN_VALIDATION_LAYER_ENABLED)
endif()
target_link_libraries(gtav PRIVATE plume)

# Apple: the native renderer can run on Plume's Metal backend (--gtav_native_api=metal). Its
# shaders are the SPIR-V ones translated to MSL by SPIRV-Cross when they load (metal_shaders.cpp).
# GTAV_SPIRV_CROSS_DIR: a local SPIRV-Cross checkout; otherwise the tag Plume uses is fetched.
if(APPLE)
    set(GTAV_SPIRV_CROSS_DIR "" CACHE PATH "SPIRV-Cross source tree (empty: fetch it)")
    set(SPIRV_CROSS_STATIC ON CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_SHARED OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_CLI OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_GLSL ON CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_MSL ON CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_HLSL OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_CPP OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_REFLECT OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_UTIL OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_C_API OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_SKIP_INSTALL ON CACHE BOOL "" FORCE)
    if(GTAV_SPIRV_CROSS_DIR)
        add_subdirectory(${GTAV_SPIRV_CROSS_DIR} ${CMAKE_BINARY_DIR}/spirv-cross EXCLUDE_FROM_ALL)
    else()
        include(FetchContent)
        FetchContent_Declare(spirv_cross GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Cross.git
                             GIT_TAG vulkan-sdk-1.4.335.0 GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(spirv_cross)
    endif()
    foreach(t spirv-cross-core spirv-cross-glsl spirv-cross-msl)
        set_target_properties(${t} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    endforeach()
    target_link_libraries(gtav PRIVATE spirv-cross-msl spirv-cross-glsl spirv-cross-core)
    # MetalFX (metalfx.mm), Objective-C++ against the SDK's own headers.
    enable_language(OBJCXX)
    target_sources(gtav PRIVATE src/native/metalfx.mm src/native/display_hdr.mm src/native/raytrace.mm src/native/hud_apple.mm)
    set_source_files_properties(src/native/metalfx.mm src/native/display_hdr.mm src/native/raytrace.mm src/native/hud_apple.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(gtav PRIVATE "-framework Metal" "-framework MetalFX" "-framework Foundation"
                          "-framework QuartzCore")
    # gtav_msl / gtav_msl_ios (macOS builds): the same translation on the command line, for the
    # precompiled metallibs (tools/metal/make_metallibs.sh).
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
        foreach(tool gtav_msl gtav_msl_ios)
            add_executable(${tool} EXCLUDE_FROM_ALL ../tools/metal/gtav_msl.cpp src/native/metal_shaders.cpp)
            target_compile_definitions(${tool} PRIVATE GTAV_MSL_TOOL)
            target_include_directories(${tool} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../thirdparty/plume)
            target_link_libraries(${tool} PRIVATE spirv-cross-msl spirv-cross-glsl spirv-cross-core)
        endforeach()
        target_compile_definitions(gtav_msl_ios PRIVATE GTAV_MSL_IOS)
    endif()
endif()

# The texture decoder uses the SDK's Xenos texture helpers (TextureInfo, tiling), which live in
# the xenos GPU plugin library.
find_library(REXGPU_XENOS rexgpu-xenos PATHS ${rexglue_DIR}/../.. NO_DEFAULT_PATH REQUIRED)
target_link_libraries(gtav PRIVATE ${REXGPU_XENOS})

# Native renderer's own shaders (present blit), compiled to SPIR-V headers with XenosRecomp's DXC.
set(GTAV_DXC_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../thirdparty/XenosRecomp/thirdparty/dxc-bin)
set(GTAV_DXC ${CMAKE_COMMAND} -E env DYLD_LIBRARY_PATH=${GTAV_DXC_DIR}/lib/arm64 ${GTAV_DXC_DIR}/bin/arm64/dxc-macos)
set(GTAV_NATIVE_SHADER_DIR ${CMAKE_BINARY_DIR}/native_shaders)
set(GTAV_BLIT_HLSL ${CMAKE_CURRENT_SOURCE_DIR}/src/native/shaders/native_blit.hlsl)
set(GTAV_RECTLIST_HLSL ${CMAKE_CURRENT_SOURCE_DIR}/src/native/shaders/native_rectlist.hlsl)
set(GTAV_MEMORY_HLSL ${CMAKE_CURRENT_SOURCE_DIR}/src/native/shaders/native_memory.hlsl)
set(GTAV_MENU_HLSL ${CMAKE_CURRENT_SOURCE_DIR}/src/native/shaders/native_menu.hlsl)
set(GTAV_TAA_HLSL ${CMAKE_CURRENT_SOURCE_DIR}/src/native/shaders/native_taa.hlsl)
set(GTAV_GSR2_HLSL ${CMAKE_CURRENT_SOURCE_DIR}/src/native/shaders/native_gsr2.hlsl)
set(GTAV_CMAA2_HLSL ${CMAKE_CURRENT_SOURCE_DIR}/src/native/shaders/native_cmaa2.hlsl)
set(GTAV_DEPTHUP_HLSL ${CMAKE_CURRENT_SOURCE_DIR}/src/native/shaders/native_depthup.hlsl)
# Optional: copy prebuilt headers from GTAV_PREBUILT_NATIVE_SHADERS instead of running dxc.
set(GTAV_PREBUILT_NATIVE_SHADERS "" CACHE PATH "Directory of prebuilt native shader headers (skips dxc)")
if(GTAV_PREBUILT_NATIVE_SHADERS)
    file(GLOB _gtav_prebuilt ${GTAV_PREBUILT_NATIVE_SHADERS}/*.h)
    file(COPY ${_gtav_prebuilt} DESTINATION ${GTAV_NATIVE_SHADER_DIR})
else()
add_custom_command(
    OUTPUT ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E make_directory ${GTAV_NATIVE_SHADER_DIR}
    COMMAND ${GTAV_DXC}
            -T vs_6_0 -E VSMain -spirv -fspv-target-env=vulkan1.1 -Vn g_native_blit_vs
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_blit_vs.h ${GTAV_BLIT_HLSL}
    COMMAND ${GTAV_DXC}
            -T ps_6_0 -E PSMain -spirv -fspv-target-env=vulkan1.1 -Vn g_native_blit_ps
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_blit_ps.h ${GTAV_BLIT_HLSL}
    COMMAND ${GTAV_DXC}
            -T ps_6_0 -E PSDepth -spirv -fspv-target-env=vulkan1.1 -Vn g_native_depth_ps
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_depth_ps.h ${GTAV_BLIT_HLSL}
    COMMAND ${GTAV_DXC}
            -T ps_6_0 -E PSResolve -spirv -fspv-target-env=vulkan1.1 -Vn g_native_resolve_ps
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_resolve_ps.h ${GTAV_BLIT_HLSL}
    COMMAND ${GTAV_DXC}
            -T ps_6_0 -E PSBlocks -spirv -fspv-target-env=vulkan1.1 -Vn g_native_blocks_ps
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_blocks_ps.h ${GTAV_BLIT_HLSL}
    COMMAND ${GTAV_DXC}
            -T ps_6_0 -E PSDepthPack -spirv -fspv-target-env=vulkan1.1 -Vn g_native_depth_pack_ps
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_depth_pack_ps.h ${GTAV_BLIT_HLSL}
    COMMAND ${GTAV_DXC}
            -T gs_6_0 -E main -spirv -fspv-target-env=vulkan1.1 -Vn g_native_rectlist_gs
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_rectlist_gs.h ${GTAV_RECTLIST_HLSL}
    COMMAND ${GTAV_DXC}
            -T cs_6_0 -E CSResolveToMemory -spirv -fspv-target-env=vulkan1.1 -Vn g_native_resolve_memory_cs
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_resolve_memory_cs.h ${GTAV_MEMORY_HLSL}
    COMMAND ${GTAV_DXC}
            -T ps_6_0 -E PSDigits -spirv -fspv-target-env=vulkan1.1 -Vn g_native_digits_ps
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_digits_ps.h ${GTAV_BLIT_HLSL}
    COMMAND ${GTAV_DXC}
            -T ps_6_0 -E PSAlpha -spirv -fspv-target-env=vulkan1.1 -Vn g_native_alpha_ps
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_alpha_ps.h ${GTAV_BLIT_HLSL}
    COMMAND ${GTAV_DXC}
            -T ps_6_0 -E PSAmbientShrink -spirv -fspv-target-env=vulkan1.1 -Vn g_native_ambient_shrink_ps
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_ambient_shrink_ps.h ${GTAV_BLIT_HLSL}
    COMMAND ${GTAV_DXC}
            -T ps_6_0 -E PSAmbientFill -spirv -fspv-target-env=vulkan1.1 -Vn g_native_ambient_fill_ps
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_ambient_fill_ps.h ${GTAV_BLIT_HLSL}
    COMMAND ${GTAV_DXC}
            -T vs_6_0 -E VSMenu -HV 2021 -spirv -Vn g_native_menu_vs
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_menu_vs.h ${GTAV_MENU_HLSL}
    COMMAND ${GTAV_DXC}
            -T ps_6_0 -E PSMenu -HV 2021 -spirv -Vn g_native_menu_ps
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_menu_ps.h ${GTAV_MENU_HLSL}
    COMMAND ${GTAV_DXC}
            -T ps_6_0 -E PSDiagFlat -spirv -fspv-target-env=vulkan1.1 -Vn g_native_diag_flat_ps
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_diag_flat_ps.h ${GTAV_BLIT_HLSL}
    COMMAND ${GTAV_DXC}
            -T ps_6_0 -E PSMotion -spirv -fspv-target-env=vulkan1.1 -Vn g_native_taa_motion_ps
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_taa_motion_ps.h ${GTAV_TAA_HLSL}
    COMMAND ${GTAV_DXC}
            -T ps_6_0 -E PSGsr2Convert -spirv -fspv-target-env=vulkan1.1 -Vn g_native_gsr2_convert_ps
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_gsr2_convert_ps.h ${GTAV_GSR2_HLSL}
    COMMAND ${GTAV_DXC}
            -T ps_6_0 -E PSGsr2Upscale -spirv -fspv-target-env=vulkan1.1 -Vn g_native_gsr2_upscale_ps
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_gsr2_upscale_ps.h ${GTAV_GSR2_HLSL}
    COMMAND ${GTAV_DXC}
            -T cs_6_0 -E EdgesColor2x2CS -spirv -fspv-target-env=vulkan1.1 -Vn g_native_cmaa2_edges_cs
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_cmaa2_edges_cs.h ${GTAV_CMAA2_HLSL}
    COMMAND ${GTAV_DXC}
            -T cs_6_0 -E ComputeDispatchArgsCS -spirv -fspv-target-env=vulkan1.1 -Vn g_native_cmaa2_args_cs
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_cmaa2_args_cs.h ${GTAV_CMAA2_HLSL}
    COMMAND ${GTAV_DXC}
            -T cs_6_0 -E ProcessCandidatesCS -spirv -fspv-target-env=vulkan1.1 -Vn g_native_cmaa2_process_cs
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_cmaa2_process_cs.h ${GTAV_CMAA2_HLSL}
    COMMAND ${GTAV_DXC}
            -T cs_6_0 -E DeferredColorApply2x2CS -spirv -fspv-target-env=vulkan1.1 -Vn g_native_cmaa2_apply_cs
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_cmaa2_apply_cs.h ${GTAV_CMAA2_HLSL}
    COMMAND ${GTAV_DXC}
            -T ps_6_0 -E PSDepthUp -spirv -fspv-target-env=vulkan1.1 -Vn g_native_depthup_ps
            -Fh ${GTAV_NATIVE_SHADER_DIR}/native_depthup_ps.h ${GTAV_DEPTHUP_HLSL}
    COMMAND ${CMAKE_COMMAND} -E echo "#pragma once" > ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_depthup_ps.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_digits_ps.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_diag_flat_ps.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_alpha_ps.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_ambient_shrink_ps.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_ambient_fill_ps.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_taa_motion_ps.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_gsr2_convert_ps.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_gsr2_upscale_ps.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_cmaa2_edges_cs.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_cmaa2_args_cs.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_cmaa2_process_cs.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_cmaa2_apply_cs.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_resolve_memory_cs.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_rectlist_gs.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_depth_ps.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_resolve_ps.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_depth_pack_ps.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_blocks_ps.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_blit_vs.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_blit_ps.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_menu_vs.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    COMMAND ${CMAKE_COMMAND} -E echo "#include \"native_menu_ps.h\"" >> ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h
    DEPENDS ${GTAV_BLIT_HLSL} ${GTAV_RECTLIST_HLSL} ${GTAV_MEMORY_HLSL} ${GTAV_MENU_HLSL} ${GTAV_TAA_HLSL} ${GTAV_GSR2_HLSL}
            ${GTAV_CMAA2_HLSL} ${CMAKE_CURRENT_SOURCE_DIR}/src/native/shaders/cmaa2.hlsli ${GTAV_DEPTHUP_HLSL}
    VERBATIM)
add_custom_target(gtav_native_shaders DEPENDS ${GTAV_NATIVE_SHADER_DIR}/native_blit_shaders.h)
add_dependencies(gtav gtav_native_shaders)
endif()
target_include_directories(gtav PRIVATE ${GTAV_NATIVE_SHADER_DIR})

# Background shader compiler tools (shader_compiler.cpp):
# <exe>/tools/XenosRecomp, dxc (a wrapper that sets the library path) and shader_common.h.
if(NOT GTAV_IOS)
    # macOS: tools/XenosRecomp and tools/dxc (dxc-macos) find tools/lib/libdxcompiler.dylib through
    # an @executable_path/lib rpath (re-signed ad hoc after install_name_tool).
    set(GTAV_XR_BIN ${CMAKE_CURRENT_SOURCE_DIR}/../build/xenosrecomp-mac/XenosRecomp/XenosRecomp CACHE FILEPATH
        "XenosRecomp binary for the background shader compiler")
    set(GTAV_TOOLS_DIR $<TARGET_FILE_DIR:gtav>/tools)
    add_custom_command(TARGET gtav POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory ${GTAV_TOOLS_DIR}/lib
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${GTAV_DXC_DIR}/lib/arm64/libdxcompiler.dylib ${GTAV_TOOLS_DIR}/lib/libdxcompiler.dylib
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/../thirdparty/XenosRecomp/XenosRecomp/shader_common.h ${GTAV_TOOLS_DIR}/shader_common.h
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../tools/release/macho_tool.py
                ${GTAV_XR_BIN} ${GTAV_TOOLS_DIR}/XenosRecomp
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../tools/release/macho_tool.py
                ${GTAV_DXC_DIR}/bin/arm64/dxc-macos ${GTAV_TOOLS_DIR}/dxc
        VERBATIM)
endif()

if(GTAV_IOS)
    # Memory log: the Metal device's allocated size (capture.cpp).
    target_link_libraries(gtav PRIVATE "-framework Metal" objc)
    # Setup screen: installs the game data on the phone with the PC/Mac installer's copy stages.
    enable_language(OBJCXX)
    target_sources(gtav PRIVATE src/ios_setup.mm ../loader/src/install.cpp ../loader/src/sources.cpp
                               src/native/adreno_shader_fix.cpp)
    set_source_files_properties(src/ios_setup.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(gtav PRIVATE "-framework UIKit" "-framework UniformTypeIdentifiers")
    # Situational touch controls (src/ios_touch/, Swift, from the GTA V iOS port): one object from
    # swiftc, linked against the OS's Swift runtime; the icons go next to the executable.
    file(GLOB GTAV_TOUCH_SWIFT CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/ios_touch/*.swift)
    set(GTAV_TOUCH_OBJ ${CMAKE_CURRENT_BINARY_DIR}/ios_touch.o)
    add_custom_command(OUTPUT ${GTAV_TOUCH_OBJ}
        COMMAND xcrun --sdk iphoneos swiftc -parse-as-library -wmo -O -target arm64-apple-ios17.0
                -swift-version 5 -module-name VMTouch
                -import-objc-header ${CMAKE_CURRENT_SOURCE_DIR}/src/ios_touch/TouchBridge.h
                -c ${GTAV_TOUCH_SWIFT} -o ${GTAV_TOUCH_OBJ}
        DEPENDS ${GTAV_TOUCH_SWIFT} ${CMAKE_CURRENT_SOURCE_DIR}/src/ios_touch/TouchBridge.h
        COMMENT "Swift: touch controls" VERBATIM)
    set_source_files_properties(${GTAV_TOUCH_OBJ} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
    target_sources(gtav PRIVATE ${GTAV_TOUCH_OBJ})
    execute_process(COMMAND xcrun --sdk iphoneos --show-sdk-path OUTPUT_VARIABLE GTAV_IOS_SDK OUTPUT_STRIP_TRAILING_WHITESPACE)
    execute_process(COMMAND xcrun --sdk iphoneos --find swiftc OUTPUT_VARIABLE GTAV_SWIFTC OUTPUT_STRIP_TRAILING_WHITESPACE)
    get_filename_component(GTAV_SWIFT_TOOLCHAIN ${GTAV_SWIFTC} DIRECTORY)
    target_link_directories(gtav PRIVATE ${GTAV_IOS_SDK}/usr/lib/swift ${GTAV_SWIFT_TOOLCHAIN}/../lib/swift/iphoneos)
    target_link_libraries(gtav PRIVATE "-framework GameController" "-framework CoreMotion" "-Wl,-rpath,/usr/lib/swift")
    add_custom_command(TARGET gtav POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/src/ios_touch/icons $<TARGET_FILE_DIR:gtav>
        VERBATIM)
endif()

# Bug reports name the build (bug_report.cpp).
set_source_files_properties(src/bug_report.cpp PROPERTIES COMPILE_DEFINITIONS "GTAV_BUILD_ID=\"${GTAV_BUILD_ID}\"")
