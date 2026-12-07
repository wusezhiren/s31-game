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
list(APPEND S31_EXTRA_SRCS ${S31_HANDY_SRCS} ${S31_SNES9X_SRCS} ${S31_VECX_SRCS} ${S31_GW_SRCS} ${S31_STELLA_SRCS}
    "${S31_EXTRA_ROOT}/src/lynx_adapter.cpp" "${S31_EXTRA_ROOT}/src/snes_adapter.c"
    "${S31_EXTRA_ROOT}/src/a2600_adapter.cpp" "${S31_EXTRA_ROOT}/src/vectrex_adapter.c" "${S31_EXTRA_ROOT}/src/gw_adapter.c")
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
set_source_files_properties("${S31_EXTRA_ROOT}/src/ws_adapter.c" "${S31_EXTRA_ROOT}/src/ngp_adapter.c" "${S31_EXTRA_ROOT}/src/a7800_adapter.c"
    PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Wpedantic")
