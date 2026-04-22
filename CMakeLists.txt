cmake_minimum_required(VERSION 3.16)

set(PICO_BOARD pico2_w CACHE STRING "Pico board type")
set(PICO_PLATFORM rp2350 CACHE STRING "Pico platform")

include(pico_sdk_import.cmake)

project(ble_midi_europi C CXX ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

pico_sdk_init()

# Homebrew's bare-metal GCC package on this machine ships without libstdc++
# headers. This firmware is pure C, so we strip Pico SDK's optional C++
# allocation shim to keep the toolchain requirement minimal.
if (TARGET pico_cxx_options)
    set_property(TARGET pico_cxx_options PROPERTY INTERFACE_SOURCES "")
endif()

add_executable(ble_midi_europi
    ble_midi_types.c
    main.c
    app/ble_midi_app.c
    app/calibration_mode.c
    app/clock_engine.c
    app/voice_allocator.c
    board/europi_board.c
    input/control_scan.c
    output/cv_output.c
    output/pulse_scheduler.c
    protocol/ble_midi_btstack.c
    protocol/ble_midi_transport.c
    protocol/midi_parser.c
    storage/ble_midi_storage.c
    ui/ble_midi_ui.c
)

target_include_directories(ble_midi_europi PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(ble_midi_europi PRIVATE
    pico_stdlib
    pico_flash
    hardware_adc
    hardware_flash
    hardware_gpio
    hardware_i2c
    hardware_irq
    hardware_pwm
    hardware_sync
    hardware_timer
    pico_btstack_ble
    pico_btstack_cyw43
    pico_cyw43_arch_none
)

pico_btstack_make_gatt_header(ble_midi_europi PRIVATE ${CMAKE_CURRENT_LIST_DIR}/profile.gatt)

pico_enable_stdio_usb(ble_midi_europi 1)
pico_enable_stdio_uart(ble_midi_europi 0)

pico_set_program_name(ble_midi_europi "EuroPi BLE MIDI")
pico_set_program_version(ble_midi_europi "0.1.0")
pico_add_extra_outputs(ble_midi_europi)

if (COMMAND suppress_btstack_warnings)
    suppress_btstack_warnings()
endif()

if (CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(ble_midi_europi PRIVATE
        -Wall
        -Wextra
        -Wno-unused-parameter
        -Wno-sign-conversion
    )
endif()
