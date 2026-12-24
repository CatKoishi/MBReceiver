# 应用源文件列表，固件和测试共用。增删文件时请同步修改 Keil 工程。
set(APP_SOURCES
  User/main.c
  User/init.c
  User/systick.c
  User/lowpower.c
  User/critical.c
  User/gd32f10x_it.c
  User/hardware/tuner.c
  User/hardware/tuneradapt.c
  User/hardware/soft_i2c.c
  User/hardware/at24cxx.c
  User/hardware/LCD19264.c
  User/hardware/font8.c
  User/hardware/font16.c
  User/hardware/gui.c
  User/hardware/rds.c
)
set(APP_INCLUDE_DIRS User User/hardware)
