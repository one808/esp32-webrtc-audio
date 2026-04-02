/*
 * WebRTC AGC - Automatic Gain Control (Fixed-Point)
 * Simplified implementation for ESP32
 *
 * Uses level-based gain adjustment with smooth transitions
 */

#include "webrtc_agc.h"
#include <string.h>

/* ---- Constants ---- */
#define AGC_ANALYSIS_LEN     160
#define AGC_NUM_SUBFRAMES    8
#define AGC_SUBFRAME_LEN     (AGC_ANALYSIS_LEN / AGC_NUM_SUBFRAMES)
#define AGC_MAX_LEVEL        32767
#define AGC_ATTACK_MS        5
#define AGC_RELEASE_MS       200
#define AGC_SMOOTHING        100   /* Smoothing factor */

/* Gain table (index = level in dB, value = linear gain in Q10) */
/* Maps dB values 0 to 30 to linear gains */
static const WebRtc_Word32 kGainTableQ10[31] = {
    1024,   /* 0 dB  */
    1153,   /* 1 dB  */
    1299,   /* 2 dB  */
    1463,   /* 3 dB  */
    1647,   /* 4 dB  */
    1854,   /* 5 dB  */
    2089,   /* 6 dB  */
    2353,   /* 7 dB  */
    2651,   /* 8 dB  */
    2986,   /* 9 dB  */
    3363,   /* 10 dB */
    3787,   /* 11 dB */
    4265,   /* 12 dB */
    4803,   /* 13 dB */
    5409,   /* 14 dB */
    6091,   /* 15 dB */
    6860,   /* 16 dB */
    7727,   /* 17 dB */
    8704,   /* 18 dB */
    9807,   /* 19 dB */
    11052,  /* 20 dB */
    12457,  /* 21 dB */
    14039,  /* 22 dB */
    15821,  /* 23 dB */
    17826,  /* 24 dB */
    20083,  /* 25 dB */
    22623,  /* 26 dB */
    25483,  /* 27 dB */
    28703,  /* 28 dB */
    32331,  /* 29 dB */
    36421   /* 30 dB */
};

/* ---- AGC Instance ---- */
struct WebRtcAgcInst {
    int init_flag;
    int mode;
    int sample_rate;

    /* Gain state */
    WebRtc_Word32 current_gain;       /* Current gain in Q10 */
    WebRtc_Word32 target_gain;        /* Target gain in Q10 */
    WebRtc_Word32 max_gain;           /* Maximum allowed gain (Q10) */
    WebRtc_Word32 min_gain;           /* Minimum allowed gain (Q10) */

    /* Level estimation */
    WebRtc_Word32 signal_level;       /* Current signal level (RMS) */
    WebRtc_Word32 peak_level;         /* Peak level */
    WebRtc_Word32 noise_floor;        /* Estimated noise floor */
    WebRtc_Word32 target_level;       /* Target output level */

    /* Mic level */
    int mic_level;                    /* Current mic level (0-255) */
    int min_mic_level;
    int max_mic_level;
    int add_mic_level;                /* Additional mic level recommendation */

    /* Statistics */
    WebRtc_Word32 subframe_levels[AGC_NUM_SUBFRAMES]; /* Per-subframe levels */
    int saturation_counter;           /* Frames with clipping */

    /* History for level smoothing */
    WebRtc_Word32 level_history[8];
    int level_history_pos;
};

/* ---- Helper functions ---- */

/* Compute RMS of a sub-frame */
static WebRtc_Word32 ComputeRms(const WebRtc_Word16* data, int length) {
    WebRtc_Word64 sum_sq = 0;
    for (int i = 0; i < length; i++) {
        sum_sq += (WebRtc_Word64)data[i] * (WebRtc_Word64)data[i];
    }
    if (sum_sq <= 0) return 0;
    /* Integer square root */
    WebRtc_Word32 val = (WebRtc_Word32)(sum_sq / length);
    WebRtc_Word32 sqrt_val = 0;
    WebRtc_Word32 bit = 1 << 30;
    while (bit > val) bit >>= 2;
    while (bit != 0) {
        if (val >= sqrt_val + bit) {
            val -= sqrt_val + bit;
            sqrt_val = (sqrt_val >> 1) + bit;
        } else {
            sqrt_val >>= 1;
        }
        bit >>= 2;
    }
    return sqrt_val;
}

/* Convert level to dB */
static int LevelToDb(WebRtc_Word32 level) {
    if (level <= 1) return -90;
    /* 20 * log10(level / 32768) */
    int db = 0;
    WebRtc_Word32 val = level;
    while (val < 16384 && db > -90) { val <<= 1; db -= 6; }
    while (val >= 65536 && db < 30) { val >>= 1; db += 6; }
    /* Fine adjustment */
    db += (val - 32768) * 6 / 32768;
    return db;
}

/* Convert dB to gain index (clamped) */
static int DbToGainIndex(int db) {
    if (db < 0) db = 0;
    if (db > 30) db = 30;
    return db;
}

/* ---- Public API ---- */

WebRtcAgcInst* WebRtcAgc_Create(void) {
    WebRtcAgcInst* self = (WebRtcAgcInst*)malloc(sizeof(WebRtcAgcInst));
    if (self) {
        memset(self, 0, sizeof(WebRtcAgcInst));
    }
    return self;
}

void WebRtcAgc_Free(WebRtcAgcInst* inst) {
    if (inst) {
        free(inst);
    }
}

int WebRtcAgc_Init(WebRtcAgcInst* inst,
                   int min_level,
                   int max_level,
                   int mode,
                   int fs) {
    if (!inst) return AGC_NULL_POINTER;
    if (fs != 8000 && fs != 16000) return AGC_BAD_PARAM;

    memset(inst, 0, sizeof(WebRtcAgcInst));

    inst->sample_rate = fs;
    inst->mode = mode;

    /* Set mic level range */
    inst->min_mic_level = (min_level < 0) ? 0 : ((min_level > 255) ? 255 : min_level);
    inst->max_mic_level = (max_level < 0) ? 0 : ((max_level > 255) ? 255 : max_level);
    if (inst->min_mic_level > inst->max_mic_level) {
        int tmp = inst->min_mic_level;
        inst->min_mic_level = inst->max_mic_level;
        inst->max_mic_level = tmp;
    }
    inst->mic_level = (inst->min_mic_level + inst->max_mic_level) / 2;

    /* Initial gain: unity */
    inst->current_gain = 1024;   /* 1.0 in Q10 */
    inst->target_gain = 1024;
    inst->max_gain = kGainTableQ10[AGC_MAX_GAIN_DB];
    inst->min_gain = 64;          /* Minimum gain (about -24dB) */

    /* Target level */
    inst->target_level = 8000;    /* Target RMS level */
    inst->noise_floor = 100;      /* Initial noise floor estimate */

    inst->add_mic_level = 0;
    inst->saturation_counter = 0;

    inst->init_flag = 42;

    return AGC_OK;
}

int WebRtcAgc_Process(WebRtcAgcInst* inst,
                      const WebRtc_Word16* in_near,
                      int num_bands,
                      int samples,
                      WebRtc_Word16* out,
                      const WebRtc_Word16* in_near_low,
                      int* saturationWarning) {
    if (!inst || !in_near || !out || !saturationWarning) {
        return AGC_NULL_POINTER;
    }
    if (inst->init_flag != 42) return AGC_ERROR;

    *saturationWarning = 0;

    /* Use low-pass filtered input for level estimation if provided */
    const WebRtc_Word16* level_input = in_near_low ? in_near_low : in_near;

    /* ---- Compute per-subframe levels ---- */
    int subframe_len = samples / AGC_NUM_SUBFRAMES;
    if (subframe_len < 1) subframe_len = samples;

    for (int sf = 0; sf < AGC_NUM_SUBFRAMES && sf * subframe_len < samples; sf++) {
        int start = sf * subframe_len;
        int len = subframe_len;
        if (start + len > samples) len = samples - start;
        inst->subframe_levels[sf] = ComputeRms(&level_input[start], len);
    }

    /* ---- Compute overall signal level ---- */
    WebRtc_Word32 signal_level = 0;
    for (int sf = 0; sf < AGC_NUM_SUBFRAMES; sf++) {
        signal_level += inst->subframe_levels[sf];
    }
    signal_level /= AGC_NUM_SUBFRAMES;

    /* Smooth signal level */
    inst->signal_level = (inst->signal_level * 7 + signal_level) >> 3;

    /* Update noise floor (track minimum level) */
    if (inst->signal_level < inst->noise_floor || inst->noise_floor == 0) {
        inst->noise_floor = inst->signal_level;
    } else {
        /* Slow adaptation upward */
        inst->noise_floor = inst->noise_floor + 1;
    }

    /* ---- Compute target gain ---- */
    WebRtc_Word32 effective_level = inst->signal_level;
    if (effective_level < inst->noise_floor * 2) {
        effective_level = inst->noise_floor * 2; /* Don't amplify noise */
    }

    if (effective_level > 0) {
        /* Compute gain to reach target level */
        WebRtc_Word32 gain = (inst->target_level << 10) / effective_level;

        /* Clamp gain */
        if (gain > inst->max_gain) gain = inst->max_gain;
        if (gain < inst->min_gain) gain = inst->min_gain;

        inst->target_gain = gain;
    }

    /* ---- Smooth gain transition ---- */
    WebRtc_Word32 gain_diff = inst->target_gain - inst->current_gain;
    if (gain_diff > 0) {
        /* Attack: faster gain increase */
        WebRtc_Word32 step = gain_diff >> 3;  /* ~12% per frame */
        if (step < 1) step = 1;
        inst->current_gain += step;
    } else {
        /* Release: slower gain decrease */
        WebRtc_Word32 step = (-gain_diff) >> 5;  /* ~3% per frame */
        if (step < 1) step = 1;
        inst->current_gain -= step;
    }

    /* ---- Apply gain to output ---- */
    int clipped = 0;
    for (int i = 0; i < samples; i++) {
        WebRtc_Word32 sample = (WebRtc_Word32)in_near[i];
        WebRtc_Word32 amplified = (sample * inst->current_gain) >> 10;

        /* Check for clipping */
        if (amplified > 32767) {
            amplified = 32767;
            clipped = 1;
        } else if (amplified < -32768) {
            amplified = -32768;
            clipped = 1;
        }
        out[i] = (WebRtc_Word16)amplified;
    }

    /* ---- Saturation handling ---- */
    if (clipped) {
        inst->saturation_counter++;
        *saturationWarning = 1;
        /* Reduce gain on saturation */
        inst->target_gain = (inst->target_gain * 900) >> 10;  /* ~90% */
        if (inst->current_gain > inst->target_gain) {
            inst->current_gain = inst->target_gain;
        }
    } else {
        if (inst->saturation_counter > 0) {
            inst->saturation_counter--;
        }
    }

    /* ---- Update mic level recommendation ---- */
    if (inst->mode == AGC_MODE_ADAPTIVE) {
        int current_db = LevelToDb(inst->signal_level);
        int target_db = LevelToDb(inst->target_level);
        int gain_db = target_db - current_db;

        if (gain_db > 5 && inst->mic_level < inst->max_mic_level) {
            inst->add_mic_level = 1;
        } else if (gain_db < -5 && inst->mic_level > inst->min_mic_level) {
            inst->add_mic_level = -1;
        } else {
            inst->add_mic_level = 0;
        }
    }

    return AGC_OK;
}

int WebRtcAgc_SetMicLevel(WebRtcAgcInst* inst, int level) {
    if (!inst) return AGC_NULL_POINTER;
    if (inst->init_flag != 42) return AGC_ERROR;
    inst->mic_level = (level < 0) ? 0 : ((level > 255) ? 255 : level);
    return AGC_OK;
}

int WebRtcAgc_GetMicLevel(WebRtcAgcInst* inst) {
    if (!inst) return -1;
    return inst->mic_level;
}

int WebRtcAgc_GetAddMicLevel(WebRtcAgcInst* inst) {
    if (!inst) return 0;
    return inst->add_mic_level;
}
