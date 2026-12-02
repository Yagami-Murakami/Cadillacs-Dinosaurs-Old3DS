cmake_minimum_required(VERSION 3.21)
project(CadillacsDinosaursRecompPC VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_package(ZLIB REQUIRED)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(SDL2 QUIET sdl2)
endif()

set(GAME "dino")
set(GAME_DIR "${CMAKE_SOURCE_DIR}/games/${GAME}")
set(WORK_DIR "${CMAKE_SOURCE_DIR}/work/${GAME}" CACHE PATH "Generated artifacts directory")
set(GEN_DIR "${WORK_DIR}/gen")
set(ROM_DIR "${CMAKE_SOURCE_DIR}/roms" CACHE PATH "Local ROM directory")

# Archive reader (zip / 7z)
include(recomp-common/archive.cmake)

# Generate game_info.h from game.cfg
file(MAKE_DIRECTORY "${GEN_DIR}")
add_custom_command(
    OUTPUT "${GEN_DIR}/game_info.h"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/gamecfg.py" --header "${GEN_DIR}/game_info.h" "${GAME}"
    DEPENDS "${GAME_DIR}/game.cfg" "${CMAKE_SOURCE_DIR}/tools/gamecfg.py"
    COMMENT "Generating game_info.h for ${GAME}"
)
add_custom_target(gen_game_info DEPENDS "${GEN_DIR}/game_info.h")

set(CORE_SOURCES
    video/video.cpp
    video/native.cpp
    video/native_render.cpp
    sound/z80.cpp
    sound/qsound.cpp
    sound/okim6295.cpp
    third_party/ymfm_opm.cpp
    machine/m68k.cpp
    machine/machine.cpp
    machine/cps1_sound.cpp
    machine/sound_board.cpp
    machine/soundtrack.cpp
    machine/eeprom.cpp
    machine/romset.cpp
    machine/cps2crypt.cpp
    machine/kabuki.cpp
    runtime/recomp.cpp
    runtime/recomp_z80.cpp
    runtime/game.cpp
    runtime/board.cpp
    runtime/spare.cpp
    runtime/guest.cpp
    runtime/no_game.cpp
    recomp-common/settings.cpp
)

file(GLOB GEN_M68K_SOURCES CONFIGURE_DEPENDS "${GEN_DIR}/native_*.cpp")
if(GEN_M68K_SOURCES)
    message(STATUS "cadillac: found M68K recompiled units in ${GEN_DIR}")
else()
    message(STATUS "cadillac: no M68K recompiled units yet (building Stage 1 interpreter)")
    set(GEN_M68K_SOURCES runtime/no_blocks.cpp)
endif()

file(GLOB GEN_Z80_SOURCES CONFIGURE_DEPENDS "${GEN_DIR}/z80_*.cpp")
if(GEN_Z80_SOURCES)
    message(STATUS "cadillac: found Z80 recompiled units in ${GEN_DIR}")
else()
    set(GEN_Z80_SOURCES runtime/no_z80_blocks.cpp)
endif()

add_executable(dino_pc
    src/pc/main_pc.cpp
    ${CORE_SOURCES}
    ${GEN_M68K_SOURCES}
    ${GEN_Z80_SOURCES}
)
add_dependencies(dino_pc gen_game_info)
target_include_directories(dino_pc PRIVATE
    "${CMAKE_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/machine"
    "${CMAKE_SOURCE_DIR}/runtime"
    "${CMAKE_SOURCE_DIR}/sound"
    "${CMAKE_SOURCE_DIR}/video"
    "${GEN_DIR}"
)
target_link_libraries(dino_pc PRIVATE recomp_archive ZLIB::ZLIB)

if(SDL2_FOUND)
    message(STATUS "cadillac: SDL2 ${SDL2_VERSION} enabled for interactive PC window")
    target_compile_definitions(dino_pc PRIVATE CADILLAC_HAVE_SDL2=1)
    target_include_directories(dino_pc PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(dino_pc PRIVATE ${SDL2_LIBRARIES})
endif()

add_executable(dino_pc_check EXCLUDE_FROM_ALL
    src/pc/main_pc.cpp
    ${CORE_SOURCES}
    ${GEN_M68K_SOURCES}
    ${GEN_Z80_SOURCES}
)
add_dependencies(dino_pc_check gen_game_info)
target_compile_definitions(dino_pc_check PRIVATE CPS2RECOMP_CHECK=1)
target_include_directories(dino_pc_check PRIVATE
    "${CMAKE_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/machine"
    "${CMAKE_SOURCE_DIR}/runtime"
    "${CMAKE_SOURCE_DIR}/sound"
    "${CMAKE_SOURCE_DIR}/video"
    "${GEN_DIR}"
)
target_link_libraries(dino_pc_check PRIVATE recomp_archive ZLIB::ZLIB)

set_source_files_properties(third_party/ymfm_opm.cpp PROPERTIES COMPILE_OPTIONS "-w")
