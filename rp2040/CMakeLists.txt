# RP2040（RP2040-Zero）のファームウェア。docs/SERIAL.md
#   基板の USB-C を、PC を挿せば USB シリアル（ポケコンの COM:）、キーボードを挿せばホストとして使い、
#   FPGA とは UART 1 本ずつ（1Mbps）でつなぐ。
#
# ビルド（WSL）: rp2040/build.sh（PICO_SDK_PATH は build.sh が既定の場所を入れる）
cmake_minimum_required(VERSION 3.13)

# 基板は SDK を読み込む前に決める（後だと既定の pico になる）
set(PICO_BOARD waveshare_rp2040_zero CACHE STRING "board")
include(${PICO_SDK_PATH}/external/pico_sdk_import.cmake)

project(pce500_rp2040 C CXX ASM)
set(CMAKE_C_STANDARD 11)

pico_sdk_init()

add_executable(pce500_rp2040
    main.c
    link.c
    usb_descriptors.c
)
pico_generate_pio_header(pce500_rp2040 ${CMAKE_CURRENT_LIST_DIR}/ws2812.pio)
target_include_directories(pce500_rp2040 PRIVATE ${CMAKE_CURRENT_LIST_DIR})
target_compile_options(pce500_rp2040 PRIVATE -Wall -Wextra -Wno-unused-parameter)
# 電源を入れただけでは起動しないことがある（書き込み直後は動く）。水晶の立ち上がりを長めに待つ
# （RP2040-Zero などでよく知られた対処。SDK の既定は 6ms）
target_compile_definitions(pce500_rp2040 PRIVATE PICO_XOSC_STARTUP_DELAY_MULTIPLIER=64)
target_link_libraries(pce500_rp2040
    pico_stdlib
    pico_unique_id
    hardware_uart
    tinyusb_device
    tinyusb_host
    hardware_watchdog
    hardware_pio
)
pico_add_extra_outputs(pce500_rp2040)
