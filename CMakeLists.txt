#
# frank-video — an MPEG-1 video player for the RP2350, on frank-sdk
#
# Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
#
# Licensed under the GNU General Public License v3.0 or later.
#
cmake_minimum_required(VERSION 3.19)

# The board: the frank-sdk boards with HDMI and 8 MB of PSRAM (frank-sdk/boards/*.yaml)
set(VIDEO_BOARDS M1 M2 NA NB FZ FN Z0 OP TW AF OL PB C2)
set(FRANK_BOARD "M2" CACHE STRING "Board: ${VIDEO_BOARDS}")
string(TOUPPER "${FRANK_BOARD}" FRANK_BOARD)
if(NOT FRANK_BOARD IN_LIST VIDEO_BOARDS)
    message(FATAL_ERROR "frank-video: FRANK_BOARD must be one of ${VIDEO_BOARDS}")
endif()

# frank-sdk: the submodule, or a checkout next to it while both change
set(FRANK_SDK_PATH "${CMAKE_CURRENT_LIST_DIR}/frank-sdk" CACHE PATH "frank-sdk checkout")

# The USB ports. Where the native port is the only USB host it is the
# keyboard's, mouse's and pads': no console on M1/M2/OP/PB (their UART0 pins
# are a PS/2 port), the UART on NA/NB/TW/OL. A bench build takes
# -DFRANK_CONSOLE=usb (the native port is then the console, PS/2 the
# keyboard). FN, FZ, AF, Z0 have the host on PIO-USB: no console there.
if(NOT DEFINED FRANK_CONSOLE)
    if(FRANK_BOARD MATCHES "^(M1|M2|OP|PB|FN|FZ|AF|Z0)$")
        set(FRANK_CONSOLE none CACHE STRING "Console: usb, uart or none")
    elseif(FRANK_BOARD MATCHES "^(NA|NB|TW|OL)$")
        set(FRANK_CONSOLE uart CACHE STRING "Console: usb, uart or none")
    endif()
endif()
if(NOT DEFINED FRANK_USB_HOST AND FRANK_BOARD MATCHES "^(M1|M2|OP|PB|NA|NB|TW|OL)$")
    if(FRANK_CONSOLE STREQUAL "usb")
        set(FRANK_USB_HOST none CACHE STRING "USB host: native, pio or none")
    else()
        set(FRANK_USB_HOST native CACHE STRING "USB host: native, pio or none")
    endif()
endif()

# Lines of the player's own (Y, Cb, Cr turned to RGB): the HSTX, or on the
# boards whose HDMI pins it does not reach the PIO by look-up (lut)
if(NOT DEFINED FRANK_HDMI_BACKEND AND FRANK_BOARD MATCHES "^(M1|Z0)$")
    set(FRANK_HDMI_BACKEND lut CACHE STRING "HDMI back-end: hstx or lut")
endif()
set(FRANK_HDMI_LUT_DIRECT ON CACHE BOOL "RGB444 lines on the LUT")

include(${FRANK_SDK_PATH}/cmake/board.cmake)

set(FRANK_VIDEO_OUT "hdmi" CACHE STRING "Video output: hdmi")
if(NOT FRANK_VIDEO_OUT STREQUAL "hdmi" OR FRANK_HDMI_BACKEND MATCHES "^(murm|pio)$")
    message(FATAL_ERROR "frank-video: the picture is HDMI, on the HSTX or the LUT")
endif()

# version.txt: "2 0" is 2.00
file(READ "${CMAKE_CURRENT_LIST_DIR}/version.txt" _v)
string(REGEX MATCHALL "[0-9]+" _v "${_v}")
list(GET _v 0 _major)
list(GET _v 1 _minor)
math(EXPR _minor "${_minor}")
if(_minor LESS 10)
    set(_minor "0${_minor}")
endif()
set(FRANK_VERSION "${_major}.${_minor}")

include(${FRANK_SDK_DIR}/pico_sdk_import.cmake)
project(frank-video C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
pico_sdk_init()
add_subdirectory(${FRANK_SDK_PATH} frank-sdk)

# IRQ code must stay in SRAM: stop GCC from turning copy loops into calls
set(FW_SOURCES src/fw/browser.c src/fw/cfg.c src/fw/convert.c src/fw/font6x8.c src/fw/fw_ui.c src/fw/jobs.c src/fw/main.c src/fw/player.c
    src/fw/sound.c src/fw/ui_hal_pico.c src/fw/vhs.c src/fw/vid.c)
file(GLOB UI_SOURCES CONFIGURE_DEPENDS src/ui/*.c)
set(MPEG_SOURCES src/mpeg/mpa.c src/mpeg/mpv.c src/mpeg/ps.c)
add_executable(frank-video ${FW_SOURCES} ${UI_SOURCES} ${MPEG_SOURCES})
set_source_files_properties(src/fw/vid.c src/fw/vhs.c src/fw/convert.c src/fw/jobs.c src/fw/sound.c ${MPEG_SOURCES}
    PROPERTIES COMPILE_OPTIONS "-O3;-fno-tree-loop-distribute-patterns")
target_include_directories(frank-video PRIVATE src src/fw src/mpeg src/ui src/ui/fonts
    ${FRANK_SDK_PATH}/drivers/video/hstx)
target_compile_options(frank-video PRIVATE -Wall)
target_compile_definitions(frank-video PRIVATE
    FRANK_VERSION="${FRANK_VERSION}"
    VIDEO_BOARD="${FRANK_BOARD}"
    PICO_MALLOC_PANIC=0
    PICO_HEAP_SIZE=0
    PICO_CORE1_STACK_SIZE=0
    FRANK_CPU_MHZ=504
    FRANK_VREG=VREG_VOLTAGE_1_60
    FRANK_PSRAM_MHZ=66
    FRANK_FLASH_MHZ=66
    FRANK_SRAM_SMALL=0          # malloc is the PSRAM's: the SRAM is the pictures'
    FRANK_AUDIO_RING=1024
    FRANK_HDMI_AUDIO_RING=1024
    FRANK_CORE1_STACK=2560      # 752 bytes used at most
    FRANK_VIDEO_CRT=0
    FRANK_VIDEO_MAX_W=720
    FRANK_CONSOLE_LINE=256)
target_link_libraries(frank-video
    pico_stdlib pico_multicore pico_sync hardware_clocks hardware_dma hardware_pio hardware_irq hardware_vreg
    hardware_watchdog hardware_xip_cache hardware_flash frank_video frank_audio frank_storage frank_input)

# frank-sdk's linker script with a main stack of 14 KB (of its 32) and, where
# the HSTX sends the player's own lines, the SDK's line builder and its buffers
# out of the SRAM: the pictures need it
function(video_linker_script target)
    file(READ ${FRANK_SDK_DIR}/ld/memmap_frank.ld _ld)
    function(_patch from to)
        string(FIND "${_ld}" "${from}" _at)
        if(_at LESS 0)
            message(FATAL_ERROR "frank-video: frank-sdk's ld/memmap_frank.ld no longer has: ${from}")
        endif()
        string(REPLACE "${from}" "${to}" _ld "${_ld}")
        set(_ld "${_ld}" PARENT_SCOPE)
    endfunction()
    _patch("LENGTH = 512k - 32k" "LENGTH = 512k - 14k")
    _patch("ORIGIN = 0x20078000, LENGTH = 32k - 256" "ORIGIN = 0x2007C800, LENGTH = 14k - 256")
    if(FRANK_HDMI_BACKEND STREQUAL "hstx")
        _patch("        *(.fini)\n" "        *(.fini)\n        *frank_video.c.o(.time_critical.on_line_built*)\n")
        _patch("        __psram_bss_start__ = .;\n" "        __psram_bss_start__ = .;\n        *frank_video.c.o(.bss.lines .bss.border_line .bss.black)\n")
    endif()
    set(_out ${CMAKE_CURRENT_BINARY_DIR}/${target}_memmap.ld)
    file(WRITE ${_out} "${_ld}")
    pico_set_linker_script(${target} ${_out})
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS ${FRANK_SDK_DIR}/ld/memmap_frank.ld)
endfunction()

# The HSTX driver with 32-bit pixels, 8 bits a channel (convert.h's PX32), for
# 16-bit ones: a copy in the build folder, as the SDK is used as it is
function(video_hstx32)
    get_target_property(_all frank_video INTERFACE_SOURCES)
    set(_src ${_all})
    list(FILTER _src INCLUDE REGEX "hstx/psx_video\\.c$")
    list(LENGTH _src _n)
    if(NOT _n EQUAL 1)
        message(FATAL_ERROR "frank-video: where is frank-sdk's psx_video.c? (${_src})")
    endif()
    file(READ ${_src} _c)
    function(_patch from to)
        string(FIND "${_c}" "${from}" _at)
        if(_at LESS 0)
            message(FATAL_ERROR "frank-video: frank-sdk's psx_video.c no longer has: ${from}")
        endif()
        string(REPLACE "${from}" "${to}" _c "${_c}")
        set(_c "${_c}" PARENT_SCOPE)
    endfunction()
    _patch("set_dma_size(ch, DMA_SIZE_32);\n        ch->transfer_count = MODE_H_ACTIVE_PIXELS / 2;"
           "set_dma_size(ch, DMA_SIZE_32);\n        ch->transfer_count = MODE_H_ACTIVE_PIXELS;")
    _patch("static uint16_t blank_line[" "static uint32_t blank_line[")
    _patch("next_line.pixels = blank_line;" "next_line.pixels = (const uint16_t *)blank_line;")
    _patch("4 << HSTX_CTRL_EXPAND_TMDS_L2_NBITS_LSB | PSXV_ROT_R <<" "7 << HSTX_CTRL_EXPAND_TMDS_L2_NBITS_LSB | 16 <<")
    _patch("4 << HSTX_CTRL_EXPAND_TMDS_L1_NBITS_LSB | PSXV_ROT_G <<" "7 << HSTX_CTRL_EXPAND_TMDS_L1_NBITS_LSB | 8 <<")
    _patch("4 << HSTX_CTRL_EXPAND_TMDS_L0_NBITS_LSB | PSXV_ROT_B <<" "7 << HSTX_CTRL_EXPAND_TMDS_L0_NBITS_LSB | 0 <<")
    _patch("2 << HSTX_CTRL_EXPAND_SHIFT_ENC_N_SHIFTS_LSB | 16 <<" "1 << HSTX_CTRL_EXPAND_SHIFT_ENC_N_SHIFTS_LSB | 0 <<")
    set(_out ${CMAKE_CURRENT_BINARY_DIR}/psx_video.c)
    file(WRITE ${_out} "${_c}")
    list(REMOVE_ITEM _all ${_src})
    set_property(TARGET frank_video PROPERTY INTERFACE_SOURCES ${_all} ${_out})
endfunction()

frank_firmware(frank-video NAME frank-video_hdmi)
video_linker_script(frank-video)
if(FRANK_HDMI_BACKEND STREQUAL "hstx")
    video_hstx32()
endif()
target_link_options(frank-video PRIVATE -Wl,-Map=frank-video.map -Wl,--no-enum-size-warning
    -Wl,--wrap=frank_reboot_clean)   # cfg.c: a restart asked for is no failed start

message(STATUS "frank-video: ${FRANK_VERSION} for ${FRANK_BOARD}: console ${FRANK_CONSOLE}, USB host ${FRANK_USB_HOST}")
