set(S31_EXTRA_ROOT "${CMAKE_CURRENT_LIST_DIR}/..")
file(GLOB S31_OSWAN_SRCS "${S31_EXTRA_ROOT}/third_party/oswan/*.c" "${S31_EXTRA_ROOT}/third_party/oswan/cpu/*.c")
file(GLOB S31_RACE_SRCS "${S31_EXTRA_ROOT}/third_party/race/*.c")
file(GLOB S31_PROSYSTEM_SRCS "${S31_EXTRA_ROOT}/third_party/prosystem/*.c" "${S31_EXTRA_ROOT}/third_party/prosystem/bupboop/coretone/*.c")
set(S31_EXTRA_SRCS ${S31_OSWAN_SRCS} ${S31_RACE_SRCS} ${S31_PROSYSTEM_SRCS}
    "${S31_EXTRA_ROOT}/src/ws_adapter.c" "${S31_EXTRA_ROOT}/src/ngp_adapter.c" "${S31_EXTRA_ROOT}/src/a7800_adapter.c")
file(GLOB S31_HANDY_SRCS "${S31_EXTRA_ROOT}/third_party/handy/*.cpp")
file(GLOB S31_SNES9X_SRCS "${S31_EXTRA_ROOT}/third_party/snes9x/src/*.c")
file(GLOB S31_VECX_SRCS "${S31_EXTRA_ROOT}/third_party/vecx/*.c")
file(GLOB S31_GW_SRCS "${S31_EXTRA_ROOT}/third_party/gw/src/*.c" "${S31_EXTRA_ROOT}/third_party/gw/src/cpus/*.c" "${S31_EXTRA_ROOT}/third_party/gw/src/gw_sys/*.c")
file(GLOB S31_STELLA_SRCS "${S31_EXTRA_ROOT}/third_party/stella2014/src/common/*.cxx" "${S31_EXTRA_ROOT}/third_party/stella2014/src/emucore/*.cxx" "${S31_EXTRA_ROOT}/third_party/stella2014/src/emucore/*.c")
file(GLOB S31_MGBA_SRCS
    "${S31_EXTRA_ROOT}/third_party/mgba/src/arm/*.c"
    "${S31_EXTRA_ROOT}/third_party/mgba/src/core/*.c"
    "${S31_EXTRA_ROOT}/third_party/mgba/src/gba/*.c"
    "${S31_EXTRA_ROOT}/third_party/mgba/src/gba/cart/*.c"
    "${S31_EXTRA_ROOT}/third_party/mgba/src/gba/renderers/*.c"
    "${S31_EXTRA_ROOT}/third_party/mgba/src/gb/*.c"
    "${S31_EXTRA_ROOT}/third_party/mgba/src/util/*.c"
    "${S31_EXTRA_ROOT}/third_party/mgba/src/util/vfs/*.c"
    "${S31_EXTRA_ROOT}/third_party/mgba/src/third-party/blip_buf/*.c"
    "${S31_EXTRA_ROOT}/third_party/mgba/src/third-party/inih/*.c"
    "${S31_EXTRA_ROOT}/third_party/mgba/src/platform/s31/*.c")
file(GLOB S31_ARCADE_THIRD_PARTY_SRCS
    "${S31_EXTRA_ROOT}/third_party/arcade/z80.c"
    "${S31_EXTRA_ROOT}/third_party/arcade/i8048.c")
file(GLOB S31_CPS1_THIRD_PARTY_SRCS
    "${S31_EXTRA_ROOT}/third_party/cps1/*.c"
    "${S31_EXTRA_ROOT}/third_party/cps1/musashi/*.c"
    "${S31_EXTRA_ROOT}/third_party/cps1/miniz/miniz.c")
list(APPEND S31_EXTRA_SRCS ${S31_HANDY_SRCS} ${S31_SNES9X_SRCS} ${S31_VECX_SRCS} ${S31_GW_SRCS} ${S31_STELLA_SRCS} ${S31_MGBA_SRCS} ${S31_ARCADE_THIRD_PARTY_SRCS} ${S31_CPS1_THIRD_PARTY_SRCS}
    "${S31_EXTRA_ROOT}/src/lynx_adapter.cpp" "${S31_EXTRA_ROOT}/src/snes_adapter.c"
    "${S31_EXTRA_ROOT}/src/a2600_adapter.cpp" "${S31_EXTRA_ROOT}/src/vectrex_adapter.c" "${S31_EXTRA_ROOT}/src/gw_adapter.c"
    "${S31_EXTRA_ROOT}/src/gba_adapter.c"
    "${S31_EXTRA_ROOT}/src/arcade_rom.c"
    "${S31_EXTRA_ROOT}/src/arcade_adapter.c"
    "${S31_EXTRA_ROOT}/src/cps1_probe.c"
    "${S31_EXTRA_ROOT}/src/cps1_adapter.c")
if(CMAKE_SCRIPT_MODE_FILE)
    return()
endif()
set_source_files_properties(${S31_HANDY_SRCS} PROPERTIES COMPILE_OPTIONS "-w")
set_source_files_properties(${S31_VECX_SRCS} PROPERTIES COMPILE_OPTIONS "-w" INCLUDE_DIRECTORIES "${S31_EXTRA_ROOT}/third_party/vecx")
set_source_files_properties(${S31_GW_SRCS} PROPERTIES COMPILE_OPTIONS "-w"
    COMPILE_DEFINITIONS "ROM_DATA=gw_rom_data;ROM_DATA_LENGTH=gw_rom_data_length"
    INCLUDE_DIRECTORIES "${S31_EXTRA_ROOT}/third_party/gw/src;${S31_EXTRA_ROOT}/third_party/gw/src/cpus;${S31_EXTRA_ROOT}/third_party/gw/src/gw_sys")
set_source_files_properties(${S31_STELLA_SRCS} PROPERTIES COMPILE_OPTIONS "-w"
    COMPILE_DEFINITIONS "THUMB_SUPPORT=1"
    INCLUDE_DIRECTORIES "${S31_EXTRA_ROOT}/third_party/stella2014/src/common;${S31_EXTRA_ROOT}/third_party/stella2014/src/emucore;${S31_EXTRA_ROOT}/third_party/stella2014/stubs")
set_source_files_properties("${S31_EXTRA_ROOT}/src/a2600_adapter.cpp" PROPERTIES
    INCLUDE_DIRECTORIES "${S31_EXTRA_ROOT}/third_party/stella2014/src/common;${S31_EXTRA_ROOT}/third_party/stella2014/src/emucore;${S31_EXTRA_ROOT}/third_party/stella2014/stubs")
set_source_files_properties("${S31_EXTRA_ROOT}/src/vectrex_adapter.c" PROPERTIES
    INCLUDE_DIRECTORIES "${S31_EXTRA_ROOT}/third_party/vecx"
    COMPILE_OPTIONS "-Wall;-Wextra;-Wpedantic")
set_source_files_properties("${S31_EXTRA_ROOT}/src/gw_adapter.c" PROPERTIES
    COMPILE_DEFINITIONS "ROM_DATA=gw_rom_data;ROM_DATA_LENGTH=gw_rom_data_length"
    INCLUDE_DIRECTORIES "${S31_EXTRA_ROOT}/third_party/gw/src;${S31_EXTRA_ROOT}/third_party/gw/src/gw_sys"
    COMPILE_OPTIONS "-Wall;-Wextra;-Wpedantic")
set_source_files_properties(${S31_SNES9X_SRCS} "${S31_EXTRA_ROOT}/src/snes_adapter.c"
    PROPERTIES COMPILE_DEFINITIONS "RIGHTSHIFT_IS_SAR=1;NO_ZERO_LUT=1")
set_source_files_properties(${S31_SNES9X_SRCS} PROPERTIES COMPILE_OPTIONS "-w")
set_source_files_properties(${S31_OSWAN_SRCS} PROPERTIES COMPILE_OPTIONS "-w" COMPILE_DEFINITIONS "WS_NO_SPLASH_SCREEN=1")
set_source_files_properties(${S31_RACE_SRCS} PROPERTIES COMPILE_OPTIONS "-w" COMPILE_DEFINITIONS "CZ80=1;NGPC_W=160;NGPC_H=152")
set_source_files_properties(${S31_PROSYSTEM_SRCS} PROPERTIES COMPILE_OPTIONS "-w" INCLUDE_DIRECTORIES "${S31_EXTRA_ROOT}/third_party/prosystem")
set_source_files_properties("${S31_EXTRA_ROOT}/src/ngp_adapter.c" PROPERTIES COMPILE_DEFINITIONS "CZ80=1;NGPC_W=160;NGPC_H=152")
set_source_files_properties("${S31_EXTRA_ROOT}/src/a7800_adapter.c" PROPERTIES INCLUDE_DIRECTORIES "${S31_EXTRA_ROOT}/third_party/prosystem")
set_source_files_properties(${S31_MGBA_SRCS} PROPERTIES COMPILE_OPTIONS "-w"
    COMPILE_DEFINITIONS "M_CORE_GBA;MINIMAL_CORE=2;DISABLE_THREADING;MGBA_STANDALONE;COLOR_16_BIT;COLOR_5_6_5;HAVE_STRDUP=1;HAVE_STRNDUP=1;HAVE_LOCALTIME_R=1"
    INCLUDE_DIRECTORIES "${S31_EXTRA_ROOT}/third_party/mgba/include;${S31_EXTRA_ROOT}/third_party/mgba/src;${S31_EXTRA_ROOT}/third_party/mgba/src/third-party/blip_buf")
set_source_files_properties("${S31_EXTRA_ROOT}/src/gba_adapter.c" PROPERTIES
    COMPILE_DEFINITIONS "M_CORE_GBA;MINIMAL_CORE=2;DISABLE_THREADING;MGBA_STANDALONE;COLOR_16_BIT;COLOR_5_6_5"
    INCLUDE_DIRECTORIES "${S31_EXTRA_ROOT}/third_party/mgba/include;${S31_EXTRA_ROOT}/third_party/mgba/src;${S31_EXTRA_ROOT}/third_party/mgba/src/third-party/blip_buf"
    COMPILE_OPTIONS "-Wall;-Wextra;-Wno-pedantic")
set_source_files_properties(${S31_ARCADE_THIRD_PARTY_SRCS} PROPERTIES COMPILE_OPTIONS "-w"
    INCLUDE_DIRECTORIES "${S31_EXTRA_ROOT}/third_party/arcade")
set_source_files_properties("${S31_EXTRA_ROOT}/src/arcade_rom.c" "${S31_EXTRA_ROOT}/src/arcade_adapter.c" PROPERTIES
    INCLUDE_DIRECTORIES "${S31_EXTRA_ROOT}/third_party/arcade"
    COMPILE_OPTIONS "-Wall;-Wextra;-Wpedantic")
set_source_files_properties(${S31_CPS1_THIRD_PARTY_SRCS} PROPERTIES COMPILE_OPTIONS "-Wno-pedantic;-w"
    COMPILE_DEFINITIONS "CPS_M68K_PROFILE=0;CPS_FRAME_STATS=0;MINIZ_NO_STDIO;MINIZ_NO_TIME;MINIZ_NO_ARCHIVE_APIS;MINIZ_NO_DEFLATE_APIS;MINIZ_NO_ZLIB_APIS"
    INCLUDE_DIRECTORIES "${S31_EXTRA_ROOT}/third_party/cps1;${S31_EXTRA_ROOT}/third_party/cps1/musashi;${S31_EXTRA_ROOT}/third_party/cps1/miniz")
set_source_files_properties("${S31_EXTRA_ROOT}/src/cps1_probe.c" "${S31_EXTRA_ROOT}/src/cps1_adapter.c" PROPERTIES
    INCLUDE_DIRECTORIES "${S31_EXTRA_ROOT}/third_party/cps1"
    COMPILE_OPTIONS "-Wall;-Wextra;-Wpedantic")
set_source_files_properties("${S31_EXTRA_ROOT}/src/ws_adapter.c" "${S31_EXTRA_ROOT}/src/ngp_adapter.c" "${S31_EXTRA_ROOT}/src/a7800_adapter.c"
    PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Wpedantic")
