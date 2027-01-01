/* 每个用例对应一个已修复的缺陷。 */
#include "test.h"

#define FM(level, st) level, 50, 50, 0, st

static const sim_station_t fm[] = {
	{ 8800, FM(450, true) }, { 9500, FM(400, true) }, { 10170, FM(600, true) }, { 10800, FM(500, true) },
};

static void boot(void)
{
	sim_eeprom_defaults();
	sim_set_stations(false, fm, 4);
	sim_boot();
	sim_run(200);
}

static void open_menu(int item)
{
	sim_press(KEY_MENU);
	while (--item > 0)
		sim_press(KEY_DOWN);
	sim_press(KEY_OK);
}

static void store_fm_channels(int n, const uint16_t *f)
{
	sim_eeprom[3][0] = (uint8_t)n;
	for (int i = 0; i < n; i++) {
		sim_eeprom[3][1 + 2 * i] = (uint8_t)(f[i] >> 8);
		sim_eeprom[3][2 + 2 * i] = (uint8_t)f[i];
	}
}

TEST(volume_knob_still_works_in_menu)
{
	boot();
	open_menu(1);
	CHECK_EQ(sim_volume_reg(), 0x80 | 18);
	sim_turn_right_knob(2);
	CHECK_EQ(sim_volume_reg(), 0x80 | 20);
	sim_press(KEY_MUTE);
	CHECK_EQ(sim_volume_reg(), 0x80);
	sim_press(KEY_MUTE);
	CHECK_EQ(sim_volume_reg(), 0x80 | 20);
}

TEST(timer2_irq_clears_its_own_flag)
{
	boot();
	sim_run(1000);
	CHECK_EQ(sim_stuck_irqs(), 0);
}

TEST(volume_32_sets_gain_bit)
{
	boot();
	sim_turn_right_knob(13);
	CHECK_EQ(sim_volume_reg(), 0x80 | 31);
	sim_turn_right_knob(1);
	CHECK_EQ(sim_volume_reg(), 0x80 | 0x20 | 31);
	sim_turn_right_knob(3);
	CHECK_EQ(sim_volume_reg(), 0x80 | 0x20 | 31);
}

TEST(volume_32_survives_power_cycle)
{
	sim_eeprom_defaults();
	sim_eeprom[0][73] = 32;
	sim_boot();
	sim_run(10);
	CHECK_EQ(sim_volume_reg(), 0x80 | 0x20 | 31);
}

TEST(autosave_zero_volume_on_blank_eeprom)
{
	memset(sim_eeprom, 0xFF, sizeof sim_eeprom);
	sim_boot();
	CHECK_EQ(sim_volume_reg(), 0x80 | 18);
	sim_turn_right_knob(-18);
	CHECK_EQ(sim_volume_reg(), 0x80);
	sim_rtc_alarm();
	sim_run(100);
	CHECK_EQ(sim_eeprom[0][73], 0);
}

TEST(autosave_keeps_volume_changed_with_frequency)
{
	boot();
	sim_turn_left_knob(1);
	sim_turn_right_knob(2);
	sim_rtc_alarm();
	CHECK_EQ(sim_eeprom[0][71] << 8 | sim_eeprom[0][72], 10180);
	CHECK_EQ(sim_eeprom[0][73], 20);
}

TEST(first_channel_is_saved)
{
	boot();
	sim_long_press(KEY_OK);
	CHECK_EQ(sim_eeprom[3][0], 1);
	CHECK_EQ(sim_eeprom[3][1] << 8 | sim_eeprom[3][2], 10170);
}

TEST(saving_a_stored_channel_again_keeps_the_list)
{
	static const uint16_t list[3] = { 9500, 10170, 10360 };
	sim_eeprom_defaults();	/* 开机停在 101.70 */
	sim_eeprom[3][0] = 3;
	for (int i = 0; i < 3; i++) {
		sim_eeprom[3][2 * i + 1] = list[i] >> 8;
		sim_eeprom[3][2 * i + 2] = list[i] & 0xFF;
	}
	sim_boot();
	sim_press(KEY_UP);
	CHECK_EQ(sim_tuned_freq(), 9500);
	sim_long_press(KEY_OK);
	sim_press(KEY_DOWN);
	CHECK_EQ(sim_tuned_freq(), 10170);
	sim_press(KEY_DOWN);
	CHECK_EQ(sim_tuned_freq(), 10360);
}

TEST(device_page_shows_measured_values)
{
	boot();
	open_menu(5);
	CHECK(sim_screen_has("1.200"));  /* 1490 * 0.8056641 mV */
	CHECK(sim_screen_has("29.6"));   /* 3575.58 - 1.873637 * 1750 */
	CHECK(sim_screen_has("P2.24"));
	CHECK(sim_screen_has("HW1.02"));
	CHECK(sim_screen_has("SW2.24"));
}

static void pick_narrow_filter(void)
{
	sim_press(KEY_OK);
	sim_turn_left_knob(8); /* 28、32、36、42、48、56、64、72 */
	sim_press(KEY_OK);
	CHECK_EQ(sim_tuner_param(32, 10, 1), 720);
}

TEST(aborted_seek_restores_filter)
{
	boot();
	pick_narrow_filter();
	sim_knob_at(1400, 1);
	sim_long_press(KEY_DOWN);
	sim_run(500);
	CHECK(sim_tuned_freq() > 10170 && sim_tuned_freq() < 10800); /* 停在中止处 */
	CHECK_EQ(sim_tuner_param(32, 10, 1), 720);
}

TEST(seek_hitting_band_edge_restores_filter)
{
	sim_eeprom_defaults();
	sim_eeprom[0][71] = 10700 >> 8;
	sim_eeprom[0][72] = 10700 & 0xFF;
	sim_boot(); /* 没有任何电台 */
	pick_narrow_filter();
	sim_long_press(KEY_DOWN);
	sim_run(200);
	CHECK_EQ(sim_tuned_freq(), 10700);
	CHECK_EQ(sim_tuner_param(32, 10, 1), 720);
}

TEST(full_scan_includes_upper_limit)
{
	boot();
	open_menu(3);
	for (int i = 0; i < 7; i++)
		sim_press(KEY_DOWN);
	sim_press(KEY_OK);
	sim_run(50);
	CHECK(sim_screen_has("DONE"));
	CHECK_EQ(sim_tune_count(10800), 1);
	CHECK_EQ(sim_eeprom[3][0], 4);
}

TEST(stopped_scan_shows_stop)
{
	boot();
	open_menu(3);
	for (int i = 0; i < 7; i++)
		sim_press(KEY_DOWN);
	sim_key_at(2000, KEY_MENU, true);
	sim_key_at(2050, KEY_MENU, false);
	sim_press(KEY_OK);
	sim_run(50);
	CHECK(sim_screen_has("STOP"));
	CHECK_EQ(sim_eeprom[3][0], 1); /* 停止前已搜到 88.00 */
}

TEST(delete_last_channel_selects_previous)
{
	static const uint16_t f[] = { 8800, 9500 };
	sim_eeprom_defaults();
	store_fm_channels(2, f);
	sim_boot();
	open_menu(4);
	sim_turn_left_knob(1);
	CHECK_EQ(sim_tuned_freq(), 9500);
	sim_long_press(KEY_OK);
	CHECK_EQ(sim_eeprom[3][0], 1);
	CHECK_EQ(sim_tuned_freq(), 8800);
	CHECK_EQ(sim_tune_count(0), 0);
}

TEST(delete_only_channel_leaves_empty_list)
{
	static const uint16_t f[] = { 8800 };
	sim_eeprom_defaults();
	store_fm_channels(1, f);
	sim_boot();
	open_menu(4);
	sim_long_press(KEY_OK);
	CHECK_EQ(sim_eeprom[3][0], 0);
	CHECK(sim_screen_has("Empty Memory!"));
	sim_turn_left_knob(2);
	CHECK_EQ(sim_tune_count(0), 0);
	sim_press(KEY_MENU);
	sim_press(KEY_MENU);
	sim_run(200);
	CHECK_EQ(sim_tuned_freq(), 10170);
	sim_press(KEY_DOWN); /* 没有存台时不应改变频率 */
	CHECK_EQ(sim_tuned_freq(), 10170);
}

TEST(am_memory_page_tunes_first_channel)
{
	sim_eeprom_defaults();
	sim_eeprom[0][64] = 1; /* 开机停在 MW */
	sim_eeprom[1][0] = 1;
	sim_eeprom[1][1] = 639 >> 8;
	sim_eeprom[1][2] = 639 & 0xFF;
	sim_boot();
	open_menu(4);
	CHECK_EQ(sim_tuned_freq(), 639);
	CHECK_EQ(sim_tuner_param(33, 1, 0), 1); /* Jump 模式只适用于 FM */
}

TEST(menu_does_not_write_volume_during_another_transfer)
{
	boot();
	open_menu(6);
	sim_tick_inside_bus = true;
	sim_turn_left_knob(-1);
	sim_press(KEY_DOWN);
	sim_turn_left_knob(-1);
	sim_tick_inside_bus = false;
	CHECK_EQ(sim_bus_collisions(), 0);
}

TEST(rtc_autosave_does_not_corrupt_channel_write)
{
	static const uint16_t f[] = { 8800, 9500 };
	uint8_t settings[39];
	store_fm_channels(0, f);
	sim_eeprom_defaults();
	store_fm_channels(2, f);
	sim_set_stations(false, fm, 4);
	sim_boot();
	sim_run(200);
	memcpy(settings, sim_eeprom[0], sizeof settings);
	sim_turn_left_knob(1);
	sim_rtc_inside_eeprom = true; /* 存台写第一页时 5 分钟定时到 */
	sim_long_press(KEY_OK);
	CHECK(memcmp(settings, sim_eeprom[0], sizeof settings) == 0);
	CHECK_EQ(sim_eeprom[3][0], 3);
	CHECK_EQ(sim_bus_collisions(), 0);
}

TEST(interrupts_do_not_block)
{
	boot();
	sim_press(KEY_MUTE);
	sim_press(KEY_MUTE);
	sim_press(KEY_MENU);
	CHECK_EQ(sim_blocking_isr_ms(), 0);
}

TEST(negative_offset_and_level_are_signed)
{
	/* 频偏 -2 kHz 的单声道台；88.50 信号为 -5 dBuV，不能被当成强信号 */
	static const sim_station_t s[] = {
		{ 8850, -50, 50, 50, 0, false }, { 9500, 450, 50, 50, -20, false },
	};
	sim_eeprom_defaults();
	sim_set_stations(false, s, 2);
	sim_boot();
	open_menu(3);
	for (int i = 0; i < 7; i++)
		sim_press(KEY_DOWN);
	sim_press(KEY_OK);
	sim_run(50);
	CHECK_EQ(sim_eeprom[3][0], 1);
	CHECK_EQ(sim_eeprom[3][1] << 8 | sim_eeprom[3][2], 9500);
}

TEST(baseline_toggle_takes_effect_at_once)
{
	boot();
	open_menu(1);
	sim_press(KEY_DOWN);
	int before = sim_backlight();
	sim_press(KEY_OK);
	CHECK(sim_screen_has("540"));
	CHECK_EQ(sim_backlight() - before, 540 - 15);
}

/* 以下几项用来保证与原项目的行为一致，不是缺陷修复 */
TEST(af_seek_without_result_cancels_mute)
{
	sim_eeprom_defaults();
	sim_eeprom[0][17] = 2; /* AF 模式 */
	sim_boot();
	sim_press(KEY_MUTE);
	CHECK_EQ(sim_volume_reg(), 0x80);
	sim_knob_at(1500, 1); /* 中止搜台 */
	sim_long_press(KEY_DOWN);
	sim_run(1000);
	CHECK_EQ(sim_volume_reg(), 0x80 | 18);
}

TEST(knob_is_ignored_while_stereo_mode_changes)
{
	boot();
	open_menu(2);
	for (int i = 0; i < 3; i++)
		sim_press(KEY_DOWN);
	sim_knob_at(1, 1);
	sim_knob_at(20, 1);
	sim_run(200);
	CHECK(sim_screen_has("STL0"));
}

TEST(ok_key_is_ignored_while_saving_channels)
{
	boot();
	sim_key_at(1, KEY_OK, true);
	sim_key_at(1012, KEY_OK, false);
	sim_key_at(1022, KEY_OK, true);
	sim_key_at(1062, KEY_OK, false);
	sim_run(1400);
	sim_turn_left_knob(1); /* 仍然是调频率，而不是调带宽 */
	CHECK_EQ(sim_tuned_freq(), 10180);
}
