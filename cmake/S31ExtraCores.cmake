set(S31_EXTRA_ROOT "${CMAKE_CURRENT_LIST_DIR}/..")
file(GLOB S31_OSWAN_SRCS "${S31_EXTRA_ROOT}/third_party/oswan/*.c" "${S31_EXTRA_ROOT}/third_party/oswan/cpu/*.c")
file(GLOB S31_RACE_SRCS "${S31_EXTRA_ROOT}/third_party/race/*.c")
file(GLOB S31_PROSYSTEM_SRCS "${S31_EXTRA_ROOT}/third_party/prosystem/*.c" "${S31_EXTRA_ROOT}/third_party/prosystem/bupboop/coretone/*.c")
set(S31_EXTRA_SRCS ${S31_OSWAN_SRCS} ${S31_RACE_SRCS} ${S31_PROSYSTEM_SRCS}
    "${S31_EXTRA_ROOT}/src/ws_adapter.c" "${S31_EXTRA_ROOT}/src/ngp_adapter.c" "${S31_EXTRA_ROOT}/src/a7800_adapter.c")
file(GLOB S31_HANDY_SRCS "${S31_EXTRA_ROOT}/third_party/handy/*.cpp")
file(GLOB S31_SNES9X_SRCS "${S31_EXTRA_ROOT}/third_party/snes9x/src/*.c")
list(APPEND S31_EXTRA_SRCS ${S31_HANDY_SRCS} ${S31_SNES9X_SRCS}
    "${S31_EXTRA_ROOT}/src/lynx_adapter.cpp" "${S31_EXTRA_ROOT}/src/snes_adapter.c")
if(CMAKE_SCRIPT_MODE_FILE)
    return()
endif()
set_source_files_properties(${S31_HANDY_SRCS} PROPERTIES COMPILE_OPTIONS "-w")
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
