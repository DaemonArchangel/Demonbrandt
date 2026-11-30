cmake_minimum_required(VERSION 3.25)
project(demonbrandt_vm LANGUAGES C CXX)
if(NOT NINTENDO_SWITCH OR NOT CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch")
    message(FATAL_ERROR "Use devkitPro Switch.cmake")
endif()
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(PS3RECOMP_SOURCE "" CACHE PATH "Exact pinned ps3recomp with build-only NX overlay")
add_executable(des_nx_vm main.cpp nx_vm.cpp test_vm.c
    "${PS3RECOMP_SOURCE}/runtime/memory/vm_local.c"
    "${PS3RECOMP_SOURCE}/runtime/memory/vm_sysmem.c")
target_include_directories(des_nx_vm PRIVATE "${PS3RECOMP_SOURCE}" "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(des_nx_vm PRIVATE -Wall -Wextra -fno-strict-aliasing)
nx_create_nro(des_nx_vm)
