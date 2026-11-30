cmake_minimum_required(VERSION 3.25)
project(demonbrandt_vmx LANGUAGES C CXX)
if(NOT NINTENDO_SWITCH OR NOT CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch")
    message(FATAL_ERROR "Use devkitPro Switch.cmake")
endif()
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(PS3RECOMP_SOURCE "" CACHE PATH "Exact pinned ps3recomp with build-only NX overlay")
set(ELF_CORE_SOURCE "" CACHE FILEPATH "Generated pinned loader core")
add_executable(des_nx_vmx main.cpp ../vm/nx_vm.cpp test_vmx.cpp ../ppu/lv2_bridge.c "${ELF_CORE_SOURCE}" "${CMAKE_CURRENT_BINARY_DIR}/../vmx-core/ppu_recomp.cpp"
    "${PS3RECOMP_SOURCE}/runtime/memory/vm_local.c"
    "${PS3RECOMP_SOURCE}/runtime/memory/vm_sysmem.c"
    "${PS3RECOMP_SOURCE}/runtime/syscalls/sys_memory.c"
    "${PS3RECOMP_SOURCE}/runtime/syscalls/sys_vm.c")
target_include_directories(des_nx_vmx PRIVATE "${PS3RECOMP_SOURCE}" "${CMAKE_CURRENT_SOURCE_DIR}/../vm" "${PS3RECOMP_SOURCE}/include" "${CMAKE_CURRENT_BINARY_DIR}/../vmx-core")
target_compile_definitions(des_nx_vmx PRIVATE PPU_VM_NO_INLINE=1)
target_compile_options(des_nx_vmx PRIVATE -Wall -Wextra -fno-strict-aliasing -ffp-contract=off)
nx_create_nro(des_nx_vmx)
