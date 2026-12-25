find_package(Threads REQUIRED)
include(${CMAKE_SOURCE_DIR}/cmake/sources.cmake)

# 这些文件直接操作硬件，由 sim.c 代替
set(HW_ONLY User/init.c User/systick.c User/lowpower.c User/critical.c User/hardware/soft_i2c.c)
set(TEST_SOURCES ${APP_SOURCES})
list(REMOVE_ITEM TEST_SOURCES ${HW_ONLY})
list(TRANSFORM TEST_SOURCES PREPEND ${CMAKE_SOURCE_DIR}/)
set(TEST_INCLUDES ${APP_INCLUDE_DIRS})
list(TRANSFORM TEST_INCLUDES PREPEND ${CMAKE_SOURCE_DIR}/)

add_executable(sim_tests ${TEST_SOURCES} sim/sim.c 
  test_main.c test_defects.c test_ui.c test_air.c test_channels.c test_soft_i2c.c)
target_include_directories(sim_tests PRIVATE sim ${TEST_INCLUDES})
target_include_directories(sim_tests SYSTEM PRIVATE
  ${CMAKE_SOURCE_DIR}/Firmware/GD32F10x_standard_peripheral/Include
  ${CMAKE_SOURCE_DIR}/Firmware/CMSIS
  ${CMAKE_SOURCE_DIR}/Firmware/CMSIS/GD/GD32F10x/Include
)
target_compile_definitions(sim_tests PRIVATE GD32F10X_HD GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden")
target_compile_options(sim_tests PRIVATE -std=gnu11 -O1 -g -Wno-int-to-pointer-cast -Wno-pointer-to-int-cast)
target_link_libraries(sim_tests PRIVATE Threads::Threads -Wl,--wrap=TEF_AirSupported)

set_source_files_properties(${CMAKE_SOURCE_DIR}/User/main.c PROPERTIES COMPILE_DEFINITIONS main=firmware_main)

add_test(NAME sim_tests COMMAND sim_tests)
