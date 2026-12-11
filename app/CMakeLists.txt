# Compagnon: a native app (.e16app) for the E16 launcher. Cross-compiled with
# the launcher's app SDK, as Swell is:
#
#   cmake -S app -B app/build -G Ninja && cmake --build app/build   # app/build/compagnon.e16app
#
# Needs arm-none-eabi-gcc (Arm GNU Toolchain), CMake, Ninja, Python 3, and
# the launcher's tree with its E16-SDK submodule (E16_LAUNCHER_DIR, default
# ../reference/e16-sdk-examples). Copy the .e16app to /apps on the E16's
# drive in Disk mode.
#
# The host tests are separate: test/run_tests.ps1 (clang).
cmake_minimum_required(VERSION 3.20)
set(E16_LAUNCHER_DIR ${CMAKE_CURRENT_LIST_DIR}/../reference/e16-sdk-examples CACHE PATH "e16-sdk-examples checkout")
if(NOT EXISTS ${E16_LAUNCHER_DIR}/apps/sdk/cmake/e16app.cmake)
    message(FATAL_ERROR "E16_LAUNCHER_DIR (${E16_LAUNCHER_DIR}) has no apps/sdk: clone charlesvestal/e16-sdk-examples --recursive")
endif()
set(CMAKE_TOOLCHAIN_FILE ${E16_LAUNCHER_DIR}/external/E16-SDK/cmake/arm-none-eabi.cmake)
project(compagnon C)
set(CMAKE_C_STANDARD 11)
# The toolchain file links firmware against newlib-nano; apps link against
# libgcc only (e16app.cmake).
set(CMAKE_EXE_LINKER_FLAGS "")
include(${E16_LAUNCHER_DIR}/apps/sdk/cmake/e16app.cmake)

e16_add_app(compagnon
    src/app.c src/ui.c src/scene_uroboros.c
    src/core/model.c src/core/accel.c src/core/ctl.c src/core/out.c src/core/proto.c src/core/router.c
    src/core/store.c src/core/editor.c src/core/clock.c src/core/loop.c src/core/perf.c src/core/sxq.c src/core/menu.c
    ${E16_LAUNCHER_DIR}/src/ui/font.c)  # the launcher's 5x7 font (freestanding)
target_include_directories(compagnon.elf PRIVATE src src/core ${E16_LAUNCHER_DIR}/src/ui)
