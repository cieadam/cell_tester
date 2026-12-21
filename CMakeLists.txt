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
# copy pico_sdk_import.cmake form pico_sdk
include(pico_sdk_import.cmake) 
project(cell_tester C CXX ASM)
pico_sdk_init()

add_executable(cell_tester cell_tester.c lcd1602/lcd1602.c encoder/encoder.c)
pico_generate_pio_header(cell_tester ${CMAKE_CURRENT_LIST_DIR}/encoder/quadrature.pio)
pico_enable_stdio_uart(cell_tester 0)
pico_enable_stdio_usb(cell_tester 1)
target_include_directories(cell_tester PRIVATE lcd1602 encoder)
target_link_libraries(cell_tester pico_stdlib hardware_i2c hardware_pio hardware_clocks hardware_pwm hardware_adc hardware_dma)
pico_add_extra_outputs(cell_tester)
