# MBReceiver

基于 TEF6686 系列收音芯片和 GD32F103RC 的 LW/MW/SW/FM 收音机固件。

原项目：[CatKoishi/MBReceiver](https://github.com/CatKoishi/MBReceiver)。历史版本的更新记录见 [User/README.txt](User/README.txt)。

## 硬件

| 部件 | 型号 | 连接 |
| --- | --- | --- |
| 主控 | GD32F103RC，108 MHz | |
| 收音芯片 | TEF6686/6687/6688/6689 | 软件 I2C，PB10 SCL、PB11 SDA |
| 耳机放大 | MAX9723 | 与收音芯片同一条 I2C |
| 存储 | AT24C08 | 软件 I2C，PB8、PB9 |
| 屏幕 | ST7525，192×64 | SPI1，PC6 RST、PC7 DC、PC8 CS |

## 代码结构

```
User/
  main.c, init.c          启动和外设初始化
  gd32f10x_it.c           中断入口，只设标志和计数，不做 I2C、EEPROM 操作
  systick.c, critical.c   延时、临界区
  app/
    radio                 当前状态 gRadio、主循环、后台任务
    seek                  搜台
    menu                  列表菜单（表驱动）
    menu_pages            存台、设备信息、定时关机、信号发生器等页面
    settings              用户设置 gSettings、断电记忆、EEPROM 布局
    channels              存台列表 gChannels
    band                  各波段的频率范围和步进
    input, backlight, power   按键旋钮、背光、电池和定时关机
  hardware/
    tef668x               收音芯片和耳放驱动
    LCD19264, gui         屏幕驱动和界面绘制
    soft_i2c, at24cxx     I2C 和 EEPROM
    board                 DAC、ADC 内部通道、RTC
    rds                   RDS 解码
  project/                Keil 工程
tests/                    在电脑上运行的模拟测试
```

常见修改：

- 增加一个设置项：在 `settings.h` 的结构体和 `settings.c` 的读写函数里加字段，再在 `menu.c` 对应的表里加一行。
- 修改分档参数（降噪、软静音、高切、立体声混合）：改 `tef668x.c` 里的常量表。

## 编译

### Keil MDK

打开 `User/project/MBReceiver.uvprojx`。源文件为 UTF-8 编码，如果中文注释显示乱码，在 Edit → Configuration → Editor 里把 Encoding 设为 UTF-8。

增删源文件时，Keil 工程和 `cmake/sources.cmake` 都要改。

### CMake + GCC

需要 `gcc-arm-none-eabi` 和 CMake。

```
cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=cmake/arm-none-eabi.cmake
cmake --build build -j4
```

生成 `build/MBReceiver.hex` 和 `build/MBReceiver.bin`。

## 测试

整套应用代码可以在 Linux 上运行，收音芯片、EEPROM、屏幕和按键由 `tests/sim` 模拟。

```
cmake -S . -B build-host
cmake --build build-host -j4
./build-host/tests/sim_tests            # 全部用例
./build-host/tests/sim_tests ui_        # 只运行名称包含 ui_ 的用例
```

`tests/golden` 记录了每一步操作后的画面、背光、发给收音芯片的命令和 EEPROM 写入。有意改变行为时用 `sim_tests -u` 更新，并检查 `git diff` 是否只有预期的变化。

模拟测试不能代替真机。烧录后请检查：

- [ ] 正常开机，原有设置和存台没有丢失
- [ ] 各波段调台正常，接收灵敏度与之前相同
- [ ] 四个波段的单次搜台和全波段搜台，三种 ATS 模式
- [ ] 音量 0 到 32，音量 32 时比 31 响；静音键
- [ ] 菜单里转动音量旋钮，声音和画面正常
- [ ] 立体声指示、RDS 台名、S 表
- [ ] 背光超时熄灭，操作后重新点亮
- [ ] 改设置和存台后断电重启，内容仍在
- [ ] 设备页的温度、参考电压和 LSI 校准
- [ ] 定时关机，以及长按 MENU 键唤醒

工程保持不开编译优化。延时和共享变量已经整理过，但开启优化需要先在真机上验证。
