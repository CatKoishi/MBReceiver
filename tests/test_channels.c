/* 存台数量超过旧版本上限时的保存、读取和显示。 */
#include "channels.h" /* GD32 头文件须在 stdbool.h 之前 */
#include "settings.h"
#include "test.h"

static ChannelList saved[NUM_BANDS];
static uint32_t seed = 1;

static uint32_t rnd(uint32_t n)
{
	seed = seed * 1103515245 + 12345;
	return (seed >> 8) % n;
}

/* 从整个波段里均匀选出 num 个频率 */
static void fill_random(uint8_t band, uint16_t num)
{
	ChannelList *list = &gChannels[band];
	uint32_t left = Bands[band].max - Bands[band].min + 1;
	list->num = 0;
	for (uint32_t f = Bands[band].min; f <= Bands[band].max; f++, left--)
		if (rnd(left) < (uint32_t)(num - list->num))
			list->freq[list->num++] = f;
}

/* 间隔为 2^shift 的倍数时压缩数据最长，最后一台在波段上限 */
static void fill_longest(uint8_t band, uint16_t num, uint16_t gap)
{
	ChannelList *list = &gChannels[band];
	uint32_t f = Bands[band].min;
	list->num = 0;
	while (list->num < num) {
		uint32_t rest = num - list->num - 1; /* 后面的台还需要的位置 */
		uint32_t next = f + gap;
		if (next + rest > Bands[band].max)
			next = rest ? f : Bands[band].max;
		list->freq[list->num++] = next;
		f = next + 1;
	}
}

static void check_lists(void)
{
	for (int band = 0; band < NUM_BANDS; band++) {
		CHECK_EQ(gChannels[band].num, saved[band].num);
		CHECK(!memcmp(gChannels[band].freq, saved[band].freq, saved[band].num * 2));
	}
}

/* 保存全部波段后清空再读回，设置区不能变 */
static void check_round_trip(void)
{
	uint8_t settings[0x58];
	memcpy(settings, sim_eeprom[0], sizeof settings);
	memcpy(saved, gChannels, sizeof saved);
	for (int band = 0; band < NUM_BANDS; band++)
		Channels_Save(band);
	for (int band = NUM_BANDS - 1; band >= 0; band--) /* 换一种顺序，检查互不覆盖 */
		Channels_Save(band);
	memset(gChannels, 0, sizeof gChannels);
	Channels_Load();
	check_lists();
	CHECK(!memcmp(settings, sim_eeprom[0], sizeof settings));
}

TEST(channel_limits)
{
	CHECK_EQ(Bands[BAND_LW].channelMax, 20);
	CHECK_EQ(Bands[BAND_MW].channelMax, 100);
	CHECK_EQ(Bands[BAND_SW].channelMax, 400);
	CHECK_EQ(Bands[BAND_FM].channelMax, 200);
	CHECK_EQ(Bands[BAND_AIR].channelMax, 50);
}

TEST(full_channel_lists_fit_in_eeprom)
{
	static const uint16_t gap[] = { 0, 1, 7, 8, 15, 16, 31, 32, 63, 64, 1000, 20000 };
	sim_eeprom_defaults();
	for (unsigned i = 0; i < sizeof gap / sizeof gap[0]; i++) {
		for (int band = 0; band < NUM_BANDS; band++)
			fill_longest(band, Bands[band].channelMax, gap[i]);
		check_round_trip();
	}
}

TEST(random_channel_lists_round_trip)
{
	sim_eeprom_defaults();
	for (int i = 0; i < 60; i++) {
		for (int band = 0; band < NUM_BANDS; band++)
			fill_random(band, i < 10 ? Bands[band].channelMax : rnd(Bands[band].channelMax + 1));
		check_round_trip();
	}
}

TEST(full_channel_lists_survive_power_cycle)
{
	sim_eeprom_defaults();
	for (int band = 0; band < NUM_BANDS; band++) {
		fill_random(band, Bands[band].channelMax);
		Channels_Save(band);
	}
	memcpy(saved, gChannels, sizeof saved);
	memset(gChannels, 0, sizeof gChannels);
	sim_boot();
	check_lists();
	CHECK_EQ(gSettings.airSquelch, 15);
}

TEST(short_lists_keep_old_format)
{
	sim_eeprom_defaults();
	fill_random(BAND_FM, 100);
	Channels_Save(BAND_FM);
	CHECK_EQ(sim_eeprom[3][0], 100);
	CHECK_EQ(sim_eeprom[3][199] << 8 | sim_eeprom[3][200], gChannels[BAND_FM].freq[99]);
	fill_random(BAND_FM, 101);
	Channels_Save(BAND_FM);
	CHECK_EQ(sim_eeprom[3][0], 0xF5);
	fill_random(BAND_FM, 3); /* 减少后恢复普通格式 */
	Channels_Save(BAND_FM);
	CHECK_EQ(sim_eeprom[3][0], 3);
}

/* 以前的固件保存的 SW 压缩格式，从 2300 kHz 算起，与被测的代码分开写 */
static int old_pack(const uint16_t *freq, int num, uint8_t *out)
{
	int pos = 24, next = 2300;
	memset(out, 0, 410);
	for (int i = 0; i < num; i++) {
		int diff = freq[i] - next;
		for (int n = diff / 32; n > 0; n--, pos++)
			out[pos / 8] |= 0x80 >> pos % 8;
		pos++;
		for (int n = 4; n >= 0; n--, pos++)
			out[pos / 8] |= (diff >> n & 1) * (0x80 >> pos % 8);
		next = freq[i] + 1;
	}
	out[0] = 0xF5;
	out[1] = (uint8_t)(num >> 8);
	out[2] = (uint8_t)num;
	return (pos + 7) / 8;
}

TEST(old_sw_lists_still_load)
{
	static const struct { int block, addr, size; } part[] = { { 2, 0, 256 }, { 0, 0xA9, 87 }, { 0, 0x58, 40 }, { 1, 0xE5, 27 } };
	static ChannelList want;
	uint8_t data[410];
	for (int round = 0; round < 20; round++) {
		sim_eeprom_defaults();
		want.num = 0;
		int num = round == 0 ? 400 : round == 1 ? 101 : 101 + (int)rnd(300);
		for (uint32_t f = 2300, left = 24701; f <= 27000; f++, left--)
			if (rnd(left) < (uint32_t)(num - want.num))
				want.freq[want.num++] = f;
		if (round == 2)
			want.freq[0] = 2300;
		int size = old_pack(want.freq, num, data), done = 0;
		for (int i = 0; i < 4; i++)
			for (int a = 0; a < part[i].size && done < size; a++)
				sim_eeprom[part[i].block][part[i].addr + a] = data[done++];
		Channels_Load();
		CHECK_EQ(gChannels[BAND_SW].num, num);
		CHECK(!memcmp(gChannels[BAND_SW].freq, want.freq, num * 2));
		Channels_Save(BAND_SW); /* 没有 2300 以下的台时，写回的内容和以前相同 */
		done = 0;
		for (int i = 0; i < 4; i++)
			for (int a = 0; a < part[i].size && done < size; a++)
				CHECK_EQ(sim_eeprom[part[i].block][part[i].addr + a], data[done++]);
		/* 加一个 160 米的台后换成新的标志，删除后恢复 */
		if (num < 400) {
			CHECK(Channels_Insert(BAND_SW, 1830));
			Channels_Save(BAND_SW);
			CHECK_EQ(sim_eeprom[2][0], 0xF6);
			memset(gChannels, 0, sizeof gChannels);
			Channels_Load();
			CHECK_EQ(gChannels[BAND_SW].num, num + 1);
			CHECK_EQ(gChannels[BAND_SW].freq[0], 1830);
			CHECK(!memcmp(gChannels[BAND_SW].freq + 1, want.freq, num * 2));
			Channels_Delete(BAND_SW, 0);
			CHECK_EQ(sim_eeprom[2][0], 0xF5);
		}
	}
}

TEST(damaged_channel_data_is_ignored)
{
	sim_eeprom_defaults();
	for (int i = 0; i < 300; i++) {
		for (int block = 1; block < 4; block++)
			for (int a = 0; a < 256; a++)
				sim_eeprom[block][a] = i % 3 ? rnd(256) : 0xFF;
		sim_eeprom[1][0] = sim_eeprom[2][0] = sim_eeprom[3][0] = 0xF5;
		if (i % 4 == 2)
			sim_eeprom[2][0] = 0xF6;
		if (i % 2)
			sim_eeprom[1][1] = sim_eeprom[2][1] = sim_eeprom[3][1] = 0;
		Channels_Load();
		for (int band = BAND_MW; band <= BAND_FM; band++) {
			const ChannelList *list = &gChannels[band];
			CHECK(list->num <= Bands[band].channelMax);
			for (int n = 0; n < list->num; n++)
				CHECK(list->freq[n] >= (n ? list->freq[n - 1] + 1 : Bands[band].min) && list->freq[n] <= Bands[band].max);
		}
	}
}

TEST(old_air_list_over_limit_keeps_first_50)
{
	sim_eeprom_defaults();
	sim_eeprom[1][0x80] = 60;
	for (int i = 0; i < 60; i++) {
		sim_eeprom[1][0x81 + 2 * i] = (23600 + 5 * i) >> 8;
		sim_eeprom[1][0x82 + 2 * i] = (23600 + 5 * i) & 255;
	}
	Channels_Load();
	CHECK_EQ(gChannels[BAND_AIR].num, 50);
	CHECK_EQ(gChannels[BAND_AIR].freq[49], 23600 + 5 * 49);
}

static void press_keys(sim_key_t key, int n)
{
	while (n--)
		sim_press(key);
}

TEST(fm_scan_and_memory_page_over_100_channels)
{
	static sim_station_t fm[150];
	for (int i = 0; i < 150; i++)
		fm[i] = (sim_station_t){ 8800 + 10 * i, 500, 50, 50, 0, true, 0 };
	sim_eeprom_defaults();
	sim_set_stations(false, fm, 150);
	sim_boot();
	sim_run(200);
	sim_press(KEY_MENU);
	press_keys(KEY_DOWN, 2);
	sim_press(KEY_OK);
	press_keys(KEY_DOWN, 7);
	sim_press(KEY_OK); /* Seek CH */
	sim_run(50);
	CHECK(sim_screen_has("DONE"));
	CHECK(sim_screen_has("150"));
	CHECK_EQ(gChannels[BAND_FM].num, 150);

	sim_press(KEY_MENU);
	sim_press(KEY_DOWN);
	sim_press(KEY_OK); /* Memory */
	CHECK_EQ(sim_tuned_freq(), 8800);
	sim_press(KEY_UP);
	CHECK_EQ(sim_tuned_freq(), 8800);
	press_keys(KEY_DOWN, 4); /* 第 129 台，在第 5 页 */
	CHECK_EQ(sim_tuned_freq(), 8800 + 1280);
	CHECK(sim_screen_has("*100.80"));
	CHECK(sim_screen_has("102.90"));
	sim_press(KEY_DOWN);
	CHECK_EQ(sim_tuned_freq(), 8800 + 1490);
	CHECK(sim_screen_has("*102.90"));
	sim_long_press(KEY_OK); /* 删除最后一台 */
	CHECK_EQ(gChannels[BAND_FM].num, 149);
	CHECK_EQ(sim_tuned_freq(), 8800 + 1480);
	sim_press(KEY_UP);
	CHECK_EQ(sim_tuned_freq(), 8800 + 1160);

	memcpy(saved, gChannels, sizeof saved);
	memset(gChannels, 0, sizeof gChannels);
	Channels_Load();
	check_lists();
}
