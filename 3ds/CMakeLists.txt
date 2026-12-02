cmake_minimum_required(VERSION 3.21)
project(CadillacsDinosaursOld3DS VERSION 0.2.0 LANGUAGES C CXX)

if(NOT NINTENDO_3DS)
    message(FATAL_ERROR "Configure with devkitPro's 3DS.cmake toolchain")
endif()
if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "armv6k")
    message(FATAL_ERROR "Expected Old 3DS ARMv6K target; got '${CMAKE_SYSTEM_PROCESSOR}'")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT DEVKITPRO)
    if(DEFINED ENV{DEVKITPRO})
        set(DEVKITPRO "$ENV{DEVKITPRO}")
    else()
        message(FATAL_ERROR "Set DEVKITPRO or source the local environment")
    endif()
endif()

get_filename_component(CADILLAC_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(GAME "dino")
set(GAME_DIR "${CADILLAC_ROOT}/games/${GAME}")
set(GEN_DIR "${CADILLAC_ROOT}/work/${GAME}/gen" CACHE PATH "Host-generated C++ directory")
set(DIST_DIR "${CADILLAC_ROOT}/dist" CACHE PATH "Output directory for 3DS packages")

foreach(req
    "${GEN_DIR}/game_info.h"
    "${GEN_DIR}/native_table.cpp"
    "${GEN_DIR}/z80_table.cpp")
    if(NOT EXISTS "${req}")
        message(FATAL_ERROR "Missing host-generated file: ${req}. Run the V0.1 Linux recompilation first.")
    endif()
endforeach()

file(GLOB GEN_M68K_SOURCES CONFIGURE_DEPENDS "${GEN_DIR}/native_*.cpp")
file(GLOB GEN_Z80_SOURCES CONFIGURE_DEPENDS "${GEN_DIR}/z80_*.cpp")
if(NOT GEN_M68K_SOURCES OR NOT GEN_Z80_SOURCES)
    message(FATAL_ERROR "Missing generated M68K/Z80 C++ units in ${GEN_DIR}")
endif()

find_program(DKP_3DSXTOOL 3dsxtool HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
find_program(DKP_BANNERTOOL bannertool HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
find_program(DKP_MAKEROM makerom HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
find_program(DKP_PICASSO picasso HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
find_package(ZLIB REQUIRED)

set(SMDH_ICON "${CADILLAC_ROOT}/assets/icon.png" CACHE FILEPATH "Homebrew icon" FORCE)
set(BANNER_PNG "${CADILLAC_ROOT}/assets/banner.png" CACHE FILEPATH "Homebrew banner PNG" FORCE)
set(BANNER_WAV "${CADILLAC_ROOT}/assets/banner.wav" CACHE FILEPATH "Homebrew banner audio WAV" FORCE)
set(CADILLAC_RSF "${CMAKE_CURRENT_LIST_DIR}/CadillacsDinosaurs-Old3DS.rsf" CACHE FILEPATH "CIA exheader RSF" FORCE)
set(PACKAGE_BASENAME "CadillacsDinosaurs-Old3DS" CACHE STRING "Output package basename")

set(OLD3DS_COMMON_FLAGS
    -march=armv6k -mtune=mpcore -mfloat-abi=hard -mfpu=vfp -ffast-math
    -fno-strict-aliasing -ffunction-sections -fdata-sections)

option(CADILLAC_3DS_LTO "Enable Link-Time Optimization for ARM11" ON)
option(CADILLAC_ENABLE_BLOCK_STATS "Enable per-block native instruction/block counters (disable in production)" OFF)
if(CADILLAC_3DS_LTO)
    set(OLD3DS_LTO_FLAGS -flto=auto -ffat-lto-objects)
else()
    set(OLD3DS_LTO_FLAGS)
endif()

set(CADILLAC_BLOCK_STAT_DEFS)
if(NOT CADILLAC_ENABLE_BLOCK_STATS)
    set(CADILLAC_BLOCK_STAT_DEFS CADILLAC_NO_BLOCK_STATS=1)
endif()

# Archive library (zip/7z ROM loader)
set(RECOMP_LZMA_SOURCES
    7zAlloc 7zArcIn 7zBuf 7zCrc 7zCrcOpt 7zDec 7zStream
    Bcj2 Bra Bra86 BraIA64 CpuArch Delta Lzma2Dec LzmaDec Ppmd7 Ppmd7Dec)
list(TRANSFORM RECOMP_LZMA_SOURCES PREPEND "${CADILLAC_ROOT}/recomp-common/lzma/")
list(TRANSFORM RECOMP_LZMA_SOURCES APPEND .c)

add_library(cadillac_archive_3ds STATIC
    "${CADILLAC_ROOT}/recomp-common/archive.cpp"
    ${RECOMP_LZMA_SOURCES})
target_compile_definitions(cadillac_archive_3ds PRIVATE Z7_PPMD_SUPPORT Z7_EXTRACT_ONLY)
target_include_directories(cadillac_archive_3ds PUBLIC "${CADILLAC_ROOT}/recomp-common")
target_compile_options(cadillac_archive_3ds PRIVATE -Os ${OLD3DS_COMMON_FLAGS} -w)
target_link_libraries(cadillac_archive_3ds PUBLIC ZLIB::ZLIB)

# Core arcade + runtime library
set(CORE_HOT_SOURCES
    "${CADILLAC_ROOT}/video/video.cpp"
    "${CADILLAC_ROOT}/sound/z80.cpp"
    "${CADILLAC_ROOT}/sound/qsound.cpp"
    "${CADILLAC_ROOT}/machine/m68k.cpp"
    "${CADILLAC_ROOT}/machine/machine.cpp"
    "${CADILLAC_ROOT}/machine/kabuki.cpp"
    "${CADILLAC_ROOT}/runtime/recomp.cpp"
    "${CADILLAC_ROOT}/runtime/recomp_z80.cpp"
)
set(CORE_COLD_SOURCES
    "${CADILLAC_ROOT}/video/native.cpp"
    "${CADILLAC_ROOT}/video/native_render.cpp"
    "${CADILLAC_ROOT}/sound/okim6295.cpp"
    "${CADILLAC_ROOT}/third_party/ymfm_opm.cpp"
    "${CADILLAC_ROOT}/machine/cps1_sound.cpp"
    "${CADILLAC_ROOT}/machine/sound_board.cpp"
    "${CADILLAC_ROOT}/machine/soundtrack.cpp"
    "${CADILLAC_ROOT}/machine/eeprom.cpp"
    "${CADILLAC_ROOT}/machine/romset.cpp"
    "${CADILLAC_ROOT}/machine/cps2crypt.cpp"
    "${CADILLAC_ROOT}/runtime/game.cpp"
    "${CADILLAC_ROOT}/runtime/board.cpp"
    "${CADILLAC_ROOT}/runtime/spare.cpp"
    "${CADILLAC_ROOT}/runtime/guest.cpp"
    "${CADILLAC_ROOT}/runtime/no_game.cpp"
    "${CADILLAC_ROOT}/recomp-common/settings.cpp"
)
set_source_files_properties(${CORE_HOT_SOURCES} PROPERTIES COMPILE_OPTIONS "-O3")
set_source_files_properties(${CORE_COLD_SOURCES} PROPERTIES COMPILE_OPTIONS "-Os")
set_source_files_properties("${CADILLAC_ROOT}/third_party/ymfm_opm.cpp" PROPERTIES COMPILE_OPTIONS "-Os;-w")

add_library(cadillac_core_3ds STATIC ${CORE_HOT_SOURCES} ${CORE_COLD_SOURCES})
target_include_directories(cadillac_core_3ds PUBLIC
    "${CADILLAC_ROOT}"
    "${CADILLAC_ROOT}/machine"
    "${CADILLAC_ROOT}/runtime"
    "${CADILLAC_ROOT}/sound"
    "${CADILLAC_ROOT}/video"
    "${GEN_DIR}"
)
target_compile_definitions(cadillac_core_3ds PRIVATE ${CADILLAC_BLOCK_STAT_DEFS})
target_compile_options(cadillac_core_3ds PRIVATE ${OLD3DS_COMMON_FLAGS} ${OLD3DS_LTO_FLAGS})
target_link_libraries(cadillac_core_3ds PUBLIC cadillac_archive_3ds ZLIB::ZLIB)

# Recompiled 68000 & Z80 native code
set(CADILLAC_M68K_OPT "-O2" CACHE STRING "Optimization flag for generated M68K C++ units (-Os, -O2, or -O3)")
set(CADILLAC_Z80_OPT "-O2" CACHE STRING "Optimization flag for generated Z80 C++ units (-Os or -O2)")
set(CADILLAC_RECOMP_ISA "-marm" CACHE STRING "Instruction set for generated M68K/Z80 C++ units (-marm or -mthumb)")

add_library(cadillac_recompiled_3ds STATIC ${GEN_M68K_SOURCES} ${GEN_Z80_SOURCES})
set_source_files_properties(${GEN_M68K_SOURCES} PROPERTIES COMPILE_OPTIONS "${CADILLAC_M68K_OPT};${CADILLAC_RECOMP_ISA}")
set_source_files_properties(${GEN_Z80_SOURCES} PROPERTIES COMPILE_OPTIONS "${CADILLAC_Z80_OPT};${CADILLAC_RECOMP_ISA}")
target_compile_definitions(cadillac_recompiled_3ds PRIVATE ${CADILLAC_BLOCK_STAT_DEFS})
target_include_directories(cadillac_recompiled_3ds PUBLIC
    "${CADILLAC_ROOT}"
    "${CADILLAC_ROOT}/machine"
    "${CADILLAC_ROOT}/runtime"
    "${CADILLAC_ROOT}/sound"
    "${CADILLAC_ROOT}/video"
    "${GEN_DIR}"
)
target_compile_options(cadillac_recompiled_3ds PRIVATE
    ${OLD3DS_COMMON_FLAGS} ${OLD3DS_LTO_FLAGS}
    -Wno-unused-label -Wno-unused-variable -Wno-unused-but-set-variable)

# PICA200 vertex shader (.v.pica -> .shbin -> .o)
set(DINO_VIDEO_SHADER "${CADILLAC_ROOT}/src/3ds/dino_video.v.pica")
set(DINO_VIDEO_SHADER_BIN "${CMAKE_CURRENT_BINARY_DIR}/dino_video.shbin")
set(DINO_VIDEO_SHADER_OBJ "${CMAKE_CURRENT_BINARY_DIR}/dino_video_shbin.o")
add_custom_command(OUTPUT "${DINO_VIDEO_SHADER_OBJ}"
    BYPRODUCTS "${DINO_VIDEO_SHADER_BIN}"
    COMMAND "${DKP_PICASSO}" "--out=${DINO_VIDEO_SHADER_BIN}" "${DINO_VIDEO_SHADER}"
    COMMAND "${CMAKE_OBJCOPY}" -I binary -O elf32-littlearm -B arm
        --set-section-alignment .data=4
        --rename-section .data=.rodata,alloc,load,readonly,data,contents
        dino_video.shbin dino_video_shbin.o
    DEPENDS "${DINO_VIDEO_SHADER}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "Building PICA200 video shader"
    VERBATIM)
set_source_files_properties("${DINO_VIDEO_SHADER_OBJ}" PROPERTIES
    GENERATED TRUE EXTERNAL_OBJECT TRUE)

# 3DS Executable (.elf -> .3dsx)
add_executable(CadillacsDinosaursOld3DS
    "${CADILLAC_ROOT}/src/3ds/main_3ds.cpp"
    "${CADILLAC_ROOT}/src/3ds/video_3ds.cpp"
    "${CADILLAC_ROOT}/src/3ds/input_3ds.cpp"
    "${CADILLAC_ROOT}/src/3ds/audio_3ds.cpp"
    "${DINO_VIDEO_SHADER_OBJ}"
)
set_target_properties(CadillacsDinosaursOld3DS PROPERTIES
    OUTPUT_NAME "${PACKAGE_BASENAME}"
    SUFFIX ".elf")
target_include_directories(CadillacsDinosaursOld3DS PRIVATE
    "${CADILLAC_ROOT}"
    "${CADILLAC_ROOT}/machine"
    "${CADILLAC_ROOT}/runtime"
    "${CADILLAC_ROOT}/sound"
    "${CADILLAC_ROOT}/video"
    "${GEN_DIR}"
)

set(CADILLAC_OPENDSP_INCLUDE_DIR "" CACHE PATH "Optional OpenDSP include directory")
set(CADILLAC_OPENDSP_LIBRARY "" CACHE FILEPATH "Optional OpenDSP ARMv6K static library")
if(NOT CADILLAC_OPENDSP_INCLUDE_DIR)
    find_path(CADILLAC_OPENDSP_INCLUDE_DIR opendsp.h
        HINTS
            "$ENV{OPENDSP_ROOT}/library/include"
            "${CADILLAC_ROOT}/third_party/OpenDSP/library/include"
            "${DEVKITPRO}/portlibs/3ds/include"
        NO_DEFAULT_PATH)
endif()
if(NOT CADILLAC_OPENDSP_LIBRARY)
    find_library(CADILLAC_OPENDSP_LIBRARY NAMES opendsp
        HINTS
            "$ENV{OPENDSP_ROOT}/build/lib"
            "$ENV{OPENDSP_ROOT}/lib"
            "${CADILLAC_ROOT}/third_party/OpenDSP/lib"
            "${DEVKITPRO}/portlibs/3ds/lib"
        NO_DEFAULT_PATH)
endif()

set(CADILLAC_EXTRA_LIBS)
if(CADILLAC_OPENDSP_INCLUDE_DIR AND CADILLAC_OPENDSP_LIBRARY AND
   EXISTS "${CADILLAC_OPENDSP_INCLUDE_DIR}/opendsp.h" AND EXISTS "${CADILLAC_OPENDSP_LIBRARY}")
    add_library(cadillac_opendsp STATIC IMPORTED)
    set_target_properties(cadillac_opendsp PROPERTIES
        IMPORTED_LOCATION "${CADILLAC_OPENDSP_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${CADILLAC_OPENDSP_INCLUDE_DIR}")
    target_compile_definitions(CadillacsDinosaursOld3DS PRIVATE CADILLAC_HAVE_OPENDSP=1)
    list(APPEND CADILLAC_EXTRA_LIBS cadillac_opendsp)
    message(STATUS "OpenDSP enabled: ${CADILLAC_OPENDSP_LIBRARY}")
endif()

target_compile_definitions(CadillacsDinosaursOld3DS PRIVATE ${CADILLAC_BLOCK_STAT_DEFS})
target_compile_options(CadillacsDinosaursOld3DS PRIVATE -O3 ${OLD3DS_COMMON_FLAGS} ${OLD3DS_LTO_FLAGS} -Wall -Wextra)
target_link_options(CadillacsDinosaursOld3DS PRIVATE
    ${OLD3DS_LTO_FLAGS}
    "-Wl,--gc-sections"
    "-Wl,-Map,${CMAKE_CURRENT_BINARY_DIR}/${PACKAGE_BASENAME}.map")
target_link_libraries(CadillacsDinosaursOld3DS PRIVATE
    -Wl,--start-group
    cadillac_recompiled_3ds
    cadillac_core_3ds
    -Wl,--end-group
    ${CADILLAC_EXTRA_LIBS}
    citro3d ctru m)

add_custom_command(
    OUTPUT "${SMDH_ICON}" "${BANNER_PNG}" "${BANNER_WAV}"
    COMMAND python3 "${CADILLAC_ROOT}/tools/make_assets.py"
    WORKING_DIRECTORY "${CADILLAC_ROOT}"
    COMMENT "Generating V0.8 icon/banner assets"
    VERBATIM)

set(SMDH_FILE "${CMAKE_CURRENT_BINARY_DIR}/${PACKAGE_BASENAME}.smdh")
add_custom_command(OUTPUT "${SMDH_FILE}"
    COMMAND "${DKP_BANNERTOOL}" makesmdh
        -s "Cadillacs & Dinos V0.8"
        -l "Cadillacs & Dinosaurs Recomp V0.8 (Old 3DS)"
        -p "Old 3DS Static Recomp"
        -r regionfree
        -f visible,recordusage
        -i "${SMDH_ICON}"
        -o "${SMDH_FILE}"
    DEPENDS "${SMDH_ICON}"
    COMMENT "Creating SMDH metadata"
    VERBATIM)

set(BANNER_BNR "${CMAKE_CURRENT_BINARY_DIR}/${PACKAGE_BASENAME}.bnr")
add_custom_command(OUTPUT "${BANNER_BNR}"
    COMMAND "${DKP_BANNERTOOL}" makebanner
        -i "${BANNER_PNG}"
        -a "${BANNER_WAV}"
        -o "${BANNER_BNR}"
    DEPENDS "${BANNER_PNG}" "${BANNER_WAV}"
    COMMENT "Creating 3DS HOME banner"
    VERBATIM)

add_custom_target(CadillacsDinosaursOld3DS_assets DEPENDS "${SMDH_FILE}" "${BANNER_BNR}")

set(OUT_3DSX "${DIST_DIR}/${PACKAGE_BASENAME}.3dsx")
add_custom_command(OUTPUT "${OUT_3DSX}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${DIST_DIR}"
    COMMAND "${DKP_3DSXTOOL}" "$<TARGET_FILE:CadillacsDinosaursOld3DS>" "${OUT_3DSX}" "--smdh=${SMDH_FILE}"
    DEPENDS CadillacsDinosaursOld3DS CadillacsDinosaursOld3DS_assets "${SMDH_FILE}"
    COMMENT "Packaging ${OUT_3DSX}"
    VERBATIM)
add_custom_target(CadillacsDinosaursOld3DS_3dsx ALL DEPENDS "${OUT_3DSX}")

set(OUT_CIA "${DIST_DIR}/${PACKAGE_BASENAME}.cia")
add_custom_command(OUTPUT "${OUT_CIA}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${DIST_DIR}"
    COMMAND "${DKP_MAKEROM}" -f cia -o "${OUT_CIA}"
        -elf "$<TARGET_FILE:CadillacsDinosaursOld3DS>"
        -rsf "${CADILLAC_RSF}"
        -icon "${SMDH_FILE}"
        -banner "${BANNER_BNR}"
        -exefslogo -target t
    DEPENDS CadillacsDinosaursOld3DS CadillacsDinosaursOld3DS_assets "${SMDH_FILE}" "${BANNER_BNR}" "${CADILLAC_RSF}"
    COMMENT "Packaging standalone ${OUT_CIA}"
    VERBATIM)
add_custom_target(CadillacsDinosaursOld3DS_cia ALL DEPENDS "${OUT_CIA}")
