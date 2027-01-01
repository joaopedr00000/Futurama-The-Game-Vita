# Futurama (Xbox, 2003) as a native Windows / Linux game: the release build, nothing else (no options, tests or
# tools). Written by the original project's tools/export/export_clean.py from its release configuration.
cmake_minimum_required(VERSION 3.25)
option(FUT_VITA "Build the native PS Vita port" OFF)
if(FUT_VITA AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE FILEPATH "")
endif()
project(FuturamaPC LANGUAGES C CXX)
if(CMAKE_SYSTEM_NAME STREQUAL "Vita")
    set(FUT_VITA ON)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(FUT_VITA)
    if(NOT CMAKE_CROSSCOMPILING OR NOT CMAKE_CXX_COMPILER MATCHES "arm-vita-eabi")
        message(FATAL_ERROR "Use the VitaSDK arm-vita-eabi toolchain")
    endif()
    add_compile_definitions(FUT_VITA=1 _DEFAULT_SOURCE=1)
    add_compile_options(-O3 -mcpu=cortex-a9 -mfpu=neon -ffp-contract=off -ffunction-sections -fdata-sections)
elseif(MSVC)
    add_compile_options(/W4 /permissive- /utf-8 /Zc:__cplusplus)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
    # no fused multiply-adds (MSVC makes none), so the floats stay as on the Xbox; 64-bit file offsets for the ISO
    add_compile_options(-Wall -Wextra -ffp-contract=off)
    add_compile_definitions(_FILE_OFFSET_BITS=64)
    set(CMAKE_INSTALL_RPATH "$ORIGIN")
    set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,--disable-new-dtags")   # (DT_RPATH: transitive)
endif()
# The static C / C++ runtime (/MT): the exe needs no VC++ redistributable, only DLLs that ship with Windows.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# SDL3 (the window, input and clock layer), linked statically: a system SDL3 when CMake finds one, else the pinned
# release fetched at configure time.
if(FUT_VITA)
    find_package(SDL3 CONFIG REQUIRED)
else()
find_package(SDL3 CONFIG QUIET)
if(NOT SDL3_FOUND)
    include(FetchContent)
    if(WIN32)                                         # static: the one-exe release
        set(SDL_SHARED OFF CACHE BOOL "" FORCE)
        set(SDL_STATIC ON CACHE BOOL "" FORCE)
    else()                                            # shared: DXVK-native dlopens libSDL3.so.0 (the same SDL)
        set(SDL_SHARED ON CACHE BOOL "" FORCE)
        set(SDL_STATIC OFF CACHE BOOL "" FORCE)
    endif()
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-3.4.18
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(SDL3)
endif()

if(NOT WIN32)
    set(FUT_DXVK_ROOT "" CACHE PATH "DXVK-native prefix (the release tarball's usr directory)")
    find_path(DXVK_DIRECTX_INCLUDE_DIR d3d11_1.h HINTS "${FUT_DXVK_ROOT}/include/dxvk" REQUIRED)
    find_path(DXVK_WINDOWS_INCLUDE_DIR windows_base.h HINTS "${FUT_DXVK_ROOT}/include/dxvk" REQUIRED)
    find_library(DXVK_D3D11_LIBRARY NAMES dxvk_d3d11 HINTS "${FUT_DXVK_ROOT}/lib" "${FUT_DXVK_ROOT}/lib64" REQUIRED)
    find_library(DXVK_DXGI_LIBRARY NAMES dxvk_dxgi HINTS "${FUT_DXVK_ROOT}/lib" "${FUT_DXVK_ROOT}/lib64" REQUIRED)
endif()

endif() # desktop dependencies

add_library(fut_core STATIC
    src/core/FatalError.cpp
    src/core/XbeImage.cpp
    src/core/memory/MemoryManager.cpp
    src/core/fs/ImgArchive.cpp
    src/core/fs/Xdvdfs.cpp
    src/core/fs/Vfs.cpp
    src/game/script/ScriptVM.cpp
    src/game/script/ScriptNatives.cpp
    src/game/script/GameNatives.cpp
    src/engine/ni/NiStream.cpp
    src/engine/ni/NiObjects.cpp
    src/engine/ni/NiSceneGraph.cpp
    src/engine/ni/NiClone.cpp
    src/engine/ni/NiCollision.cpp
    src/engine/ni/NiCull.cpp
    src/engine/ni/NiOutline.cpp
    src/engine/ni/NiAnimation.cpp
    src/engine/ni/NiKeyframeManager.cpp
    src/engine/ni/NiRenderState.cpp
    src/engine/ni/ScreenCanvas.cpp
    src/engine/stream/StreamManager.cpp
    src/game/text/LanguageDb.cpp
    src/game/text/TextLayout.cpp
    src/game/text/TextObject.cpp
    src/game/input/Pad.cpp
    src/game/defs/Defs.cpp
    src/game/defs/CharacterDef.cpp
    src/game/defs/IngameEvent.cpp
    src/game/defs/ExplosionDef.cpp
    src/game/defs/EffectDefs.cpp
    src/game/defs/NpcDefs.cpp
    src/game/sound/GameSound.cpp
    src/game/sound/SoundEvents.cpp
    src/game/sound/SoundSystem.cpp
    src/game/level/LevelData.cpp
    src/game/level/LevelLoader.cpp
    src/game/level/LevelAnimation.cpp
    src/game/level/LightManager.cpp
    src/game/level/Intermission.cpp
    src/game/level/Session.cpp
    src/game/level/Hud.cpp
    src/game/level/Dialogue.cpp
    src/game/level/QuickSave.cpp
    src/game/level/Camera.cpp
    src/game/level/ScriptTriggers.cpp
    src/game/level/ClosestPoint.cpp
    src/game/level/Stage.cpp
    src/game/level/TriggerManager.cpp
    src/game/level/StagePreCache.cpp
    src/game/app/App.cpp
    src/game/app/Breakdown.cpp
    src/game/app/CheatCodes.cpp
    src/game/app/Contexts.cpp
    src/game/app/LanguageSelect.cpp
    src/game/app/ErrorOverlay.cpp
    src/game/app/Extras.cpp
    src/game/app/Frontend.cpp
    src/game/app/LoadPanel.cpp
    src/game/app/MemoryCards.cpp
    src/game/app/MenuScene.cpp
    $<IF:$<BOOL:${FUT_VITA}>,src/platform/sdl/VitaMovie.cpp,src/game/app/MoviePlayer.cpp>
    src/game/app/Options.cpp
    src/game/app/OptionsPanel.cpp
    src/game/app/PauseMenu.cpp
    src/game/app/SaveStorage.cpp
    src/game/object/Emitter.cpp
    src/game/object/Explosion.cpp
    src/game/object/Spell.cpp
    src/game/object/Fire.cpp
    src/game/object/GameObject.cpp
    src/game/object/Impact.cpp
    src/game/object/Ripple.cpp
    src/game/object/RespawnEffect.cpp
    src/game/object/Splash.cpp
    src/game/object/Laser.cpp
    src/game/object/Liquid.cpp
    src/game/object/MarkInstance.cpp
    src/game/object/Character.cpp
    src/game/object/LipSync.cpp
    src/game/object/CharacterUpdate.cpp
    src/game/object/Cannon.cpp
    src/game/object/ChickenWalker.cpp
    src/game/object/PlayerControl.cpp
    src/game/object/Destructable.cpp
    src/game/object/GenericNpc.cpp
    src/game/object/SimpleNpc.cpp
    src/game/object/Moveable.cpp
    src/game/object/Pickup.cpp
    src/game/object/RatRide.cpp
    src/game/object/Static.cpp
    src/game/physics/Physics.cpp
    src/game/data/ConfigFile.cpp
    src/render/xd3d/XD3DTypes.cpp
    src/render/xd3d/XD3DDevice.cpp
    src/render/nixbox/NiXBoxGeometryBuffers.cpp
    src/render/nixbox/NiXBoxRenderer.cpp
    src/render/nixbox/NiXBoxRenderState.cpp
    src/render/nixbox/NiXBoxLightManager.cpp
    src/render/nixbox/NiXBoxTexturePipeline.cpp
    src/audio/Wav.cpp
    src/audio/xdsound/XdsMath.cpp
    src/audio/xdsound/XdsDirectSound.cpp
    src/audio/vp/VpFrontEnd.cpp
    src/audio/vp/Vp.cpp
    src/audio/vp/VpBridge.cpp
    src/audio/vp/VpStream.cpp
    src/audio/dsp/DsImage.cpp
    src/audio/dsp/Dsp56300.cpp
    src/audio/dsp/McpxGp.cpp
    src/audio/dsp/McpxEp.cpp
    src/audio/dsp/AudioDsp.cpp
    src/video/xmv/XmvImage.cpp
    src/video/xmv/Wmv2Decoder.cpp
    src/video/xmv/Wmv2Kernels.cpp
    src/video/xmv/XmvDecoder.cpp
)
target_include_directories(fut_core PRIVATE src)

if(FUT_VITA)
    include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
    target_sources(fut_core PRIVATE src/platform/vita/CpuKernels.c)
    # Preserve NaNs, collision thresholds and animation time in game code.
    # Keep scalar tails and NEON groups in the same evaluation order for UV projections.
    set_source_files_properties(src/platform/vita/CpuKernels.c PROPERTIES COMPILE_OPTIONS "-ffast-math;-fno-associative-math;-ffp-contract=off")
    add_executable(fut_vita
        app/game/VitaMain.cpp
        src/platform/sdl/SdlSoundBackend.cpp
        src/platform/sdl/MovieService.cpp
        src/render/TextureDecode.cpp
        src/render/xd3d/VitaDevice.cpp)
    target_include_directories(fut_vita PRIVATE src)
    target_link_options(fut_vita PRIVATE -Wl,--gc-sections -Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/fut_vita.map)
    set(FUT_SCE_ROOM "${CMAKE_CURRENT_SOURCE_DIR}/cmake/vita-sce-room.ld")
    target_link_options(fut_vita PRIVATE "-Wl,-T,${FUT_SCE_ROOM}")
    set_property(TARGET fut_vita APPEND PROPERTY LINK_DEPENDS "${FUT_SCE_ROOM}")
    target_compile_options(fut_vita PRIVATE -g)
    target_compile_options(fut_core PRIVATE -g)
    option(FUT_VITA_LTO "Cross-module CPU optimization" ON)
    if(FUT_VITA_LTO)
        include(CheckIPOSupported)
        check_ipo_supported(RESULT fut_ipo OUTPUT fut_ipo_error LANGUAGES C CXX)
        if(fut_ipo)
            set_property(TARGET fut_core fut_vita PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
            message(STATUS "Futurama: LTO enabled")
        else()
            message(WARNING "Futurama: LTO unavailable: ${fut_ipo_error}")
        endif()
    endif()
    target_link_libraries(fut_vita PRIVATE fut_core SDL3::SDL3-static
        vitaGL vitashark SceShaccCgExt mathneon taihen_stub
        SceGxm_stub SceDisplay_stub SceCtrl_stub ScePower_stub SceAppMgr_stub
        SceSysmodule_stub SceShaccCg_stub SceCommonDialog_stub SceKernelDmacMgr_stub
        SceAvPlayer_stub SceAudio_stub SceAppUtil_stub SceLibKernel_stub ScePvf_stub ScePgf_stub
        jpeg freetype png16 z pthread m)
    vita_create_self(eboot.bin fut_vita UNSAFE)
    # Request +109 MiB of USER_RW RAM through param.sfo (256 -> 365 MiB).
    set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")
    vita_create_vpk(Futurama-Vita-experimental.vpk FUTU00001 eboot.bin
        VERSION 00.56 NAME "Futurama Vita"
        FILE assets/vita/icon0.png sce_sys/icon0.png
             assets/vita/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
             assets/vita/livearea/contents/bg.png sce_sys/livearea/contents/bg.png
             assets/vita/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
             assets/vita/prompts/cross.png prompts/cross.png
             assets/vita/prompts/circle.png prompts/circle.png
             assets/vita/prompts/square.png prompts/square.png
             assets/vita/prompts/triangle.png prompts/triangle.png
             assets/vita/prompts/l1.png prompts/l1.png
             assets/vita/prompts/r1.png prompts/r1.png
             assets/vita/prompts/l2.png prompts/l2.png
             assets/vita/prompts/r2.png prompts/r2.png
             assets/vita/prompts/dpad_left.png prompts/dpad_left.png
             assets/vita/prompts/dpad_right.png prompts/dpad_right.png
             assets/vita/prompts/dpad_up.png prompts/dpad_up.png
             assets/vita/prompts/dpad_down.png prompts/dpad_down.png
             assets/vita/prompts/l.png prompts/l.png
             assets/vita/prompts/r.png prompts/r.png
             assets/vita/prompts/start.png prompts/start.png
             assets/vita/prompts/select.png prompts/select.png
             assets/vita/prompts/select_l.png prompts/select_l.png
             assets/vita/prompts/select_r.png prompts/select_r.png)
    # Avoid a second vita_create_vpk invocation: some SDK versions retain
    # the first macro's -a arguments and then add duplicate ZIP entries.
    # Build the lab explicitly with an independent SFO and fresh output.
    set(lab_sfo "${CMAKE_CURRENT_BINARY_DIR}/futurama-lab-param.sfo")
    set(lab_vpk "${CMAKE_CURRENT_BINARY_DIR}/Futurama-Vita-lab.vpk")
    set(lab_marker "${CMAKE_CURRENT_SOURCE_DIR}/assets/vita/lab.enable")
    set(lab_args -a "${lab_marker}=lab.enable")
    set(lab_inputs "${lab_marker}")
    foreach(file icon0.png livearea/contents/template.xml livearea/contents/bg.png livearea/contents/startup.png)
        set(asset "${CMAKE_CURRENT_SOURCE_DIR}/assets/vita/${file}")
        list(APPEND lab_args -a "${asset}=sce_sys/${file}")
        list(APPEND lab_inputs "${asset}")
    endforeach()
    foreach(icon cross circle square triangle l1 r1 l2 r2 dpad_left dpad_right dpad_up dpad_down l r start select select_l select_r)
        set(asset "${CMAKE_CURRENT_SOURCE_DIR}/assets/vita/prompts/${icon}.png")
        list(APPEND lab_args -a "${asset}=prompts/${icon}.png")
        list(APPEND lab_inputs "${asset}")
    endforeach()
    add_custom_command(OUTPUT "${lab_sfo}"
        COMMAND "${VITA_MKSFOEX}" -d ATTRIBUTE2=12 -s APP_VER=00.56 -s TITLE_ID=FUTL00001
                "Futurama Vita AI Lab" "${lab_sfo}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt"
        VERBATIM)
    add_custom_command(OUTPUT "${lab_vpk}"
        COMMAND "${CMAKE_COMMAND}" -E rm -f "${lab_vpk}.tmp"
        COMMAND "${VITA_PACK_VPK}" ${lab_args} -s "${lab_sfo}" -b "${CMAKE_CURRENT_BINARY_DIR}/eboot.bin" "${lab_vpk}.tmp"
        COMMAND "${CMAKE_COMMAND}" -E rename "${lab_vpk}.tmp" "${lab_vpk}"
        DEPENDS "${lab_sfo}" "${CMAKE_CURRENT_BINARY_DIR}/eboot.bin" ${lab_inputs}
                "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt"
        VERBATIM)
    add_custom_target(futurama_lab_package ALL DEPENDS "${lab_vpk}")
    # Optional human-controlled build: same executable, separate packaged mode.
    set(manual_sfo "${CMAKE_CURRENT_BINARY_DIR}/futurama-manual-param.sfo")
    set(manual_vpk "${CMAKE_CURRENT_BINARY_DIR}/Futurama-Vita-lab-manual.vpk")
    set(manual_marker "${CMAKE_CURRENT_SOURCE_DIR}/assets/vita/lab.manual")
    add_custom_command(OUTPUT "${manual_vpk}"
        COMMAND "${VITA_MKSFOEX}" -d ATTRIBUTE2=12 -s APP_VER=00.56 -s TITLE_ID=FUTL00001
                "Futurama Vita LAB" "${manual_sfo}"
        COMMAND "${CMAKE_COMMAND}" -E rm -f "${manual_vpk}.tmp"
        COMMAND "${VITA_PACK_VPK}" ${lab_args} -a "${manual_marker}=lab.manual"
                -s "${manual_sfo}" -b "${CMAKE_CURRENT_BINARY_DIR}/eboot.bin" "${manual_vpk}.tmp"
        COMMAND "${CMAKE_COMMAND}" -E rename "${manual_vpk}.tmp" "${manual_vpk}"
        DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/eboot.bin" ${lab_inputs} "${manual_marker}"
                "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt"
        VERBATIM)
    add_custom_target(futurama_manual_package DEPENDS "${manual_vpk}")
    add_dependencies(futurama_manual_package futurama_lab_package)
    # Serialize packaging and ensure the common SELF target has finished.
    if(TARGET Futurama-Vita-experimental.vpk-vpk)
        add_dependencies(futurama_lab_package Futurama-Vita-experimental.vpk-vpk)
    else()
        add_dependencies(futurama_lab_package Futurama-Vita-experimental.vpk)
    endif()
    return()
endif()

add_library(fut_render STATIC
    src/platform/sdl/Window.cpp
    src/platform/sdl/GamepadInput.cpp
    src/platform/sdl/Launcher.cpp
    src/platform/sdl/SdlSoundBackend.cpp
    src/platform/sdl/MovieService.cpp
    src/render/TextureDecode.cpp
    src/render/xd3d/D3D11Device.cpp
)
target_include_directories(fut_render PRIVATE src)
if(NOT WIN32)
    target_include_directories(fut_render PUBLIC "${DXVK_DIRECTX_INCLUDE_DIR}" "${DXVK_WINDOWS_INCLUDE_DIR}")
endif()
target_link_libraries(fut_render PUBLIC $<IF:$<BOOL:${WIN32}>,SDL3::SDL3-static,SDL3::SDL3-shared> fut_core)

add_executable(fut_game
    app/game/GameMain.cpp
)
set_target_properties(fut_game PROPERTIES WIN32_EXECUTABLE ON OUTPUT_NAME FuturamaRecomp)
if(MSVC)
    target_link_options(fut_game PRIVATE /ENTRY:mainCRTStartup)
endif()
target_include_directories(fut_game PRIVATE src)
if(WIN32)
    target_link_libraries(fut_game PRIVATE SDL3::SDL3-static fut_core fut_render winmm imm32 version setupapi dinput8 d3d11 dxgi xinput)
else()
    target_link_libraries(fut_game PRIVATE SDL3::SDL3-shared fut_core fut_render "${DXVK_D3D11_LIBRARY}" "${DXVK_DXGI_LIBRARY}")
endif()
if(NOT WIN32)
    install(TARGETS fut_game RUNTIME DESTINATION .)
    foreach(lib "${DXVK_D3D11_LIBRARY}" "${DXVK_DXGI_LIBRARY}")
        get_filename_component(real "${lib}" REALPATH)
        get_filename_component(name "${lib}" NAME)
        install(FILES "${real}" DESTINATION . RENAME "${name}.0")
    endforeach()
    if(TARGET SDL3-shared)
        install(TARGETS SDL3-shared LIBRARY DESTINATION . NAMELINK_SKIP)
    endif()
endif()
