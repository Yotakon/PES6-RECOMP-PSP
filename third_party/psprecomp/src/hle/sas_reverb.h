/* PSP SAS reverb (the SPU reverb with the PSP's presets), as the hardware does it: the send is
 * taken every other frame, and the 22 kHz result is returned on even frames at twice the level.
 *
 * Ported from PPSSPP, Core/HW/SasReverb.cpp, Copyright (c) 2015- PPSSPP Project.
 * This file is free software under the GNU GPL version 2.0 or later (not the toolkit's MIT). */
#define REVERB_BUFSIZE 0x20000
#define REVERB_TYPES   9

typedef struct {
    int32_t size;
    int16_t dAPF1, dAPF2, vIIR, vCOMB1, vCOMB2, vCOMB3, vCOMB4, vWALL, vAPF1, vAPF2, mLSAME, mRSAME, mLCOMB1, mRCOMB1, mLCOMB2, mRCOMB2, dLSAME, dRSAME, mLDIFF, mRDIFF, mLCOMB3, mRCOMB3, mLCOMB4, mRCOMB4, dLDIFF, dRDIFF, mLAPF1, mRAPF1, mLAPF2, mRAPF2;
} reverb_preset;

static const reverb_preset REVERB_PRESETS[9] = {
	{
				0x26C0,
		0x007D,0x005B,0x6D80,0x54B8,(int16_t)0xBED0,0x0000,0x0000,(int16_t)0xBA80,
		0x5800,0x5300,0x04D6,0x0333,0x03F0,0x0227,0x0374,0x01EF,
		0x0336,0x01B7,0x0335,0x01B6,0x0334,0x01B5,0x0334,0x01B5,
		0x0334,0x01B5,0x01B4,0x0136,0x00B8,0x005C, 
	},
	{
				0x1F40,
		0x0033,0x0025,0x70F0,0x4FA8,(int16_t)0xBCE0,0x4410,(int16_t)0xC0F0,(int16_t)0x9C00,
		0x5280,0x4EC0,0x03E4,0x031B,0x03A4,0x02AF,0x0372,0x0266,
		0x031C,0x025D,0x025C,0x018E,0x022F,0x0135,0x01D2,0x00B7,
		0x018F,0x00B5,0x00B4,0x0080,0x004C,0x0026, 
	},
	{
				0x4840,
		0x00B1,0x007F,0x70F0,0x4FA8,(int16_t)0xBCE0,0x4510,(int16_t)0xBEF0,(int16_t)0xB4C0,
		0x5280,0x4EC0,0x0904,0x076B,0x0824,0x065F,0x07A2,0x0616,
		0x076C,0x05ED,0x05EC,0x042E,0x050F,0x0305,0x0462,0x02B7,
		0x042F,0x0265,0x0264,0x01B2,0x0100,0x0080, 
	},
	{
				0x6FE0,
		0x00E3,0x00A9,0x6F60,0x4FA8,(int16_t)0xBCE0,0x4510,(int16_t)0xBEF0,(int16_t)0xA680,
		0x5680,0x52C0,0x0DFB,0x0B58,0x0D09,0x0A3C,0x0BD9,0x0973,
		0x0B59,0x08DA,0x08D9,0x05E9,0x07EC,0x04B0,0x06EF,0x03D2,
		0x05EA,0x031D,0x031C,0x0238,0x0154,0x00AA, 
	},
	{
				0xADE0,
		0x01A5,0x0139,0x6000,0x5000,0x4C00,(int16_t)0xB800,(int16_t)0xBC00,(int16_t)0xC000,
		0x6000,0x5C00,0x15BA,0x11BB,0x14C2,0x10BD,0x11BC,0x0DC1,
		0x11C0,0x0DC3,0x0DC0,0x09C1,0x0BC4,0x07C1,0x0A00,0x06CD,
		0x09C2,0x05C1,0x05C0,0x041A,0x0274,0x013A, 
	},
	{
				0xF6C0,
		0x033D,0x0231,0x7E00,0x5000,(int16_t)0xB400,(int16_t)0xB000,0x4C00,(int16_t)0xB000,
		0x6000,0x5400,0x1ED6,0x1A31,0x1D14,0x183B,0x1BC2,0x16B2,
		0x1A32,0x15EF,0x15EE,0x1055,0x1334,0x0F2D,0x11F6,0x0C5D,
		0x1056,0x0AE1,0x0AE0,0x07A2,0x0464,0x0232, 
	},
	{
				0x18040,
		0x0003,0x0003,0x7FFF,0x7FFF,0x0000,0x0000,0x0000,(int16_t)0x8100,
		0x0000,0x0000,0x1FFD,0x0FFD,0x1009,0x0009,0x0000,0x0000,
		0x1009,0x0009,0x1FFF,0x1FFF,0x1FFE,0x1FFE,0x1FFE,0x1FFE,
		0x1FFE,0x1FFE,0x1008,0x1004,0x0008,0x0004, 
	},
	{
				0x18040,
		0x0003,0x0003,0x7FFF,0x7FFF,0x0000,0x0000,0x0000,0x0000,
		0x0000,0x0000,0x1FFD,0x0FFD,0x1009,0x0009,0x0000,0x0000,
		0x1009,0x0009,0x1FFF,0x1FFF,0x1FFE,0x1FFE,0x1FFE,0x1FFE,
		0x1FFE,0x1FFE,0x1008,0x1004,0x0008,0x0004, 
	},
	{
				0x3C00,
		0x0017,0x0013,0x70F0,0x4FA8,(int16_t)0xBCE0,0x4510,(int16_t)0xBEF0,(int16_t)0x8500,
		0x5F80,0x54C0,0x0371,0x02AF,0x02E5,0x01DF,0x02B0,0x01D7,
		0x0358,0x026A,0x01D6,0x011E,0x012D,0x00B1,0x011F,0x0059,
		0x01A0,0x00E3,0x0058,0x0040,0x0028,0x0014, 
	},
};

static int16_t g_rv_buf[REVERB_BUFSIZE];
static reverb_preset g_rv;                    /* the preset in effect (Echo/Delay are computed) */
static int g_rv_type = -1, g_rv_pos, g_rv_delay, g_rv_feedback;

static void rv_params(void) {
    if (g_rv_type < 0) return;
    g_rv = REVERB_PRESETS[g_rv_type];
    if (g_rv_type != 6 && g_rv_type != 7) return;
    const int d16 = (g_rv_delay + 1) * 16;
    g_rv.mLSAME = (int16_t)(d16 * 2 - g_rv.dAPF1);
    g_rv.mRSAME = (int16_t)(d16 - g_rv.dAPF2);
    g_rv.mLCOMB1 = (int16_t)(g_rv.mRCOMB1 + d16);
    g_rv.dLSAME = (int16_t)(g_rv.dRSAME + d16);
    g_rv.mLAPF1 = (int16_t)(g_rv.mLAPF2 + d16);
    g_rv.mRAPF1 = (int16_t)(d16 + (g_rv.mLAPF2 >> 1));
    g_rv.vWALL = (int16_t)(-(g_rv_feedback << 8));
}

static void rv_type(int type) {
    if (type == g_rv_type) return;
    g_rv_type = type;
    g_rv_pos = type >= 0 ? REVERB_BUFSIZE - REVERB_PRESETS[type].size : 0;
    memset(g_rv_buf, 0, sizeof g_rv_buf);
    rv_params();
}

/* The delay line: the last `size` samples of the buffer, circular. */
static inline int16_t *rv_at(const reverb_preset *d, int index) {
    int a = g_rv_pos + index;
    if (a >= REVERB_BUFSIZE) a -= d->size;
    if (a < REVERB_BUFSIZE - d->size) a += d->size;
    return &g_rv_buf[a];
}

/* `frames` 22 kHz stereo frames in, frames * 2 44.1 kHz frames out. */
static void rv_process(int16_t *output, const int16_t *input, uint32_t frames, int volLeft, int volRight) {
    const reverb_preset *d = &g_rv;
    for (uint32_t i = 0; i < frames; i++) {
		int16_t LeftInput = input[i * 2] >> 2;
		int16_t RightInput = input[i * 2 + 1] >> 2;

		int16_t Lin = LeftInput;
		int16_t Rin = RightInput;
		*rv_at(d, d->mLSAME) = (int16_t)clamp16_64(Lin + (*rv_at(d, d->dLSAME) * d->vWALL >> 15) - (*rv_at(d, d->mLSAME - 1)*d->vIIR >> 15) + *rv_at(d, d->mLSAME - 1));
		*rv_at(d, d->mRSAME) = (int16_t)clamp16_64(Rin + (*rv_at(d, d->dRSAME) * d->vWALL >> 15) - (*rv_at(d, d->mRSAME - 1)*d->vIIR >> 15) + *rv_at(d, d->mRSAME - 1));
		*rv_at(d, d->mLDIFF) = (int16_t)clamp16_64(Lin + (*rv_at(d, d->dRDIFF) * d->vWALL >> 15) - (*rv_at(d, d->mLDIFF - 1)*d->vIIR >> 15) + *rv_at(d, d->mLDIFF - 1));
		*rv_at(d, d->mRDIFF) = (int16_t)clamp16_64(Rin + (*rv_at(d, d->dLDIFF) * d->vWALL >> 15) - (*rv_at(d, d->mRDIFF - 1)*d->vIIR >> 15) + *rv_at(d, d->mRDIFF - 1));
		int32_t Lout = (int32_t)(((int64_t)d->vCOMB1**rv_at(d, d->mLCOMB1) + (int64_t)d->vCOMB2**rv_at(d, d->mLCOMB2) + (int64_t)d->vCOMB3**rv_at(d, d->mLCOMB3) + (int64_t)d->vCOMB4**rv_at(d, d->mLCOMB4)) >> 15);
		int32_t Rout = (int32_t)(((int64_t)d->vCOMB1**rv_at(d, d->mRCOMB1) + (int64_t)d->vCOMB2**rv_at(d, d->mRCOMB2) + (int64_t)d->vCOMB3**rv_at(d, d->mRCOMB3) + (int64_t)d->vCOMB4**rv_at(d, d->mRCOMB4)) >> 15);
		*rv_at(d, d->mLAPF1) = (int16_t)clamp16_64(Lout - (d->vAPF1**rv_at(d, (d->mLAPF1 - d->dAPF1)) >> 15));
		Lout = *rv_at(d, (d->mLAPF1 - d->dAPF1)) + (*rv_at(d, d->mLAPF1) * d->vAPF1 >> 15);
		*rv_at(d, d->mRAPF1) = (int16_t)clamp16_64(Rout - (d->vAPF1**rv_at(d, (d->mRAPF1 - d->dAPF1)) >> 15));
		Rout = *rv_at(d, (d->mRAPF1 - d->dAPF1)) + (*rv_at(d, d->mRAPF1) * d->vAPF1 >> 15);
		*rv_at(d, d->mLAPF2) = (int16_t)clamp16_64(Lout - (d->vAPF2**rv_at(d, (d->mLAPF2 - d->dAPF2)) >> 15));
		Lout = *rv_at(d, (d->mLAPF2 - d->dAPF2)) + (*rv_at(d, d->mLAPF2) * d->vAPF2 >> 15);
		*rv_at(d, d->mRAPF2) = (int16_t)clamp16_64(Rout - (d->vAPF2**rv_at(d, (d->mRAPF2 - d->dAPF2)) >> 15));
		Rout = *rv_at(d, (d->mRAPF2 - d->dAPF2)) + (*rv_at(d, d->mRAPF2) * d->vAPF2 >> 15);
        output[i * 4 + 0] = (int16_t)clamp16_64(((int64_t)Lout * volLeft) >> 14);
        output[i * 4 + 1] = (int16_t)clamp16_64(((int64_t)Rout * volRight) >> 14);
        output[i * 4 + 2] = 0;
        output[i * 4 + 3] = 0;
        if (++g_rv_pos >= REVERB_BUFSIZE) g_rv_pos -= d->size;
    }
}
