/* 解调方式、微调、带宽、降噪、137 MHz 以上的 VHF 和设置面板 */
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>
#include "test.h"

enum { AM, SAM, USB, LSB, CW, NFM };
enum { TEF_DEMOD_SAM = SAM, TEF_DEMOD_USB = USB, TEF_DEMOD_LSB = LSB, TEF_DEMOD_CW = CW };
enum { BAND_LW, BAND_MW, BAND_SW, BAND_FM, BAND_AIR };
enum { NR = 1, AGC_FAST = 2, FM_FAST = 4 };

/* 两种芯片的内存地址，V102 在前 */
#define ADDR(v102, v205) (sim_chip_v205 ? (v205) : (v102))
#define SHIFT ADDR(0x07F9, 0x17B9)
#define FINE ADDR(0x07FA, 0x17BA)
#define TONE_STEP ADDR(0x07FD, 0x17C2)
#define TONE_ON ADDR(0x0802, 0x17C6)
#define SAM_ON ADDR(0x0803, 0x17C7)
#define GAIN_FLOOR ADDR(0x07F3, 0x17BF)
#define ENTRY_AM ADDR(0x0EA0 + 29, 0x0EA0 + 47)
#define ENTRY_NFM ADDR(0x0EA0 + 36, 0x0EA0 + 48)
#define ENTRY_OFF ADDR(0x3FFF, 0xDFFF)
#define DETECTOR ADDR(0x421D, 0x824D)
#define AM_WIDTH sim_tuner_param(33, 10, 1)
#define HIGHCUT(i) sim_tuner_param(33, 56, i)
#define GAIN sim_tuner_param(48, 10, 0)

static uint8_t *demod(void) { return &sim_eeprom[0][0x28]; }

static void seal(void)
{
	uint8_t sum = 0;
	for (int i = 0; i < 17; i++)
		sum += demod()[i];
	demod()[17] = sum;
}

/* 写入有效的解调设置，其余为默认值 */
static void setup(int band, int freq, int slot, int mode)
{
	static const uint8_t data[] = { 0xD1, AM, AM, AM, AM, NFM, 40, 27, 15, 80, FM_FAST, 70, 1, 0, 0, 0, 0 };
	static const uint8_t offset[] = { 1, 3, 5, 7, 10 };
	sim_eeprom_defaults();
	memcpy(demod(), data, sizeof data);
	demod()[1 + slot] = (uint8_t)mode;
	seal();
	if (sim_chip_v205) {
		sim_eeprom[0][35] = 2;
		sim_eeprom[0][36] = 5;
	}
	sim_eeprom[0][0x40] = (uint8_t)band;
	sim_eeprom[0][0x40 + offset[band]] = (uint8_t)(freq >> 8);
	sim_eeprom[0][0x41 + offset[band]] = (uint8_t)freq;
}

/* 中波、长波不足 1 kHz 的部分 */
static void low_fine(int band, int fine)
{
	uint8_t *d = &sim_eeprom[0][0x3A];
	d[0] = 0xD2;
	d[1] = d[2] = 0;
	d[1 + band] = (uint8_t)fine;
	d[3] = d[0] + d[1] + d[2];
}

static void open_panel(void)
{
	sim_press(KEY_OK);
	sim_press(KEY_OK);
}

/* ------------------------------------------------------ 与原项目逐项比较 */

/* 期望值由 TEF6686_ESP32（c732048）的 Tuner_Patch() 实际发出的数据算出 */
static void check_patch(uint32_t size, uint32_t patch, uint32_t lut)
{
	int n;
	CHECK_EQ(sim_patch_hash(false, &n), patch);
	CHECK_EQ(n, size);
	CHECK_EQ(sim_patch_hash(true, &n), lut);
	CHECK_EQ(n, 128);
}

TEST(ext_patch_matches_reference_fm_v102)
{
	setup(BAND_FM, 10170, 0, AM);
	sim_boot();
	check_patch(6138, 0x17959906, 0x5EF43D79);
	CHECK_EQ(sim_tuner_memory(0x0DB3), 0x25DA);
	CHECK_EQ(sim_tuner_memory(0x1D8E), 0);
	CHECK_EQ(sim_tuner_memory(0x1ECB), 0);
	CHECK_EQ(sim_tuner_memory(0x0EA0), 0x5753);
	CHECK_EQ(sim_tuner_memory(0x0C19), 2); /* 缩短静音 */
}

TEST(ext_patch_matches_reference_fm_v205)
{
	sim_chip_v205 = true;
	setup(BAND_FM, 10170, 0, AM);
	sim_boot();
	check_patch(6144, 0xE0D9759A, 0xA7DF671E);
	CHECK_EQ(sim_tuner_memory(0x1D03), 0);
	CHECK_EQ(sim_tuner_memory(0x1923), 0x63A7);
	CHECK_EQ(sim_tuner_memory(0x0EA0), 0x998E);
	CHECK_EQ(sim_tuner_memory(0x1C9E), 0x63FC);
}

TEST(ext_patch_matches_reference_hf_v102)
{
	setup(BAND_SW, 7050, 2, LSB);
	sim_boot();
	check_patch(6138, 0x91828F28, 0xFA6777CA);
	CHECK_EQ(sim_tuner_memory(0x0DB3), 0);
}

TEST(ext_patch_matches_reference_hf_v205)
{
	sim_chip_v205 = true;
	setup(BAND_SW, 7050, 2, LSB);
	sim_boot();
	check_patch(6144, 0x4860D91D, 0x55A2D71E);
}

/* 期望值由原项目的 SetFreqFine() 算出：调谐命令、移频和不足 10 kHz 的部分。两种芯片相同 */
static const struct { bool air; int mode; int khz, fine; int tuned; uint16_t shift; int rest; } ref[] = {
	{ false, TEF_DEMOD_SAM, 14195, 0, 14195, 0xFCDA, 0 },
	{ false, TEF_DEMOD_SAM, 2300, 0, 2300, 0xFCDA, 0 },
	{ false, TEF_DEMOD_USB, 14195, 0, 14197, 0xF03E, 0 },
	{ false, TEF_DEMOD_USB, 14195, 25, 14197, 0xF1D2, 0 },
	{ false, TEF_DEMOD_USB, 7050, 99, 7053, 0xF02E, 0 },
	{ false, TEF_DEMOD_USB, 3500, 50, 3503, 0xED17, 0 },
	{ false, TEF_DEMOD_USB, 2300, 0, 2302, 0xF03E, 0 },
	{ false, TEF_DEMOD_USB, 26999, 99, 27002, 0xF02E, 0 },
	{ false, TEF_DEMOD_LSB, 14195, 0, 14192, 0x0FC2, 0 },
	{ false, TEF_DEMOD_LSB, 14195, 25, 14192, 0x1155, 0 },
	{ false, TEF_DEMOD_LSB, 7050, 99, 7048, 0x0FB2, 0 },
	{ false, TEF_DEMOD_LSB, 3500, 50, 3497, 0x12E9, 0 },
	{ false, TEF_DEMOD_LSB, 2300, 0, 2297, 0xF03E, 0 },
	{ false, TEF_DEMOD_LSB, 26999, 99, 26997, 0x0FB2, 0 },
	{ false, TEF_DEMOD_CW, 14195, 0, 14196, 0xF222, 0 },
	{ false, TEF_DEMOD_CW, 14195, 25, 14197, 0xED68, 0 },
	{ false, TEF_DEMOD_CW, 7050, 99, 7052, 0xF212, 0 },
	{ false, TEF_DEMOD_CW, 3500, 50, 3502, 0xEEFB, 0 },
	{ false, TEF_DEMOD_CW, 2300, 0, 2301, 0xF222, 0 },
	{ false, TEF_DEMOD_CW, 26999, 99, 27001, 0xF212, 0 },
	/* 调谐命令低于 2300 kHz 时频谱不反转，移频的方向相反。中波、长波和 160 米 */
	{ false, TEF_DEMOD_USB, 1711, 0, 1713, 0x0FC2, 0 },
	{ false, TEF_DEMOD_LSB, 1840, 25, 1837, 0xEEAB, 0 },
	{ false, TEF_DEMOD_CW, 1830, 0, 1831, 0x0DDE, 0 },
	{ false, TEF_DEMOD_USB, 2297, 49, 2299, 0x0CAB, 0 },
	{ false, TEF_DEMOD_USB, 2297, 50, 2300, 0xED17, 0 },
	{ false, TEF_DEMOD_LSB, 2302, 50, 2299, 0xED17, 0 },
	{ false, TEF_DEMOD_LSB, 2302, 51, 2300, 0x0CAB, 0 },
	{ false, TEF_DEMOD_SAM, 639, 0, 639, 0x0326, 0 },
	{ false, TEF_DEMOD_USB, 639, 0, 641, 0x0FC2, 0 },
	{ false, TEF_DEMOD_LSB, 639, 0, 636, 0xF03E, 0 },
	{ false, TEF_DEMOD_CW, 639, 0, 640, 0x0DDE, 0 },
	{ false, TEF_DEMOD_USB, 1710, 0, 1712, 0x0FC2, 0 },
	{ false, TEF_DEMOD_LSB, 144, 0, 141, 0xF03E, 0 },
	{ false, TEF_DEMOD_USB, 198, 50, 201, 0x12E9, 0 },
	{ true , TEF_DEMOD_SAM, 118100, 0, 11810, 0x0000, 0 },
	{ true , TEF_DEMOD_USB, 118100, 0, 11810, 0xED17, 30 },
	{ true , TEF_DEMOD_USB, 123455, 37, 12345, 0xEF6C, 80 },
	{ true , TEF_DEMOD_USB, 136975, 99, 13697, 0xF355, 80 },
	{ true , TEF_DEMOD_LSB, 118100, 0, 11809, 0x12E9, 70 },
	{ true , TEF_DEMOD_LSB, 123455, 37, 12345, 0x0EF0, 30 },
	{ true , TEF_DEMOD_LSB, 136975, 99, 13697, 0x12D8, 30 },
	{ true , TEF_DEMOD_CW, 118100, 0, 11810, 0xEEFB, 20 },
	{ true , TEF_DEMOD_CW, 123455, 37, 12345, 0xF151, 70 },
	{ true , TEF_DEMOD_CW, 136975, 99, 13697, 0xEEEB, 80 },
};

static void check_tuning(void)
{
	for (unsigned i = 0; i < sizeof ref / sizeof ref[0]; i++) {
		fflush(stdout);
		pid_t pid = fork();
		if (pid) {
			int st;
			waitpid(pid, &st, 0);
			if (st)
				printf("    row %u\n", i);
			CHECK(st == 0);
			continue;
		}
		static int fails;
		int band = ref[i].air ? BAND_AIR : ref[i].khz < 300 ? BAND_LW : ref[i].khz <= 1710 ? BAND_MW : BAND_SW;
		setup(band, ref[i].air ? ref[i].khz / 5 : ref[i].khz, ref[i].air ? 3 : band, ref[i].mode);
		if (band == BAND_LW || band == BAND_MW)
			low_fine(band, ref[i].fine);
		else
			demod()[ref[i].air ? 16 : 14] = (uint8_t)ref[i].fine;
		seal();
		sim_boot();
		fails += sim_tuned_freq() != ref[i].tuned;
		fails += sim_tuner_memory(SHIFT) != ref[i].shift;
		fails += ref[i].air && sim_tuner_memory(FINE) != ref[i].rest;
		fails += sim_tuner_memory(SAM_ON) != (ref[i].mode == SAM);
		fails += sim_tuner_memory(ENTRY_AM) != DETECTOR;
		fails += sim_tuner_memory(ENTRY_NFM) != ENTRY_OFF;
		_exit(fails != 0);
	}
}

TEST(tuning_matches_reference_v102) { check_tuning(); }
TEST(tuning_matches_reference_v205)
{
	sim_chip_v205 = true;
	check_tuning();
}

/* ---------------------------------------------------------------- 短波 */

TEST(sw_fine_steps_move_only_the_detector)
{
	setup(BAND_SW, 14195, 2, USB);
	sim_boot();
	CHECK_EQ(sim_tuned_freq(), 14197);
	int shift = sim_tuner_memory(SHIFT), count = sim_tune_count(14197);
	sim_turn_left_knob(2); /* 默认 100 Hz */
	CHECK_EQ((int16_t)(sim_tuner_memory(SHIFT) - shift), 323); /* 200 Hz */
	sim_press(KEY_STEP); /* 10 Hz */
	sim_turn_left_knob(1);
	CHECK_EQ((int16_t)(sim_tuner_memory(SHIFT) - shift), 339);
	CHECK_EQ(sim_tune_count(14197), count); /* 没有重新调谐，声音不中断 */
	sim_press(KEY_STEP); /* 100 kHz */
	sim_press(KEY_STEP); /* 1 MHz */
	sim_turn_left_knob(-1);
	CHECK_EQ(sim_tuned_freq(), 13197);
	sim_press(KEY_STEP); /* 1 kHz，先对齐 */
	sim_turn_left_knob(1);
	CHECK_EQ(sim_tuned_freq(), 13198);
	CHECK_EQ((uint16_t)sim_tuner_memory(SHIFT), 0xF03E);
}

TEST(sw_band_edges_in_ssb)
{
	setup(BAND_SW, 26999, 2, USB);
	sim_boot();
	sim_turn_left_knob(30);
	CHECK_EQ(sim_tuned_freq(), 27002);
	CHECK_EQ((uint16_t)sim_tuner_memory(SHIFT), 0xF03E);
}

TEST(panel_changes_mode_and_returns)
{
	setup(BAND_SW, 14195, 2, AM);
	sim_boot();
	CHECK_EQ(sim_tuner_memory(ENTRY_AM), -1); /* 普通AM不需要SSB的补丁 */
	open_panel();
	CHECK(sim_screen_has("OK:EXIT"));
	sim_turn_left_knob(2);
	CHECK_EQ(sim_tuner_memory(ENTRY_AM), DETECTOR);
	CHECK_EQ(sim_tuned_freq(), 14197);
	CHECK_EQ(AM_WIDTH, 30);
	CHECK_EQ(HIGHCUT(1), 2200); /* 2.7 kHz */
	sim_press(KEY_DOWN);
	sim_turn_left_knob(-2);
	CHECK_EQ(HIGHCUT(1), 1350); /* 1.5 kHz */
	sim_turn_left_knob(3);
	CHECK_EQ(HIGHCUT(0), 0);    /* 4 kHz，不限制 */
	sim_press(KEY_OK);
	CHECK(!sim_screen_has("OK:EXIT"));
	CHECK_EQ(demod()[3], USB);
	CHECK_EQ(demod()[7], 40);
	sim_turn_left_knob(1); /* 回到频率 */
	CHECK_EQ(sim_tuned_freq(), 14197);
	open_panel();
	sim_turn_left_knob(-2); /* AM */
	CHECK_EQ(sim_tuner_memory(ENTRY_AM), ENTRY_OFF);
	CHECK_EQ(sim_tuned_freq(), 14195);
	CHECK_EQ(HIGHCUT(1), 4000); /* 恢复高切的设置 */
	CHECK_EQ(AM_WIDTH, 40);
}

/* 中波、长波可以用 AM、SAM、USB、LSB、CW */
TEST(lw_and_mw_modes)
{
	static const struct { int mode, tuned; } want[] = { { SAM, 639 }, { USB, 641 }, { LSB, 636 }, { CW, 640 } };
	setup(BAND_MW, 639, 1, AM);
	sim_boot();
	open_panel();
	for (int i = 0; i < 4; i++) {
		sim_turn_left_knob(1);
		CHECK_EQ(sim_tuned_freq(), want[i].tuned);
		CHECK_EQ(sim_tuner_memory(SAM_ON), want[i].mode == SAM);
	}
	CHECK(sim_screen_has("TONE"));
	CHECK(sim_screen_has("USB"));
	CHECK(!sim_screen_has("NFM"));
	CHECK(!sim_screen_has("RTTY"));
	sim_turn_left_knob(3); /* CW 是最后一项 */
	CHECK_EQ(sim_tuned_freq(), 640);
	sim_press(KEY_MENU); /* 也可以用 MENU 返回，不会打开菜单 */
	CHECK(!sim_screen_has("OK:EXIT"));
	CHECK(!sim_screen_has("Advance"));
	CHECK(sim_screen_has("find signal")); /* 文字界面 */
	sim_press(KEY_OK);
	sim_turn_left_knob(-4);
	sim_press(KEY_OK);
	CHECK_EQ(sim_tuned_freq(), 639);
	CHECK_EQ(sim_tuner_memory(ENTRY_AM), ENTRY_OFF);
	sim_turn_left_knob(1); /* AM 的步进不变 */
	CHECK_EQ(sim_tuned_freq(), 648);
}

/* 微调，步进没有 1 MHz，长波也没有 100 kHz；频率断电后还在，波段之间互不影响 */
TEST(lw_and_mw_fine_tuning)
{
	setup(BAND_LW, 198, 0, USB);
	demod()[2] = LSB;
	demod()[3] = USB;
	demod()[14] = 77;
	demod()[12] = 4; /* 短波上选了 1 MHz，这里当作 1 kHz */
	seal();
	sim_boot();
	CHECK_EQ(sim_tuned_freq(), 200);
	sim_turn_left_knob(1);
	CHECK_EQ(sim_tuned_freq(), 201);
	sim_long_press(KEY_STEP); /* 中波 522 */
	sim_long_press(KEY_STEP); /* 短波 2300.77，仍是 1 MHz */
	sim_turn_left_knob(1);
	CHECK_EQ(sim_tuned_freq(), 3303);
	for (int i = 0; i < 3; i++)
		sim_long_press(KEY_STEP); /* FM、AIR、长波 */
	sim_press(KEY_STEP); /* 100 Hz */
	sim_turn_left_knob(3);
	sim_press(KEY_STEP); /* 10 Hz */
	sim_turn_left_knob(-1);
	CHECK_EQ(sim_tuned_freq(), 201); /* 199.29 */
	CHECK_EQ((uint16_t)sim_tuner_memory(SHIFT), (uint16_t)(2210 * 65536 / 40612));
	sim_press(KEY_STEP); /* 回到 1 kHz */
	sim_turn_left_knob(1);
	CHECK_EQ((uint16_t)sim_tuner_memory(SHIFT), 0x0FC2); /* 200.00 */
	sim_press(KEY_STEP);
	sim_turn_left_knob(5); /* 200.50 */
	sim_long_press(KEY_STEP);
	sim_turn_left_knob(-1); /* 522 是下限 */
	CHECK_EQ(sim_tuned_freq(), 519);
	sim_turn_left_knob(7); /* 522.70 */
	sim_rtc_alarm();
	sim_run(50);
	CHECK_EQ(sim_eeprom[0][0x3B], 50);
	CHECK_EQ(sim_eeprom[0][0x3C], 70);
	CHECK_EQ(sim_eeprom[0][0x42], 200);
	CHECK_EQ(demod()[14], 77);
	CHECK_EQ(sim_eeprom[0][0x3E], 0xFF);
	CHECK_EQ(sim_eeprom[0][0x40], BAND_MW);
}

TEST(mw_top_edge_in_ssb)
{
	setup(BAND_MW, 1709, 1, USB);
	low_fine(BAND_MW, 95);
	sim_boot();
	sim_turn_left_knob(4);
	CHECK_EQ(sim_tuned_freq(), 1712);
	CHECK_EQ((uint16_t)sim_tuner_memory(SHIFT), 0x0FC2);
}

/* 短波下限。上调时对齐到步进的整数倍，2300 以上的频点与以前相同 */
TEST(sw_lower_edge)
{
	setup(BAND_SW, 2300, 2, AM);
	sim_boot();
	sim_turn_left_knob(-1);
	CHECK_EQ(sim_tuned_freq(), 2295);
	sim_press(KEY_STEP); /* 100 kHz */
	sim_turn_left_knob(-9);
	CHECK_EQ(sim_tuned_freq(), 1711);
	sim_turn_left_knob(1);
	CHECK_EQ(sim_tuned_freq(), 1800);
	sim_press(KEY_STEP); /* 1 MHz */
	sim_turn_left_knob(-1);
	sim_turn_left_knob(1);
	CHECK_EQ(sim_tuned_freq(), 2000);
	sim_turn_left_knob(-1);
	sim_press(KEY_STEP); /* 1 kHz */
	sim_turn_left_knob(1);
	CHECK_EQ(sim_tuned_freq(), 1712);
	sim_turn_left_knob(-2);
	sim_press(KEY_STEP); /* 5 kHz */
	sim_turn_left_knob(1);
	CHECK_EQ(sim_tuned_freq(), 1715);
	sim_rtc_alarm();
	sim_run(50);
	CHECK_EQ(sim_eeprom[0][0x45] << 8 | sim_eeprom[0][0x46], 1715);
}

/* 从 2300 以上向下搜台，到 2300 为止，与以前相同；从下面开始时搜索整个范围 */
TEST(sw_seek_around_2300)
{
	static const sim_station_t am[] = { { 1900, 500, 100, 0, 0, false }, { 2310, 500, 100, 0, 0, false }, { 2400, 500, 100, 0, 0, false } };
	setup(BAND_SW, 2310, 2, AM);
	sim_set_stations(true, am, 3);
	sim_boot();
	sim_long_press(KEY_UP);
	CHECK_EQ(sim_tuned_freq(), 2310);
	CHECK(sim_tune_count(2300) > 0);
	CHECK_EQ(sim_tune_count(2295), 0);
	sim_press(KEY_STEP);
	sim_turn_left_knob(-9); /* 1711 */
	CHECK_EQ(sim_tuned_freq(), 1711);
	sim_long_press(KEY_DOWN);
	CHECK_EQ(sim_tuned_freq(), 1900);
	CHECK(sim_tune_count(1715) > 0);
	sim_long_press(KEY_DOWN);
	CHECK_EQ(sim_tuned_freq(), 2310);
	sim_press(KEY_STEP);
	sim_press(KEY_STEP);
	sim_turn_left_knob(-11); /* 2299 */
	CHECK_EQ(sim_tuned_freq(), 2299);
	sim_long_press(KEY_UP);
	CHECK_EQ(sim_tuned_freq(), 1900);
	CHECK(sim_tune_count(2295) > 0);
	sim_long_press(KEY_UP);
	CHECK_EQ(sim_tuned_freq(), 1900); /* 到下限后回到原处 */
	CHECK(sim_tune_count(1715) > 1);
}

TEST(cw_narrow_filter_and_tone)
{
	setup(BAND_SW, 7020, 2, CW);
	sim_boot();
	CHECK_EQ(sim_tuner_memory(TONE_ON), 0);
	sim_press(KEY_OK); /* 文字界面按一次就打开面板 */
	sim_press(KEY_DOWN);
	sim_turn_left_knob(-1); /* 200 Hz */
	CHECK_EQ(sim_tuner_memory(TONE_ON), 1);
	CHECK_EQ((uint16_t)sim_tuner_memory(TONE_STEP), 0xFB97); /* 700 Hz，与原项目相同 */
	sim_press(KEY_DOWN);
	sim_press(KEY_DOWN);
	sim_turn_left_knob(1); /* 800 Hz */
	CHECK_EQ((int16_t)sim_tuner_memory(TONE_STEP), -(800 * 65536 / 40625));
	CHECK_EQ(sim_tuned_freq(), 7021); /* 7019.2 + 2.5 */
	/* 芯片更换振荡器后重新计算 */
	sim_set_tuner_memory(0x0CDC, 1);
	sim_run(400);
	CHECK_EQ((int16_t)sim_tuner_memory(TONE_STEP), -(800 * 65536 / 42187));
}

TEST(agc_speed_only_on_v205)
{
	setup(BAND_SW, 7050, 2, LSB);
	sim_boot();
	open_panel();
	CHECK(!sim_screen_has("AGC"));
	CHECK_EQ(sim_tuner_memory(0x17C5), -1);
}

TEST(agc_speed_is_written_on_v205)
{
	sim_chip_v205 = true;
	setup(BAND_SW, 7050, 2, LSB);
	sim_boot();
	CHECK_EQ(sim_tuner_memory(0x17C5), 24000);
	open_panel();
	sim_press(KEY_UP); /* 最后一项 */
	sim_turn_left_knob(1);
	CHECK_EQ(sim_tuner_memory(0x17C5), 2000);
	sim_press(KEY_OK);
	CHECK(sim_screen_has("AGC-F"));
	CHECK_EQ(demod()[10], FM_FAST | AGC_FAST);
}

TEST(seek_in_ssb_uses_am_and_restores_mode)
{
	static const sim_station_t am[] = { { 7100, 500, 100, 0, 0, false } };
	setup(BAND_SW, 7050, 2, LSB);
	sim_set_stations(true, am, 1);
	sim_boot();
	sim_long_press(KEY_DOWN);
	CHECK(sim_tune_count(7055) > 0);
	CHECK_EQ(sim_tuner_memory(ENTRY_AM), DETECTOR);
	CHECK_EQ(sim_tuned_freq(), 7097); /* 7100 kHz LSB */
	CHECK_EQ(HIGHCUT(1), 2200);
	CHECK_EQ(sim_volume_reg(), 0x80 | 18);
}

TEST(store_rounds_to_khz)
{
	setup(BAND_SW, 14195, 2, USB);
	demod()[14] = 60; /* 14195.60 */
	seal();
	sim_boot();
	sim_long_press(KEY_OK);
	CHECK_EQ(sim_eeprom[2][1] << 8 | sim_eeprom[2][2], 14196);
}

/* ---------------------------------------------------------------- 降噪 */

TEST(nr_lowers_gain_without_signal)
{
	setup(BAND_SW, 9730, 2, AM);
	demod()[10] = FM_FAST | NR;
	seal();
	sim_boot();
	sim_run(3000);
	CHECK_EQ(GAIN, -10); /* 有载波，默认 -1 dB */
	sim_noise = true;
	sim_run(6000);
	CHECK_EQ(GAIN, -210);
	sim_noise = false;
	sim_run(1500);
	CHECK_EQ(GAIN, -10);
}

TEST(nr_gates_ssb_by_audio_level)
{
	setup(BAND_SW, 7050, 2, LSB);
	demod()[10] = FM_FAST | NR;
	seal();
	sim_noise = true;
	sim_audio_level = 100;
	sim_boot();
	sim_run(8000);
	CHECK_EQ(GAIN, -210);
	CHECK(sim_tuner_memory(GAIN_FLOOR) > 0); /* 增益控制的最低电平 */
	sim_audio_level = 400; /* 有人说话 */
	sim_run(300);
	CHECK_EQ(GAIN, -10);
}

TEST(nr_off_keeps_gain)
{
	setup(BAND_SW, 7050, 2, LSB);
	sim_noise = true;
	sim_boot();
	sim_run(8000);
	CHECK_EQ(GAIN, -10);
}

TEST(nr_is_released_for_fm_and_wave_generator)
{
	setup(BAND_SW, 9730, 2, AM);
	demod()[10] = FM_FAST | NR;
	seal();
	sim_noise = true;
	sim_boot();
	sim_run(6000);
	CHECK_EQ(GAIN, -210);
	sim_press(KEY_MENU);
	sim_press(KEY_DOWN);
	sim_press(KEY_OK);
	sim_press(KEY_UP);
	sim_press(KEY_OK);
	CHECK_EQ(GAIN, -10);
	sim_press(KEY_MENU);
	sim_press(KEY_MENU);
	sim_press(KEY_MENU);
	sim_run(6000);
	CHECK_EQ(GAIN, -210);
	sim_long_press(KEY_STEP); /* FM */
	sim_run(500);
	CHECK_EQ(GAIN, -10);
}

/* 载波偏离时移频跟随，读数的角度由两次之间的转动得到 */
TEST(sam_follows_carrier)
{
	setup(BAND_SW, 9730, 2, SAM);
	sim_boot();
	int shift = sim_tuner_memory(SHIFT);
	sim_set_tuner_memory(0x07FE, 1000); /* 频差为 0，相位差 45 度 */
	sim_set_tuner_memory(0x07FF, 1000);
	sim_run(150);
	CHECK((int16_t)(sim_tuner_memory(SHIFT) - shift) < 0);
	CHECK((int16_t)(sim_tuner_memory(SHIFT) - shift) >= -60);
}

/* ---------------------------------------------------------------- 带宽 */

TEST(am_own_filter_is_written_to_unused_set)
{
	setup(BAND_SW, 9730, 2, AM);
	sim_boot();
	sim_press(KEY_OK);
	sim_turn_left_knob(1); /* 4.7 kHz：第二组正在使用，写入第一组 */
	CHECK_EQ(AM_WIDTH, 30);
	CHECK_EQ(sim_tuner_memory(0x10DF), 1);
	CHECK_EQ(sim_tuner_memory(0x10DF + 7), 8741);
	CHECK_EQ(sim_tuner_memory(0x10DF + 8), 8741);
	CHECK_EQ(sim_tuner_memory(0x1123), 47);
	sim_turn_left_knob(1); /* 5.1 kHz */
	CHECK_EQ(AM_WIDTH, 40);
	CHECK_EQ(sim_tuner_memory(0x1124), 51);
	sim_turn_left_knob(1); /* 6 kHz，芯片自带 */
	CHECK_EQ(AM_WIDTH, 60);
	sim_turn_left_knob(5);
	CHECK_EQ(sim_tuner_memory(0x1124), 170);
	sim_turn_left_knob(-13);
	CHECK_EQ(AM_WIDTH == 30 ? sim_tuner_memory(0x1123) : sim_tuner_memory(0x1124), 18);
}

TEST(fm_narrow_filters)
{
	setup(BAND_FM, 10170, 0, AM);
	sim_boot();
	sim_press(KEY_OK);
	sim_turn_left_knob(1); /* 28 kHz */
	CHECK_EQ(sim_tuner_param(32, 10, 1), 560);
	CHECK_EQ(sim_tuner_memory(0x0B4D), 18);
	CHECK_EQ(sim_tuner_memory(0x114C + 30 * 18), 0);
	CHECK_EQ(sim_tuner_memory(0x114C + 30 * 18 + 28), 13781);
	sim_turn_left_knob(1); /* 32 kHz */
	CHECK_EQ(sim_tuner_memory(0x0B4D), 17);
	CHECK_EQ(sim_tuner_memory(0x114C + 30 * 17 + 28), 15160);
	sim_turn_left_knob(4); /* 56 kHz */
	CHECK_EQ(sim_tuner_param(32, 10, 1), 560);
}

TEST(fm_fast_tune_can_be_switched_off)
{
	int size;
	setup(BAND_FM, 10170, 0, AM);
	sim_boot();
	sim_press(KEY_OK);
	sim_turn_left_knob(1);
	sim_press(KEY_OK);
	uint32_t fast = sim_patch_hash(false, &size);
	sim_press(KEY_MENU);
	sim_press(KEY_DOWN);
	sim_press(KEY_DOWN);
	sim_press(KEY_OK);
	sim_press(KEY_UP); /* 第 9 项，页面向下滚动 */
	CHECK(sim_screen_has("FM Fast Tune"));
	CHECK(!sim_screen_has("ATS Mode"));
	sim_turn_left_knob(1);
	sim_run(600);
	CHECK(sim_patch_hash(false, &size) != fast);
	CHECK_EQ(sim_tuner_memory(0x0C19), -1);
	CHECK_EQ(sim_tuned_freq(), 10170);
	CHECK_EQ(sim_tuner_param(48, 11, 0), 0); /* 声音恢复 */
	CHECK_EQ(sim_tuner_param(32, 10, 1), 560);
	sim_press(KEY_MENU);
	sim_press(KEY_MENU);
	CHECK_EQ(demod()[10], 0);
	sim_turn_left_knob(1);
	CHECK_EQ(sim_tuned_freq(), 10180); /* 100 kHz 步进 */
	sim_long_press(KEY_STEP); /* 航空波段 */
	sim_long_press(KEY_STEP); /* LW，原厂补丁 */
	sim_run(1000);
	CHECK_EQ(sim_tuned_freq(), 144);
	CHECK_EQ(sim_tuner_memory(0x0506), -1);
}

/* ------------------------------------------------------------ 137 MHz 以上 */

static int vhf(int khz10) { return 27400 + (khz10 - 1370000) / 25; } /* 参数单位 100 Hz */

TEST(vhf_crosses_137_mhz)
{
	setup(BAND_AIR, 27400, 3, AM);
	sim_boot();
	CHECK_EQ(sim_air_carrier(), 1370000);
	CHECK_EQ(sim_tuner_memory(ENTRY_NFM), ENTRY_OFF);
	sim_turn_left_knob(1);
	CHECK_EQ(sim_air_carrier(), 1370125);
	CHECK_EQ(sim_tuner_memory(ENTRY_NFM), DETECTOR); /* 自动改为 NFM */
	CHECK(sim_step_is("12.5"));
	sim_turn_left_knob(1);
	CHECK_EQ(sim_air_carrier(), 1370250);
	sim_turn_left_knob(-2);
	CHECK_EQ(sim_air_carrier(), 1370000);
	CHECK_EQ(sim_tuner_memory(ENTRY_NFM), ENTRY_OFF);
	sim_press(KEY_STEP);
	sim_press(KEY_STEP);
	sim_press(KEY_STEP);
	sim_turn_left_knob(8);
	CHECK_EQ(sim_air_carrier(), 1450000);
	sim_turn_left_knob(80);
	CHECK_EQ(sim_air_carrier(), 2100000);
	sim_turn_left_knob(-80);
	CHECK_EQ(sim_air_carrier(), 1300000);
	CHECK_EQ(AM_WIDTH, 80);
}

TEST(vhf_channels_are_stored_exactly)
{
	setup(BAND_AIR, vhf(1450125), 4, NFM);
	sim_boot();
	CHECK_EQ(sim_air_carrier(), 1450125);
	sim_long_press(KEY_OK);
	CHECK_EQ(sim_eeprom[1][0x80], 1);
	CHECK_EQ(sim_eeprom[1][0x81] << 8 | sim_eeprom[1][0x82], vhf(1450125));
	sim_press(KEY_STEP); /* 5 kHz */
	sim_turn_left_knob(1);
	CHECK_EQ(sim_air_carrier(), 1450150);
	sim_press(KEY_UP);
	CHECK_EQ(sim_air_carrier(), 1450125);
}

TEST(vhf_ssb_fine_tuning)
{
	setup(BAND_AIR, vhf(1443000), 4, USB);
	sim_boot();
	CHECK_EQ(sim_tuned_freq(), 14430); /* 144.303 */
	CHECK_EQ(sim_tuner_memory(FINE), 30);
	sim_turn_left_knob(5); /* 500 Hz，不重新调谐 */
	CHECK_EQ(sim_tuner_memory(FINE), 30);
	sim_turn_left_knob(5);
	CHECK_EQ(sim_tuner_memory(FINE), 40);
}

TEST(vhf_scan_stays_in_current_part)
{
	static const sim_station_t st[] = { { 14550, 400, 500, 0, 0, false, 0 } };
	setup(BAND_AIR, vhf(1450000), 4, NFM);
	sim_set_air_stations(st, 1);
	sim_boot();
	sim_lockstep = true;
	sim_long_press(KEY_DOWN);
	sim_run(3000);
	CHECK_EQ(sim_air_carrier(), 1455000);
	CHECK(sim_screen_has("HOLD"));
	CHECK_EQ(sim_tuner_memory(ENTRY_NFM), DETECTOR); /* 停台后恢复 NFM */
	sim_press(KEY_OK);
	CHECK_EQ(sim_air_carrier(), 1455000);
	CHECK_EQ(sim_tune_count(11800), 0);
}

/* 144 和 148 MHz 同时是相邻频段的边界。经过边界后仍须在原来的一段循环。 */
static void check_vhf_wrap(int start, sim_key_t key, int target)
{
	const sim_station_t station = { target, 400, 500, 0, 0, false, 0 };
	setup(BAND_AIR, vhf(start), 4, NFM);
	sim_set_air_stations(&station, 1);
	sim_boot();
	sim_lockstep = true;
	sim_long_press(key);
	sim_run(1000);
	CHECK_EQ(sim_air_carrier(), target * 100);
	CHECK(sim_screen_has("HOLD"));
	CHECK_EQ(sim_tune_count(13700), 0);
}

TEST(vhf_scan_wraps_at_lower_boundary)
{
	check_vhf_wrap(1440125, KEY_UP, 14800);
}

TEST(vhf_scan_wraps_at_upper_boundary)
{
	/* 先经过 144.000，再检查下一步，防止在共享边界切到 137–144 MHz。 */
	check_vhf_wrap(1479875, KEY_DOWN, 14405);
}

TEST(air_scan_limit_can_exceed_137)
{
	setup(BAND_AIR, 23620, 3, AM);
	sim_boot();
	sim_press(KEY_MENU);
	sim_press(KEY_DOWN);
	sim_press(KEY_DOWN);
	sim_press(KEY_OK);
	for (int i = 0; i < 4; i++)
		sim_press(KEY_DOWN);
	sim_turn_left_knob(11);
	CHECK(sim_screen_has("148MHz"));
	sim_press(KEY_MENU);
	sim_press(KEY_MENU);
	CHECK_EQ(sim_eeprom[0][0x56] << 8 | sim_eeprom[0][0x57], vhf(1480000));
}

TEST(air_nfm_steps_through_833_memories)
{
	/* 频道名 118.005、118.010、118.015、118.025，前两台的载波低于频道名。 */
	static const uint16_t channels[] = { 23601, 23602, 23603, 23605 };
	setup(BAND_AIR, 23600, 3, NFM);
	sim_eeprom[1][0x80] = 4;
	for (int i = 0; i < 4; i++) {
		sim_eeprom[1][0x81 + i * 2] = channels[i] >> 8;
		sim_eeprom[1][0x82 + i * 2] = channels[i] & 255;
	}
	sim_boot();
	static const uint32_t carrier[] = { 1180000, 1180083, 1180167, 1180250 };
	for (int i = 1; i <= 4; i++) {
		sim_press(KEY_DOWN);
		CHECK_EQ(sim_air_carrier(), carrier[i % 4]);
	}
	for (int i = 3; i >= 0; i--) {
		sim_press(KEY_UP);
		CHECK_EQ(sim_air_carrier(), carrier[i]);
	}
}

TEST(air_mode_change_keeps_real_frequency)
{
	setup(BAND_AIR, 23622, 3, AM); /* 频道名 118.110，实际 118.1083 */
	sim_boot();
	CHECK_EQ(sim_air_carrier(), 1181083);
	sim_press(KEY_OK);
	sim_press(KEY_OK);
	sim_press(KEY_OK);
	sim_turn_left_knob(5); /* NFM */
	CHECK_EQ(sim_air_carrier(), 1181083);
	sim_turn_left_knob(-5);
	CHECK_EQ(sim_air_carrier(), 1181083);
	sim_press(KEY_OK);
	CHECK(sim_step_is("25"));
}

/* ---------------------------------------------------------------- 设置 */

TEST(demod_settings_survive_power_cycle)
{
	setup(BAND_SW, 14195, 2, AM);
	demod()[3] = LSB;
	demod()[14] = 37;
	demod()[12] = 2;
	seal();
	sim_boot();
	CHECK(sim_screen_has("LSB"));
	sim_turn_left_knob(1); /* 10 Hz */
	sim_rtc_alarm();
	sim_run(50);
	CHECK_EQ(demod()[14], 38);
	CHECK_EQ(sim_eeprom[0][0x27], 0xFF); /* 前后的内容没有改变 */
	CHECK_EQ(sim_eeprom[0][0x3A], 0xFF);
}

TEST(damaged_demod_settings_are_ignored)
{
	setup(BAND_SW, 14195, 2, USB);
	demod()[17] ^= 1;
	sim_boot();
	CHECK_EQ(sim_tuned_freq(), 14195);
}

TEST(tuner_bus_is_never_reentered)
{
	setup(BAND_SW, 7020, 2, CW);
	demod()[10] = FM_FAST | NR;
	seal();
	sim_tick_inside_bus = true;
	sim_boot();
	sim_run(2000);
	sim_press(KEY_OK);
	sim_turn_left_knob(-2);
	sim_press(KEY_OK);
	sim_run(1000);
	CHECK_EQ(sim_bus_collisions(), 0);
	CHECK_EQ(sim_stuck_irqs(), 0);
}

/* ------------------------------------------------ 画面，用 SIM_SHOTS 保存 */

static const sim_station_t sw[] = { { 9730, 520, 100, 0, 0, false }, { 14197, 340, 100, 0, 0, false }, { 7021, 280, 100, 0, 0, false } };

TEST(shots_sw)
{
	sim_chip_v205 = true;
	setup(BAND_SW, 9730, 2, AM);
	sim_set_stations(true, sw, 3);
	sim_boot();
	sim_run(3000);
	sim_screen_save("sw_am");
	open_panel();
	sim_screen_save("panel_am");
}

TEST(shots_sw_usb)
{
	sim_chip_v205 = true;
	setup(BAND_SW, 14195, 2, USB);
	demod()[10] = FM_FAST | NR;
	demod()[14] = 25;
	seal();
	sim_set_stations(true, sw, 3);
	sim_boot();
	sim_run(3000);
	sim_screen_save("sw_usb");
	open_panel();
	sim_screen_save("panel_usb");
}

TEST(shots_mw)
{
	static const sim_station_t mw[] = { { 639, 520, 100, 0, 0, false }, { 640, 480, 100, 0, 0, false }, { 641, 480, 100, 0, 0, false } };
	setup(BAND_MW, 639, 1, USB);
	sim_set_stations(true, mw, 3);
	sim_boot();
	sim_run(3000);
	sim_screen_save("mw_usb");
	open_panel();
	sim_screen_save("panel_mw");
}

TEST(shots_sw_cw)
{
	setup(BAND_SW, 7020, 2, CW);
	demod()[8] = 2;
	demod()[12] = 2;
	seal();
	sim_set_stations(true, sw, 3);
	sim_boot();
	sim_run(3000);
	sim_screen_save("sw_cw");
	sim_press(KEY_OK);
	sim_screen_save("panel_cw");
}

TEST(shots_vhf)
{
	static const sim_station_t st[] = { { 11810, 300, 500, 0, 0, false, 0 }, { 14501, 360, 500, 0, 0, false, 25 }, { 14430, 220, 500, 0, 0, false, 30 } };
	setup(BAND_AIR, 23620, 3, AM);
	demod()[10] = FM_FAST | NR;
	seal();
	sim_set_air_stations(st, 3);
	sim_boot();
	sim_run(3000);
	sim_screen_save("air_am");
	for (int i = 0; i < 3; i++)
		sim_press(KEY_OK);
	sim_screen_save("panel_air");
}

TEST(shots_vhf_nfm)
{
	static const sim_station_t st[] = { { 14501, 360, 500, 0, 0, false, 25 }, { 14430, 220, 500, 0, 0, false, 30 } };
	setup(BAND_AIR, vhf(1450125), 4, NFM);
	sim_set_air_stations(st, 2);
	sim_boot();
	sim_run(3000);
	sim_screen_save("vhf_nfm");
	for (int i = 0; i < 3; i++)
		sim_press(KEY_OK);
	sim_turn_left_knob(-3);
	sim_screen_save("panel_vhf");
	sim_press(KEY_OK);
	sim_run(3000);
	sim_screen_save("vhf_usb");
}

TEST(shots_fm)
{
	setup(BAND_FM, 10170, 0, AM);
	sim_boot();
	sim_press(KEY_OK);
	sim_turn_left_knob(3);
	sim_run(1000);
	sim_screen_save("fm_narrow");
}
