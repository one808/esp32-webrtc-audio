/*
 * WebRTC NS - Noise Suppression (Fixed-Point)
 * Simplified implementation for ESP32
 *
 * Uses frequency-domain Wiener filter with adaptive noise estimation
 */

#include "webrtc_ns.h"
#include <string.h>

/* ---- Constants ---- */
#define NS_BLOCK_LEN1        (NS_BLOCK_LEN + 1)
#define NS_WINDOW_LEN        NS_BLOCK_LEN
#define NS_HIST_SIZE         50    /* History length for noise estimation */
#define NS_PI                3.14159265358979f

/* Suppression factors per level (in Q14, 16384 = unity) */
static const WebRtc_Word16 kSuppressionGain[4] = {
    14746,  /* Level 0: ~6dB  (0.9 in Q14 ≈ -0.9dB) */
    11469,  /* Level 1: ~12dB (0.7 in Q14) */
    8192,   /* Level 2: ~18dB (0.5 in Q14) */
    6554    /* Level 3: ~21dB (0.4 in Q14) */
};

/* Noise floor adaptation rate (Q15) */
#define NOISE_ADAPT_FAST     655    /* ~2% per frame */
#define NOISE_ADAPT_SLOW     66     /* ~0.2% per frame */

/* ---- NS Instance ---- */
struct WebRtcNsInst {
    int init_flag;
    int sample_rate;
    int policy;                    /* Suppression level */

    /* Spectrum analysis */
    WebRtc_Word16 analyze_buf[NS_BLOCK_LEN];
    WebRtc_Word16 synth_buf[NS_BLOCK_LEN];

    /* Window function (Q14) */
    WebRtc_Word16 window[NS_WINDOW_LEN];

    /* Current frame spectrum */
    WebRtc_Word32 magn[NS_BLOCK_LEN1];     /* Magnitude spectrum */
    WebRtc_Word32 noise[NS_BLOCK_LEN1];    /* Noise estimate per bin */
    WebRtc_Word32 prev_magn[NS_BLOCK_LEN1]; /* Previous magnitude */

    /* Noise estimation history */
    WebRtc_Word32 noise_hist[NS_HIST_SIZE][NS_BLOCK_LEN1];
    int noise_hist_pos;
    int noise_hist_count;

    /* Wiener filter state */
    WebRtc_Word32 filter[NS_BLOCK_LEN1];   /* Wiener filter gains (Q14) */

    /* Band noise estimates */
    WebRtc_Word32 band_noise[NS_NUM_BANDS];

    /* Overlap-add buffer */
    WebRtc_Word16 overlap[NS_BLOCK_LEN / 2];

    /* Frame counter */
    int frame_count;

    /* Speech probability estimate (Q14) */
    WebRtc_Word32 speech_prob;
};

/* ---- Helper: Simple real FFT for 128-point blocks ---- */
static void BitRev128(WebRtc_Word16* re, WebRtc_Word16* im) {
    int j = 0;
    for (int i = 0; i < NS_BLOCK_LEN - 1; i++) {
        if (i < j) {
            WebRtc_Word16 tmp;
            tmp = re[i]; re[i] = re[j]; re[j] = tmp;
            tmp = im[i]; im[i] = im[j]; im[j] = tmp;
        }
        int k = NS_BLOCK_LEN >> 1;
        while (k <= j) {
            j -= k;
            k >>= 1;
        }
        j += k;
    }
}

static void Fft128(WebRtc_Word16* re, WebRtc_Word16* im) {
    BitRev128(re, im);

    for (int len = 2; len <= NS_BLOCK_LEN; len <<= 1) {
        int half = len >> 1;
        /* Pre-computed twiddle step: 2*pi/len in Q15 approximation */
        WebRtc_Word32 w_step_re = 32767 - ((32767 * 2 * 1029) / (len * len));
        WebRtc_Word32 w_step_im = -(32767 * 6283) / (len * 10000);

        for (int i = 0; i < NS_BLOCK_LEN; i += len) {
            WebRtc_Word32 wr = 32767;
            WebRtc_Word32 wi = 0;
            for (int j = 0; j < half; j++) {
                int p = i + j;
                int q = p + half;

                WebRtc_Word32 tre = (wr * re[q] - wi * im[q]) >> 15;
                WebRtc_Word32 tim = (wr * im[q] + wi * re[q]) >> 15;

                re[q] = (WebRtc_Word16)(re[p] - tre);
                im[q] = (WebRtc_Word16)(im[p] - tim);
                re[p] = (WebRtc_Word16)(re[p] + tre);
                im[p] = (WebRtc_Word16)(im[p] + tim);

                /* Update twiddle */
                WebRtc_Word32 new_wr = (wr * w_step_re - wi * w_step_im) >> 15;
                WebRtc_Word32 new_wi = (wr * w_step_im + wi * w_step_re) >> 15;
                wr = new_wr;
                wi = new_wi;
            }
        }
    }
}

static void Ifft128(WebRtc_Word16* re, WebRtc_Word16* im) {
    for (int i = 0; i < NS_BLOCK_LEN; i++) {
        im[i] = -im[i];
    }
    Fft128(re, im);
    for (int i = 0; i < NS_BLOCK_LEN; i++) {
        im[i] = -im[i];
        re[i] = re[i] / NS_BLOCK_LEN;
        im[i] = im[i] / NS_BLOCK_LEN;
    }
}

/* ---- Init Hann window ---- */
static void InitWindow(WebRtc_Word16* window, int len) {
    /* Hann window: 0.5 * (1 - cos(2*pi*n/len)) in Q14 */
    for (int i = 0; i < len; i++) {
        /* Approximate Hann with parabola: w(n) ≈ 4*n*(len-n)/(len*len) */
        WebRtc_Word32 n = i;
        WebRtc_Word32 w = (4 * n * (len - n) * 16384) / (len * len);
        if (w > 16384) w = 16384;
        if (w < 0) w = 0;
        window[i] = (WebRtc_Word16)w;
    }
}

/* ---- Compute magnitude spectrum ---- */
static void ComputeMagnitude(const WebRtc_Word16* re, const WebRtc_Word16* im,
                              WebRtc_Word32* magn, int len) {
    for (int i = 0; i < len; i++) {
        WebRtc_Word32 r = re[i];
        WebRtc_Word32 j = im[i];
        /* Magnitude approximation: |x| ≈ |re| + |imag| * 0.4 */
        WebRtc_Word32 abs_r = (r < 0) ? -r : r;
        WebRtc_Word32 abs_j = (j < 0) ? -j : j;
        magn[i] = abs_r + ((abs_j * 410) >> 10);
    }
}

/* ---- Update noise estimate ---- */
static void UpdateNoiseEstimate(WebRtcNsInst* inst) {
    if (inst->noise_hist_count < NS_HIST_SIZE) {
        /* Still collecting initial statistics */
        memcpy(inst->noise_hist[inst->noise_hist_pos],
               inst->magn, NS_BLOCK_LEN1 * sizeof(WebRtc_Word32));
        inst->noise_hist_pos = (inst->noise_hist_pos + 1) % NS_HIST_SIZE;
        inst->noise_hist_count++;

        /* During initial collection, use minimum */
        if (inst->noise_hist_count >= 5) {
            for (int bin = 0; bin < NS_BLOCK_LEN1; bin++) {
                WebRtc_Word32 min_val = inst->noise_hist[0][bin];
                for (int h = 1; h < inst->noise_hist_count; h++) {
                    if (inst->noise_hist[h][bin] < min_val) {
                        min_val = inst->noise_hist[h][bin];
                    }
                }
                inst->noise[bin] = min_val;
            }
        }
    } else {
        /* Adaptive noise estimation */
        for (int bin = 0; bin < NS_BLOCK_LEN1; bin++) {
            WebRtc_Word32 mag = inst->magn[bin];
            WebRtc_Word32 noise = inst->noise[bin];

            if (mag < noise * 2) {
                /* Likely noise - adapt quickly */
                inst->noise[bin] = noise + ((mag - noise) * NOISE_ADAPT_FAST >> 15);
            } else {
                /* Likely speech - adapt slowly */
                inst->noise[bin] = noise + ((mag - noise) * NOISE_ADAPT_SLOW >> 15);
            }

            /* Ensure minimum noise floor */
            if (inst->noise[bin] < 1) inst->noise[bin] = 1;
        }

        /* Update history */
        memcpy(inst->noise_hist[inst->noise_hist_pos],
               inst->magn, NS_BLOCK_LEN1 * sizeof(WebRtc_Word32));
        inst->noise_hist_pos = (inst->noise_hist_pos + 1) % NS_HIST_SIZE;
    }
}

/* ---- Compute Wiener filter ---- */
static void ComputeWienerFilter(WebRtcNsInst* inst) {
    WebRtc_Word16 suppr = kSuppressionGain[inst->policy];

    for (int bin = 0; bin < NS_BLOCK_LEN1; bin++) {
        WebRtc_Word32 mag = inst->magn[bin];
        WebRtc_Word32 noise = inst->noise[bin];

        if (mag > 0 && noise > 0) {
            /* Wiener filter: H = (S^2) / (S^2 + N^2) ≈ (mag - noise) / mag */
            WebRtc_Word32 signal_power = mag * mag;
            WebRtc_Word32 total_power = signal_power + (noise * noise);

            if (total_power > 0) {
                WebRtc_Word32 gain = (signal_power << 14) / total_power;  /* Q14 */

                /* Apply suppression level */
                gain = (gain * suppr) >> 14;

                /* Clamp */
                if (gain < 0) gain = 0;
                if (gain > 16384) gain = 16384;

                inst->filter[bin] = gain;
            } else {
                inst->filter[bin] = 0;
            }
        } else {
            /* Suppress entirely if no signal */
            inst->filter[bin] = 0;
        }

        /* Smooth filter transitions */
        inst->filter[bin] = (inst->filter[bin] + inst->prev_magn[bin]) >> 1;
        inst->prev_magn[bin] = inst->filter[bin];
    }
}

/* ---- Public API ---- */

WebRtcNsInst* WebRtcNs_Create(void) {
    WebRtcNsInst* self = (WebRtcNsInst*)malloc(sizeof(WebRtcNsInst));
    if (self) {
        memset(self, 0, sizeof(WebRtcNsInst));
    }
    return self;
}

void WebRtcNs_Free(WebRtcNsInst* inst) {
    if (inst) {
        free(inst);
    }
}

int WebRtcNs_Init(WebRtcNsInst* inst, int fs) {
    if (!inst) return NS_NULL_POINTER;
    if (fs != 8000 && fs != 16000) return NS_BAD_PARAM;

    memset(inst, 0, sizeof(WebRtcNsInst));

    inst->sample_rate = fs;
    inst->policy = NS_LEVEL_MODERATE;

    /* Initialize window */
    InitWindow(inst->window, NS_WINDOW_LEN);

    /* Initialize noise estimate to a reasonable default */
    for (int bin = 0; bin < NS_BLOCK_LEN1; bin++) {
        inst->noise[bin] = 100;
        inst->filter[bin] = 16384;  /* Unity gain initially */
        inst->prev_magn[bin] = 16384;
    }

    inst->frame_count = 0;
    inst->speech_prob = 8192;  /* 0.5 in Q14 */

    inst->init_flag = 42;

    return NS_OK;
}

int WebRtcNs_set_policy(WebRtcNsInst* inst, int level) {
    if (!inst) return NS_NULL_POINTER;
    if (level < 0 || level > 3) return NS_BAD_PARAM;
    inst->policy = level;
    return NS_OK;
}

int WebRtcNs_Process(WebRtcNsInst* inst,
                     const WebRtc_Word16* in_near,
                     WebRtc_Word16* out) {
    if (!inst || !in_near || !out) return NS_NULL_POINTER;
    if (inst->init_flag != 42) return NS_ERROR;

    inst->frame_count++;

    /* ---- Step 1: Apply analysis window ---- */
    WebRtc_Word16 fft_re[NS_BLOCK_LEN];
    WebRtc_Word16 fft_im[NS_BLOCK_LEN];

    for (int i = 0; i < NS_BLOCK_LEN; i++) {
        WebRtc_Word32 windowed = ((WebRtc_Word32)in_near[i] * inst->window[i]) >> 14;
        fft_re[i] = (WebRtc_Word16)windowed;
        fft_im[i] = 0;
    }

    /* ---- Step 2: FFT ---- */
    Fft128(fft_re, fft_im);

    /* ---- Step 3: Compute magnitude spectrum ---- */
    ComputeMagnitude(fft_re, fft_im, inst->magn, NS_BLOCK_LEN1);

    /* ---- Step 4: Update noise estimate ---- */
    UpdateNoiseEstimate(inst);

    /* ---- Step 5: Compute Wiener filter ---- */
    ComputeWienerFilter(inst);

    /* ---- Step 6: Apply Wiener filter ---- */
    for (int i = 0; i < NS_BLOCK_LEN1 && i < NS_BLOCK_LEN; i++) {
        WebRtc_Word32 gain = inst->filter[i];
        fft_re[i] = (WebRtc_Word16)((fft_re[i] * gain) >> 14);
        fft_im[i] = (WebRtc_Word16)((fft_im[i] * gain) >> 14);
    }
    /* Mirror for negative frequencies */
    for (int i = NS_BLOCK_LEN1; i < NS_BLOCK_LEN; i++) {
        int mirror = NS_BLOCK_LEN - i;
        WebRtc_Word32 gain = inst->filter[mirror];
        fft_re[i] = (WebRtc_Word16)((fft_re[i] * gain) >> 14);
        fft_im[i] = (WebRtc_Word16)((fft_im[i] * gain) >> 14);
    }

    /* ---- Step 7: IFFT ---- */
    Ifft128(fft_re, fft_im);

    /* ---- Step 8: Apply synthesis window and overlap-add ---- */
    for (int i = 0; i < NS_BLOCK_LEN; i++) {
        WebRtc_Word32 windowed = ((WebRtc_Word32)fft_re[i] * inst->window[i]) >> 14;

        /* Overlap-add with previous frame */
        if (i < NS_BLOCK_LEN / 2) {
            windowed += inst->overlap[i];
        }

        /* Output (with bounds checking) */
        WebRtc_Word32 sample = windowed;
        if (sample > 32767) sample = 32767;
        if (sample < -32768) sample = -32768;

        if (i < NS_FRAME_LEN) {
            out[i] = (WebRtc_Word16)sample;
        }

        /* Save overlap for next frame */
        if (i >= NS_BLOCK_LEN / 2) {
            inst->overlap[i - NS_BLOCK_LEN / 2] = (WebRtc_Word16)windowed;
        }
    }

    /* If output is shorter than block, pad with zeros or repeat */
    if (NS_FRAME_LEN > NS_BLOCK_LEN) {
        for (int i = NS_BLOCK_LEN; i < NS_FRAME_LEN; i++) {
            out[i] = 0;
        }
    }

    return NS_OK;
}

int WebRtcNs_GetNoiseEstimate(WebRtcNsInst* inst, WebRtc_Word32* bands) {
    if (!inst || !bands) return NS_NULL_POINTER;
    if (inst->init_flag != 42) return NS_ERROR;

    int band_size = NS_BLOCK_LEN1 / NS_NUM_BANDS;
    for (int b = 0; b < NS_NUM_BANDS; b++) {
        WebRtc_Word64 sum = 0;
        int start = b * band_size;
        int end = start + band_size;
        if (end > NS_BLOCK_LEN1) end = NS_BLOCK_LEN1;
        for (int i = start; i < end; i++) {
            sum += inst->noise[i];
        }
        bands[b] = (WebRtc_Word32)(sum / (end - start));
    }

    return NS_OK;
}
