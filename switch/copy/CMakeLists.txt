cmake_minimum_required(VERSION 3.25)
project(demonbrandt_checked_copy LANGUAGES C CXX)
if(NOT NINTENDO_SWITCH OR NOT CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch")
    message(FATAL_ERROR "Use devkitPro Switch.cmake")
endif()
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(PS3RECOMP_SOURCE "" CACHE PATH "Exact pinned ps3recomp with build-only NX overlay")
add_executable(des_nx_copy main.cpp test.c ../vm/nx_vm.cpp
    "${PS3RECOMP_SOURCE}/runtime/memory/vm_local.c"
    "${PS3RECOMP_SOURCE}/runtime/memory/vm_sysmem.c")
target_include_directories(des_nx_copy PRIVATE "${PS3RECOMP_SOURCE}" "${CMAKE_CURRENT_SOURCE_DIR}/../vm")
target_compile_options(des_nx_copy PRIVATE -Wall -Wextra -fno-strict-aliasing)
nx_create_nro(des_nx_copy)
