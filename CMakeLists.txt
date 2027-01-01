cmake_minimum_required(VERSION 3.20)
project(MBReceiver LANGUAGES C ASM)

# 交叉编译时生成固件；用本机编译器配置时只编译并运行模拟测试。
if(NOT CMAKE_CROSSCOMPILING)
  enable_testing()
  add_subdirectory(tests)
  return()
endif()

set(CMSIS_DIR Firmware/CMSIS)
set(PERIPH_DIR Firmware/GD32F10x_standard_peripheral)
file(GLOB PERIPH_SOURCES CONFIGURE_DEPENDS ${PERIPH_DIR}/Source/*.c)
include(cmake/sources.cmake)

add_executable(MBReceiver
  ${APP_SOURCES}
  ${PERIPH_SOURCES}
  ${CMSIS_DIR}/GD/GD32F10x/Source/system_gd32f10x.c
  cmake/startup_gd32f10x_hd_gcc.S
)
set_target_properties(MBReceiver PROPERTIES SUFFIX .elf)

target_include_directories(MBReceiver PRIVATE ${APP_INCLUDE_DIRS})
target_include_directories(MBReceiver SYSTEM PRIVATE
  ${PERIPH_DIR}/Include
  ${CMSIS_DIR}
  ${CMSIS_DIR}/GD/GD32F10x/Include
)
target_compile_definitions(MBReceiver PRIVATE GD32F10X_HD)

# 与 Keil 工程一样不开优化。
target_compile_options(MBReceiver PRIVATE
  -mcpu=cortex-m3 -mthumb -ffunction-sections -fdata-sections
  $<$<COMPILE_LANGUAGE:C>:-O0 -g3 -std=gnu99>
)
set_source_files_properties(${APP_SOURCES} PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Wno-unused-function")

target_link_libraries(MBReceiver PRIVATE m)
target_link_options(MBReceiver PRIVATE
  -mcpu=cortex-m3 -mthumb -nostartfiles --specs=nano.specs --specs=nosys.specs
  -T${CMAKE_SOURCE_DIR}/cmake/gd32f103rc.ld
  -Wl,--gc-sections -Wl,-Map=MBReceiver.map -Wl,--no-warn-rwx-segments
)
set_target_properties(MBReceiver PROPERTIES LINK_DEPENDS ${CMAKE_SOURCE_DIR}/cmake/gd32f103rc.ld)

add_custom_command(TARGET MBReceiver POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:MBReceiver> MBReceiver.hex
  COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:MBReceiver> MBReceiver.bin
  COMMAND ${CMAKE_SIZE} $<TARGET_FILE:MBReceiver>
)
