set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR powerpc64)

set(PS3DEV "/usr/local/ps3dev")
set(PS3_PPU "${PS3DEV}/ppu")

set(CMAKE_C_COMPILER "${PS3_PPU}/bin/powerpc64-ps3-elf-gcc")
set(CMAKE_CXX_COMPILER "${PS3_PPU}/bin/powerpc64-ps3-elf-g++")
set(CMAKE_AR "${PS3_PPU}/bin/powerpc64-ps3-elf-ar")
set(CMAKE_RANLIB "${PS3_PPU}/bin/powerpc64-ps3-elf-ranlib")
set(CMAKE_STRIP "${PS3_PPU}/bin/powerpc64-ps3-elf-strip")

set(CMAKE_C_FLAGS_INIT "-mcpu=cell -mhard-float -fmodulo-sched -ffunction-sections -fdata-sections -O3 -I${PS3_PPU}/include")
set(CMAKE_CXX_FLAGS_INIT "-mcpu=cell -mhard-float -fmodulo-sched -ffunction-sections -fdata-sections -O3 -I${PS3_PPU}/include")

set(CMAKE_FIND_ROOT_PATH "${PS3_PPU}")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
