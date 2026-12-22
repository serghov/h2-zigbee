# Define minimal required version of CMake.
cmake_minimum_required(VERSION "3.25")

# Project definition
project(
	xiao_battery_lamp
	VERSION 1.0
	LANGUAGES C CXX ASM
)

# Include the definition of the slc_xiao_battery_lamp target,
# which contains the content of the SLC project
include(xiao_battery_lamp.cmake)

add_executable(xiao_battery_lamp
    # Add additional sources here
    "../../common/h2_bpf.c"
    "../../common/h2_rules.c"
    "../../common/h2_rules_zcl.c"
    "../../common/h2_safe.c"
)

target_include_directories(xiao_battery_lamp PUBLIC
    # Add additional include paths here
)

# Include dirs on slc so app.c (compiled under slc) can find common/ headers
target_include_directories(slc PUBLIC
    "../../common"
    ".."
)

target_compile_definitions(xiao_battery_lamp PUBLIC
    # Add additional macros here
)

target_compile_options(xiao_battery_lamp PUBLIC
    # Set additional compiler flags here
)

target_link_options(xiao_battery_lamp PUBLIC
    # Set additional linker flags here
)

# Bench build: H2_BENCH=1 in the environment keeps the USB serial console (and the bench-only
# features of ../common, see common/h2_build.h). Without it the build is the one for battery
# use: no console, so the processor can sleep.
if(DEFINED ENV{H2_BENCH})
    target_compile_definitions(slc PUBLIC H2_BENCH=$ENV{H2_BENCH})
    message(STATUS "H2_BENCH=$ENV{H2_BENCH}")
endif()

# Link with the content defined in the SLC project
target_link_libraries(xiao_battery_lamp PRIVATE
    slc
)

# Include managed project content if available
include(xiao_battery_lamp_project.cmake OPTIONAL RESULT_VARIABLE managed_project)
if(managed_project)
    message(STATUS "Using managed project content from ${managed_project}")
endif()

# Force the gcc linker command
set_target_properties(xiao_battery_lamp PROPERTIES LINKER_LANGUAGE C)

# Create .bin, .hex and .s37 artifacts after building the project
add_custom_command(TARGET xiao_battery_lamp
    POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} ${OBJCOPY_SREC_CMD} "$<TARGET_FILE:xiao_battery_lamp>" "$<TARGET_FILE_DIR:xiao_battery_lamp>/$<TARGET_FILE_BASE_NAME:xiao_battery_lamp>.s37"
    COMMAND ${CMAKE_OBJCOPY} ${OBJCOPY_IHEX_CMD} "$<TARGET_FILE:xiao_battery_lamp>" "$<TARGET_FILE_DIR:xiao_battery_lamp>/$<TARGET_FILE_BASE_NAME:xiao_battery_lamp>.hex"
    COMMAND ${CMAKE_OBJCOPY} ${OBJCOPY_BIN_CMD}  "$<TARGET_FILE:xiao_battery_lamp>" "$<TARGET_FILE_DIR:xiao_battery_lamp>/$<TARGET_FILE_BASE_NAME:xiao_battery_lamp>.bin" 
)

# Run post-build pipeline to perform additional post-processing
if(post_build_command)
add_custom_command(TARGET xiao_battery_lamp
    POST_BUILD
    WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}/..
    COMMAND ${post_build_command}
)
endif()

# Create OTA image after build
add_custom_command(TARGET xiao_battery_lamp
    POST_BUILD
    COMMAND ${CMAKE_COMMAND}
        -DPROJECT_NAME=xiao_battery_lamp
        -DIMAGE_TYPE=0x4C50
        -DOTA_STRING=XIAO\ battery\ lamp
        -DMANUFACTURER_ID=0x115F
        -DDEVICE=EFR32MG24B220F1536IM48
        -DAPP_C=${CMAKE_CURRENT_LIST_DIR}/../app.c
        -DS37=$<TARGET_FILE_DIR:xiao_battery_lamp>/xiao_battery_lamp.s37
        -DOUT_DIR=$<TARGET_FILE_DIR:xiao_battery_lamp>
        -P ${CMAKE_CURRENT_LIST_DIR}/../../common/create_ota.cmake
    COMMENT "Creating OTA image for xiao_battery_lamp..."
    VERBATIM
)
