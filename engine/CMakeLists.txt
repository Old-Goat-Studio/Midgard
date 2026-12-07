# SPDX-License-Identifier: Apache-2.0
find_package(nlohmann_json CONFIG REQUIRED)
find_package(unofficial-sqlite3 CONFIG REQUIRED)
find_package(VulkanHeaders CONFIG REQUIRED)
find_package(volk CONFIG REQUIRED)
find_package(VulkanMemoryAllocator CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(Stb REQUIRED)

# Warnings, and strict floating point so procedural generation gives identical results on every
# target (see the roadmap, §7 "Procedural generation").
add_library(midgard_options INTERFACE)
if(MSVC)
    target_compile_options(midgard_options INTERFACE /W4 /permissive- /utf-8 /fp:precise /Zc:__cplusplus)
    # Standard C functions (getenv, sscanf) are portable; MSVC's "_s" replacements are not.
    target_compile_definitions(midgard_options INTERFACE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(midgard_options INTERFACE -Wall -Wextra -Wpedantic -ffp-contract=off)
endif()

configure_file(core/version.h.in "${CMAKE_CURRENT_BINARY_DIR}/generated/midgard/version.h" @ONLY)

# ---- core: packages and data, no graphics (shared by the runtime, server and tools) ----------
find_package(Threads REQUIRED)
add_library(midgard_core STATIC
    core/src/manifest.cpp
    core/src/package.cpp
    core/src/jobs.cpp
    core/src/profile.cpp
    core/src/det.cpp
    core/src/shape.cpp
    core/src/body.cpp
    core/src/terrain.cpp
    core/src/world_type.cpp
    core/src/worldgen.cpp
    core/src/world_map.cpp
    core/src/calendar.cpp
    core/src/time_service.cpp
    core/src/weather.cpp
    core/src/weather_sim.cpp
    core/src/survival.cpp
    core/src/stats.cpp
    core/src/sky.cpp
    core/src/hud.cpp
    core/src/screen.cpp
    core/src/ui_design.cpp
    core/src/touch_layout.cpp
    core/src/compass.cpp
    core/src/texture_gen.cpp
)
target_include_directories(midgard_core PUBLIC
    core/include
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
)
target_link_libraries(midgard_core
    PUBLIC nlohmann_json::nlohmann_json Threads::Threads glm::glm
    PRIVATE unofficial::sqlite3::sqlite3 midgard_options
)

# ---- shaders: GLSL compiled to SPIR-V at build time and embedded as C arrays ----------------
# glslangValidator is a host tool (vcpkg "host" dependency), so this also works when
# cross-compiling for Android.
file(GLOB GLSLANG_TOOL_DIRS LIST_DIRECTORIES true "${VCPKG_INSTALLED_DIR}/*/tools/glslang")
find_program(GLSLANG_VALIDATOR glslangValidator HINTS ${GLSLANG_TOOL_DIRS} REQUIRED)
set(SHADER_OUT "${CMAKE_CURRENT_BINARY_DIR}/generated/shaders")
file(MAKE_DIRECTORY "${SHADER_OUT}")
set(SHADER_HEADERS)
# Each shader becomes a header with a C array named after it (mesh.vert -> mesh_vert).
foreach(shader mesh.vert mesh_skinned.vert mesh.frag water.frag terrain.frag shadow.vert
        shadow_skinned.vert shadow_cut.vert shadow_cut.frag sky.vert sky.frag line.vert line.frag
        overlay.vert overlay.frag fullscreen.vert tonemap.frag falling.vert falling.frag
        surface_error.frag ui.vert ui.frag)
    string(REPLACE "." "_" name "${shader}")
    set(src "${CMAKE_CURRENT_SOURCE_DIR}/render/shaders/${shader}")
    set(out "${SHADER_OUT}/${name}.h")
    add_custom_command(
        OUTPUT "${out}"
        COMMAND "${GLSLANG_VALIDATOR}" -V --target-env vulkan1.1 --vn ${name} -o "${out}" "${src}"
        DEPENDS "${src}" "${CMAKE_CURRENT_SOURCE_DIR}/render/shaders/frame.glsl"
                "${CMAKE_CURRENT_SOURCE_DIR}/render/shaders/atmosphere.glsl"
                "${CMAKE_CURRENT_SOURCE_DIR}/render/shaders/surface.glsl"
        COMMENT "Compiling shader ${shader}")
    list(APPEND SHADER_HEADERS "${out}")
endforeach()
# The surface shaders the runtime's "surfaces" test scene draws (5.17), compiled the same way.
set(TEST_SHADER_HEADERS)
foreach(shader surface_stripes.frag surface_dissolve.frag surface_ripples.frag)
    string(REPLACE "." "_" name "${shader}")
    set(src "${CMAKE_CURRENT_SOURCE_DIR}/runtime/test_shaders/${shader}")
    set(out "${SHADER_OUT}/${name}.h")
    add_custom_command(
        OUTPUT "${out}"
        COMMAND "${GLSLANG_VALIDATOR}" -V --target-env vulkan1.1 --vn ${name}
                -I"${CMAKE_CURRENT_SOURCE_DIR}/render/shaders" -o "${out}" "${src}"
        DEPENDS "${src}" "${CMAKE_CURRENT_SOURCE_DIR}/render/shaders/frame.glsl"
                "${CMAKE_CURRENT_SOURCE_DIR}/render/shaders/atmosphere.glsl"
                "${CMAKE_CURRENT_SOURCE_DIR}/render/shaders/surface.glsl"
        COMMENT "Compiling test shader ${shader}")
    list(APPEND TEST_SHADER_HEADERS "${out}")
endforeach()
add_custom_target(midgard_shaders DEPENDS ${SHADER_HEADERS} ${TEST_SHADER_HEADERS})

# ---- render: the Vulkan renderer -----------------------------------------------------------
add_library(midgard_render STATIC
    render/src/renderer.cpp
    render/src/overlay.cpp
    render/src/ui_draw.cpp
    render/src/mesh_data.cpp
    render/src/ktx.cpp
    render/src/shadows.cpp
    render/src/atmosphere.cpp
    render/src/quality.cpp
    render/src/third_party_impl.cpp
)
add_dependencies(midgard_render midgard_shaders)
target_include_directories(midgard_render
    PUBLIC render/include
    PRIVATE "${SHADER_OUT}" ${Stb_INCLUDE_DIR}
)
target_compile_definitions(midgard_render PUBLIC GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_FORCE_RADIANS)
find_package(mikktspace CONFIG REQUIRED)
find_package(Ktx CONFIG REQUIRED)
target_link_libraries(midgard_render
    PUBLIC glm::glm
    PRIVATE volk::volk Vulkan::Headers GPUOpen::VulkanMemoryAllocator mikktspace::mikktspace
            KTX::ktx midgard_options
)

# ---- ui: the in-game UI engine (milestone 6.0): RmlUi over the renderer's UI layer ----------
find_package(RmlUi CONFIG REQUIRED)
set(UI_GEN "${CMAKE_CURRENT_BINARY_DIR}/generated/ui")
file(MAKE_DIRECTORY "${UI_GEN}")
# The base style sheet and the test screen, as text; the fonts, as bytes.
set(UI_TEXT_SOURCES)
foreach(pair "base.rcss:kUiBaseRcss:ui_base_rcss.h" "test_screen.rml:kUiTestScreen:ui_test_screen.h"
        "hud.rml:kUiHudRml:ui_hud_rml.h" "touch.rml:kUiTouchRml:ui_touch_rml.h")
    string(REPLACE ":" ";" parts "${pair}")
    list(GET parts 0 file)
    list(GET parts 1 name)
    list(GET parts 2 header)
    add_custom_command(
        OUTPUT "${UI_GEN}/${header}"
        COMMAND "${CMAKE_COMMAND}" -DOUTPUT=${UI_GEN}/${header} -DNAME=${name} -DPLAIN=ON
                "-DINPUTS=${CMAKE_CURRENT_SOURCE_DIR}/ui/resources/${file}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_text.cmake"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/ui/resources/${file}"
                "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_text.cmake"
        COMMENT "Embedding ${file}"
        VERBATIM)
    list(APPEND UI_TEXT_SOURCES "${UI_GEN}/${header}")
endforeach()
set(UI_FONT_SOURCES)
foreach(pair "Inconsolata.otf:font_inconsolata" "OpenDyslexic3-Regular.ttf:font_opendyslexic_regular"
        "OpenDyslexic3-Bold.ttf:font_opendyslexic_bold")
    string(REPLACE ":" ";" parts "${pair}")
    list(GET parts 0 file)
    list(GET parts 1 name)
    add_custom_command(
        OUTPUT "${UI_GEN}/${name}.cpp"
        COMMAND "${CMAKE_COMMAND}" -DOUTPUT=${UI_GEN}/${name}.cpp -DNAME=${name}
                "-DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/ui/fonts/${file}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_binary.cmake"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/ui/fonts/${file}"
                "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_binary.cmake"
        COMMENT "Embedding the font ${file}"
        VERBATIM)
    list(APPEND UI_FONT_SOURCES "${UI_GEN}/${name}.cpp")
endforeach()
add_library(midgard_ui STATIC
    ui/src/ui.cpp
    ui/src/checks.cpp
    ui/src/test_screen.cpp
    ui/src/hud.cpp
    ui/src/touch.cpp
    ui/src/screens.cpp
    ui/src/portal_menu.cpp
    ui/src/fonts.cpp
    ${UI_TEXT_SOURCES}
    ${UI_FONT_SOURCES}
)
target_include_directories(midgard_ui PUBLIC ui/include PRIVATE "${UI_GEN}" ${Stb_INCLUDE_DIR})
target_link_libraries(midgard_ui PUBLIC midgard_core midgard_render RmlUi::RmlUi PRIVATE glm::glm midgard_options)

# ---- shader: GLSL to SPIR-V inside Midgard (milestone 5.17), for the editor ------------------
# Games carry compiled shaders, so only where the editor runs (not Android) is glslang linked.
if(NOT ANDROID)
    find_package(glslang CONFIG REQUIRED)
    # Surface shaders are wrapped in Midgard's own surface code (frame, atmosphere, surface):
    # built into the compiler as text, so the editor compiles them as the engine draws them.
    set(SURFACE_TEMPLATE "${CMAKE_CURRENT_BINARY_DIR}/generated/shader/surface_template.h")
    set(SURFACE_PARTS "${CMAKE_CURRENT_SOURCE_DIR}/render/shaders/frame.glsl"
                      "${CMAKE_CURRENT_SOURCE_DIR}/render/shaders/atmosphere.glsl"
                      "${CMAKE_CURRENT_SOURCE_DIR}/render/shaders/surface.glsl")
    add_custom_command(
        OUTPUT "${SURFACE_TEMPLATE}"
        COMMAND "${CMAKE_COMMAND}" -DOUTPUT=${SURFACE_TEMPLATE} -DNAME=kSurfaceTemplate
                "-DINPUTS=${SURFACE_PARTS}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_text.cmake"
        DEPENDS ${SURFACE_PARTS} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_text.cmake"
        COMMENT "Embedding the surface shader template"
        VERBATIM)  # (the list of parts is one argument: unquoted, a Unix shell splits it at ';')
    add_library(midgard_shader STATIC shader/src/shader_compiler.cpp "${SURFACE_TEMPLATE}")
    target_include_directories(midgard_shader PUBLIC shader/include
                               PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/shader")
    target_link_libraries(midgard_shader
        PRIVATE glslang::glslang glslang::SPIRV glslang::glslang-default-resource-limits
                midgard_options)
endif()

# ---- input: the actions layer (platform independent) ----------------------------------------
add_library(midgard_input STATIC input/src/input.cpp)
target_include_directories(midgard_input PUBLIC input/include)
target_link_libraries(midgard_input PRIVATE unofficial::sqlite3::sqlite3 midgard_options)

# ---- physics: Jolt Physics (double precision; vcpkg-overlays/joltphysics) ---------------------
find_package(Jolt CONFIG REQUIRED)
add_library(midgard_physics STATIC physics/src/physics.cpp)
target_include_directories(midgard_physics PUBLIC physics/include)
target_link_libraries(midgard_physics PUBLIC midgard_core glm::glm PRIVATE Jolt::Jolt midgard_options)
# Jolt's x86 build uses SSE4.2 (no AVX, LZCNT or FMA), and its headers must see the same
# instruction sets as the library; its CMake package doesn't pass them on, so they're set here.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    if(MSVC)
        target_compile_definitions(midgard_physics PRIVATE JPH_USE_SSE4_1 JPH_USE_SSE4_2)
    else()
        target_compile_options(midgard_physics PRIVATE -msse4.2 -mpopcnt)
    endif()
endif()

# ---- nav: navigation meshes and paths (Recast & Detour; milestone 5.12) ---------------------
find_package(recastnavigation CONFIG REQUIRED)
add_library(midgard_nav STATIC nav/src/navmesh.cpp)
target_include_directories(midgard_nav PUBLIC nav/include)
target_link_libraries(midgard_nav PUBLIC midgard_core glm::glm
                      PRIVATE RecastNavigation::Recast RecastNavigation::Detour midgard_options)

# ---- anim: skeletons, clips and poses (ozz-animation; milestone 5.13) ------------------------
find_package(ozz-animation CONFIG REQUIRED)
add_library(midgard_anim STATIC anim/src/animation.cpp anim/src/humanoid.cpp anim/src/ik.cpp)
target_include_directories(midgard_anim PUBLIC anim/include)
target_link_libraries(midgard_anim PUBLIC midgard_core glm::glm
                      PRIVATE ozz::animation_offline ozz::animation ozz::base midgard_options)

# ---- audio: the mixer, buses and the audio device (miniaudio; milestone 5.14) ---------------
find_path(MINIAUDIO_INCLUDE_DIR miniaudio.h REQUIRED)
# miniaudio's implementation (with stb_vorbis), built once without the engine's warnings.
add_library(midgard_miniaudio STATIC audio/src/miniaudio_impl.cpp)
target_include_directories(midgard_miniaudio SYSTEM PUBLIC "${MINIAUDIO_INCLUDE_DIR}"
                           PRIVATE ${Stb_INCLUDE_DIR})
find_package(Threads REQUIRED)
target_link_libraries(midgard_miniaudio PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
if(UNIX AND NOT APPLE)
    target_link_libraries(midgard_miniaudio PUBLIC m)
endif()
find_package(OpusFile CONFIG REQUIRED)  # (Ogg Opus in games; Vorbis is stb_vorbis's)
add_library(midgard_audio STATIC audio/src/audio.cpp audio/src/opus_backend.cpp
            audio/src/sound_events.cpp audio/src/reverb.cpp audio/src/music.cpp
            audio/src/ambience.cpp)
target_include_directories(midgard_audio PUBLIC audio/include)
target_link_libraries(midgard_audio PUBLIC midgard_core midgard_miniaudio
                      PRIVATE OpusFile::opusfile nlohmann_json::nlohmann_json midgard_options)
# The cook's encoders (Ogg Vorbis and Ogg Opus): the editor's module and the tests only.
find_package(Vorbis CONFIG REQUIRED)
find_package(Opus CONFIG REQUIRED)
find_library(OPUSENC_LIBRARY NAMES opusenc REQUIRED)
add_library(midgard_audio_encode STATIC audio/src/encode.cpp)
target_include_directories(midgard_audio_encode PUBLIC audio/include PRIVATE audio/src)
target_link_libraries(midgard_audio_encode PUBLIC midgard_audio
                      PRIVATE Vorbis::vorbisenc "${OPUSENC_LIBRARY}" Opus::opus
                              midgard_options)

# ---- scene: game.pak, glTF meshes and the EnTT scene built from the database ----------------
find_package(miniz CONFIG REQUIRED)
find_package(EnTT CONFIG REQUIRED)
find_package(unofficial-sqlite3 CONFIG REQUIRED)
find_path(CGLTF_INCLUDE_DIR cgltf.h REQUIRED)
add_library(midgard_scene STATIC
    scene/src/pak.cpp
    scene/src/game_settings.cpp
    scene/src/gltf.cpp
    scene/src/gltf_skin.cpp
    scene/src/anim_graph.cpp
    scene/src/characters.cpp
    scene/src/scene.cpp
    scene/src/game.cpp
    scene/src/camera_rig.cpp
    scene/src/environment.cpp
    scene/src/terrain_streamer.cpp
    scene/src/world_light.cpp
    scene/src/placed_objects.cpp
    scene/src/terrain_collision.cpp
    scene/src/sunlight.cpp
    scene/src/player_profile.cpp
    scene/src/character_save.cpp
    scene/src/world_home.cpp
    scene/src/world_save.cpp
    scene/src/validate.cpp
    scene/src/scene_physics.cpp
    scene/src/collider_outlines.cpp
    scene/src/footsteps.cpp
    scene/src/light_markers.cpp
    scene/src/scene_nav.cpp
    scene/src/nav_world.cpp
    scene/src/world_surface.cpp
    scene/src/model.cpp
    scene/src/weather_look.cpp
    scene/src/materials.cpp
    scene/src/stb_image_impl.cpp
)
target_include_directories(midgard_scene PUBLIC scene/include
                           PRIVATE "${CGLTF_INCLUDE_DIR}" ${Stb_INCLUDE_DIR})
target_link_libraries(midgard_scene
    PUBLIC midgard_core midgard_render midgard_input midgard_physics midgard_nav midgard_anim
           midgard_audio
           EnTT::EnTT
           glm::glm
           nlohmann_json::nlohmann_json
    PRIVATE miniz::miniz unofficial::sqlite3::sqlite3 midgard_options
)

# ---- link: the editor's live link (TCP, length-prefixed JSON) --------------------------------
add_library(midgard_link STATIC link/src/link.cpp)
target_include_directories(midgard_link PUBLIC link/include)
target_link_libraries(midgard_link PUBLIC nlohmann_json::nlohmann_json PRIVATE midgard_options)
find_package(Threads REQUIRED)
target_link_libraries(midgard_link PUBLIC Threads::Threads)
if(WIN32)
    target_link_libraries(midgard_link PRIVATE ws2_32)
endif()

# ---- Python ------------------------------------------------------------------------------
# Two Pythons are involved. The host's Python (the project's .venv if there is one) runs build
# tools and provides pybind11 (pip install pybind11); _midgard is built for it. The game's own
# CPython (tools/setup_python.py, in .tools/python/) is what the runtime embeds for scripts.
set(MIDGARD_PYBIND11_DIR "")
if(NOT CMAKE_CROSSCOMPILING AND (MIDGARD_BUILD_PYTHON OR MIDGARD_SCRIPTING))
    if(NOT DEFINED Python_EXECUTABLE AND EXISTS "${PROJECT_SOURCE_DIR}/.venv")
        set(Python_ROOT_DIR "${PROJECT_SOURCE_DIR}/.venv")
    endif()
    find_package(Python 3.12 COMPONENTS Interpreter Development.Module)
    if(Python_FOUND)
        execute_process(COMMAND "${Python_EXECUTABLE}" -m pybind11 --cmakedir
                        OUTPUT_VARIABLE MIDGARD_PYBIND11_DIR
                        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    endif()
    if(MIDGARD_PYBIND11_DIR)
        file(TO_CMAKE_PATH "${MIDGARD_PYBIND11_DIR}" MIDGARD_PYBIND11_DIR)  # Windows backslashes
        set(PYBIND11_FINDPYTHON ON)
        find_package(pybind11 CONFIG REQUIRED PATHS "${MIDGARD_PYBIND11_DIR}" NO_DEFAULT_PATH)
    endif()
elseif(CMAKE_CROSSCOMPILING AND MIDGARD_SCRIPTING)
    # Cross-compiling (Android): the host's Python only runs tools and has pybind11's headers.
    # Searched in PATH order (the .venv first): the toolchain's search roots would otherwise find
    # the system's Python rather than the one pybind11 was installed into.
    find_program(Python_EXECUTABLE NAMES python3 python NAMES_PER_DIR
                 PATHS "${PROJECT_SOURCE_DIR}/.venv/bin" "${PROJECT_SOURCE_DIR}/.venv/Scripts"
                       ENV PATH
                 NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
    if(Python_EXECUTABLE)
        execute_process(COMMAND "${Python_EXECUTABLE}" -m pybind11 --cmakedir
                        OUTPUT_VARIABLE MIDGARD_PYBIND11_DIR
                        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    endif()
    if(MIDGARD_PYBIND11_DIR)
        file(TO_CMAKE_PATH "${MIDGARD_PYBIND11_DIR}" MIDGARD_PYBIND11_DIR)
        set(PYBIND11_NOPYTHON ON)  # headers only: the game's Python is set up below
        find_package(pybind11 CONFIG REQUIRED PATHS "${MIDGARD_PYBIND11_DIR}" NO_DEFAULT_PATH
                     NO_CMAKE_FIND_ROOT_PATH)
    endif()
endif()

# ---- script: the game's embedded CPython ----------------------------------------------------
if(MIDGARD_SCRIPTING)
    set(MIDGARD_PY_FOLDER "python")  # python-build-standalone's layout
    if(ANDROID)
        set(MIDGARD_PY_TARGET "android-arm64")
        set(MIDGARD_PY_FOLDER "prefix")  # python.org's Android build
    elseif(WIN32)
        set(MIDGARD_PY_TARGET "windows-x86_64")
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|ARM64")
        set(MIDGARD_PY_TARGET "linux-arm64")
    else()
        set(MIDGARD_PY_TARGET "linux-x86_64")
    endif()
    file(GLOB MIDGARD_GAME_PYTHON LIST_DIRECTORIES true
         "${PROJECT_SOURCE_DIR}/.tools/python/*-${MIDGARD_PY_TARGET}/${MIDGARD_PY_FOLDER}")
    if(MIDGARD_GAME_PYTHON AND TARGET pybind11::headers)
        list(GET MIDGARD_GAME_PYTHON -1 MIDGARD_GAME_PYTHON)
        add_library(midgard_python INTERFACE)
        if(WIN32)
            file(GLOB MIDGARD_PY_LIB "${MIDGARD_GAME_PYTHON}/libs/python3[0-9]*.lib")
            target_include_directories(midgard_python INTERFACE "${MIDGARD_GAME_PYTHON}/include")
        elseif(ANDROID)
            file(GLOB MIDGARD_PY_LIB "${MIDGARD_GAME_PYTHON}/lib/libpython3.*.so")
            file(GLOB MIDGARD_PY_INCLUDE LIST_DIRECTORIES true
                 "${MIDGARD_GAME_PYTHON}/include/python3.*")
            target_include_directories(midgard_python INTERFACE ${MIDGARD_PY_INCLUDE})
        else()
            file(GLOB MIDGARD_PY_LIB "${MIDGARD_GAME_PYTHON}/lib/libpython3.*.so")
            file(GLOB MIDGARD_PY_INCLUDE LIST_DIRECTORIES true
                 "${MIDGARD_GAME_PYTHON}/include/python3.*")
            target_include_directories(midgard_python INTERFACE ${MIDGARD_PY_INCLUDE})
        endif()
        target_link_libraries(midgard_python INTERFACE ${MIDGARD_PY_LIB})

        add_library(midgard_script STATIC script/src/script.cpp script/src/script_system.cpp)
        target_include_directories(midgard_script PUBLIC script/include)
        target_link_libraries(midgard_script
            PUBLIC midgard_python midgard_scene midgard_input
            PRIVATE pybind11::headers midgard_options)
        message(STATUS "Scripting: CPython from ${MIDGARD_GAME_PYTHON}")
    elseif(MIDGARD_REQUIRE_PYTHON)
        message(FATAL_ERROR "Scripting needs the game's CPython (python tools/setup_python.py "
                            "--target ${MIDGARD_PY_TARGET}) and pybind11 (pip install pybind11). "
                            "Found: CPython folder '${MIDGARD_GAME_PYTHON}', host Python "
                            "'${Python_EXECUTABLE}', pybind11 '${MIDGARD_PYBIND11_DIR}'.")
    else()
        message(STATUS "Scripting: off (run python tools/setup_python.py, and pip install "
                       "pybind11, to embed Python in the runtime)")
    endif()
endif()

if(MIDGARD_BUILD_PROGRAMS)
    find_package(SDL3 CONFIG REQUIRED)
    if(ANDROID)
        # SDL's Java activity loads the game as libmain.so (SDL is linked in statically).
        add_library(midgard_runtime SHARED runtime/main.cpp)
        set_target_properties(midgard_runtime PROPERTIES OUTPUT_NAME main)
        target_link_options(midgard_runtime PRIVATE $<$<CONFIG:Release>:-s>)
    else()
        add_executable(midgard_runtime runtime/main.cpp
                       $<$<PLATFORM_ID:Windows>:runtime/runtime.rc>)
    endif()
    target_sources(midgard_runtime PRIVATE runtime/selftest.cpp runtime/test_scenes.cpp)
    target_link_libraries(midgard_runtime PRIVATE
        midgard_core midgard_render midgard_ui midgard_scene midgard_link midgard_audio SDL3::SDL3
        Vulkan::Headers midgard_options)
    target_include_directories(midgard_runtime PRIVATE ${Stb_INCLUDE_DIR})  # the window icon
    target_include_directories(midgard_runtime PRIVATE "${SHADER_OUT}")  # (test shaders)
    add_dependencies(midgard_runtime midgard_shaders)
    if(ANDROID)
        target_link_libraries(midgard_runtime PRIVATE miniz::miniz)  # unpacking Python
    endif()
    if(WIN32)
        # A windowed program (no console behind the game). It attaches to the terminal it was
        # started from, so --version still prints there.
        set_target_properties(midgard_runtime PROPERTIES WIN32_EXECUTABLE ON)
    endif()
    if(TARGET midgard_script)
        target_link_libraries(midgard_runtime PRIVATE midgard_script)
        target_compile_definitions(midgard_runtime PRIVATE MIDGARD_HAS_SCRIPTING=1)
        # The game's Python goes beside the runtime: python314.dll next to it on Windows (where
        # it can't be delay-loaded), python/lib/libpython3.14.so through the rpath on Linux, and
        # on Android libpython3.14.so beside libmain.so (in the APK) plus a python.zip asset.
        if(NOT WIN32 AND NOT ANDROID)
            set_target_properties(midgard_runtime PROPERTIES
                BUILD_RPATH "\$ORIGIN/python/lib" INSTALL_RPATH "\$ORIGIN/python/lib")
        endif()
        add_custom_command(TARGET midgard_runtime POST_BUILD
            COMMAND "${Python_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/setup_python.py" runtime
                    --target "${MIDGARD_PY_TARGET}" --out "$<TARGET_FILE_DIR:midgard_runtime>"
            COMMENT "Adding the game's Python beside the runtime"
            VERBATIM)
    endif()

    # The dedicated server is headless: no renderer, no SDL. Android never hosts.
    if(NOT ANDROID)
        add_executable(midgard_server server/main.cpp)
        target_link_libraries(midgard_server PRIVATE midgard_core midgard_options)
    endif()
endif()

# ---- _midgard: the engine as a Python module for the editor (roadmap §2, channel 3) ---------
# Built for the host's Python (see "Python" above); skipped without pybind11.
if(MIDGARD_BUILD_PYTHON AND NOT CMAKE_CROSSCOMPILING)
    if(MIDGARD_PYBIND11_DIR)
        pybind11_add_module(_midgard bindings/module.cpp bindings/viewport.cpp
                            bindings/audio_preview.cpp bindings/weather_preview.cpp
                            bindings/screen_preview.cpp)
        target_link_libraries(_midgard PRIVATE midgard_scene midgard_link midgard_audio_encode
                              midgard_ui
                              midgard_shader volk::volk
                              Vulkan::Headers midgard_options)
        if(UNIX)
            target_link_libraries(_midgard PRIVATE ${CMAKE_DL_LIBS})
        endif()
        message(STATUS "_midgard: building for Python ${Python_VERSION} (${Python_EXECUTABLE})")
    elseif(MIDGARD_REQUIRE_PYTHON)
        message(FATAL_ERROR "_midgard needs Python 3.12+ with pybind11 (pip install pybind11)")
    else()
        message(STATUS "_midgard: skipped (needs Python 3.12+ with pybind11: pip install pybind11)")
    endif()
endif()

if(MIDGARD_BUILD_TESTS)
    find_package(doctest CONFIG REQUIRED)
    add_executable(midgard_tests
        tests/test_main.cpp
        tests/test_manifest.cpp
        tests/test_package.cpp
        tests/test_mesh_data.cpp
        tests/test_scene.cpp
        tests/test_input.cpp
        tests/test_link.cpp
        tests/test_jobs.cpp
        tests/test_overlay.cpp
        tests/test_hash.cpp
        tests/test_reference_tables.cpp
        tests/test_det.cpp
        tests/test_calendar.cpp
        tests/test_environment.cpp
        tests/test_sunlight.cpp
        tests/test_terrain.cpp
        tests/test_terrain_streamer.cpp
        tests/test_world_type.cpp
        tests/test_worldgen.cpp
        tests/test_navmesh.cpp
        tests/test_nav_world.cpp
        tests/test_animation.cpp
        tests/test_humanoid.cpp
        tests/test_anim_graph.cpp
        tests/test_ik.cpp
        tests/test_character_ik.cpp
        tests/test_first_person.cpp
        tests/test_terrain_collision.cpp
        tests/test_time_service.cpp
        tests/test_shape.cpp
        tests/test_ktx.cpp
        tests/test_shadows.cpp
        tests/test_atmosphere.cpp
        tests/test_quality.cpp
        tests/test_physics.cpp
        tests/test_model.cpp
        tests/test_audio.cpp
        tests/test_weather.cpp
        tests/test_weather_sim.cpp
        tests/test_texture_gen.cpp
        tests/test_ui.cpp
        tests/test_stats.cpp
        tests/test_hud.cpp
        tests/test_touch.cpp
        tests/test_screens.cpp
        tests/test_compass.cpp
    )
    target_link_libraries(midgard_tests PRIVATE
        midgard_core midgard_render midgard_ui midgard_scene midgard_physics midgard_link
        midgard_audio midgard_audio_encode midgard_options doctest::doctest
        unofficial::sqlite3::sqlite3 miniz::miniz nlohmann_json::nlohmann_json)
    if(TARGET midgard_shader)
        target_sources(midgard_tests PRIVATE tests/test_shader_compiler.cpp)
        target_link_libraries(midgard_tests PRIVATE midgard_shader)
    endif()
    target_compile_definitions(midgard_tests PRIVATE
        MIDGARD_SCHEMA_DIR="${PROJECT_SOURCE_DIR}/schema"
        MIDGARD_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
    if(NOT CMAKE_CROSSCOMPILING)
        add_test(NAME midgard_tests COMMAND midgard_tests)
    endif()
    # midgard_bench: timings checked against schema/budgets.json (tools/budgets.py).
    if(NOT ANDROID)
        add_executable(midgard_bench bench/main.cpp)
        target_link_libraries(midgard_bench PRIVATE midgard_core midgard_render midgard_physics
                              midgard_scene midgard_audio midgard_options
                              nlohmann_json::nlohmann_json)
    endif()
    if(TARGET _midgard)
        add_test(NAME python_module
                 COMMAND "${Python_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_bindings.py"
                         "$<TARGET_FILE_DIR:_midgard>" "${PROJECT_SOURCE_DIR}/schema"
                         "${MIDGARD_VERSION}")
    endif()
endif()
