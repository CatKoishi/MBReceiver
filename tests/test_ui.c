/*
 * 操作脚本与基准文件逐行比较。每一步记录：屏幕哈希、背光、期间发给收音芯片的命令
 * 和写入 EEPROM 的内容。重构不应改变任何一行；有意改变行为时用 -u 更新并检查差异。
 */
#include <stdlib.h>
#include "test.h"

static char *out;
static size_t out_len;
static FILE *mem;
static bool with_air;

static void snap(const char *what)
{
	fprintf(mem, "## %s\nscreen %08X backlight %d\n%s", what, sim_screen_hash(), sim_backlight(), sim_take_log());
}

#define STEP(call) do { call; snap(#call); } while (0)

/* 原有波段的用例都在没有航空波段的情况下运行，确认加入航空波段后没有变化 */
static void start(void)
{
	sim_no_air = !with_air;
	mem = open_memstream(&out, &out_len);
	sim_log_enable(true);
	sim_boot();
	snap("boot");
}

static void finish(const char *name)
{
	char path[512];
	fclose(mem);
	snprintf(path, sizeof path, "%s/%s.txt", GOLDEN_DIR, name);
	if (test_update_golden) {
		FILE *f = fopen(path, "w");
		fwrite(out, 1, out_len, f);
		fclose(f);
		return;
	}
	FILE *f = fopen(path, "r");
	if (!f) {
		CHECK(!"golden file missing, run with -u");
		return;
	}
	char want[1024], step[1024] = "";
	const char *p = out;
	int line = 0;
	while (fgets(want, sizeof want, f)) {
		size_t n = strcspn(p, "\n");
		size_t w = strcspn(want, "\n");
		line++;
		if (!strncmp(want, "## ", 3))
			strcpy(step, want);
		if (n != w || strncmp(p, want, n)) {
			char m[2600];
			snprintf(m, sizeof m, "%s line %d differs in step %.*s\n      want: %.*s\n      got:  %.*s", name, line,
			         (int)strcspn(step, "\n"), step, (int)w, want, (int)(n > 500 ? 500 : n), p);
			test_fail(__FILE__, __LINE__, m);
			fclose(f);
			return;
		}
		p += n + (p[n] == '\n');
	}
	fclose(f);
	if (*p)
		CHECK(!"more output than golden file");
}

static const sim_station_t fm[] = {
	{ 8800, 450, 50, 50, 0, true },  { 9130, 300, 150, 100, 20, false }, { 9500, 400, 80, 50, 0, true },
	{ 10170, 600, 20, 20, 0, true }, { 10360, 550, 30, 40, 0, true },    { 10540, 280, 250, 100, 0, false },
};
static const sim_station_t am[] = {
	{ 153, 450, 200, 0, 0, false },  { 198, 500, 100, 0, 0, false },   { 639, 600, 100, 0, 0, false },
	{ 981, 550, 150, 0, 0, false },  { 5975, 450, 200, 0, 0, false },  { 9730, 500, 100, 0, 10, false },
	{ 11800, 480, 150, 0, 0, false },
};

static void defaults(void)
{
	sim_eeprom_defaults();
	sim_set_stations(false, fm, 6);
	sim_set_stations(true, am, 7);
}

static void menu(int item)
{
	sim_press(KEY_MENU);
	while (--item > 0)
		sim_press(KEY_DOWN);
	sim_press(KEY_OK);
}

TEST(ui_main_screen)
{
	defaults();
	start();
	STEP(sim_run(3000)); /* 状态、电量刷新 */
	STEP(sim_turn_left_knob(3));
	STEP(sim_turn_left_knob(-5));
	STEP(sim_press(KEY_STEP));
	STEP(sim_turn_left_knob(1));
	STEP(sim_press(KEY_STEP));
	STEP(sim_press(KEY_OK)); /* 带宽选择 */
	STEP(sim_turn_left_knob(1));
	STEP(sim_turn_left_knob(17));
	STEP(sim_turn_left_knob(-18));
	STEP(sim_press(KEY_OK));
	STEP(sim_turn_right_knob(-20));
	STEP(sim_turn_right_knob(25));
	STEP(sim_press(KEY_MUTE));
	STEP(sim_press(KEY_MUTE));
	for (int band = 0; band < 4; band++) {
		STEP(sim_long_press(KEY_STEP));
		STEP(sim_run(1500));
		for (int s = 0; s < 4; s++) {
			STEP(sim_press(KEY_STEP));
			STEP(sim_turn_left_knob(2));
			STEP(sim_turn_left_knob(-3));
		}
		STEP(sim_press(KEY_OK));
		STEP(sim_turn_left_knob(4));
		STEP(sim_turn_left_knob(-1));
		STEP(sim_press(KEY_OK));
	}
	STEP(sim_rtc_alarm());
	finish("main_screen");
}

TEST(ui_channels_and_seek)
{
	defaults();
	start();
	STEP(sim_run(200));
	STEP(sim_long_press(KEY_DOWN)); /* 向上搜台 */
	STEP(sim_run(300));
	STEP(sim_long_press(KEY_OK));
	STEP(sim_long_press(KEY_UP));
	STEP(sim_long_press(KEY_OK));
	STEP(sim_long_press(KEY_UP));
	STEP(sim_long_press(KEY_OK));
	STEP(sim_long_press(KEY_OK)); /* 重复存同一个台 */
	for (int i = 0; i < 4; i++)
		STEP(sim_press(KEY_DOWN));
	for (int i = 0; i < 4; i++)
		STEP(sim_press(KEY_UP));
	STEP(menu(4));
	STEP(sim_turn_left_knob(1));
	STEP(sim_turn_left_knob(-1));
	STEP(sim_long_press(KEY_OK));
	STEP(sim_press(KEY_MENU));
	STEP(sim_press(KEY_MENU));
	STEP(sim_run(1000));
	for (int band = 0; band < 3; band++) {
		STEP(sim_long_press(KEY_STEP));
		STEP(sim_long_press(KEY_DOWN));
		STEP(sim_long_press(KEY_OK));
		STEP(sim_long_press(KEY_DOWN));
		STEP(sim_long_press(KEY_OK));
		STEP(sim_press(KEY_UP));
	}
	finish("channels_and_seek");
}

TEST(ui_scan_all)
{
	defaults();
	start();
	for (int mode = 0; mode < 3; mode++) {
		for (int band = 0; band < 4; band++) {
			STEP(menu(3));
			for (int i = 0; i < 7; i++)
				sim_press(KEY_DOWN);
			STEP(sim_press(KEY_OK));
			STEP(sim_run(20));
			STEP(sim_press(KEY_MENU));
			STEP(sim_press(KEY_MENU));
			STEP(menu(4));
			STEP(sim_turn_left_knob(1));
			STEP(sim_press(KEY_MENU));
			STEP(sim_press(KEY_MENU));
			STEP(sim_long_press(KEY_DOWN));
			STEP(sim_long_press(KEY_STEP));
		}
		STEP(menu(3));
		STEP(sim_turn_left_knob(1)); /* 切换搜台模式 */
		STEP(sim_press(KEY_MENU));
		STEP(sim_press(KEY_MENU));
	}
	finish("scan_all");
}

/* 菜单页的每一项都向两个方向拨到头 */
static void sweep(int page, int items, int up, int down)
{
	STEP(menu(page));
	for (int i = 0; i < items; i++) {
		fprintf(mem, "# item %d\n", i + 1);
		STEP(sim_turn_left_knob(1));
		STEP(sim_turn_left_knob(up));
		STEP(sim_turn_left_knob(-1));
		STEP(sim_turn_left_knob(-down));
		STEP(sim_press(KEY_STEP));
		STEP(sim_press(KEY_DOWN));
	}
	STEP(sim_press(KEY_UP));
	STEP(sim_press(KEY_MENU));
	STEP(sim_press(KEY_MENU));
	STEP(sim_run(300));
}

TEST(ui_menu_display)
{
	defaults();
	start();
	sweep(1, 7, 6, 4);
	STEP(menu(1));
	STEP(sim_press(KEY_DOWN));
	STEP(sim_press(KEY_OK)); /* 背光基线快速切换 */
	STEP(sim_turn_left_knob(1));
	STEP(sim_press(KEY_OK));
	STEP(sim_turn_left_knob(-1));
	STEP(sim_press(KEY_MENU));
	STEP(sim_press(KEY_MENU));
	finish("menu_display");
}

TEST(ui_menu_audio)
{
	defaults();
	start();
	sweep(2, 8, 5, 6);
	finish("menu_audio");
}

TEST(ui_menu_tune)
{
	defaults();
	start();
	sweep(3, 7, 6, 8);
	finish("menu_tune");
}

TEST(ui_menu_advance)
{
	defaults();
	start();
	sweep(6, 8, 5, 6);
	finish("menu_advance");
}

TEST(ui_wave_generator)
{
	defaults();
	start();
	STEP(menu(2));
	STEP(sim_press(KEY_UP));
	STEP(sim_press(KEY_OK));
	for (int i = 0; i < 7; i++)
		STEP(sim_turn_left_knob(1));
	STEP(sim_turn_left_knob(-3));
	for (int ch = 0; ch < 2; ch++) {
		STEP(sim_press(KEY_DOWN));
		for (int m = 0; m < 3; m++) {
			STEP(sim_turn_left_knob(2));
			STEP(sim_turn_left_knob(-12));
			STEP(sim_press(KEY_STEP));
		}
		STEP(sim_press(KEY_OK));
		for (int m = 0; m < 3; m++) {
			STEP(sim_turn_left_knob(2));
			STEP(sim_turn_left_knob(-4));
			STEP(sim_press(KEY_STEP));
		}
		STEP(sim_press(KEY_OK));
	}
	STEP(sim_press(KEY_DOWN));
	STEP(sim_press(KEY_UP));
	STEP(sim_press(KEY_MENU));
	STEP(sim_press(KEY_MENU));
	STEP(sim_press(KEY_MENU));
	finish("wave_generator");
}

TEST(ui_other_menus)
{
	defaults();
	start();
	STEP(sim_press(KEY_MENU));
	for (int i = 0; i < 8; i++)
		STEP(sim_press(KEY_DOWN));
	STEP(sim_press(KEY_UP));
	STEP(sim_press(KEY_MENU));
	STEP(menu(4)); /* 没有存台 */
	STEP(sim_press(KEY_MENU));
	STEP(sim_press(KEY_MENU));
	STEP(menu(8));
	STEP(sim_press(KEY_UP));
	STEP(sim_press(KEY_DOWN));
	STEP(sim_press(KEY_UP));
	STEP(sim_press(KEY_DOWN)); /* 彩蛋音乐 */
	STEP(sim_press(KEY_MENU));
	STEP(sim_press(KEY_MENU));
	finish("other_menus");
}

TEST(ui_device_page_calibration)
{
	defaults();
	start();
	STEP(menu(5));
	STEP(sim_press(KEY_OK));
	STEP(sim_press(KEY_MENU));
	STEP(sim_press(KEY_MENU));
	finish("device_page");
}

TEST(ui_auto_power_off)
{
	defaults();
	start();
	STEP(menu(7));
	STEP(sim_turn_left_knob(-12));
	STEP(sim_turn_left_knob(1));
	STEP(sim_press(KEY_OK));
	STEP(sim_press(KEY_MENU));
	STEP(sim_press(KEY_MENU));
	STEP(sim_rtc_alarm());
	CHECK(!sim_asleep());
	STEP(sim_rtc_alarm());
	CHECK(sim_asleep());
	finish("auto_power_off");
}

TEST(ui_first_boot)
{
	memset(sim_eeprom, 0xFF, sizeof sim_eeprom);
	start();
	STEP(sim_run(1500));
	finish("first_boot");
}

TEST(ui_backlight_timeout)
{
	defaults();
	sim_eeprom[0][5] = 50; /* 5 秒 */
	start();
	STEP(sim_run(4500));
	STEP(sim_run(1000));
	STEP(sim_turn_right_knob(1));
	STEP(sim_run(200));
	STEP(sim_run(5000));
	finish("backlight_timeout");
}

TEST(ui_air_band)
{
	static const sim_station_t air[] = { { 11810, 300, 500, 0, 0, false, 0 }, { 12435, 350, 500, 0, 0, false, 83 } };
	defaults();
	sim_set_air_stations(air, 2);
	with_air = true;
	start();
	STEP(sim_long_press(KEY_STEP));
	STEP(sim_run(1000));
	STEP(sim_long_press(KEY_OK));
	for (int s = 0; s < 4; s++) {
		STEP(sim_turn_left_knob(2));
		STEP(sim_turn_left_knob(-1));
		STEP(sim_press(KEY_STEP));
	}
	STEP(sim_long_press(KEY_OK));
	for (int i = 0; i < 3; i++) {
		STEP(sim_press(KEY_OK)); /* 静噪、带宽、频率 */
		if (i == 2)
			STEP(sim_press(KEY_OK)); /* 离开设置面板 */
		STEP(sim_turn_left_knob(-2));
		STEP(sim_turn_left_knob(1));
	}
	STEP(sim_press(KEY_UP));
	STEP(sim_press(KEY_DOWN));
	STEP(menu(4));
	STEP(sim_turn_left_knob(1));
	STEP(sim_press(KEY_MENU));
	STEP(sim_press(KEY_MENU));
	sweep(3, 8, 3, 4);
	STEP(menu(3));
	for (int i = 0; i < 7; i++)
		sim_press(KEY_DOWN);
	STEP(sim_press(KEY_OK));
	STEP(sim_press(KEY_MENU));
	STEP(sim_press(KEY_MENU));
	STEP(sim_long_press(KEY_STEP));
	STEP(sim_run(300));
	finish("air_band");
}
