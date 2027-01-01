/*
	解码的方法来自 TEF6686_ESP32 的 src/cw.cpp，
	https://github.com/PE5PVB/TEF6686_ESP32 ，版本 c732048，Copyright (C) PE5PVB 及其贡献者，
	按 GNU General Public License 第3版或更新版本授权，全文见 LICENSES/GPL-3.0.txt。
	2027-01-01 改写为C。角度用整数计算；CW的平滑随速度变化；RTTY改为分别测量两个音的强度；
	PSK31的边界、频偏和累加的方法也做了修改，使弱信号和有频偏时也能解码
*/
#include "decoder.h"
#include "math.h"
#include "string.h"

#define HZ_PER_TURN	(1e6f / 65536)	//角度变化除以us，换算为Hz

static DecoderConfig config;
static uint32_t lastTime;
static uint16_t lastAngle;
static bool started;

/****************************公用的计算****************************/

float Decoder_Magnitude(int16_t i, int16_t q)
{
	return sqrtf((float)((uint32_t)((int32_t)i * i) + (uint32_t)((int32_t)q * q)));
}

//误差不超过0.25度
uint16_t Decoder_Angle(int16_t i, int16_t q)
{
	int32_t x = (i < 0) ? -(int32_t)i : i;
	int32_t y = (q < 0) ? -(int32_t)q : q;
	int32_t big = (x > y) ? x : y, small = (x > y) ? y : x;
	if(big == 0)
		return 0;
	int32_t ratio = (small << 15) / big;
	int32_t angle = (ratio * (8192 + ((2847 * (32768 - ratio)) >> 15))) >> 15;	//0到45度
	if(y > x)
		angle = 16384 - angle;
	if(i < 0)
		angle = 32768 - angle;
	return (uint16_t)(q < 0 ? -angle : angle);
}

static int16_t Sin(uint16_t angle)
{
	static const int16_t quarter[65] =
	{
		0, 804, 1608, 2410, 3212, 4011, 4808, 5602, 6393, 7179, 7962, 8739, 9512,
		10278, 11039, 11793, 12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530, 18204, 18868,
		19519, 20159, 20787, 21403, 22005, 22594, 23170, 23731, 24279, 24811, 25329, 25832, 26319,
		26790, 27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956, 30273, 30571, 30852, 31113,
		31356, 31580, 31785, 31971, 32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757, 32767,
	};
	uint16_t half = angle & 0x7FFF;
	if(half > 16384)
		half = 32768 - half;
	int32_t low = quarter[half >> 8];
	if((half & 0xFF) != 0)
		low += ((quarter[(half >> 8) + 1] - low) * (half & 0xFF)) >> 8;
	return (angle & 0x8000) ? -low : low;
}

//长度为length、角度为angle的向量
typedef struct
{
	float re, im;
} Vector;

static Vector Polar(float length, uint16_t angle)
{
	length *= 1.0f / 32767;
	return (Vector){ length * Sin(angle + 16384), length * Sin(angle) };
}

static void Smooth(Vector *average, Vector now, float rate)
{
	average->re += (now.re - average->re) * rate;
	average->im += (now.im - average->im) * rate;
}

static float Length(Vector v)
{
	return sqrtf(v.re * v.re + v.im * v.im);
}

static uint16_t Direction(Vector v)
{
	float max = fabsf(v.re) > fabsf(v.im) ? fabsf(v.re) : fabsf(v.im);
	if(max <= 0)
		return 0;
	max = 16000 / max;
	return Decoder_Angle((int16_t)(v.re * max), (int16_t)(v.im * max));
}

//频率为hz的信号经过time us后转过的角度
static uint16_t Turned(float hz, uint32_t time)
{
	return (uint16_t)(int32_t)(hz * time * (65536 * 1e-6f));
}

static uint8_t Decibel(float signal, float noise)
{
	if(noise < 1)
		noise = 1;
	if(signal <= noise)
		return 0;
	float db = 20 * log10f(signal / noise);
	return (db > 60) ? 60 : (uint8_t)(db + 0.5f);
}

static int16_t Round(float value)
{
	return (int16_t)(value < 0 ? value - 0.5f : value + 0.5f);
}

/****************************CW****************************/

#define CW_MARKS	12	//用来区分点和划的长度

//从1开始，点为乘2，划为乘2加1。*为没有使用
static const char Morse[65] = "**ETIANMSURWDKGOHVF*L*PJBXCYZQ**54*3***2**+****16=/*****7***8*90";

/*
	先估计信号的实际频率，把它移到0频率再平滑，速度越慢平滑得越多，噪声和旁边电台的影响越小。
	强度超过最近峰值的一半，并明显超过两次发报之间的噪声，就是按下。超过两个点长的是划，
	点长由最近最短和最长的若干次得到
*/
#define CW_NOISE	2.6f	//按下时至少是噪声平均值的多少倍
#define CW_OPEN		3.3f	//峰值达到噪声的多少倍才输出文字
#define CW_RECENT	4000000	//us，这么久没有新的文字就不再算锁定
static struct
{
	float level, peak, noise;
	float rate;			//平滑的系数
	float best;			//最近一次按下时的峰值
	Vector tone;			//平滑后的信号
	Vector turn;			//每2ms转过的角度，按强度加权
	uint16_t phase;
	uint8_t count;
	bool down, pending, spaced;
	uint32_t changed, edge;		//us
	uint32_t charAt;
	float offset;
	uint16_t marks[CW_MARKS];	//ms
	uint16_t limit;			//两个点长 ms
	uint8_t markCount, code;
	uint8_t good;			//最近连续解出的字数，用来判断是否锁定
} cw;

static void SetLimit(uint16_t limit)
{
	cw.limit = (limit < 40) ? 40 : (limit > 500) ? 500 : limit;
	cw.rate = 20.0f / cw.limit;	//时间常数约为点长的五分之一
}

static void StartCW(void)
{
	memset(&cw, 0, sizeof(cw));
	cw.spaced = true;
	cw.code = 1;
	SetLimit(120);		//开始时按每分钟20个单词
}

static void AddMark(uint16_t length)
{
	if(cw.markCount == CW_MARKS)
		memmove(cw.marks, cw.marks + 1, sizeof(cw.marks[0]) * --cw.markCount);
	cw.marks[cw.markCount++] = length;
	uint16_t shortest = 65535, longest = 0;
	for(uint8_t i = 0; i < cw.markCount; i++)
	{
		if(cw.marks[i] < shortest)
			shortest = cw.marks[i];
	}
	for(uint8_t i = 0; i < cw.markCount; i++)
	{
		if(cw.marks[i] <= shortest * 5 && cw.marks[i] > longest)
			longest = cw.marks[i];
	}
	if(longest >= shortest * 2)
		SetLimit((shortest + longest) / 2);
}

static char FeedCW(uint32_t time, float read, uint16_t angle, int16_t turned, uint32_t gap)
{
	float power = read * read;
	if(gap < 4000)
		Smooth(&cw.turn, Polar(power * power, (uint16_t)(turned * 2000L / (int32_t)gap)), 0.002f);
	if(++cw.count >= 16)
	{
		cw.count = 0;
		cw.offset = (int16_t)Direction(cw.turn) * (HZ_PER_TURN / 2000);
	}
	cw.phase += Turned(cw.offset, gap);
	Smooth(&cw.tone, Polar(read, angle - cw.phase), cw.rate);
	cw.level = Length(cw.tone);
	cw.peak = (cw.level > cw.peak) ? cw.level : cw.peak * 0.998f;	//约0.7s降到一半
	float threshold = cw.peak * 0.5f;
	if(threshold < cw.noise * CW_NOISE + 50)
		threshold = cw.noise * CW_NOISE + 50;
	bool key = cw.level > (cw.down ? threshold * 0.8f : threshold);
	if(!key && !cw.down && time - cw.changed > cw.limit * 500UL)	//等信号的余音过去
		cw.noise += (cw.level - cw.noise) * 0.01f;
	
	uint16_t least = cw.limit / 8;		//比四分之一个点还短的不算
	least = (least < 6) ? 6 : (least > 20) ? 20 : least;
	if(key == cw.down)
		cw.edge = time;
	else if(time - cw.edge >= least * 1000UL)
	{
		uint32_t length = (cw.edge - cw.changed) / 1000;
		cw.down = key;
		cw.changed = cw.edge;
		if(!cw.down && length <= 1500)	//更长的是载波
		{
			cw.best = cw.peak;
			if(cw.best >= cw.noise * CW_OPEN)	//噪声不参与计算速度
				AddMark(length);
			if(cw.code < 64)
				cw.code = cw.code * 2 + (length > cw.limit);
			cw.pending = true;
			cw.spaced = false;
		}
	}
	if(cw.down || key)
		return 0;
	
	uint32_t space = (time - cw.changed) / 1000;
	if(cw.pending && space > cw.limit)	//字之间为3个点
	{
		char c = (cw.code < 64) ? Morse[cw.code] : '*';
		cw.code = 1;
		cw.pending = false;
		if(c == '*')
		{
			cw.good = 0;
			return 0;
		}
		if(cw.best < cw.noise * CW_OPEN)
			return 0;
		if(time - cw.charAt > CW_RECENT)
			cw.good = 0;
		cw.charAt = time;
		if(cw.good < 255)
			cw.good++;
		return c;
	}
	if(!cw.spaced && !cw.pending && space > cw.limit * 5UL / 2)	//词之间为7个点
	{
		cw.spaced = true;
		return ' ';
	}
	return 0;
}

/****************************RTTY****************************/

/*
	ITA2编码，5位，1.5个停止位。滤波器停在两个音的中间，再分别测量两个音的强度，较强的就是正在
	发的音。mark是频率较高的一个，也就是显示的频率
*/
const RttyMode RttyModes[RTTY_MODE_NUM] =
{
	{ 22000, 170, 45, "45/170" },	//业余电台
	{ 20000, 450, 50, "50/450" },	//气象
	{ 13333, 170, 75, "75/170" },
};

static const char Letters[32] =
{
	0, 'E', '\n', 'A', ' ', 'S', 'I', 'U', '\r', 'D', 'R', 'J', 'N', 'F', 'C', 'K',
	'T', 'Z', 'L', 'W', 'H', 'Y', 'P', 'Q', 'O', 'B', 'G', 0, 'M', 'X', 'V', 0,
};
static const char Figures[32] =
{
	0, '3', '\n', '-', ' ', '\'', '8', '7', '\r', 0, '4', 0, ',', '!', ':', '(',
	'5', '+', ')', '2', '#', '6', '0', '1', '9', '?', '&', 0, '.', '/', '=', 0,
};

static struct
{
	float hz, center;	//当前的频率，以及两个音的中间
	Vector tone[2];		//两个音各自的强度，高的在前
	uint16_t phase[2];
	float strong, weak;	//较强和较弱的音的平均强度
	float quality;		//停止位正确的比例
	bool mark, figures, receiving;
	int8_t bit;		//-1为起始位，0到4为数据，5为停止位
	int16_t sum;
	uint8_t code;
	uint32_t start, charAt;
} rtty;

static void StartRTTY(void)
{
	memset(&rtty, 0, sizeof(rtty));
	rtty.mark = true;
}

static char RttyChar(uint8_t code)
{
	if(code == 31 || code == 27)
	{
		rtty.figures = (code == 27);
		return 0;
	}
	char c = rtty.figures ? Figures[code] : Letters[code];
	if(code == 4)		//空格之后回到字母
		rtty.figures = false;
	return (c == '\n' || c == '\r') ? ' ' : c;
}

#define RTTY_OPEN	2.0f	//较强的音达到另一个的多少倍才算有信号
#define RTTY_OFFSET	70	//最多跟随多少Hz的频偏

static char FeedRTTY(uint32_t time, float read, uint16_t angle, float hz, uint32_t gap)
{
	const RttyMode *mode = &RttyModes[config.rttyMode];
	const uint32_t bitTime = mode->bitTime;
	char c = 0;
	
	//把两个音分别移到0频率再平滑，时间常数约为位长的四分之一
	float rate = gap * 4.0f / (bitTime + gap * 4.0f);
	float half = mode->shift / 2;
	rtty.phase[0] += Turned(rtty.center + half, gap);
	rtty.phase[1] += Turned(rtty.center - half, gap);
	Smooth(&rtty.tone[0], Polar(read, angle - rtty.phase[0]), rate);
	Smooth(&rtty.tone[1], Polar(read, angle - rtty.phase[1]), rate);
	float high = Length(rtty.tone[0]), low = Length(rtty.tone[1]);
	bool isHigh = high > low;
	bool mark = (isHigh != config.reverse);
	rtty.strong += ((isHigh ? high : low) - rtty.strong) * 0.01f;
	rtty.weak += ((isHigh ? low : high) - rtty.weak) * 0.01f;
	bool present = rtty.strong > rtty.weak * RTTY_OPEN;
	
	//由相位的转动得到实际的频率，修正两个音的中间。相隔太久时，相位可能转过半周以上，不可信
	if(gap * mode->shift < 900000)
		rtty.hz += (hz - rtty.hz) * (bitTime < 15000 ? 0.7f : 0.4f);
	if(present)
	{
		float error = rtty.hz - (isHigh ? half : -half) - rtty.center;
		if(error < mode->shift / 3 && error > -(mode->shift / 3))	//换音的途中不算
			rtty.center += error * 0.005f;
		rtty.center = (rtty.center > RTTY_OFFSET) ? RTTY_OFFSET : (rtty.center < -RTTY_OFFSET) ? -RTTY_OFFSET : rtty.center;
	}
	
	if(!rtty.receiving)
	{
		if(present && rtty.mark && !mark)	//起始位的边沿
		{
			rtty.receiving = true;
			rtty.start = time - gap / 2;
			rtty.bit = -1;
			rtty.sum = 0;
			rtty.code = 0;
		}
	}
	else
	{
		//每位只取中间的一半
		int32_t into = (int32_t)(time - rtty.start) - (rtty.bit + 1) * (int32_t)bitTime;
		if(into >= (int32_t)bitTime / 4 && into <= (int32_t)bitTime * 3 / 4)
			rtty.sum += mark ? 1 : -1;
		else if(into > (int32_t)bitTime * 3 / 4)
		{
			bool value = rtty.sum > 0;
			if(rtty.bit == -1 && value)	//不是起始位
				rtty.receiving = false;
			else if(rtty.bit >= 0 && rtty.bit < 5)
				rtty.code |= value << rtty.bit;
			else if(rtty.bit == 5)
			{
				rtty.quality += ((value ? 1.0f : 0.0f) - rtty.quality) * 0.2f;
				if(value)	//没有停止位的是噪声
				{
					c = RttyChar(rtty.code);
					rtty.charAt = time;
				}
				rtty.receiving = false;
			}
			rtty.bit++;
			rtty.sum = 0;
		}
	}
	rtty.mark = mark;
	return c;
}

/****************************PSK31****************************/

/*
	每秒31.25个符号，相位不变为1，翻转为0，字之间有两个0。相位翻转时强度先降到0再回升，所以强度按
	符号的周期变化，最低处就是符号的边界。每个符号按正弦的形状加权累加，累加时去掉频偏。频偏先由
	平方后的相位粗略得到，平方之后翻转不再影响相位；解码正常后再由每个符号剩余的角度细调
*/
#define PSK_SYMBOL	32000	//us
#define PSK_OPEN	0.55f	//相位变化接近0或180度的程度，只有噪声时约为0

static const uint16_t Varicode[95] =	//空格到~，包括开头的1
{
	1, 511, 351, 501, 475, 725, 699, 383, 251, 247, 367, 479, 117, 53, 87, 431, 183, 189, 237, 255, 375, 347, 363, 429,
	427, 439, 245, 445, 493, 85, 471, 687, 701, 125, 235, 173, 181, 119, 219, 253, 341, 127, 509, 381, 215, 187, 221,
	171, 213, 477, 175, 111, 109, 343, 437, 349, 373, 379, 685, 503, 495, 507, 703, 365, 735, 11, 95, 47, 45, 3, 61, 91,
	43, 13, 491, 191, 27, 59, 15, 7, 63, 447, 21, 23, 5, 55, 123, 107, 223, 93, 469, 695, 443, 693, 727,
};

static struct
{
	float hz;			//频偏
	float quality;			//每次的相位变化都是0或180度时为1，任意角度时为0
	Vector clock;			//强度随符号周期的变化
	Vector turn;			//平方后每2ms转过的角度，按强度加权
	Vector sum, last;		//这个符号和上一个符号的累加
	uint32_t origin, start, lastStart, charAt;
	uint16_t into;			//上次的位置，用来发现新的符号
	bool valid;
	uint16_t bits;
} psk;

static void StartPSK(uint32_t time)
{
	memset(&psk, 0, sizeof(psk));
	psk.origin = time;
}

static char PskChar(uint16_t code)
{
	if(psk.quality < PSK_OPEN)
		return 0;
	if(code == 29 || code == 31)	//换行和回车
		return ' ';
	for(uint8_t i = 0; i < 95; i++)
	{
		if(Varicode[i] == code)
			return ' ' + i;
	}
	return 0;
}

//一个符号结束，与上一个符号比较
static char PskSymbol(uint32_t time)
{
	char c = 0;
	bool before = psk.valid;
	uint32_t apart = psk.start - psk.lastStart;
	psk.valid = (psk.sum.re != 0 || psk.sum.im != 0);
	if(!before || apart > PSK_SYMBOL * 3 / 2 || apart < PSK_SYMBOL / 2)	//上一个符号没有收到
		return 0;
	Vector turn = Polar(1, Turned(-psk.hz, apart));
	float re = psk.sum.re * psk.last.re + psk.sum.im * psk.last.im;
	float im = psk.sum.im * psk.last.re - psk.sum.re * psk.last.im;
	float dr = re * turn.re - im * turn.im, di = re * turn.im + im * turn.re;
	float size = dr * dr + di * di;
	if(size > 0)	//变化角度两倍的余弦
	{
		psk.quality += ((dr * dr - di * di) / size - psk.quality) * 0.08f;
		if(psk.quality > PSK_OPEN)	//剩余的角度换算为Hz，慢慢修正
			psk.hz += dr * di / size * (1 / (6.2831853f * 0.032f)) * 0.06f;
	}
	psk.bits = (psk.bits << 1) | (dr > 0);
	if((psk.bits & 3) == 0)
	{
		if((psk.bits >> 2) != 0)
		{
			c = PskChar(psk.bits >> 2);
			if(c != 0)
				psk.charAt = time;
		}
		psk.bits = 0;
	}
	else if(psk.bits > 0x3FFF)	//比任何一个字都长
		psk.bits &= 1;
	return c;
}

static char FeedPSK(uint32_t time, float read, uint16_t angle, int16_t turned, uint32_t gap)
{
	char c = 0;
	float power = read * read;
	uint32_t since = time - psk.origin;
	if(since >= PSK_SYMBOL * 1024UL)	//保持数值较小，time回绕时也不受影响
	{
		psk.origin += PSK_SYMBOL * 1024UL;
		since -= PSK_SYMBOL * 1024UL;
	}
	uint16_t position = (uint16_t)((since % PSK_SYMBOL) * 65536 / PSK_SYMBOL);	//一个符号为65536
	
	Smooth(&psk.clock, Polar(power, position), 0.005f);
	if(gap < 4000)
	{
		int32_t twice = (int16_t)(turned * 2) * 2000L / (int32_t)gap;
		Smooth(&psk.turn, Polar(power * power, (uint16_t)twice), 0.005f);
	}
	
	uint16_t into = position - (uint16_t)(Direction(psk.clock) + 32768);	//从强度最低处开始
	if(into < 16384 && psk.into >= 49152)
	{
		c = PskSymbol(time);
		psk.last = psk.sum;
		psk.lastStart = psk.start;
		psk.start = time;
		psk.sum = (Vector){ 0, 0 };
		if(psk.quality < PSK_OPEN)
			psk.hz = (int16_t)Direction(psk.turn) * (0.5f * HZ_PER_TURN / 2000);
	}
	psk.into = into;
	Vector now = Polar(read * Sin(into >> 1), angle - Turned(psk.hz, time - psk.start));
	psk.sum.re += now.re;
	psk.sum.im += now.im;
	return c;
}

/****************************************************************/

void Decoder_Start(const DecoderConfig *c)
{
	config = *c;
	started = false;
	StartCW();
	StartRTTY();
	StartPSK(0);
}

char Decoder_Feed(uint32_t time, int16_t i, int16_t q)
{
	uint16_t angle = Decoder_Angle(i, q);
	float read = Decoder_Magnitude(i, q);
	if(!started)
	{
		started = true;
		lastTime = time;
		lastAngle = angle;
		cw.changed = cw.edge = time;
		StartPSK(time);
		return 0;
	}
	uint32_t gap = time - lastTime;
	int16_t turned = (int16_t)(angle - lastAngle);
	if(config.mirrored)
		turned = -turned;
	lastTime = time;
	lastAngle = angle;
	if(gap == 0)
		return 0;
	float hz = turned * HZ_PER_TURN / gap;
	uint16_t tone = config.mirrored ? (uint16_t)-angle : angle;
	switch(config.kind)
	{
		case DECODER_RTTY:	return FeedRTTY(time, read, tone, hz, gap);
		case DECODER_PSK:	return FeedPSK(time, read, tone, turned, gap);
		default:		return FeedCW(time, read, tone, turned, gap);
	}
}

DecoderStatus Decoder_Status(void)
{
	DecoderStatus st = {0};
	bool recent;
	switch(config.kind)
	{
		case DECODER_RTTY:
			recent = rtty.charAt != 0 && lastTime - rtty.charAt < 3000000;
			st.locked = recent && rtty.quality > 0.7f;
			st.offset = Round(rtty.center);
			st.snr = Decibel(rtty.strong, rtty.weak);
			break;
		case DECODER_PSK:
			recent = psk.charAt != 0 && lastTime - psk.charAt < 5000000;
			st.locked = recent && psk.quality > PSK_OPEN;
			st.offset = Round(psk.hz);
			if(psk.quality < 0.999f)
				st.snr = Decibel(sqrtf(2 / (1 - psk.quality)), 1);
			else
				st.snr = 33;
			break;
		default:
			recent = cw.markCount >= 4 && cw.good >= 2 && lastTime - cw.charAt < CW_RECENT;
			st.locked = recent && cw.good >= 4;
			st.offset = Round(cw.offset);
			st.snr = Decibel(cw.best, cw.noise);
			if(recent)
				st.speed = (2400 + cw.limit / 2) / cw.limit;
			break;
	}
	st.offsetValid = recent;
	if(!recent)
		st.snr = 0;
	return st;
}
