cmake_minimum_required(VERSION 3.20)
project(MegaMan2Recomp C CXX)
set(NESRECOMP_GAME_VERSION "1.0.5" CACHE STRING "Game release version")
set(NESRECOMP_MOD_AUTHOR "mstan")

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

set(NESRECOMP_ROOT "${CMAKE_SOURCE_DIR}/nesrecomp" CACHE PATH "NESRecomp engine checkout")
set(NESRECOMP_ROM "" CACHE FILEPATH "Original North American Mega Man 2 ROM")
if(NOT NESRECOMP_ROM AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Mega Man 2 (USA).nes")
    set(NESRECOMP_ROM "${CMAKE_CURRENT_SOURCE_DIR}/Mega Man 2 (USA).nes" CACHE FILEPATH "Original Mega Man 2 ROM" FORCE)
endif()
if(NOT EXISTS "${NESRECOMP_ROM}")
    message(FATAL_ERROR "Supply Mega Man 2 (USA).nes beside CMakeLists.txt or set NESRECOMP_ROM")
endif()

find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
# The character art is part of the trusted mod, including headless/netplay
# launches. Generate its immutable bytes from the credited package asset.
set(mm2_proto_png "${CMAKE_CURRENT_SOURCE_DIR}/mods/preloaded/packages/mega-man-2-usa.character.protoman/1.0.0/assets/protoman.png")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${mm2_proto_png}")
set(mm2_proto_jump_png "${CMAKE_CURRENT_SOURCE_DIR}/mods/preloaded/packages/mega-man-2-usa.character.protoman/1.0.0/assets/jump-open.png")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${mm2_proto_jump_png}")
file(READ "${mm2_proto_jump_png}" MM2_PROTO_JUMP_PNG_BYTES HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1,\n" MM2_PROTO_JUMP_PNG_BYTES "${MM2_PROTO_JUMP_PNG_BYTES}")
file(READ "${mm2_proto_png}" MM2_PROTO_PNG_BYTES HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1,\n" MM2_PROTO_PNG_BYTES "${MM2_PROTO_PNG_BYTES}")
set(mm2_bass_png "${CMAKE_CURRENT_SOURCE_DIR}/mods/preloaded/packages/mega-man-2-usa.character.protoman/1.0.0/assets/bass.png")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${mm2_bass_png}")
file(READ "${mm2_bass_png}" MM2_BASS_PNG_BYTES HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1,\n" MM2_BASS_PNG_BYTES "${MM2_BASS_PNG_BYTES}")
configure_file(src/mm2_proto_sheet.h.in "${CMAKE_CURRENT_BINARY_DIR}/mm2_proto_sheet.h" @ONLY)
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/rom_profile.py" "${NESRECOMP_ROM}"
    RESULT_VARIABLE profile_result OUTPUT_VARIABLE profile OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT profile_result EQUAL 0)
    message(FATAL_ERROR "Mega Man 2 ROM profile validation failed")
endif()
list(GET profile 0 megaman2_region)
list(GET profile 1 megaman2_variant)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/rom_profile.py" "${NESRECOMP_ROM}")

# Observed native coverage for this payload (`--miss-log`); a build input.
set(NESRECOMP_CYCLE_SEEDS "${CMAKE_CURRENT_SOURCE_DIR}/cyc_seeds_${megaman2_variant}.txt" CACHE FILEPATH
    "Cycle seed file (observed instruction starts)")
set(NESRECOMP_HOST_COMPILER "" CACHE FILEPATH "Optional prebuilt host compiler")
if(NOT EXISTS "${NESRECOMP_ROOT}/runner/cyc/project.cmake")
    message(FATAL_ERROR "Mega Man 2 requires the cycle engine; set NESRECOMP_ROOT to a current NESRecomp checkout")
endif()

# Host-side sources of the mods (each mod's own files; merged by src/mm2_host.c).
set(MM2_HOST_EXTRAS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_net.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_coop.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_coop_menu.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_coop_weapons.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_coop_spawn.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_coop_overflow.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_coop_view.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_host.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_ws.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_ws_world.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_ws_sprites.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_ws_game.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_ws_preview.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/mods/widescreen_plugin.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/mods/noflicker_plugin.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_bp_core.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_bp_donor.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_bp_slide.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_bp_charge.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_bp_audio.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_bp_tiles.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_proto.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_weapons.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/mods/weapons_plugin.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/mods/protoman_plugin.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/mods/coop_plugin.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/mods/backports_plugin.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mm2_slowdown.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/mods/slowdown_plugin.c")

message(STATUS "Mega Man 2: ${megaman2_variant} payload, ${megaman2_region} timing")
include("${NESRECOMP_ROOT}/runner/cyc/project.cmake")
nesrecomp_add_cycle_game(MegaMan2Recomp
    ROM "${NESRECOMP_ROM}"
    GAME_CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/game.toml"
    RECOMPILER "${NESRECOMP_HOST_COMPILER}"
    SEED_FILE "${NESRECOMP_CYCLE_SEEDS}"
    GAME_ID "mega-man-2-${megaman2_variant}"
    PLAYERS 3
    REGION "${megaman2_region}"
    BOXART "${CMAKE_CURRENT_SOURCE_DIR}/boxart.tga"
    WIDESCREEN WIDESCREEN_OPTIONS "${CMAKE_CURRENT_SOURCE_DIR}/mods/widescreen_options.toml"
    INTERPOLATION
    HOST_EXTRAS ${MM2_HOST_EXTRAS})
target_compile_definitions(MegaMan2Recomp PRIVATE MM2_HAS_WIDESCREEN=1)
target_include_directories(MegaMan2Recomp PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" "${CMAKE_CURRENT_BINARY_DIR}" "${NESRECOMP_ROOT}/runner/src")

# The preloaded mod catalog beside the executable (packages only: the player's
# selection, state.toml, is written there by the launcher).
add_custom_command(TARGET MegaMan2Recomp POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/mods/preloaded" "$<TARGET_FILE_DIR:MegaMan2Recomp>/mods"
    COMMENT "Staging the preloaded mod packages")

# Online co-op: this title opts in to the engine's netplay.
nesrecomp_enable_recomp_net(MegaMan2Recomp)
# Three local seats, but rooms seat two players (mm2_net.c): never offer a third.
get_target_property(mm2_definitions MegaMan2Recomp COMPILE_DEFINITIONS)
list(REMOVE_ITEM mm2_definitions NESRECOMP_GAME_PLAYERS=3)
set_target_properties(MegaMan2Recomp PROPERTIES COMPILE_DEFINITIONS "${mm2_definitions};NESRECOMP_GAME_PLAYERS=2")

# Disposable rollback fixtures never enter a production build.
option(MM2_NETPLAY_TEST_BOOT "Allow exact current-build preadmission QA fixtures" OFF)
if(MM2_NETPLAY_TEST_BOOT)
    set_property(SOURCE "${NESRECOMP_ROOT}/runner/cyc/cyc_net.c" APPEND PROPERTY COMPILE_DEFINITIONS NESRECOMP_NET_TEST_BOOT=1)
endif()
