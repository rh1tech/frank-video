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
# boards whose HDMI pins it does not reach the PIO (pio; frank-sdk's lut gives
# no picture on Z0)
if(NOT DEFINED FRANK_HDMI_BACKEND AND FRANK_BOARD MATCHES "^(M1|Z0)$")
    set(FRANK_HDMI_BACKEND pio CACHE STRING "HDMI back-end: hstx or pio")
endif()

include(${FRANK_SDK_PATH}/cmake/board.cmake)

# hdmi; or a television's composite, NTSC (src/fw/tv.c): cvbs from the one PWM
# pin of PB (FRANK PGA rev B), composite from the eight pins with resistors of
# the M2 family (FRANK PGA rev A)
set(FRANK_VIDEO_OUT "hdmi" CACHE STRING "Video output: hdmi, composite (M2) or cvbs (PB)")
set(VIDEO_MHZ 504)
set(VIDEO_TV OFF)
if(FRANK_VIDEO_OUT STREQUAL "cvbs" AND FRANK_BOARD STREQUAL "PB")
    set(VIDEO_TV ON)
    set(VIDEO_MHZ 501)      # near a multiple of the samples' rate (frank-sdk's cvbs.c)
elseif(FRANK_VIDEO_OUT STREQUAL "composite" AND FRANK_BOARD STREQUAL "M2")
    set(VIDEO_TV ON)
elseif(NOT FRANK_VIDEO_OUT STREQUAL "hdmi" OR FRANK_HDMI_BACKEND MATCHES "^(murm|lut)$")
    message(FATAL_ERROR "frank-video: the picture is HDMI on the HSTX or the PIO, composite on M2, or cvbs on PB")
endif()
if(VIDEO_TV)
    set(FRANK_CPU_MHZ ${VIDEO_MHZ})     # (frank-sdk takes 315 for cvbs if none is set)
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
if(VIDEO_TV)
    list(REMOVE_ITEM FW_SOURCES src/fw/convert.c)
    list(APPEND FW_SOURCES src/fw/tv.c)
    set_source_files_properties(src/fw/tv.c PROPERTIES COMPILE_OPTIONS "-O3;-fno-tree-loop-distribute-patterns")
endif()
add_executable(frank-video ${FW_SOURCES} ${UI_SOURCES} ${MPEG_SOURCES})
set_source_files_properties(src/fw/vid.c src/fw/vhs.c src/fw/convert.c src/fw/jobs.c src/fw/sound.c ${MPEG_SOURCES}
    PROPERTIES COMPILE_OPTIONS "-O3;-fno-tree-loop-distribute-patterns")
target_include_directories(frank-video PRIVATE src src/fw src/mpeg src/ui src/ui/fonts
    ${FRANK_SDK_PATH}/drivers/video/hstx)
target_compile_options(frank-video PRIVATE -Wall)
target_compile_definitions(frank-video PRIVATE
    FRANK_VERSION="${FRANK_VERSION}"
    VIDEO_BOARD="${FRANK_BOARD}"
    VID_TV=$<BOOL:${VIDEO_TV}>
    PICO_MALLOC_PANIC=0
    PICO_HEAP_SIZE=0
    PICO_CORE1_STACK_SIZE=0
    FRANK_CPU_MHZ=${VIDEO_MHZ}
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

# frank-sdk's linker script with a main stack of 14 KB (of its 32; 10 where the SRAM is short) and, where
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
    if(FRANK_BOARD MATCHES "^(NA|NB|FZ|FN|AF|Z0)$")
        # Their SDIO and PIO USB take up to 14 KB more: a main stack of 10 KB
        # (3.1 KB used at most), and what only the menus and core 0 use rarely
        # goes to the PSRAM
        _patch("LENGTH = 512k - 32k" "LENGTH = 512k - 10k")
        _patch("ORIGIN = 0x20078000, LENGTH = 32k - 256" "ORIGIN = 0x2007D800, LENGTH = 10k - 256")
        _patch("        __psram_bss_start__ = .;\n" "        __psram_bss_start__ = .;\n        *thumb.c.o(.bss.err*)\n        *palette.c.o(.bss.to_lin)\n        *fw_ui.c.o(.bss.wanted .bss.path*)\n        *sd_spi_fallback.c.o(.bss.crc16_table)\n")
        _patch("        __psram_data_start__ = .;\n" "        __psram_data_start__ = .;\n        *player.c.o(.data.aes .data.ves)\n")
        if(FRANK_HDMI_BACKEND STREQUAL "hstx")
            _patch("        __psram_bss_start__ = .;\n" "        __psram_bss_start__ = .;\n        *frank_video.c.o(.bss.pal16 .bss.pal16_next .bss.pal12 .bss.pal12_next)\n")
        endif()
    else()
        _patch("LENGTH = 512k - 32k" "LENGTH = 512k - 14k")
        _patch("ORIGIN = 0x20078000, LENGTH = 32k - 256" "ORIGIN = 0x2007C800, LENGTH = 14k - 256")
    endif()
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

# The PIO's HDMI driver with vid.c's lines (vid_pio.h) in its 640x480 mode, for
# lines of palette entries: a copy in the build folder too
function(video_pio)
    get_target_property(_all frank_video INTERFACE_SOURCES)
    set(_dir ${FRANK_SDK_DIR}/drivers/video)
    set(_src ${_all})
    list(FILTER _src INCLUDE REGEX "pio/hdmi_pio\\.c$")
    list(LENGTH _src _n)
    if(NOT _n EQUAL 1)
        message(FATAL_ERROR "frank-video: where is frank-sdk's hdmi_pio.c? (${_src})")
    endif()
    file(READ ${_src} _c)
    function(_patch from to)
        string(FIND "${_c}" "${from}" _at)
        if(_at LESS 0)
            message(FATAL_ERROR "frank-video: frank-sdk's hdmi_pio.c no longer has: ${from}")
        endif()
        string(REPLACE "${from}" "${to}" _c "${_c}")
        set(_c "${_c}" PARENT_SCOPE)
    endfunction()
    _patch("#include \"../pio_video_compat.h\"" "#include \"${_dir}/pio_video_compat.h\"\n#include \"vid_pio.h\"\nstatic uint16_t vid_black_px;")
    _patch("#include \"../hdmi_lane_order.h\"" "#include \"${_dir}/hdmi_lane_order.h\"")
    _patch("        const uint8_t *src = row_cb ? row_cb(line) : NULL;\n" "        const uint8_t *src = NULL;\n")
    _patch("            row = hf->ramp[line & 3];
            if (src)
                expand_line(hf->sym[line & 3], src, hf->pal);
            else
                fill_line(hf->sym[line & 3], hf->black);
" "            const int k = vid_pio_line(line);
            row = k < 0 ? NULL : hf->ramp[k];
")
    _patch("set_block(&b[3], row, ROW_PIXELS, ctrl_quiet);" "set_block(&b[3], row ? row : &vid_black_px, ROW_PIXELS, row ? ctrl_quiet : ctrl_quiet_fixed);")
    _patch("static void __not_in_flash_func(expand_line)" "static void __attribute__((unused)) __not_in_flash_func(expand_line)")
    string(APPEND _c "
uint64_t vid_pio_lane(int channel, uint32_t level) { return ser_lane(bal_sym[level & 255], channel); }
uint64_t vid_pio_symbol(uint32_t r, uint32_t g, uint32_t b) { return ser3(bal_sym[b & 255], bal_sym[g & 255], bal_sym[r & 255]); }
/* black lines: the palette's first entry, which this mode does not use */
uint64_t (*vid_pio_init(void))[VID_PIO_W] {
    uint64_t *c = (uint64_t *)pal_tab;
    c[0] = c[1] = hf->black;
    vid_black_px = pal_idx;
    return hf->sym;
}
")
    set(_out ${CMAKE_CURRENT_BINARY_DIR}/hdmi_pio.c)
    file(WRITE ${_out} "${_c}")
    list(REMOVE_ITEM _all ${_src})
    set_property(TARGET frank_video PROPERTY INTERFACE_SOURCES ${_all} ${_out})
endfunction()

# The composite drivers with vid.c's lines (vid_tv_line: samples, not palette
# entries) for their own: copies in the build folder too
function(video_tv)
    get_target_property(_all frank_video INTERFACE_SOURCES)
    if(FRANK_VIDEO_OUT STREQUAL "cvbs")
        set(_dir ${FRANK_SDK_DIR}/drivers/video/cvbs)
        set(_name cvbs.c)
        set(_edit cvbs.c)
    else()
        set(_dir ${FRANK_SDK_DIR}/drivers/video/composite)
        set(_name composite_tv.c)
        set(_edit tv-software.c)        # (composite_tv.c includes it)
    endif()
    if(NOT "${_dir}/${_name}" IN_LIST _all)
        message(FATAL_ERROR "frank-video: where is frank-sdk's ${_name}? (${_all})")
    endif()
    file(READ ${_dir}/${_edit} _c)
    function(_patch from to)
        string(FIND "${_c}" "${from}" _at)
        if(_at LESS 0)
            message(FATAL_ERROR "frank-video: frank-sdk's ${_edit} no longer has: ${from}")
        endif()
        string(REPLACE "${from}" "${to}" _c "${_c}")
        set(_c "${_c}" PARENT_SCOPE)
    endfunction()
    if(FRANK_VIDEO_OUT STREQUAL "cvbs")
        _patch("#include \"cvbs.h\"\n" "#include \"cvbs.h\"\n#include \"tv.h\"\n")
        _patch("#define PIC_AT        202u" "#define PIC_AT        138u")
        _patch("(CVBS_W * 2u)" "TV_W")
        _patch("x < CVBS_W; x++) px[x] = v;" "x < PIC_LEN / 2u; x++) px[x] = v;")
        _patch("    const uint8_t *row = NULL;\n" "    const uint8_t *row = NULL;\n    if (ln >= PIC_FIRST && vid_tv_line(2u * (ln - PIC_FIRST), false, out + PIC_AT)) return;\n")
    else()
        _patch("#include \"../pio_video_compat.h\"" "#include \"${FRANK_SDK_DIR}/drivers/video/pio_video_compat.h\"\n#include \"tv.h\"")
        # (the field it calls the first has the lower lines on a set)
        _patch("            if ((y >= 240) || (y < 0) || (input_buffer == NULL"
               "            if (y >= 0 && y < 240 && vid_tv_line((uint32_t)(2 * y + !field), (li != 0) != (conv_color[li] == conv_colorINV[li]), (uint8_t *)lines_buf[lines_buf_inx] + 144)) {\n            } else if ((y >= 240) || (y < 0) || (input_buffer == NULL")
        # Sync was half as deep again as it should be against the picture, and
        # a set turned all of it down (measured on FRANK PGA rev A): blanking
        # at 9 of the 63 steps for 15, black at 13, the burst 20 IRE
        _patch("video_mode.LVL_C_MAX = 15;" "video_mode.LVL_C_MAX = 9;")
        _patch("video_mode.LVL_BLACK += 2;" "video_mode.LVL_BLACK += 4;")
        _patch("ampl = max_ampl * 0.5;" "ampl = 8;")
        file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/tv/tv-software.c "${_c}")
        file(READ ${_dir}/composite_tv.c _c)
    endif()
    set(_out ${CMAKE_CURRENT_BINARY_DIR}/tv/${_name})
    file(WRITE ${_out} "${_c}")
    list(REMOVE_ITEM _all ${_dir}/${_name})
    set_property(TARGET frank_video PROPERTY INTERFACE_SOURCES ${_all} ${_out})
endfunction()

frank_firmware(frank-video NAME frank-video_${FRANK_VIDEO_OUT})
video_linker_script(frank-video)
if(VIDEO_TV)
    video_tv()
elseif(FRANK_HDMI_BACKEND STREQUAL "hstx")
    video_hstx32()
else()
    video_pio()
endif()
target_link_options(frank-video PRIVATE -Wl,-Map=frank-video.map -Wl,--no-enum-size-warning
    -Wl,--wrap=frank_reboot_clean)   # cfg.c: a restart asked for is no failed start

message(STATUS "frank-video: ${FRANK_VERSION} for ${FRANK_BOARD}, ${FRANK_VIDEO_OUT}: console ${FRANK_CONSOLE}, USB host ${FRANK_USB_HOST}")
