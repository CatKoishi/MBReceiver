/* 航空波段：补丁内容、频道换算、静噪、扫描和存储 */
#include "test.h"

/* 118.100、118.750、121.500、124.3583（频道名 124.360） */
static const sim_station_t air[] = {
	{ 11810, 300, 500, 0, 0, false, 0 },
	{ 11875, 250, 500, 0, 30, false, 0 },
	{ 12150, 400, 500, 0, 0, false, 0 },
	{ 12435, 350, 500, 0, 0, false, 83 },
};
enum { MUTE_CMD = 11, CLOSED = 1, OPEN = 0 };
#define AUDIO_MUTE sim_tuner_param(48, MUTE_CMD, 0)

static void boot_to_air(void)
{
	sim_eeprom_defaults();
	sim_set_air_stations(air, 4);
	sim_boot();
	sim_long_press(KEY_STEP);
	sim_run(300);
	sim_lockstep = true;
}

static void air_menu(int row)
{
	sim_press(KEY_MENU);
	sim_press(KEY_DOWN);
	sim_press(KEY_DOWN);
	sim_press(KEY_OK);
	while (--row > 0)
		sim_press(KEY_DOWN);
}

static void leave_menu(void)
{
	sim_press(KEY_MENU);
	sim_press(KEY_MENU);
}

/* 期望值由 TEF6686_ESP32（b44eed0）的 Tuner_Patch(TEF, PATCH_AIR) 实际发出的数据算出 */
static void check_patch(uint32_t patch_size, uint32_t patch, uint32_t lut)
{
	int size;
	CHECK(sim_air_mode());
	CHECK_EQ(sim_patch_hash(false, &size), patch);
	CHECK_EQ(size, patch_size);
	CHECK_EQ(sim_patch_hash(true, &size), lut);
	CHECK_EQ(size, 128);
}

TEST(air_patch_matches_reference_v102)
{
	boot_to_air();
	check_patch(6138, 0x9701361D, 0xB01F5B37);
	CHECK_EQ(sim_tuner_memory(0x0D8E), 0x0254);
	CHECK_EQ(sim_tuner_memory(0x0DB3), 0);
	CHECK_EQ(sim_tuner_memory(0x0506), 3000);
}

TEST(air_patch_matches_reference_v205)
{
	sim_chip_v205 = true;
	sim_eeprom_defaults();
	sim_eeprom[0][35] = 2; /* 保存的芯片版本 */
	sim_eeprom[0][36] = 5;
	sim_set_air_stations(air, 4);
	sim_boot();
	sim_long_press(KEY_STEP);
	sim_run(300);
	check_patch(6144, 0x5782370C, 0xE67361D8);
	CHECK_EQ(sim_tuner_memory(0x178D), 0x4087);
	CHECK_EQ(sim_tuner_memory(0x051F), 3000);
	CHECK_EQ(sim_air_carrier(), 1181000);
}

TEST(air_band_reloads_normal_patch_when_leaving)
{
	boot_to_air();
	CHECK(sim_screen_has("MHz"));
	CHECK(sim_step_is("25"));
	sim_long_press(KEY_STEP); /* LW */
	sim_run(1000);            /* 加载补丁 */
	CHECK(!sim_air_mode());
	CHECK_EQ(sim_tuned_freq(), 144);
	CHECK_EQ(AUDIO_MUTE, OPEN);
	CHECK_EQ(sim_tuner_param(33, 10, 1), 40);  /* 带宽 4 kHz，不受航空波段影响 */
	CHECK_EQ(sim_tuner_param(33, 45, 1), 320); /* 软静音恢复为设置的档位 */
}

TEST(air_band_is_skipped_on_unknown_chip)
{
	sim_eeprom_defaults();
	sim_eeprom[0][35] = 3;
	sim_boot();
	sim_long_press(KEY_STEP);
	CHECK(!sim_air_mode());
	CHECK_EQ(sim_tuned_freq(), 144);
}

TEST(air_channel_steps)
{
	boot_to_air();
	CHECK_EQ(sim_air_carrier(), 1181000);
	sim_turn_left_knob(1);
	CHECK_EQ(sim_air_carrier(), 1181250);
	sim_press(KEY_STEP); /* 8.33 kHz：.125 .130 .135 .140 .150 */
	CHECK(sim_step_is("8.33"));
	static const uint32_t carrier[] = { 1181250, 1181333, 1181417, 1181500 };
	for (int i = 0; i < 4; i++) {
		sim_turn_left_knob(1);
		CHECK_EQ(sim_air_carrier(), carrier[i]);
	}
	for (int i = 2; i >= 0; i--) {
		sim_turn_left_knob(-1);
		CHECK_EQ(sim_air_carrier(), carrier[i]);
	}
	sim_turn_left_knob(1); /* .135 */
	sim_press(KEY_STEP);   /* 100 kHz 保留频道 */
	sim_turn_left_knob(1);
	CHECK_EQ(sim_air_carrier(), 1182333);
	sim_press(KEY_STEP);   /* 1 MHz */
	sim_turn_left_knob(-40);
	CHECK_EQ(sim_air_carrier(), 1080000);
	CHECK(sim_screen_has("NAV"));
	sim_turn_left_knob(1);
	sim_press(KEY_STEP);   /* 25 kHz */
	sim_turn_left_knob(-1);
	CHECK_EQ(sim_air_carrier(), 1089750);
}

TEST(air_25k_step_returns_to_channel_raster)
{
	boot_to_air();
	sim_press(KEY_STEP);
	sim_turn_left_knob(3); /* .115 */
	CHECK_EQ(sim_air_carrier(), 1181167);
	for (int i = 0; i < 3; i++)
		sim_press(KEY_STEP);
	sim_turn_left_knob(-1);
	CHECK_EQ(sim_air_carrier(), 1181000);
}

TEST(air_squelch_follows_signal)
{
	boot_to_air();
	CHECK_EQ(AUDIO_MUTE, OPEN); /* 118.100 有信号 */
	CHECK(sim_screen_has("OPEN"));
	sim_turn_left_knob(1);
	sim_run(300);
	CHECK_EQ(AUDIO_MUTE, CLOSED);
	CHECK(!sim_screen_has("OPEN"));
	sim_press(KEY_OK); /* 选中静噪，降到底为关闭 */
	CHECK(sim_screen_has("*SQL"));
	sim_turn_left_knob(-15);
	sim_run(300);
	CHECK(sim_screen_has("OFF"));
	CHECK_EQ(AUDIO_MUTE, OPEN);
	CHECK_EQ(sim_air_carrier(), 1181250); /* 没有改变频率 */
	sim_press(KEY_OK);                    /* 带宽 */
	CHECK(!sim_screen_has("*SQL"));
	CHECK_EQ(sim_eeprom[0][0x51], 0);     /* 离开静噪调节时保存 */
	sim_turn_left_knob(-2);               /* 7、6 kHz */
	CHECK_EQ(sim_tuner_param(33, 10, 1), 60);
	sim_press(KEY_OK);                    /* 设置面板 */
	sim_press(KEY_OK);
	sim_turn_left_knob(-1);
	CHECK_EQ(sim_air_carrier(), 1181000);
}

TEST(air_squelch_closes_after_signal_ends)
{
	boot_to_air();
	CHECK_EQ(AUDIO_MUTE, OPEN);
	sim_set_air_stations(air + 1, 3);
	sim_run(150);
	CHECK_EQ(AUDIO_MUTE, OPEN); /* 短暂起伏不关闭 */
	sim_run(400);
	CHECK_EQ(AUDIO_MUTE, CLOSED);
	sim_set_air_stations(air, 4);
	sim_run(200);
	CHECK_EQ(AUDIO_MUTE, OPEN);
}

TEST(air_squelch_does_not_silence_wave_generator)
{
	boot_to_air();
	sim_turn_left_knob(1);
	sim_run(500);
	CHECK_EQ(AUDIO_MUTE, CLOSED);
	sim_press(KEY_MENU);
	sim_press(KEY_DOWN);
	sim_press(KEY_OK);
	sim_press(KEY_UP);
	sim_press(KEY_OK);
	sim_run(500);
	CHECK_EQ(AUDIO_MUTE, OPEN);
	sim_press(KEY_MENU);
	sim_run(500);
	CHECK_EQ(AUDIO_MUTE, CLOSED);
}

TEST(air_scan_holds_and_resumes)
{
	boot_to_air();
	sim_long_press(KEY_DOWN);
	sim_run(3000);
	CHECK_EQ(sim_air_carrier(), 1187500);
	CHECK(sim_screen_has("HOLD"));
	CHECK_EQ(AUDIO_MUTE, OPEN);
	CHECK_EQ(sim_volume_reg(), 0x80 | 18);
	sim_run(6000);
	CHECK_EQ(sim_air_carrier(), 1187500); /* 有信号时一直停留 */
	sim_set_air_stations(air + 2, 2);
	sim_run(2500);
	CHECK_EQ(sim_air_carrier(), 1187500);
	sim_run(9000);
	CHECK_EQ(sim_air_carrier(), 1215000); /* 消失 3 秒后继续 */
	sim_press(KEY_OK);                    /* 短按只停止扫描 */
	CHECK(!sim_screen_has("HOLD"));
	CHECK(!sim_screen_has("*SQL"));
	CHECK_EQ(sim_air_carrier(), 1215000);
	CHECK_EQ(sim_volume_reg(), 0x80 | 18);
}

TEST(air_scan_long_press_skips_and_stores)
{
	boot_to_air();
	sim_long_press(KEY_DOWN);
	sim_run(3000);
	CHECK_EQ(sim_air_carrier(), 1187500);
	sim_long_press(KEY_DOWN); /* 跳过 */
	sim_run(9000);
	CHECK_EQ(sim_air_carrier(), 1215000);
	sim_long_press(KEY_OK);   /* 停止并存台 */
	sim_run(200);
	CHECK(!sim_screen_has("HOLD"));
	CHECK_EQ(sim_eeprom[1][0x80], 1);
	CHECK_EQ(sim_eeprom[1][0x81] << 8 | sim_eeprom[1][0x82], 24300);
	CHECK_EQ(sim_bus_collisions(), 0);
}

TEST(air_scan_wraps_and_stops_on_knob)
{
	boot_to_air();
	sim_long_press(KEY_UP);   /* 118.100 向下，经 118.000 回到 137.000 */
	sim_run(2000);
	CHECK(sim_air_carrier() > 1350000);
	sim_turn_left_knob(1);
	sim_run(200);
	uint32_t stopped = sim_air_carrier();
	sim_run(1000);
	CHECK_EQ(sim_air_carrier(), stopped);
	CHECK_EQ(sim_volume_reg(), 0x80 | 18);
}

TEST(air_scan_keeps_user_mute)
{
	boot_to_air();
	sim_press(KEY_MUTE);
	CHECK_EQ(sim_volume_reg(), 0x80);
	sim_long_press(KEY_DOWN);
	sim_run(3000);
	CHECK(sim_screen_has("HOLD"));
	CHECK_EQ(sim_volume_reg(), 0x80);
	sim_press(KEY_MUTE); /* 停台时取消静音 */
	CHECK_EQ(sim_volume_reg(), 0x80 | 18);
	sim_turn_left_knob(1);
	sim_run(200);
	CHECK_EQ(sim_volume_reg(), 0x80 | 18);
}

TEST(air_memory_scan_visits_only_stored_channels)
{
	static const sim_station_t one[] = { { 12150, 400, 500, 0, 0, false, 0 } };
	static const uint8_t list[] = { 3, 23620 >> 8, 23620 & 255, 24300 >> 8, 24300 & 255, 25000 >> 8, 25000 & 255 };
	sim_eeprom_defaults();
	memcpy(sim_eeprom[1] + 0x80, list, sizeof list);
	sim_set_air_stations(NULL, 0);
	sim_boot();
	sim_long_press(KEY_STEP);
	air_menu(2);
	sim_turn_left_knob(1);
	leave_menu();
	CHECK_EQ(sim_eeprom[0][0x52], 1);
	sim_lockstep = true;
	sim_long_press(KEY_DOWN);
	sim_run(2000);
	CHECK(sim_tune_count(11810) > 5);
	CHECK(sim_tune_count(12500) > 5);
	CHECK_EQ(sim_tune_count(11812), 0);
	sim_set_air_stations(one, 1);
	sim_run(1000);
	CHECK_EQ(sim_air_carrier(), 1215000);
	CHECK(sim_screen_has("HOLD"));
}

TEST(air_memory_scan_without_channels_shows_hint)
{
	boot_to_air();
	air_menu(2);
	sim_turn_left_knob(1);
	leave_menu();
	sim_key_at(1, KEY_DOWN, true);
	sim_key_at(1100, KEY_DOWN, false);
	sim_run(1050);
	sim_run(1500);
	CHECK_EQ(sim_air_carrier(), 1181000);
	CHECK(sim_screen_has("SQL"));
}

TEST(air_seek_all_adds_to_stored_channels)
{
	static const uint8_t list[] = { 1, 25000 >> 8, 25000 & 255 };
	sim_eeprom_defaults();
	memcpy(sim_eeprom[1] + 0x80, list, sizeof list);
	sim_set_air_stations(air, 4);
	sim_boot();
	sim_long_press(KEY_STEP);
	sim_press(KEY_STEP); /* 8.33 kHz */
	air_menu(8);
	sim_press(KEY_OK);
	sim_run(200);
	CHECK(sim_screen_has("DONE"));
	CHECK_EQ(sim_eeprom[1][0x80], 5); /* 原有 1 个，搜到 4 个 */
	CHECK_EQ(sim_eeprom[1][0x81] << 8 | sim_eeprom[1][0x82], 23620);
	CHECK_EQ(sim_eeprom[1][0x87] << 8 | sim_eeprom[1][0x88], 24872); /* 124.360 */
	leave_menu();
	CHECK_EQ(sim_air_carrier(), 1181000);
}

TEST(air_channels_do_not_overlap_mw)
{
	static const uint8_t mw[] = { 1, 639 >> 8, 639 & 255 };
	sim_eeprom_defaults();
	memcpy(sim_eeprom[1], mw, sizeof mw);
	sim_set_air_stations(air, 4);
	sim_boot();
	sim_long_press(KEY_STEP);
	sim_long_press(KEY_OK);
	CHECK(!memcmp(sim_eeprom[1], mw, sizeof mw));
	sim_long_press(KEY_STEP);
	sim_long_press(KEY_STEP); /* MW */
	sim_long_press(KEY_OK);
	CHECK_EQ(sim_eeprom[1][0], 2);
	CHECK_EQ(sim_eeprom[1][0x80], 1);
	CHECK_EQ(sim_eeprom[1][0x81] << 8 | sim_eeprom[1][0x82], 23620);
}

TEST(air_state_survives_power_cycle)
{
	/* 其余内容为旧版本写入的数据 */
	static const uint8_t settings[] = { 0xA1, 22, 0, 5, 119 * 200 >> 8, 119 * 200 & 255, 130 * 200 >> 8, 130 * 200 & 255 };
	sim_eeprom_defaults();
	memcpy(sim_eeprom[0] + 0x50, settings, sizeof settings);
	sim_eeprom[0][0x40] = 4;
	sim_eeprom[0][0x4A] = 24300 >> 8;
	sim_eeprom[0][0x4B] = 24300 & 255;
	sim_set_air_stations(air, 4);
	sim_boot();
	sim_run(300);
	CHECK_EQ(sim_air_carrier(), 1215000);
	CHECK(sim_screen_has("SOS"));
	CHECK(sim_screen_has("22"));
	CHECK_EQ(AUDIO_MUTE, OPEN);
	sim_turn_left_knob(1);
	sim_rtc_alarm();
	sim_run(50);
	CHECK_EQ(sim_eeprom[0][0x4A] << 8 | sim_eeprom[0][0x4B], 24305);
	CHECK_EQ(sim_eeprom[0][0x49], 18); /* 音量没有被覆盖 */
}
