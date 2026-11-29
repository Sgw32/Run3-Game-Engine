cmake_minimum_required(VERSION 3.28)
if(POLICY CMP0207)
    cmake_policy(SET CMP0207 NEW)
endif()

project(
    Run3
    VERSION 0.1.0
    DESCRIPTION "Run3 game engine modernization"
    LANGUAGES C CXX)

include(GNUInstallDirs)

option(RUN3_BUILD_TESTS "Build the Run3 test suite" ON)
option(RUN3_BUILD_TOOLS "Build Run3 developer tools" ON)
option(RUN3_ENABLE_OPTIONAL_DEVICES
       "Enable optional hardware device backends" OFF)
option(RUN3_BUILD_LEGACY "Build the controlled legacy compatibility target" ON)
option(RUN3_ENABLE_SANITIZERS
       "Enable AddressSanitizer and UndefinedBehaviorSanitizer where supported"
       OFF)

option(RUN3_LEGACY_ENABLE_OIS "Enable OIS compatibility" OFF)
option(RUN3_LEGACY_ENABLE_CEGUI "Enable CEGUI compatibility" OFF)
option(RUN3_LEGACY_ENABLE_HYDRAX "Enable Hydrax compatibility" OFF)
option(RUN3_LEGACY_ENABLE_SKYX "Enable SkyX compatibility" OFF)
option(RUN3_LEGACY_ENABLE_DIRECTSHOW "Enable DirectShow compatibility" OFF)
option(RUN3_LEGACY_ENABLE_SERIAL "Enable legacy serial devices" OFF)
option(RUN3_LEGACY_ENABLE_NAMED_PIPES "Enable legacy named pipes" OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(Run3Warnings)
run3_create_warning_targets()

find_package(
    OGRE 14.5.2 EXACT CONFIG REQUIRED
    COMPONENTS Bites Overlay RTShaderSystem)
find_package(Bullet 3.25 EXACT CONFIG REQUIRED)
find_package(Lua 5.4 EXACT REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(pugixml CONFIG REQUIRED)
find_package(SDL2 CONFIG REQUIRED)
# The vcpkg manifest/override is the exact version authority. sol2 3.5.0's
# upstream config advertises its compatibility ABI as 4.0.0, so CMake's EXACT
# package-version check cannot be used reliably here.
find_package(sol2 CONFIG REQUIRED)
find_package(tinyxml2 CONFIG REQUIRED)
find_package(Threads REQUIRED)
find_path(MINIAUDIO_INCLUDE_DIR miniaudio.h REQUIRED)

# Import the user-controlled modern Assimp checkout; do not substitute an older
# package to satisfy the archived OgreAssimp build scripts.
set(ASSIMP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ASSIMP_TOOLS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
set(ASSIMP_INSTALL OFF CACHE BOOL "" FORCE)
set(ASSIMP_NO_EXPORT ON CACHE BOOL "" FORCE)
set(ASSIMP_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ZLIB ON CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
add_subdirectory(assimp EXCLUDE_FROM_ALL)
set(OGREASSIMP_BUILD_TOOL OFF CACHE BOOL "" FORCE)
add_subdirectory(ogre-assimp EXCLUDE_FROM_ALL)

# Step 9A: MyGUI is source-controlled as an exact gitlink. Never search a
# developer installation and never update the checkout from CMake.
set(RUN3_MYGUI_REVISION "8629ea76896fba2d837cffde9fce9f32935a1d11")
set(RUN3_MYGUI_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/mygui")
if(NOT EXISTS "${RUN3_MYGUI_SOURCE_DIR}/MyGUIEngine/CMakeLists.txt")
    message(FATAL_ERROR
            "Pinned MyGUI submodule is missing. Run: git submodule update --init mygui")
endif()
find_package(Git QUIET)
if(Git_FOUND AND EXISTS "${RUN3_MYGUI_SOURCE_DIR}/.git")
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" -C "${RUN3_MYGUI_SOURCE_DIR}" rev-parse HEAD
        OUTPUT_VARIABLE _run3_mygui_head
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE _run3_mygui_revision_result)
    if(NOT _run3_mygui_revision_result EQUAL 0 OR
       NOT _run3_mygui_head STREQUAL RUN3_MYGUI_REVISION)
        message(FATAL_ERROR
                "MyGUI checkout must be ${RUN3_MYGUI_REVISION}; found '${_run3_mygui_head}'")
    endif()
endif()
set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build static project libraries" FORCE)
set(MYGUI_RENDERSYSTEM 3 CACHE STRING "Use Ogre classic" FORCE)
set(MYGUI_BUILD_RENDERSYSTEMS 3 CACHE STRING "Build Ogre platform only" FORCE)
set(MYGUI_USE_FREETYPE OFF CACHE BOOL "Use MyGUI's generated font atlas" FORCE)
set(MYGUI_USE_SYSTEM_PUGIXML ON CACHE BOOL "Use pinned vcpkg pugixml" FORCE)
set(MYGUI_BUILD_DEMOS OFF CACHE BOOL "Disable upstream MyGUI demos" FORCE)
set(MYGUI_BUILD_ADVANCED_DEMOS OFF CACHE BOOL "Disable upstream MyGUI demos" FORCE)
set(MYGUI_BUILD_TOOLS OFF CACHE BOOL "Disable upstream MyGUI tools" FORCE)
set(MYGUI_BUILD_UNITTESTS OFF CACHE BOOL "Disable upstream MyGUI tests" FORCE)
set(MYGUI_BUILD_TEST_APP OFF CACHE BOOL "Disable upstream MyGUI test app" FORCE)
set(MYGUI_BUILD_DOCS OFF CACHE BOOL "Disable upstream MyGUI docs" FORCE)
set(FETCHCONTENT_UPDATES_DISCONNECTED ON CACHE BOOL
    "Never update pinned transitive sources" FORCE)
add_subdirectory("${RUN3_MYGUI_SOURCE_DIR}"
                 "${CMAKE_CURRENT_BINARY_DIR}/mygui" EXCLUDE_FROM_ALL)
if(NOT TARGET MyGUI::MyGUI OR NOT TARGET MyGUI::OgrePlatform)
    message(FATAL_ERROR "Pinned MyGUI did not export MyGUI::MyGUI and MyGUI::OgrePlatform")
endif()

set(_run3_required_ogre_targets
    OgreMain
    OgreBites
    OgreOverlay
    OgreRTShaderSystem
    RenderSystem_GL3Plus
    Plugin_ParticleFX
    Codec_STBI)
if(WIN32)
    find_package(FLAC CONFIG REQUIRED)
    find_package(Vorbis CONFIG REQUIRED)
    list(APPEND _run3_required_ogre_targets RenderSystem_Direct3D11)
endif()
foreach(_target IN LISTS _run3_required_ogre_targets)
    if(NOT TARGET "${_target}")
        message(FATAL_ERROR
                "Pinned Ogre 14.5.2 package does not export ${_target}")
    endif()
endforeach()

# This header-only target proves that new first-party code can be consumed
# without pulling any legacy engine source or local binary SDK into the graph.
add_library(run3_build_info INTERFACE)
add_library(run3::build_info ALIAS run3_build_info)
target_compile_features(run3_build_info INTERFACE cxx_std_17)
target_include_directories(
    run3_build_info
    INTERFACE "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_link_libraries(run3_build_info INTERFACE run3::warnings)

add_library(run3_core STATIC
            source/app/AppPaths.cpp
            source/app/Configuration.cpp
            source/app/EngineClock.cpp
            source/core/Log.cpp
            source/input/Input.cpp
            source/input/InputBindings.cpp)
add_library(run3::core ALIAS run3_core)
target_compile_features(run3_core PUBLIC cxx_std_17)
target_include_directories(
    run3_core PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_link_libraries(run3_core PRIVATE run3::warnings)

# Audiere is the original Run3 music engine.  Keep it as an isolated library:
# map music deliberately does not share the positional effects/voice mixer.
if(WIN32)
    find_path(DUMB_INCLUDE_DIR dumb.h REQUIRED)
    find_library(DUMB_LIBRARY NAMES dumb REQUIRED)
    add_library(run3_audiere STATIC
        audiere/src/basic_source.cpp
        audiere/src/debug.cpp
        audiere/src/device.cpp
        audiere/src/device_ds.cpp
        audiere/src/device_ds_buffer.cpp
        audiere/src/device_ds_stream.cpp
        audiere/src/device_mixer.cpp
        audiere/src/device_mm.cpp
        audiere/src/device_null.cpp
        audiere/src/dumb_resample.cpp
        audiere/src/dxguid.cpp
        audiere/src/file_ansi.cpp
        audiere/src/input.cpp
        audiere/src/input_aiff.cpp
        audiere/src/input_flac.cpp
        audiere/src/input_mod.cpp
        audiere/src/input_mp3.cpp
        audiere/src/input_ogg.cpp
        audiere/src/input_wav.cpp
        audiere/src/loop_point_source.cpp
        audiere/src/memory_file.cpp
        audiere/src/noise.cpp
        audiere/src/resampler.cpp
        audiere/src/sample_buffer.cpp
        audiere/src/sound.cpp
        audiere/src/sound_effect.cpp
        audiere/src/square_wave.cpp
        audiere/src/threads_win32.cpp
        audiere/src/timer_win32.cpp
        audiere/src/tone.cpp
        audiere/src/utility.cpp
        audiere/src/version.cpp
        audiere/src/mpaudec/bits.c
        audiere/src/mpaudec/mpaudec.c)
    add_library(run3::audiere ALIAS run3_audiere)
    target_include_directories(run3_audiere PUBLIC audiere/src
                               PRIVATE "${DUMB_INCLUDE_DIR}")
    target_compile_definitions(run3_audiere
        PRIVATE AUDIERE_EXPORTS DUMB_DECLARE_DEPRECATED HAVE_DSOUND HAVE_WINMM NOMINMAX
                NO_SPEEX)
    target_compile_features(run3_audiere PUBLIC cxx_std_17)
    target_link_libraries(run3_audiere
        PRIVATE run3::warnings "${DUMB_LIBRARY}" FLAC::FLAC
                Vorbis::vorbisfile dsound winmm rpcrt4)
    set_source_files_properties(
        audiere/src/mpaudec/bits.c audiere/src/mpaudec/mpaudec.c
        PROPERTIES COMPILE_OPTIONS "$<$<C_COMPILER_ID:MSVC>:/W0>;$<$<NOT:$<C_COMPILER_ID:MSVC>>:-w>")
endif()

add_library(run3_audio STATIC
            source/audio/Audio.cpp
            source/audio/AudiereMusicPlayer.cpp
            source/audio/MapAudio.cpp
            source/audio/MusicPlayer.cpp
            source/audio/NullAudioBackend.cpp
            source/audio/SoundRuntime.cpp)
add_library(run3::audio ALIAS run3_audio)
target_compile_features(run3_audio PUBLIC cxx_std_17)
target_include_directories(
    run3_audio PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_link_libraries(run3_audio PRIVATE run3::warnings)
if(WIN32)
    target_link_libraries(run3_audio PRIVATE run3::audiere)
endif()

# miniaudio.h remains private to this implementation target. Its implementation
# macro exists in exactly one translation unit; no gameplay/public header sees
# a ma_* type.
add_library(run3_audio_miniaudio STATIC
            source/audio/MiniaudioBackend.cpp
            source/audio/MiniaudioImplementation.cpp)
add_library(run3::audio_miniaudio ALIAS run3_audio_miniaudio)
target_compile_features(run3_audio_miniaudio PUBLIC cxx_std_17)
target_include_directories(run3_audio_miniaudio
                           PRIVATE "${MINIAUDIO_INCLUDE_DIR}")
target_link_libraries(run3_audio_miniaudio
                      PUBLIC run3::audio
                      PRIVATE run3::warnings Threads::Threads ${CMAKE_DL_LIBS})
set_source_files_properties(
    source/audio/MiniaudioImplementation.cpp
    PROPERTIES COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:MSVC>:/W0>;$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-w>")

add_library(run3_sanitizers INTERFACE)
add_library(run3::sanitizers ALIAS run3_sanitizers)
if(RUN3_ENABLE_SANITIZERS)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
        target_compile_options(
            run3_sanitizers INTERFACE -fsanitize=address,undefined
                                      -fno-omit-frame-pointer)
        target_link_options(run3_sanitizers INTERFACE
                            -fsanitize=address,undefined)
    else()
        message(WARNING
                "RUN3_ENABLE_SANITIZERS is unavailable for this compiler; "
                "no sanitizer flags were added")
    endif()
endif()
target_link_libraries(run3_audio PRIVATE run3::sanitizers)
target_link_libraries(run3_audio_miniaudio PRIVATE run3::sanitizers)

add_library(run3_physics STATIC
            source/physics/Physics.cpp
            source/physics/PhysicsQuery.cpp
            source/physics/NullPhysicsBackend.cpp
            source/physics/BulletPhysicsBackend.cpp)
add_library(run3::physics ALIAS run3_physics)
target_compile_features(run3_physics PUBLIC cxx_std_17)
target_include_directories(
    run3_physics PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_link_libraries(
    run3_physics
    PRIVATE run3::warnings run3::sanitizers BulletDynamics BulletCollision
            LinearMath)

add_library(run3_air3 STATIC source/air3/AirPathFind.cpp)
add_library(run3::air3 ALIAS run3_air3)
target_compile_features(run3_air3 PUBLIC cxx_std_17)
target_include_directories(
    run3_air3 PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_link_libraries(run3_air3 PUBLIC run3::physics PRIVATE run3::warnings)

add_library(run3_xml STATIC source/content/XmlParser.cpp
                            source/content/MapDefinition.cpp)
add_library(run3::xml ALIAS run3_xml)
target_compile_features(run3_xml PUBLIC cxx_std_17)
target_include_directories(
    run3_xml PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_link_libraries(run3_xml PUBLIC run3::core
                     PRIVATE run3::warnings tinyxml2::tinyxml2)

add_library(run3_entities STATIC source/gameplay/EntityRegistry.cpp
                                 source/gameplay/MapRuntimeAdapter.cpp)
add_library(run3::entities ALIAS run3_entities)
target_compile_features(run3_entities PUBLIC cxx_std_17)
target_include_directories(
    run3_entities PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_link_libraries(run3_entities PUBLIC run3::xml PRIVATE run3::warnings)

add_library(run3_ui STATIC source/ui/UiModel.cpp)
add_library(run3::ui ALIAS run3_ui)
target_compile_features(run3_ui PUBLIC cxx_std_17)
target_include_directories(
    run3_ui PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_link_libraries(run3_ui PUBLIC run3::core PRIVATE run3::warnings)

# Compile the original Ogre-overlay buttonGUI directly. It remains independent
# from MyGUI; OgreButtonGui.cpp only adapts Run3 input and Lua callbacks.
add_library(run3_ui_buttongui STATIC
            buttonGUI.cpp
            source/ui/OgreButtonGui.cpp)
add_library(run3::ui_buttongui ALIAS run3_ui_buttongui)
target_compile_features(run3_ui_buttongui PUBLIC cxx_std_17)
target_include_directories(
    run3_ui_buttongui
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(
    run3_ui_buttongui PUBLIC run3::ui
    PRIVATE run3::warnings OgreMain OgreOverlay)

# MyGUI and Ogre ownership remain private to this adapter. Gameplay sees only
# the Run3-owned run3::ui interfaces above. The native buttonGUI renderer is a
# separate dependency and is not implemented using MyGUI widgets.
add_library(run3_ui_mygui STATIC source/ui/MyGuiUiSystem.cpp)
add_library(run3::ui_mygui ALIAS run3_ui_mygui)
target_compile_features(run3_ui_mygui PUBLIC cxx_std_17)
target_include_directories(
    run3_ui_mygui PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_link_libraries(
    run3_ui_mygui PUBLIC run3::ui
    PRIVATE run3::warnings run3::ui_buttongui MyGUI::MyGUI
            MyGUI::OgrePlatform OgreMain)

add_library(run3_rendering STATIC source/rendering/OgreEnvironment.cpp
                                source/rendering/OgreCompositorEffects.cpp
                                source/rendering/Lighting.cpp
                                source/rendering/OgreLighting.cpp
                                source/rendering/OgreLightingPost.cpp
                                source/rendering/Run3SceneManager.cpp)
add_library(run3::rendering ALIAS run3_rendering)
target_compile_features(run3_rendering PUBLIC cxx_std_17)
target_include_directories(
    run3_rendering PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_link_libraries(run3_rendering PUBLIC OgreMain
                     PRIVATE run3::warnings OgreRTShaderSystem nlohmann_json::nlohmann_json)

add_library(run3_gameplay STATIC
            source/gameplay/ImportedAssetLoader.cpp
            source/gameplay/ImportedMaterial.cpp
            source/gameplay/DynamicPhysicsScene.cpp
            source/gameplay/LegacyMaterialCatalog.cpp
            source/gameplay/PlayerController.cpp
            source/gameplay/SemiInfiniteWorld.cpp
            source/gameplay/StaticMap.cpp)
add_library(run3::gameplay ALIAS run3_gameplay)
target_compile_features(run3_gameplay PUBLIC cxx_std_17)
target_include_directories(
    run3_gameplay PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_link_libraries(run3_gameplay PUBLIC run3::physics run3::entities run3::rendering
                      PRIVATE run3::warnings OgreMain OgreRTShaderSystem OgreAssimpLoader
                              nlohmann_json::nlohmann_json)

# sol2 and the Lua C API are implementation details of this target. Game and
# content code depend only on the Run3-owned ScriptEngine interface.
add_library(run3_scripting STATIC source/scripting/ScriptEngine.cpp)
add_library(run3::scripting ALIAS run3_scripting)
target_compile_features(run3_scripting PUBLIC cxx_std_17)
target_include_directories(
    run3_scripting
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
    PRIVATE ${LUA_INCLUDE_DIR})
target_link_libraries(
    run3_scripting
    PUBLIC run3::ui
    PRIVATE run3::warnings run3::sanitizers sol2::sol2 ${LUA_LIBRARIES})

add_library(run3_sequence STATIC source/gameplay/SequenceRuntime.cpp
                                source/gameplay/Credits.cpp)
add_library(run3::sequence ALIAS run3_sequence)
target_compile_features(run3_sequence PUBLIC cxx_std_17)
target_include_directories(
    run3_sequence PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_link_libraries(run3_sequence PUBLIC run3::entities run3::scripting
                      PRIVATE run3::warnings run3::sanitizers)

add_library(run3_npcs STATIC source/gameplay/NpcSystem.cpp
                             source/gameplay/NpcFacialAnimation.cpp)
add_library(run3::npcs ALIAS run3_npcs)
target_compile_features(run3_npcs PUBLIC cxx_std_17)
target_include_directories(run3_npcs
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_link_libraries(run3_npcs PUBLIC run3::entities run3::air3 run3::xml
                      PRIVATE run3::warnings run3::sanitizers)

add_library(run3_asset_validation STATIC source/content/AssetValidation.cpp
                                         source/content/Sha256.cpp)
add_library(run3::asset_validation ALIAS run3_asset_validation)
target_compile_features(run3_asset_validation PUBLIC cxx_std_17)
target_include_directories(
    run3_asset_validation
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_link_libraries(
    run3_asset_validation
    PUBLIC run3::xml run3::scripting nlohmann_json::nlohmann_json
    PRIVATE run3::warnings)

if(WIN32 AND RUN3_ENABLE_OPTIONAL_DEVICES)
    set(_run3_optional_device_source source/platform/OptionalDevicesWin32.cpp)
else()
    set(_run3_optional_device_source source/platform/OptionalDevicesNull.cpp)
endif()
add_library(run3_optional_devices STATIC ${_run3_optional_device_source})
add_library(run3::optional_devices ALIAS run3_optional_devices)
target_compile_features(run3_optional_devices PUBLIC cxx_std_17)
target_include_directories(
    run3_optional_devices
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_compile_definitions(
    run3_optional_devices
    PUBLIC RUN3_ENABLE_OPTIONAL_DEVICES=$<BOOL:${RUN3_ENABLE_OPTIONAL_DEVICES}>)
target_link_libraries(run3_optional_devices PUBLIC run3::core
                     PRIVATE run3::warnings)

add_library(run3_ogre_app STATIC
            source/app/Run3App.cpp
            source/content/OgreAssetValidation.cpp
            source/gameplay/OgreSequenceServices.cpp
            source/input/OgreBitesInputAdapter.cpp)
add_library(run3::ogre_app ALIAS run3_ogre_app)
target_compile_features(run3_ogre_app PUBLIC cxx_std_17)
target_include_directories(
    run3_ogre_app
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_link_libraries(
    run3_ogre_app
    PUBLIC run3::core run3::asset_validation OgreMain OgreBites OgreOverlay
           OgreRTShaderSystem run3::gameplay run3::sequence run3::npcs
           run3::audio_miniaudio run3::ui_mygui
    PRIVATE run3::warnings SDL2::SDL2)

if(RUN3_BUILD_LEGACY)
    include(Run3LegacySources)

    if(RUN3_LEGACY_ENABLE_SERIAL OR RUN3_LEGACY_ENABLE_NAMED_PIPES)
        message(FATAL_ERROR
                "Legacy device switches are retired; use the single "
                "RUN3_ENABLE_OPTIONAL_DEVICES gate")
    endif()

    set(_run3_unimplemented_legacy_features
        RUN3_LEGACY_ENABLE_OIS
        RUN3_LEGACY_ENABLE_CEGUI
        RUN3_LEGACY_ENABLE_HYDRAX
        RUN3_LEGACY_ENABLE_SKYX
        RUN3_LEGACY_ENABLE_DIRECTSHOW)
    foreach(_feature IN LISTS _run3_unimplemented_legacy_features)
        if(${_feature})
            message(FATAL_ERROR
                    "${_feature}=ON requested, but Step 3 provides only a "
                    "visible-failure null backend for this subsystem")
        endif()
    endforeach()

    add_library(run3_legacy STATIC
                ${RUN3_LEGACY_REUSABLE_SOURCES}
                source/legacy/LegacyFeatures.cpp
                source/legacy/LegacySmoke.cpp)
    add_library(run3::legacy ALIAS run3_legacy)
    target_compile_features(run3_legacy PUBLIC cxx_std_17)
    target_include_directories(
        run3_legacy
        PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
    target_compile_definitions(
        run3_legacy
        PUBLIC RUN3_LEGACY_ENABLE_OIS=0
               RUN3_LEGACY_ENABLE_CEGUI=0
               RUN3_LEGACY_ENABLE_HYDRAX=0
               RUN3_LEGACY_ENABLE_SKYX=0
               RUN3_LEGACY_ENABLE_DIRECTSHOW=0
               RUN3_LEGACY_ENABLE_SERIAL=0
               RUN3_LEGACY_ENABLE_NAMED_PIPES=0
        PRIVATE NOMINMAX)
    target_link_libraries(run3_legacy PUBLIC run3::core run3::optional_devices
                                             run3::xml OgreMain OgreOverlay)

    # Keep concessions local to untouched legacy translation units. New glue
    # and all other first-party targets retain the normal warning policy.
    if(MSVC)
        target_compile_options(run3_legacy PRIVATE /W3 /permissive
                               /wd4244 /wd4267 /wd4996)
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
        target_compile_options(
            run3_legacy
            PRIVATE -Wall -Wextra -Wpedantic
                    -Wno-deprecated-declarations
                    -Wno-sign-compare
                    -Wno-unused-parameter)
    endif()

    message(STATUS
            "Run3 legacy compatibility subset: "
            "${RUN3_LEGACY_REUSABLE_SOURCE_COUNT}/"
            "${RUN3_LEGACY_VCPROJ_SOURCE_COUNT} vcproj translation units")
endif()

add_executable(run3_shell source/shell_main.cpp)
target_compile_features(run3_shell PRIVATE cxx_std_17)
target_link_libraries(run3_shell PRIVATE run3::warnings run3::ogre_app)
if(UNIX AND NOT APPLE)
    set_property(TARGET run3_shell PROPERTY INSTALL_RPATH "$ORIGIN/../lib")
endif()

add_executable(run3_asset_check source/asset_check_main.cpp)
target_compile_features(run3_asset_check PRIVATE cxx_std_17)
target_link_libraries(run3_asset_check PRIVATE run3::warnings run3::ogre_app)
if(UNIX AND NOT APPLE)
    set_property(TARGET run3_asset_check PROPERTY INSTALL_RPATH "$ORIGIN/../lib")
endif()

if(RUN3_BUILD_TOOLS)
    add_executable(run3_build_probe source/build_probe_main.cpp)
    target_link_libraries(run3_build_probe PRIVATE run3::build_info)

    add_executable(run3_entity_inventory source/entity_inventory_main.cpp)
    target_compile_features(run3_entity_inventory PRIVATE cxx_std_17)
    target_link_libraries(run3_entity_inventory
                          PRIVATE run3::warnings run3::entities)

    # Isolated Ogre proof for the legacy computer-display architecture. This
    # target deliberately links no Run3 engine, gameplay, Lua, or MyGUI code.
    add_executable(run3_ogre_overlay_rtt_demo
                   samples/OgreOverlayRtt/main.cpp)
    target_compile_features(run3_ogre_overlay_rtt_demo PRIVATE cxx_std_17)
    target_compile_definitions(
        run3_ogre_overlay_rtt_demo
        PRIVATE RUN3_RTT_DEMO_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(
        run3_ogre_overlay_rtt_demo
        PRIVATE run3::warnings OgreMain OgreBites OgreOverlay
                OgreRTShaderSystem)
endif()

# Keep CMake's conventional BUILD_TESTING cache entry synchronized with the
# Run3-owned option so downstream tooling and IDEs still understand the build.
set(BUILD_TESTING "${RUN3_BUILD_TESTS}" CACHE BOOL "Enable CTest targets" FORCE)
include(CTest)

if(RUN3_BUILD_TESTS)
    find_package(Catch2 3 CONFIG REQUIRED)
    find_package(Python3 3.10 COMPONENTS Interpreter REQUIRED)

    add_executable(run3_build_probe_tests tests/build_probe_tests.cpp)
    target_link_libraries(
        run3_build_probe_tests
        PRIVATE run3::build_info Catch2::Catch2WithMain)

    include(Catch)
    catch_discover_tests(run3_build_probe_tests)

    add_executable(run3_runtime_tests tests/runtime_tests.cpp)
    target_link_libraries(
        run3_runtime_tests
        PRIVATE run3::warnings run3::core run3::ogre_app
                run3::optional_devices
                Catch2::Catch2WithMain)
    catch_discover_tests(run3_runtime_tests
                         TEST_PREFIX "run3_runtime."
                         PROPERTIES LABELS "runtime")

    add_executable(run3_audio_tests tests/audio_tests.cpp)
    if(WIN32)
        target_sources(run3_audio_tests PRIVATE tests/audiere_sync_tests.cpp)
        target_link_libraries(run3_audio_tests PRIVATE run3::audiere)
    endif()
    target_compile_features(run3_audio_tests PRIVATE cxx_std_17)
    target_compile_definitions(
        run3_audio_tests
        PRIVATE RUN3_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(
        run3_audio_tests
        PRIVATE run3::warnings run3::sanitizers run3::audio_miniaudio
                Catch2::Catch2WithMain)
    catch_discover_tests(run3_audio_tests
                         TEST_PREFIX "run3_audio."
                         PROPERTIES LABELS "audio;step7")
    add_test(
        NAME run3_audio.legacy-dependency-boundary
        COMMAND
            "${CMAKE_COMMAND}"
            "-DRUN3_SOURCE_ROOT=${CMAKE_CURRENT_SOURCE_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckAudioBoundary.cmake")
    set_tests_properties(run3_audio.legacy-dependency-boundary
                         PROPERTIES LABELS "audio;step7")
    add_test(
        NAME run3_audio.conversion-inventory
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_audio_conversion.py"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/convert_audio.py")
    set_tests_properties(run3_audio.conversion-inventory
                         PROPERTIES LABELS "audio;step7")

    add_executable(run3_asset_validation_tests
                   tests/asset_validation_tests.cpp)
    target_compile_definitions(
        run3_asset_validation_tests
        PRIVATE
            "RUN3_ASSET_FIXTURE_ROOT=\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/content\"")
    target_link_libraries(
        run3_asset_validation_tests
        PRIVATE run3::warnings run3::asset_validation
                Catch2::Catch2WithMain)
    catch_discover_tests(run3_asset_validation_tests
                         TEST_PREFIX "run3_assets."
                         PROPERTIES LABELS "assets")

    add_executable(run3_step8_tests tests/step8_tests.cpp)
    target_compile_features(run3_step8_tests PRIVATE cxx_std_17)
    target_compile_definitions(
        run3_step8_tests
        PRIVATE RUN3_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(
        run3_step8_tests
        PRIVATE run3::warnings run3::xml run3::scripting
                Catch2::Catch2WithMain)
    catch_discover_tests(run3_step8_tests
                         TEST_PREFIX "run3_step8."
                         PROPERTIES LABELS "step8;xml;lua")

    add_executable(run3_step8b_tests tests/step8b_entity_tests.cpp)
    target_compile_features(run3_step8b_tests PRIVATE cxx_std_17)
    target_compile_definitions(
        run3_step8b_tests
        PRIVATE RUN3_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(
        run3_step8b_tests
        PRIVATE run3::warnings run3::entities Catch2::Catch2WithMain)
    catch_discover_tests(run3_step8b_tests
                         TEST_PREFIX "run3_step8b."
                         PROPERTIES LABELS "step8b;entities;xml")

    add_executable(run3_step8c_tests tests/step8c_sequence_tests.cpp)
    target_compile_features(run3_step8c_tests PRIVATE cxx_std_17)
    target_compile_definitions(
        run3_step8c_tests
        PRIVATE RUN3_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(
        run3_step8c_tests
        PRIVATE run3::warnings run3::sequence run3::npcs Catch2::Catch2WithMain)
    catch_discover_tests(run3_step8c_tests
                         TEST_PREFIX "run3_step8c."
                         PROPERTIES LABELS "step8c;sequence;entities")

    add_executable(run3_step8d_tests tests/step8d_npc_tests.cpp)
    target_compile_features(run3_step8d_tests PRIVATE cxx_std_17)
    target_compile_definitions(run3_step8d_tests
        PRIVATE RUN3_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(run3_step8d_tests
        PRIVATE run3::warnings run3::npcs Catch2::Catch2WithMain)
    catch_discover_tests(run3_step8d_tests
        TEST_PREFIX "run3_step8d."
        PROPERTIES LABELS "step8d;npc;entities")

    add_executable(run3_step8e_tests tests/step8e_presentation_tests.cpp)
    target_compile_features(run3_step8e_tests PRIVATE cxx_std_17)
    target_compile_definitions(run3_step8e_tests
        PRIVATE RUN3_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(run3_step8e_tests
        PRIVATE run3::warnings run3::sequence Catch2::Catch2WithMain)
    catch_discover_tests(run3_step8e_tests
        TEST_PREFIX "run3_step8e."
        PROPERTIES LABELS "step8e;presentation;entities")

    add_executable(run3_step9a_tests tests/step9a_ui_tests.cpp)
    add_executable(run3_assimp_tests tests/imported_asset_tests.cpp)
    target_compile_definitions(run3_assimp_tests PRIVATE RUN3_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(run3_assimp_tests PRIVATE run3::gameplay OgreAssimpLoader Catch2::Catch2WithMain)
    catch_discover_tests(run3_assimp_tests TEST_PREFIX "run3_assimp." PROPERTIES LABELS "assimp")
    add_executable(run3_step9b_tests tests/step9b_lighting_tests.cpp
                                   tests/ogre_resource_lifecycle_tests.cpp)
    if(WIN32)
        target_sources(run3_step9b_tests PRIVATE tests/resonant_shader_tests.cpp)
        target_link_libraries(run3_step9b_tests PRIVATE d3d11 d3dcompiler)
    endif()
    target_compile_definitions(run3_step9b_tests PRIVATE RUN3_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(run3_step9b_tests PRIVATE run3::warnings run3::gameplay
                          OgreOverlay OgreRTShaderSystem Catch2::Catch2WithMain)
    catch_discover_tests(run3_step9b_tests TEST_PREFIX "run3_step9b."
                        PROPERTIES LABELS "step9b;lighting")
    target_compile_features(run3_step9a_tests PRIVATE cxx_std_17)
    target_compile_definitions(run3_step9a_tests
        PRIVATE RUN3_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(run3_step9a_tests
        PRIVATE run3::warnings run3::ui run3::scripting Catch2::Catch2WithMain)
    catch_discover_tests(run3_step9a_tests
        TEST_PREFIX "run3_step9a."
        PROPERTIES LABELS "step9a;ui;lua")
    add_test(
        NAME run3_step9a.shader-boundary
        COMMAND "${CMAKE_COMMAND}"
                "-DRUN3_SOURCE_ROOT=${CMAKE_CURRENT_SOURCE_DIR}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckStep9AShaders.cmake")
    set_tests_properties(run3_step9a.shader-boundary
                         PROPERTIES LABELS "step9a;shaders")
    add_test(
        NAME run3_step8.legacy-boundary
        COMMAND
            "${CMAKE_COMMAND}"
            "-DRUN3_SOURCE_ROOT=${CMAKE_CURRENT_SOURCE_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckStep8Boundary.cmake")
    set_tests_properties(run3_step8.legacy-boundary
                         PROPERTIES LABELS "step8;xml;lua")

    add_executable(run3_physics_tests tests/physics_mapping_tests.cpp)
    target_compile_features(run3_physics_tests PRIVATE cxx_std_17)
    target_link_libraries(
        run3_physics_tests
        PRIVATE run3::warnings run3::sanitizers run3::physics
                Catch2::Catch2WithMain)
    catch_discover_tests(run3_physics_tests
                         TEST_PREFIX "run3_physics."
                         PROPERTIES LABELS "physics")

    add_executable(run3_player_tests tests/player_controller_tests.cpp)
    target_compile_features(run3_player_tests PRIVATE cxx_std_17)
    target_compile_definitions(
        run3_player_tests
        PRIVATE RUN3_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(
        run3_player_tests
        PRIVATE run3::warnings run3::sanitizers run3::core run3::gameplay
                Catch2::Catch2WithMain)
    catch_discover_tests(run3_player_tests
                         TEST_PREFIX "run3_player."
                         PROPERTIES LABELS "physics;step6b")

    add_executable(run3_step6c_tests tests/step6c_physics_tests.cpp)
    target_compile_features(run3_step6c_tests PRIVATE cxx_std_17)
    target_compile_definitions(
        run3_step6c_tests
        PRIVATE RUN3_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(
        run3_step6c_tests
        PRIVATE run3::warnings run3::sanitizers run3::core run3::physics
                run3::air3 run3::gameplay Catch2::Catch2WithMain)
    catch_discover_tests(run3_step6c_tests
                         TEST_PREFIX "run3_step6c."
                         PROPERTIES LABELS "physics;step6c")
    add_test(
        NAME run3_physics.backend-header-isolation
        COMMAND
            "${CMAKE_COMMAND}"
            "-DRUN3_SOURCE_ROOT=${CMAKE_CURRENT_SOURCE_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckPhysicsBoundary.cmake")
    set_tests_properties(run3_physics.backend-header-isolation
                         PROPERTIES LABELS "physics")
    add_test(
        NAME run3_player.public-header-boundary
        COMMAND
            "${CMAKE_COMMAND}"
            "-DRUN3_SOURCE_ROOT=${CMAKE_CURRENT_SOURCE_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckStep6BBoundary.cmake")
    set_tests_properties(run3_player.public-header-boundary
                         PROPERTIES LABELS "physics;step6b")
    add_test(
        NAME run3_physics.step6c-live-newton-boundary
        COMMAND
            "${CMAKE_COMMAND}"
            "-DRUN3_SOURCE_ROOT=${CMAKE_CURRENT_SOURCE_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckStep6CBoundary.cmake")
    set_tests_properties(run3_physics.step6c-live-newton-boundary
                         PROPERTIES LABELS "physics;step6c")

    add_executable(run3_converter_stub tests/converter_stub.cpp)
    target_compile_features(run3_converter_stub PRIVATE cxx_std_17)
    target_link_libraries(run3_converter_stub PRIVATE run3::warnings)
    add_test(
        NAME run3_assets.conversion-wrapper
        COMMAND
            "${CMAKE_COMMAND}"
            "-DRUN3_CMAKE=${CMAKE_COMMAND}"
            "-DRUN3_WRAPPER=${CMAKE_CURRENT_SOURCE_DIR}/cmake/ConvertOgreAsset.cmake"
            "-DRUN3_CONVERTER=$<TARGET_FILE:run3_converter_stub>"
            "-DRUN3_TEST_ROOT=${CMAKE_BINARY_DIR}/conversion-wrapper-test/$<CONFIG>"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/TestOgreConversionWrapper.cmake")
    set_tests_properties(run3_assets.conversion-wrapper
                         PROPERTIES LABELS "assets")

    if(RUN3_BUILD_LEGACY)
        add_executable(run3_legacy_compile_tests
                       tests/legacy_compile_tests.cpp)
        target_link_libraries(
            run3_legacy_compile_tests
            PRIVATE run3::warnings run3::legacy Catch2::Catch2WithMain)
        catch_discover_tests(run3_legacy_compile_tests
                             TEST_PREFIX "run3_legacy."
                             PROPERTIES LABELS "legacy-compile-smoke")
    endif()

    set(_run3_can_smoke_test FALSE)
    if(WIN32 OR (UNIX AND DEFINED ENV{DISPLAY} AND NOT "$ENV{DISPLAY}" STREQUAL ""))
        set(_run3_can_smoke_test TRUE)
    endif()

    if(_run3_can_smoke_test)
        set(_run3_test_install "${CMAKE_BINARY_DIR}/test-install")
        add_test(
            NAME run3_shell.install
            COMMAND "${CMAKE_COMMAND}" --install "${CMAKE_BINARY_DIR}"
                    --prefix "${_run3_test_install}" --config "$<CONFIG>")
        set_tests_properties(run3_shell.install
                             PROPERTIES FIXTURES_SETUP run3_shell_installed)

        if(WIN32)
            set(_run3_smoke_renderer d3d11)
        else()
            set(_run3_smoke_renderer gl3plus)
        endif()
        set(_run3_lighting_renderers "${_run3_smoke_renderer}")
        if(WIN32)
            list(APPEND _run3_lighting_renderers gl3plus)
        endif()
        foreach(_renderer IN LISTS _run3_lighting_renderers)
            foreach(_pipeline legacy-forward deferred pbr fast-forward)
                add_test(NAME "run3_lighting.${_renderer}.${_pipeline}"
                    COMMAND "${CMAKE_COMMAND}"
                        "-DRUN3_PROGRAM=${_run3_test_install}/bin/run3_shell${CMAKE_EXECUTABLE_SUFFIX}"
                        "-DRUN3_USER_DIR=${CMAKE_BINARY_DIR}/lighting-test-${_renderer}-${_pipeline}"
                        "-DRUN3_RENDERER=${_renderer}" "-DRUN3_PIPELINE=${_pipeline}"
                        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/RunLightingSmoke.cmake")
                set_tests_properties("run3_lighting.${_renderer}.${_pipeline}" PROPERTIES
                    FIXTURES_REQUIRED run3_shell_installed TIMEOUT 100 RUN_SERIAL TRUE LABELS "step9b;lighting;shaders")
            endforeach()
        endforeach()
        add_test(
            NAME run3_shell.smoke
            COMMAND
                "${CMAKE_COMMAND}"
                "-DRUN3_PROGRAM=${_run3_test_install}/bin/run3_shell${CMAKE_EXECUTABLE_SUFFIX}"
                "-DRUN3_RENDERER=${_run3_smoke_renderer}"
                "-DRUN3_WORKING_DIR=${CMAKE_BINARY_DIR}/test-run-cwd"
                "-DRUN3_USER_DIR=${CMAKE_BINARY_DIR}/test-user"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/RunShellSmoke.cmake")
        set_tests_properties(
            run3_shell.smoke
            PROPERTIES FIXTURES_REQUIRED run3_shell_installed
                       TIMEOUT 60)

        # Windows packages both portable renderers. Keep GL3+ in the installed
        # smoke matrix instead of relying on an occasional manual launch.
        if(WIN32)
            add_test(
                NAME run3_shell.gl3plus-smoke
                COMMAND
                    "${CMAKE_COMMAND}"
                    "-DRUN3_PROGRAM=${_run3_test_install}/bin/run3_shell${CMAKE_EXECUTABLE_SUFFIX}"
                    "-DRUN3_RENDERER=gl3plus"
                    "-DRUN3_WORKING_DIR=${CMAKE_BINARY_DIR}/test-gl3plus-run-cwd"
                    "-DRUN3_USER_DIR=${CMAKE_BINARY_DIR}/test-gl3plus-user"
                    "-DRUN3_AUDIO_BACKEND=null"
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/RunShellSmoke.cmake")
            set_tests_properties(
                run3_shell.gl3plus-smoke
                PROPERTIES FIXTURES_REQUIRED run3_shell_installed
                           TIMEOUT 60
                           LABELS "step9a;shaders;gl3plus")
        endif()

        add_test(
            NAME run3_shell.null-audio-smoke
            COMMAND
                "${CMAKE_COMMAND}"
                "-DRUN3_PROGRAM=${_run3_test_install}/bin/run3_shell${CMAKE_EXECUTABLE_SUFFIX}"
                "-DRUN3_RENDERER=${_run3_smoke_renderer}"
                "-DRUN3_WORKING_DIR=${CMAKE_BINARY_DIR}/test-null-audio-run-cwd"
                "-DRUN3_USER_DIR=${CMAKE_BINARY_DIR}/test-null-audio-user"
                "-DRUN3_AUDIO_BACKEND=null"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/RunShellSmoke.cmake")
        set_tests_properties(
            run3_shell.null-audio-smoke
            PROPERTIES FIXTURES_REQUIRED run3_shell_installed
                       TIMEOUT 60
                       LABELS "audio;step7")

        add_test(
            NAME run3_asset_check.fixture
            COMMAND
                "${CMAKE_COMMAND}"
                "-DRUN3_PROGRAM=${_run3_test_install}/bin/run3_asset_check${CMAKE_EXECUTABLE_SUFFIX}"
                "-DRUN3_RENDERER=${_run3_smoke_renderer}"
                "-DRUN3_WORKING_DIR=${CMAKE_BINARY_DIR}/asset-test-run-cwd"
                "-DRUN3_USER_DIR=${CMAKE_BINARY_DIR}/asset-test-user"
                "-DRUN3_CONTENT_ROOT=${_run3_test_install}/${CMAKE_INSTALL_DATADIR}/run3/validation-fixture"
                "-DRUN3_MANIFEST=${_run3_test_install}/${CMAKE_INSTALL_DATADIR}/run3/validation-fixture/manifest.json"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/RunAssetCheckSmoke.cmake")
        set_tests_properties(
            run3_asset_check.fixture
            PROPERTIES FIXTURES_REQUIRED run3_shell_installed
                       TIMEOUT 90
                       LABELS "assets")
    else()
        message(STATUS
                "run3_shell smoke test disabled: this host has no graphical display")
    endif()
endif()

install(TARGETS run3_shell run3_asset_check
        RUNTIME_DEPENDENCY_SET run3_runtime_dependencies
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
set(_run3_plugin_targets
    RenderSystem_GL3Plus
    Plugin_ParticleFX
    Codec_STBI)
if(WIN32)
    list(PREPEND _run3_plugin_targets RenderSystem_Direct3D11)
    set(_run3_plugin_destination "${CMAKE_INSTALL_BINDIR}/plugins")
    set(_run3_plugin_folder "./plugins")
else()
    set(_run3_plugin_destination "${CMAKE_INSTALL_LIBDIR}/run3/plugins")
    set(_run3_plugin_folder "../${CMAKE_INSTALL_LIBDIR}/run3/plugins")
endif()

install(
    IMPORTED_RUNTIME_ARTIFACTS ${_run3_plugin_targets}
    RUNTIME_DEPENDENCY_SET run3_runtime_dependencies
    RUNTIME DESTINATION "${_run3_plugin_destination}"
    LIBRARY DESTINATION "${_run3_plugin_destination}")

if(WIN32)
    set(_run3_system_dependency_excludes
        ".*[\\/][Ss]ystem32[\\/].*"
        ".*[\\/][Ss]ys[Ww][Oo][Ww]64[\\/].*")
    # vcpkg's Windows app-local deployment places the complete DLL closure
    # beside the build-tree executable. Searching that one directory avoids
    # ambiguous duplicates between app-local and vcpkg's package bin folder.
    set(_run3_dependency_search_args
        DIRECTORIES "$<TARGET_FILE_DIR:run3_shell>")

    # Ninja builds are often configured from a plain PowerShell where
    # dumpbin.exe is not on PATH during `cmake --install`. It is installed
    # beside MSVC's linker, whose absolute path CMake already knows. Preserve
    # that reviewed tool path in the generated install script instead of
    # allowing file(GET_RUNTIME_DEPENDENCIES) to fall back to missing objdump.
    get_filename_component(_run3_msvc_tool_dir "${CMAKE_LINKER}" DIRECTORY)
    find_program(_run3_dumpbin NAMES dumpbin.exe dumpbin
                 HINTS "${_run3_msvc_tool_dir}" NO_DEFAULT_PATH)
    if(_run3_dumpbin)
        string(CONCAT _run3_runtime_tool_code
            "set(CMAKE_GET_RUNTIME_DEPENDENCIES_PLATFORM \"windows+pe\")\n"
            "set(CMAKE_GET_RUNTIME_DEPENDENCIES_TOOL \"dumpbin\")\n"
            "set(CMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND \"${_run3_dumpbin}\")")
        install(CODE "${_run3_runtime_tool_code}")
    endif()
else()
    set(_run3_system_dependency_excludes
        "^/lib/.*"
        "^/lib64/.*"
        "^/usr/lib/.*"
        "^/usr/lib64/.*")
    set(_run3_dependency_search_args
        DIRECTORIES "$<TARGET_FILE_DIR:OgreMain>"
                    "$<TARGET_FILE_DIR:OgreBites>")
endif()
install(
    RUNTIME_DEPENDENCY_SET run3_runtime_dependencies
    ${_run3_dependency_search_args}
    PRE_EXCLUDE_REGEXES "api-ms-.*" "ext-ms-.*"
    POST_EXCLUDE_REGEXES ${_run3_system_dependency_excludes}
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}")

string(CONCAT _run3_plugins_config
    "# Generated for the installed Run3 renderer shell.\n"
    "PluginFolder=${_run3_plugin_folder}\n")
if(WIN32)
    string(APPEND _run3_plugins_config
           "Plugin=RenderSystem_Direct3D11\n")
endif()
string(APPEND _run3_plugins_config
       "Plugin=RenderSystem_GL3Plus\n"
       "Plugin=Plugin_ParticleFX\n"
       "Plugin=Codec_STBI\n")
file(GENERATE
     OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/plugins.cfg"
     CONTENT "${_run3_plugins_config}")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/plugins.cfg"
        DESTINATION "${CMAKE_INSTALL_BINDIR}")

install(DIRECTORY "${OGRE_MEDIA_DIR}/Main"
                  "${OGRE_MEDIA_DIR}/RTShaderLib"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/run3/Media")
install(DIRECTORY "${RUN3_MYGUI_SOURCE_DIR}/Media/MyGUI_Media"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/run3/Media")
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/media/Lighting"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/run3/Media")
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/media/LegacyCompositors"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/run3/Media")
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/config/"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/run3/config")
install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/OgreSDK/Media/materials/scripts/StdQuad_vp.program"
        "${CMAKE_CURRENT_SOURCE_DIR}/OgreSDK/Media/materials/scripts/Bloom2.material"
        "${CMAKE_CURRENT_SOURCE_DIR}/OgreSDK/Media/materials/scripts/Examples.compositor"
        "${CMAKE_CURRENT_SOURCE_DIR}/OgreSDK/Media/materials/programs/HLSL_Cg/StdQuad_vp.cg"
        "${CMAKE_CURRENT_SOURCE_DIR}/OgreSDK/Media/materials/programs/HLSL_Cg/Blur_vs11.cg"
        "${CMAKE_CURRENT_SOURCE_DIR}/OgreSDK/Media/materials/programs/HLSL_Cg/BlurH_ps20.cg"
        "${CMAKE_CURRENT_SOURCE_DIR}/OgreSDK/Media/materials/programs/HLSL_Cg/BlurV_ps20.cg"
        "${CMAKE_CURRENT_SOURCE_DIR}/OgreSDK/Media/materials/programs/HLSL_Cg/BrightBloom2_ps20.cg"
        "${CMAKE_CURRENT_SOURCE_DIR}/OgreSDK/Media/materials/programs/HLSL_Cg/Bloom2_ps20.cg"
        "${CMAKE_CURRENT_SOURCE_DIR}/OgreSDK/Media/materials/programs/GLSL/StdQuad_vp.glsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/OgreSDK/Media/materials/programs/GLSL/StdQuad_Tex2_vp.glsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/OgreSDK/Media/materials/programs/GLSL/StdQuad_Tex2a_vp.glsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/OgreSDK/Media/materials/programs/GLSL/Blur_vs.glsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/OgreSDK/Media/materials/programs/GLSL/BlurH_ps20.glsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/OgreSDK/Media/materials/programs/GLSL/BlurV_ps20.glsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/OgreSDK/Media/materials/programs/GLSL/BrightBloom2_ps20.glsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/OgreSDK/Media/materials/programs/GLSL/Bloom2_ps20.glsl"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/run3/Media/LegacyCompositors")
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/content/"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/run3/validation-fixture")
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/content/manifests/"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/run3/manifests")

message(STATUS "Run3 build tests: ${RUN3_BUILD_TESTS}")
message(STATUS "Run3 developer tools: ${RUN3_BUILD_TOOLS}")
message(STATUS "Run3 optional devices: ${RUN3_ENABLE_OPTIONAL_DEVICES}")
message(STATUS "Run3 sanitizers: ${RUN3_ENABLE_SANITIZERS}")
message(STATUS "Run3 Ogre: ${OGRE_VERSION} (${OGRE_DIR})")
message(STATUS "Run3 Bullet: ${BULLET_VERSION_STRING} (${BULLET_ROOT_DIR})")
message(STATUS "Run3 miniaudio: 0.11.25 (${MINIAUDIO_INCLUDE_DIR})")
message(STATUS "Run3 MyGUI: ${RUN3_MYGUI_REVISION} (${RUN3_MYGUI_SOURCE_DIR})")
