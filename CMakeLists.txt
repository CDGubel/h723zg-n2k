cmake_minimum_required(VERSION 3.22)

#
# This file is generated only once,
# and is not re-generated if converter is called multiple times.
#
# User is free to modify the file as much as necessary
#

# Setup compiler settings
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)


# Define the build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Set the project name
set(CMAKE_PROJECT_NAME h723zg-n2k)

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

# Core project settings
project(${CMAKE_PROJECT_NAME})
message("Build type: " ${CMAKE_BUILD_TYPE})

# Enable CMake support for ASM, C and C++ (C++ for the NMEA 2000 library)
enable_language(C CXX ASM)

# Create an executable object type
add_executable(${CMAKE_PROJECT_NAME})

# The Ethernet descriptors and the lwIP zero-copy RX pool live in RAM_D2 (see
# .lwip_sec in STM32H723xG_flash.ld). SystemInit() guards the D2 SRAM clock
# enable behind this macro; without it the SRAM is never clocked and the first
# write to 0x30000000 raises an imprecise bus fault.
#
# This MUST be add_compile_definitions (directory scope) rather than
# target_compile_definitions on the executable: system_stm32h7xx.c is compiled
# into the STM32_Drivers OBJECT library created by the subdirectory below, so a
# target-scoped definition would never reach it.
add_compile_definitions(DATA_IN_D2_SRAM)

# Add STM32CubeMX generated sources
add_subdirectory(cmake/stm32cubemx)

# Link directories setup
target_link_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined library search paths
)

# Add sources to executable
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user sources here
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/can_bus.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/can_fd_test.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/can_loopback.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/cpp_runtime.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/NMEA2000_stm32h7.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/n2k_node.cpp
)

# ttlappalainen/NMEA2000 (MIT), a git submodule pinned to one commit. Only the
# parts this node uses; the library's own CMakeLists.txt is for host tests.
set(N2K_LIB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/lib/NMEA2000/src)
if(NOT EXISTS ${N2K_LIB_DIR}/NMEA2000.cpp)
    message(FATAL_ERROR "lib/NMEA2000 is empty: run  git submodule update --init")
endif()
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    ${N2K_LIB_DIR}/NMEA2000.cpp
    ${N2K_LIB_DIR}/N2kMsg.cpp
    ${N2K_LIB_DIR}/N2kMessages.cpp
    ${N2K_LIB_DIR}/N2kStream.cpp
    ${N2K_LIB_DIR}/N2kTimer.cpp
    ${N2K_LIB_DIR}/N2kGroupFunction.cpp
    ${N2K_LIB_DIR}/N2kGroupFunctionDefaultHandlers.cpp
)

# Add include paths
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined include paths
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Inc
    ${N2K_LIB_DIR}
)

# FDCAN1 mode, see App/Src/can_bus.c.
#   OFF (default): internal loopback, the transceiver held in Stand-by.
#   ON:            normal mode, the transceiver on: the board sends on the bus.
# Switch with  cmake --preset Debug -DCAN_TRANSCEIVER=ON  (or =OFF). The value
# stays in build/Debug until changed.
option(CAN_TRANSCEIVER "FDCAN1 in normal mode with the transceiver on" OFF)
if(CAN_TRANSCEIVER)
    message(STATUS "CAN_TRANSCEIVER=ON: FDCAN1 normal mode, transceiver on (sends on the bus)")
else()
    message(STATUS "CAN_TRANSCEIVER=OFF: FDCAN1 internal loopback, transceiver in Stand-by")
endif()

# CAN FD test, see App/Src/can_fd_test.c. Works with either CAN_TRANSCEIVER.
#   OFF (default): the NMEA 2000 node, classic CAN 250 kbit/s.
#   ON:            no NMEA 2000 node. A test task sends 64-byte CAN FD frames
#                  (500 kbit/s arbitration, 2 Mbit/s data) and echoes the PC's.
# Switch with  cmake --preset Debug -DCAN_FD_TEST=ON  (or =OFF).
option(CAN_FD_TEST "CAN FD test task instead of the NMEA 2000 node" OFF)
if(CAN_FD_TEST)
    message(STATUS "CAN_FD_TEST=ON: CAN FD test (500 k / 2 Mbit/s), no NMEA 2000 node")
else()
    message(STATUS "CAN_FD_TEST=OFF: NMEA 2000 node, classic CAN 250 kbit/s")
endif()

# Add project symbols (macros)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined symbols
    CAN_TRANSCEIVER=$<BOOL:${CAN_TRANSCEIVER}>
    CAN_FD_TEST=$<BOOL:${CAN_FD_TEST}>
)

# Remove wrong libob.a library dependency when using cpp files
list(REMOVE_ITEM CMAKE_C_IMPLICIT_LINK_LIBRARIES ob)

# Add linked libraries
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx

    # Add user defined libraries
)
