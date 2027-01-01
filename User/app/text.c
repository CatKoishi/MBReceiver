#include "text.h"
#include "decoder.h"
#include "demod.h"
#include "radio.h"
#include "settings.h"
#include "input.h"
#include "tef668x.h"
#include "tuner_bus.h"
#include "systick.h"
#include "string.h"

static GUI_TextView view;
static DecoderConfig running;	//正在使用的设置
static bool started = false;
static uint32_t lastFreq = 0;	//开始解码时的频率，单位10Hz
static uint32_t messageAt;	//解码器的时间 us
static bool messageNew = false;	//采样期间才有时间，所以下一次更新状态时开始计时
static uint32_t statusAt;
static uint32_t now;

bool Text_Active(void)
{
	TEF_Demod mode = Demod_Current();
	return Demod_IsText(mode) && (mode != TEF_DEMOD_CW || gSettings.cwText);
}

/****************************排版****************************/

static void NewLine(void)
{
	if(view.row < TEXT_ROWS - 1)
	{
		view.row++;
		return;
	}
	memmove(view.line[0], view.line[1], sizeof(view.line[0]) * (TEXT_ROWS - 1));
	memset(view.line[view.row], 0, sizeof(view.line[0]));
}

//一行放不下的单词整个移到下一行
static void AddChar(char c)
{
	char *line = view.line[view.row];
	uint8_t len = strlen(line);
	if(c == ' ' && (len == 0 || line[len - 1] == ' '))
		return;
	if(len < TEXT_COLUMNS)
	{
		line[len] = c;
		return;
	}
	char word[TEXT_COLUMNS + 1] = {0};
	char *space = strrchr(line, ' ');
	if(c != ' ' && space != 0)
	{
		strcpy(word, space + 1);
		memset(space, 0, strlen(space));
	}
	NewLine();
	line = view.line[view.row];
	strcpy(line, word);
	if(c != ' ')
		line[strlen(line)] = c;
}

static void EndLine(void)
{
	if(view.line[view.row][0] != 0)
		NewLine();
}

void Text_Clear(void)
{
	memset(view.line, 0, sizeof(view.line));
	view.row = 0;
}

void Text_Message(const char *message)
{
	view.message = message;
	messageNew = true;
}

/****************************解码****************************/

static DecoderConfig Wanted(void)
{
	TEF_Demod mode = Demod_Current();
	DecoderConfig config = {0};
	config.kind = (mode == TEF_DEMOD_RTTY) ? DECODER_RTTY : (mode == TEF_DEMOD_PSK) ? DECODER_PSK : DECODER_CW;
	config.rttyMode = gSettings.rttyMode;
	config.reverse = gSettings.rttyReverse;
	config.mirrored = TEF_ToneMirrored();
	return config;
}

static bool Same(const DecoderConfig *a, const DecoderConfig *b)
{
	return a->kind == b->kind && a->rttyMode == b->rttyMode && a->reverse == b->reverse && a->mirrored == b->mirrored;
}

static void UpdateStatus(void)
{
	DecoderStatus st = Decoder_Status();
	view.locked = st.locked;
	view.offsetValid = st.offsetValid;
	view.offset = st.offset;
	view.snr = st.snr;
	view.speed = st.speed;
}

static void Start(const DecoderConfig *config, uint32_t freq)
{
	if(config->kind != running.kind)
		Text_Clear();
	running = *config;
	lastFreq = freq;
	started = true;
	Decoder_Start(config);
	//450Hz的间隔和75波特都需要更密的采样
	TEF_StartTone(TEF_ToneCenter(), config->kind == DECODER_RTTY && config->rttyMode != 0 ? 1000 : 2000);
	UpdateStatus();
}

void Text_Background(uint32_t freq)
{
	if(!Text_Active() || !TEF_HasTone())	//搜台时临时使用AM，也要停下
	{
		if(started)
			TunerBus_StopSampling();
		started = false;
		return;
	}
	DecoderConfig config = Wanted();
	uint32_t moved = (freq > lastFreq) ? freq - lastFreq : lastFreq - freq;
	if(!started || !TunerBus_Sampling() || !Same(&config, &running) || moved >= 100)
	{
		if(moved >= 100)	//1kHz以上已经是别的台
			EndLine();
		Start(&config, freq);
	}
	
	TunerSample sample;
	while(TunerBus_TakeSample(&sample))
	{
		now = sample.time;
		char c = Decoder_Feed(sample.time, sample.i, sample.q);
		if(c != 0)
			AddChar(c);
	}
	if(now - statusAt >= 200000)
	{
		statusAt = now;
		UpdateStatus();
		if(messageNew)
			messageAt = now;
		messageNew = false;
		if(view.message != 0 && now - messageAt >= 2000000)
			view.message = 0;
	}
}

const GUI_TextView *Text_View(void)
{
	view.param = (running.kind == DECODER_RTTY) ? RttyModes[gSettings.rttyMode].name : 0;
	view.reverse = gSettings.rttyReverse;
	return &view;
}

/****************************找信号****************************/

#define FIND_RANGE	700	//Hz
#define FIND_STEP	100
#define FIND_NUM	(2 * FIND_RANGE / FIND_STEP + 1)

static bool KeyPressed(void)
{
	for(uint8_t i = 0; i < KEY_NUM; i++)
	{
		if(Input_PeekKey((Key)i) != 0)
			return true;
	}
	return false;
}

//滤波器停在center处ms毫秒，返回平滑后最强的强度
static float Listen(uint16_t center, uint8_t ms)
{
	TunerSample s;
	float level = 0, top = 0;
	TEF_StartTone(center, 2000);
	delay_ms(6);		//滤波器换频率后稳定
	while(TunerBus_TakeSample(&s));
	delay_ms(ms);
	while(TunerBus_TakeSample(&s))
	{
		level += (Decoder_Magnitude(s.i, s.q) - level) * 0.3f;
		if(level > top)
			top = level;
	}
	return top;
}

static float Median(const float *value, uint8_t num)
{
	float sorted[FIND_NUM];
	for(uint8_t i = 0; i < num; i++)
	{
		uint8_t j = i;
		for(; j > 0 && sorted[j - 1] > value[i]; j--)
			sorted[j] = sorted[j - 1];
		sorted[j] = value[i];
	}
	return sorted[num / 2];
}

#define BINS	60		//每10Hz一格，中间为0
#define BIN(hz)	((int8_t)((hz) / 10) + BINS / 2)

//停在center处，统计各个频率出现的多少，按强度加权
static void Histogram(uint16_t center, float top, float *bin)
{
	TunerSample s;
	uint32_t lastTime = 0;
	uint16_t lastAngle = 0;
	float hz = 0;
	bool first = true;
	memset(bin, 0, BINS * sizeof(bin[0]));
	TEF_StartTone(center, 1000);
	delay_ms(6);
	while(TunerBus_TakeSample(&s));
	for(uint8_t i = 0; i < 20; i++)
	{
		delay_ms(20);
		while(TunerBus_TakeSample(&s))
		{
			float level = Decoder_Magnitude(s.i, s.q);
			uint16_t angle = Decoder_Angle(s.i, s.q);
			uint32_t gap = s.time - lastTime;
			int16_t turned = (int16_t)(angle - lastAngle);
			lastTime = s.time;
			lastAngle = angle;
			if(first || gap > 3000)
			{
				first = false;
				continue;
			}
			float nowHz = turned * (1e6f / 65536) / gap;
			hz += ((TEF_ToneMirrored() ? -nowHz : nowHz) - hz) * 0.25f;
			if(level > top * 0.3f && hz > -290 && hz < 290)
				bin[BIN(hz)] += level;
		}
	}
}

static float Around(const float *bin, int16_t i)	//附近30Hz内的总和
{
	float sum = 0;
	for(int16_t k = i - 1; k <= i + 1; k++)
	{
		if(k >= 0 && k < BINS)
			sum += bin[k];
	}
	return sum;
}

static float PeakHz(const float *bin, int16_t i)	//附近的重心
{
	float sum = 0, moment = 0;
	for(int16_t k = i - 2; k <= i + 2; k++)
	{
		if(k >= 0 && k < BINS)
		{
			sum += bin[k];
			moment += bin[k] * (k - BINS / 2) * 10;
		}
	}
	return sum > 0 ? moment / sum : 0;
}

bool Text_Find(int16_t *offset)
{
	float level[FIND_NUM], bin[BINS];
	uint16_t want = TEF_SignalTone();
	int16_t first = TEF_ToneCenter() - FIND_RANGE;
	uint8_t num = 0, best = 0;
	if(first < 200)
		first = 200;
	
	//发报的间隙里可能没有信号，所以走两遍
	for(; num < FIND_NUM && first + num * FIND_STEP <= TEF_ToneCenter() + FIND_RANGE; num++)
		level[num] = 0;
	for(uint8_t i = 0; i < 2 * num; i++)
	{
		float heard = Listen(first + i % num * FIND_STEP, 50);
		if(heard > level[i % num])
			level[i % num] = heard;
		if(KeyPressed())
		{
			started = false;	//之后重新开始
			view.message = 0;
			return false;
		}
	}
	for(uint8_t i = 1; i < num; i++)
	{
		if(level[i] > level[best])
			best = i;
	}
	float floor = Median(level, num);
	started = false;
	if(level[best] < 200 || level[best] < floor * 2)
	{
		Text_Message("NO SIGNAL");
		return false;
	}
	
	uint16_t center = first + best * FIND_STEP;
	Histogram(center, level[best], bin);
	int16_t peak = 0;
	for(int16_t i = 1; i < BINS; i++)
	{
		if(Around(bin, i) > Around(bin, peak))
			peak = i;
	}
	float tone = center + PeakHz(bin, peak);
	
	if(Demod_Current() == TEF_DEMOD_RTTY)	//找到的可能是两个音中的任何一个，需要的是较高的
	{
		uint16_t shift = RttyModes[gSettings.rttyMode].shift;
		float above, below;
		if(shift < 250)		//两个音都能通过滤波器
		{
			above = Around(bin, peak + shift / 10);
			below = Around(bin, peak - shift / 10);
		}
		else
		{
			int8_t apart = (shift + FIND_STEP / 2) / FIND_STEP;
			above = (best + apart < num) ? level[best + apart] - floor : 0;
			below = (best >= apart) ? level[best - apart] - floor : 0;
		}
		//没有发送时只有mark一个音
		bool other = above > below * 1.5f || (gSettings.rttyReverse && below <= above * 1.5f);
		if(other)
			tone += shift;
	}
	*offset = (int16_t)(tone - want);
	Text_Message("TUNED");
	return true;
}
