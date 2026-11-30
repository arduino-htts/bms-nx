cmake_minimum_required(VERSION 3.20)
project(bms_nx VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Parser + formatting: no SDL, no libnx, so it also builds on a PC and is unit
# tested there.
add_library(bms_core src/bms.cpp src/encoding.cpp src/wav.cpp src/songdb.cpp vendor/stb_vorbis.c
    vendor/stb_image_impl.c
    vendor/pl_mpeg_impl.c)
target_include_directories(bms_core PUBLIC src)
target_include_directories(bms_core PRIVATE vendor)
target_compile_options(bms_core PRIVATE -Wall -Wextra -Wpedantic)

if(NOT NINTENDO_SWITCH)
    enable_testing()
    add_executable(parser_tests tests/parser_tests.cpp)
    target_link_libraries(parser_tests PRIVATE bms_core)
    add_test(NAME parser COMMAND parser_tests)

    # Optional desktop build of the UI for quick iteration:
    #   cmake -S . -B build-pc -DBMS_NX_DESKTOP=ON && cmake --build build-pc
    option(BMS_NX_DESKTOP "Build the SDL UI for the desktop" OFF)
    if(BMS_NX_DESKTOP)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2>=2.0.18)
        add_executable(bms-nx src/main.cpp src/font.cpp src/audio.cpp src/keymap.cpp src/skin.cpp src/bga.cpp)
        target_link_libraries(bms-nx PRIVATE bms_core PkgConfig::SDL2)
    endif()
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2>=2.0.18)

    add_executable(bms-nx src/main.cpp src/font.cpp src/audio.cpp src/keymap.cpp src/skin.cpp src/bga.cpp)
    target_link_libraries(bms-nx PRIVATE bms_core PkgConfig::SDL2 ${SDL2_STATIC_LIBRARIES})

    nx_generate_nacp(OUTPUT bms-nx.nacp
        NAME "BMS-NX"
        AUTHOR "bms-nx"
        VERSION "${PROJECT_VERSION}")
    nx_create_nro(bms-nx
        NACP bms-nx.nacp
        ICON "${CMAKE_CURRENT_SOURCE_DIR}/icon.jpg"
        ROMFS "${CMAKE_CURRENT_SOURCE_DIR}/romfs")
endif()
