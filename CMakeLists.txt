# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.1)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.1)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
cmake_minimum_required(VERSION 3.13)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)   # keeps build/compile_commands.json current for clangd
set(PICO_BOARD seeed_xiao_rp2350)
include(pico_sdk_import.cmake)   # copy from $PICO_SDK_PATH/external/
project(ui_demo C CXX ASM)
pico_sdk_init()

add_executable(ui_demo cell_tester.c lcd1602/lcd1602.c encoder/encoder.c)
pico_generate_pio_header(ui_demo ${CMAKE_CURRENT_LIST_DIR}/encoder/quadrature.pio)
pico_enable_stdio_uart(ui_demo 1)
pico_enable_stdio_usb(ui_demo 1)
target_include_directories(ui_demo PRIVATE lcd1602 encoder)
target_link_libraries(ui_demo pico_stdlib hardware_i2c hardware_pio hardware_clocks hardware_pwm hardware_adc hardware_dma)
pico_add_extra_outputs(ui_demo)
