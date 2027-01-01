# Super Mario 3D Land — Nintendo Switch Port (Thin Per-Game Repo)
#
# All generic 3DS HLE, PICA200/deko3d/Vulkan/GL rendering, audio, plugin
# loader, and one-tap updater code lives in `deps/starboard-ctr`.
# All ARM32 -> AArch64 AOT compilation and zero-dependency end-user Switch
# setup tooling lives in `deps/starboard-recomp`.

cmake_minimum_required(VERSION 3.26.0 FATAL_ERROR)

project(Sm3dlSwitch VERSION 0.4.3 LANGUAGES C CXX)

# Auto-stamp `<VERSION>-dev.<5sha>` (<= 15 chars for Switch NACP, valid SemVer)
# unless a release build explicitly passes -DSM3DL_SWITCH_NRO_VERSION=<ver>.
include("${CMAKE_CURRENT_SOURCE_DIR}/deps/starboard-ctr/CMake/StarboardSwitchVersion.cmake")

# Pin title identity & Switch metadata before loading Starboard CTR.
set(STARBOARD_TITLE_NAME "Super Mario 3D Land" CACHE STRING "" FORCE)
set(STARBOARD_TITLE_SLUG "sm3dl" CACHE STRING "" FORCE)
set(STARBOARD_SWITCH_ROOT_DIR "sdmc:/switch/sm3dl" CACHE STRING "" FORCE)
set(STARBOARD_SWITCH_NRO_AUTHOR "Starboard" CACHE STRING "" FORCE)
set(STARBOARD_SWITCH_NRO_ICON "${CMAKE_CURRENT_SOURCE_DIR}/res/switch/icon.jpg" CACHE FILEPATH "")
set(STARBOARD_SWITCH_UPDATE_MANIFEST_URL
    "https://github.com/starboard-nx/sm3dl-switch/releases/latest/download/sm3dl-switch-release.json"
    CACHE STRING "")
set(STARBOARD_RECOMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/deps/starboard-recomp" CACHE PATH "")

# Default Switch release configuration: dump-free runtime NRO + in-console updater.
if(CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch")
    option(SM3DL_DIRECT_AOT_PLUGIN "Build dump-free NRO that loads sm3dl_title_aot.so from SD" ON)
    option(SM3DL_ENABLE_SWITCH_UPDATER "Enable opt-in Settings -> Update game" ON)
endif()

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/deps/starboard-ctr/CMakeLists.txt")
    message(FATAL_ERROR
        "deps/starboard-ctr is missing. Initialise submodules first:\n"
        "  git submodule update --init --recursive")
endif()

add_subdirectory(deps/starboard-ctr "${CMAKE_BINARY_DIR}/starboard-ctr")

# Attach SM3DL-specific title hooks header & out-of-line cheats/co-op TUs.
starboard_ctr_add_title_sources(
    INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/src"
    SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/src/sm3dl_cheats_runtime.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/sm3dl_coop_overlay.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/sm3dl_coop_runtime.cpp"
    HOOKS_HEADER "sm3dl_switch_hooks.h"
    HOOKS_REGISTER "Sm3dlSwitch::RegisterTitleHooks"
)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch")
    foreach(_sm3dl_test IN ITEMS
            sm3dl_cheats_tests
            sm3dl_config_write_tests
            sm3dl_coop_hooks_tests
            sm3dl_coop_overlay_tests
            sm3dl_coop_provider_tests
            sm3dl_coop_route_a_tests)
        set(_test_srcs "${CMAKE_CURRENT_SOURCE_DIR}/tests/${_sm3dl_test}.cpp")
        if(_sm3dl_test STREQUAL "sm3dl_cheats_tests")
            list(APPEND _test_srcs "${CMAKE_CURRENT_SOURCE_DIR}/src/sm3dl_cheats_runtime.cpp")
        elseif(_sm3dl_test STREQUAL "sm3dl_coop_overlay_tests")
            list(APPEND _test_srcs
                "${CMAKE_CURRENT_SOURCE_DIR}/src/sm3dl_cheats_runtime.cpp"
                "${CMAKE_CURRENT_SOURCE_DIR}/src/sm3dl_coop_overlay.cpp"
                "${CMAKE_CURRENT_SOURCE_DIR}/src/sm3dl_coop_runtime.cpp")
        elseif(_sm3dl_test STREQUAL "sm3dl_coop_provider_tests")
            list(APPEND _test_srcs "${CMAKE_CURRENT_SOURCE_DIR}/src/sm3dl_coop_runtime.cpp")
        elseif(_sm3dl_test STREQUAL "sm3dl_coop_route_a_tests")
            list(APPEND _test_srcs
                "${CMAKE_CURRENT_SOURCE_DIR}/src/sm3dl_cheats_runtime.cpp"
                "${CMAKE_CURRENT_SOURCE_DIR}/src/sm3dl_coop_runtime.cpp")
        endif()
        add_executable(${_sm3dl_test} EXCLUDE_FROM_ALL ${_test_srcs})
        target_include_directories(${_sm3dl_test} PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src"
            "${CMAKE_CURRENT_SOURCE_DIR}/deps/starboard-ctr/tools/sm3dl/native_game_runtime"
            "${CMAKE_CURRENT_SOURCE_DIR}/deps/starboard-ctr/runtime/three_ds_recomp/include")
        target_compile_features(${_sm3dl_test} PRIVATE cxx_std_20)
        add_test(NAME ${_sm3dl_test} COMMAND ${_sm3dl_test})
    endforeach()
endif()
