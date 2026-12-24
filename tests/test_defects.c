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
