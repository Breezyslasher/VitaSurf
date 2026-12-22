# vproc's test suite on the Vita, as an app of its own (vproc_test.vpk,
# title VPRC00001). It is not part of VitaSurf's build:
#
#   cmake -S tests/vproc -B build-vproc-test \
#         -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake
#   cmake --build build-vproc-test
#
# It writes its results to ux0:data/vproc_test/results.txt and the system log.
# -DVPROC_LINUX_ABI=ON tests the Linux/ARM value translation instead.
cmake_minimum_required(VERSION 3.10)
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
endif()
project(vproc_test C)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)

option(VPROC_LINUX_ABI "Test the Linux/ARM flag and errno translation" OFF)
set(VPROC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../vita/vproc")

add_executable(vproc_test vproc_tests.c vita-main.c "${VPROC_DIR}/vproc.c")
target_include_directories(vproc_test PRIVATE "${VPROC_DIR}")
target_compile_options(vproc_test PRIVATE
    -std=gnu99 -Wall -Wextra -Wmissing-prototypes -Wcast-align=strict -Werror -O2)
if(VPROC_LINUX_ABI)
    target_compile_definitions(vproc_test PRIVATE VPROC_LINUX_ABI)
endif()
target_link_libraries(vproc_test pthread SceKernelThreadMgr_stub
    SceKernelModulemgr_stub SceLibKernel_stub SceIofilemgr_stub SceSysmem_stub
    SceAppMgr_stub SceProcessmgr_stub)
vita_create_self(vproc_test.self vproc_test)
vita_create_vpk(vproc_test.vpk VPRC00001 vproc_test.self VERSION 01.00 NAME "vproc test")
