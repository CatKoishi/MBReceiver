# MBReceiver

基于 TEF6686 系列收音芯片和 GD32F103RC 的 LW/MW/SW/FM/航空波段收音机固件。

原项目：[CatKoishi/MBReceiver](https://github.com/CatKoishi/MBReceiver)。历史版本的更新记录见 [User/README.txt](User/README.txt)。

## 硬件

| 部件 | 型号 | 连接 |
| --- | --- | --- |
| 主控 | GD32F103RC，108 MHz | |
| 收音芯片 | TEF6686/6687/6688/6689 | 软件 I2C，PB10 SCL、PB11 SDA |
| 耳机放大 | MAX9723 | 与收音芯片同一条 I2C |
| 存储 | AT24C08 | 软件 I2C，PB8、PB9 |
| 屏幕 | ST7525，192×64 | SPI1，PC6 RST、PC7 DC、PC8 CS |

## 航空波段

范围 108–137 MHz，AM 解调。移植自 [PE5PVB/TEF6686_ESP32](https://github.com/PE5PVB/TEF6686_ESP32)，只支持 V102 和 V205 版本的收音芯片，其他版本切换波段时会跳过它。使用 FM 的天线输入，灵敏度取决于硬件前端对这一频段的响应。

| 操作 | 作用 |
| --- | --- |
| 长按左旋钮 | 切换波段：LW → MW → SW → FM → AIR |
| 短按左旋钮 | 步进：25K → 8.33K → 100K → 1M |
| 短按上/下键 | 上一个/下一个存台 |
| 长按上/下键 | 向上/向下扫描 |
| 短按 OK | 左旋钮依次调节：频率 → 静噪 → 带宽 |
| 长按 OK | 存台 |
| 菜单 → Tuning | 静噪、扫描方式（BAND 整个范围，CH 只扫存台）、恢复时间、扫描范围、自动存台 |

- 扫描会循环进行，遇到信号停下收听（显示 HOLD），信号消失 3 秒后继续。短按任意键或转左旋钮停止，长按上/下键跳过当前频道，长按 OK 停止并存台。恢复时间设为 0 时，停台后不再继续。
- 电平条上的竖线是静噪门限，电平条变为实心并显示 OPEN 表示静噪已打开。静噪设为 0 时关闭静噪，扫描改用 15 dBuV 作为停台门限。
- 8.33K 步进使用航空频道名：118.005 与 118.000 是同一个载波，118.010 实际为 118.0083 MHz，118.015 实际为 118.0167 MHz。
- 低于 118 MHz 时显示 NAV（导航台），121.500 MHz 显示 SOS（应急频率）。
- 自动存台（Seek CH）只增加新频道，不会清空已有的存台。

设置保存在 EEPROM 第 0 块 0x4A–0x4B 和 0x50–0x57，存台保存在第 1 块 0x80–0xE4，都是以前没有使用的位置，原有设置和存台的布局不变。

## 存台数量

| LW | MW | SW | FM | AIR |
| --- | --- | --- | --- | --- |
| 20 | 100 | 400 | 200 | 50 |

菜单的 Memory 页每页显示 32 个台，左旋钮逐个选择，短按上/下键翻页。

MW 超过 50 个、SW 或 FM 超过 100 个时，存台改用压缩格式保存，否则仍是原来的格式，所以旧版本的存台可以直接使用。换回旧固件时，超过原来数量的波段会显示没有存台。修改上限前请看 `channels.c` 开头的空间计算。

## 代码结构

```
User/
  main.c, init.c          启动和外设初始化
  gd32f10x_it.c           中断入口，只设标志和计数，不做 I2C、EEPROM 操作
  systick.c, critical.c   延时、临界区
  app/
    radio                 当前状态 gRadio、主循环、后台任务
    seek                  搜台
    air                   航空波段的频道、静噪和扫描
    menu                  列表菜单（表驱动）
    menu_pages            存台、设备信息、定时关机、信号发生器等页面
    settings              用户设置 gSettings、断电记忆、EEPROM 布局
    channels              存台列表 gChannels
    band                  各波段的频率范围和步进
    input, backlight, power   按键旋钮、背光、电池和定时关机
  hardware/
    tef668x               收音芯片和耳放驱动
    tef668x_air.h         航空波段的芯片补丁数据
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
- [ ] SW 或 FM 存台超过 100 个后断电重启，存台仍在
- [ ] 航空波段能收到信号，频率准确，25K 和 8.33K 频道声音正常
- [ ] 静噪的打开和关闭；扫描停台、恢复、跳过和停止
- [ ] 从航空波段切换到其他波段后，FM 和 AM 接收与之前相同
- [ ] 在航空波段关机再开机，频率、设置和存台仍在

工程保持不开编译优化。延时和共享变量已经整理过，但开启优化需要先在真机上验证。

## 许可证

`User/hardware/tef668x_air.h` 和 `tef668x.c` 中的航空波段调谐方法来自 [PE5PVB/TEF6686_ESP32](https://github.com/PE5PVB/TEF6686_ESP32)，按 [GPL-3.0-or-later](LICENSES/GPL-3.0.txt) 授权。包含航空波段的固件对外发布时（源码或 hex/bin），需要遵守 GPLv3。

原项目 CatKoishi/MBReceiver 没有附带许可证，对外发布前需要取得原作者同意。
