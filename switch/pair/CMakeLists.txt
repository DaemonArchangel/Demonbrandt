cmake_minimum_required(VERSION 3.25)
project(demonbrandt_pair LANGUAGES C CXX)
if(NOT NINTENDO_SWITCH OR NOT CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch")
    message(FATAL_ERROR "Use devkitPro Switch.cmake")
endif()
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(PS3RECOMP_SOURCE "" CACHE PATH "Exact pinned ps3recomp with build-only NX overlay")
add_executable(des_nx_pair main.cpp ../vm/nx_vm.cpp ../spu/dma_range.cpp test_pair.c pair_threads.cpp
    "${PS3RECOMP_SOURCE}/runtime/spu/spu_coherency.c"
    "${PS3RECOMP_SOURCE}/nx_generated/spu/spu_recomp.c"
    "${PS3RECOMP_SOURCE}/runtime/memory/vm_local.c"
    "${PS3RECOMP_SOURCE}/runtime/memory/vm_sysmem.c")
target_include_directories(des_nx_pair PRIVATE "${PS3RECOMP_SOURCE}" "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../vm" "${CMAKE_CURRENT_SOURCE_DIR}/../spu" "${PS3RECOMP_SOURCE}/include" "${PS3RECOMP_SOURCE}/runtime/spu" "${PS3RECOMP_SOURCE}/nx_generated/spu")
target_compile_options(des_nx_pair PRIVATE -Wall -Wextra -fno-strict-aliasing -ffp-contract=off)
nx_create_nro(des_nx_pair)
