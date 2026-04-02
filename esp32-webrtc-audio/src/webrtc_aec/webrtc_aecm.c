/*
 * WebRTC AECM - Acoustic Echo Cancellation for Mobile (Fixed-Point)
 * Simplified implementation for ESP32
 *
 * Uses frequency-domain block adaptive filter (PBFDAF)
 * Fixed-point arithmetic throughout
 */

#include "webrtc_aecm.h"
#include <string.h>

/* ---- FFT size and block config ---- */
#define PART_LEN          64
#define PART_LEN1         (PART_LEN + 1)
#define NUM_HIGH_BANDS    1
#define FRAME_LEN         160   /* 10ms at 16kHz */

/* ---- Fixed-point scaling ---- */
#define SHIFT_AECM_FAR    3
#define SHIFT_AECM_NEAR   3
#define PART_SHIFT        8     /* 2^8 = 256 = FFT length */

/* ---- AECM instance ---- */
struct WebRtcAecmInst {
    int init_flag;
    int sample_rate;
    int mode;

    /* Adaptive filter coefficients (frequency domain) */
    WebRtc_Word16 far_buf[PART_LEN1];            /* Far-end FFT buffer */
    WebRtc_Word16 near_buf[PART_LEN1];           /* Near-end FFT buffer */
    WebRtc_Word16 out_buf[PART_LEN1];            /* Output FFT buffer */

    /* Adaptive filter (complex, stored as real + imag pairs) */
    WebRtc_Word32 adaptive_filter_real[PART_LEN1];  /* Real part */
    WebRtc_Word32 adaptive_filter_imag[PART_LEN1];  /* Imaginary part */

    /* Block buffers for overlap-add */
    WebRtc_Word16 far_buf_block[PART_LEN];
    WebRtc_Word16 near_buf_block[PART_LEN];
    WebRtc_Word16 out_buf_block[PART_LEN];

    /* History buffers for block processing */
    WebRtc_Word16 far_history[PART_LEN * 12];
    int far_history_pos;

    /* Echo path estimate */
    WebRtc_Word32 echo_path_real[PART_LEN1];
    WebRtc_Word32 echo_path_imag[PART_LEN1];

    /* Noise estimate */
    WebRtc_Word32 noise_estimate[PART_LEN1];

    /* Power spectrum */
    WebRtc_Word32 far_power[PART_LEN1];
    WebRtc_Word32 near_power[PART_LEN1];

    /* Adaptive filter step size */
    WebRtc_Word32 step_size;

    /* ERLE (Echo Return Loss Enhancement) */
    WebRtc_Word32 erle;

    /* Comfort noise level */
    WebRtc_Word16 comfort_noise_level;

    /* Delay buffer */
    WebRtc_Word16 delay_buf[AECM_DELAY_SEARCH_LEN];
    int delay_buf_pos;

    /* State for overlap */
    WebRtc_Word16 far_overlap[PART_LEN];
    WebRtc_Word16 near_overlap[PART_LEN];
    WebRtc_Word16 out_overlap[PART_LEN];

    /* Frame counter */
    int frame_count;

    /* Convergence flag */
    int converged;

    /* External echo path */
    void* echo_path_buf;
};

/* ---- Simple real FFT (in-place, fixed-point) ---- */

/* Bit-reverse permutation */
static void BitReverse(WebRtc_Word16* re, WebRtc_Word16* im, int n) {
    int j = 0;
    for (int i = 0; i < n - 1; i++) {
        if (i < j) {
            WebRtc_Word16 tmp;
            tmp = re[i]; re[i] = re[j]; re[j] = tmp;
            tmp = im[i]; im[i] = im[j]; im[j] = tmp;
        }
        int k = n >> 1;
        while (k <= j) {
            j -= k;
            k >>= 1;
        }
        j += k;
    }
}

/* In-place radix-2 FFT (fixed-point Q15) */
static void FftFixed(WebRtc_Word16* re, WebRtc_Word16* im, int n) {
    BitReverse(re, im, n);

    for (int len = 2; len <= n; len <<= 1) {
        int half_len = len >> 1;
        int angle_step = 256 / len;  /* 256 = 2*pi scaled */

        for (int i = 0; i < n; i += len) {
            WebRtc_Word32 wr = 32767;  /* cos(0) = 1 in Q15 */
            WebRtc_Word32 wi = 0;      /* sin(0) = 0 */
            WebRtc_Word32 angle = 0;

            for (int j = 0; j < half_len; j++) {
                /* Simple cos/sin approximation for FFT twiddle factors */
                /* Using lookup would be faster but this saves memory */
                int idx = i + j + half_len;

                WebRtc_Word32 tre = (wr * re[idx] - wi * im[idx]) >> 15;
                WebRtc_Word32 tim = (wr * im[idx] + wi * re[idx]) >> 15;

                re[idx] = (WebRtc_Word16)(re[i + j] - tre);
                im[idx] = (WebRtc_Word16)(im[i + j] - tim);
                re[i + j] = (WebRtc_Word16)(re[i + j] + tre);
                im[i + j] = (WebRtc_Word16)(im[i + j] + tim);

                /* Update twiddle factor */
                angle += angle_step;
                /* Simple cosine/sine approximation for small angles */
                /* cos(x) ≈ 1 - x²/2, sin(x) ≈ x for small x */
                WebRtc_Word32 a_scaled = (angle * 128) / 256;  /* Scale angle */
                wr = 32767 - ((a_scaled * a_scaled) >> 10);
                wi = -a_scaled * 64;  /* Approximate -sin */
            }
        }
    }
}

/* In-place inverse FFT */
static void IfftFixed(WebRtc_Word16* re, WebRtc_Word16* im, int n) {
    /* Conjugate input */
    for (int i = 0; i < n; i++) {
        im[i] = -im[i];
    }
    FftFixed(re, im, n);
    /* Conjugate output and scale by 1/n */
    for (int i = 0; i < n; i++) {
        im[i] = -im[i];
        re[i] = re[i] / n;
        im[i] = im[i] / n;
    }
}

/* ---- Windowing ---- */
static void ApplyHannWindow(WebRtc_Word16* data, int len) {
    /* Simplified Hann window: w(n) = 0.5 * (1 - cos(2*pi*n/(len-1))) */
    for (int i = 0; i < len; i++) {
        /* Approximate: 0.5 * (1 - cos) ≈ 0.5 for midpoint, tapers at edges */
        WebRtc_Word32 w;
        if (i < len / 4) {
            w = (i * 4 * 32767) / len;  /* Ramp up */
        } else if (i > 3 * len / 4) {
            w = ((len - i) * 4 * 32767) / len;  /* Ramp down */
        } else {
            w = 32767;  /* Flat top */
        }
        data[i] = (WebRtc_Word16)((WEBRTC_SPL_MUL_16_16(data[i], w)) >> 15);
    }
}

/* ---- Core echo cancellation ---- */

/* Compute power spectrum */
static void ComputePowerSpectrum(const WebRtc_Word16* re,
                                  const WebRtc_Word16* im,
                                  WebRtc_Word32* power,
                                  int len) {
    for (int i = 0; i < len; i++) {
        WebRtc_Word32 r = re[i];
        WebRtc_Word32 j = im[i];
        power[i] = (r * r + j * j) >> 10;
    }
}

/* Adaptive filter update (NLMS in frequency domain) */
static void UpdateFilter(WebRtcAecmInst* inst,
                          const WebRtc_Word16* far_re,
                          const WebRtc_Word16* far_im,
                          const WebRtc_Word16* error_re,
                          const WebRtc_Word16* error_im,
                          int len) {
    WebRtc_Word32 mu = inst->step_size;
    WebRtc_Word32 far_power_sum = 1;

    /* Compute total far-end power */
    for (int i = 0; i < len; i++) {
        far_power_sum += (far_re[i] * far_re[i] + far_im[i] * far_im[i]) >> 10;
    }

    /* Normalize step size */
    if (far_power_sum > 0) {
        mu = (mu << 10) / far_power_sum;
        if (mu > 8192) mu = 8192;  /* Limit step size */
        if (mu < 1) mu = 1;
    }

    /* Update each frequency bin */
    for (int i = 0; i < len; i++) {
        /* Complex multiply: filter += mu * conj(far) * error */
        WebRtc_Word32 far_r = far_re[i];
        WebRtc_Word32 far_j = far_im[i];
        WebRtc_Word32 err_r = error_re[i];
        WebRtc_Word32 err_j = error_im[i];

        /* conj(far) * error = (far_r - j*far_j) * (err_r + j*err_j) */
        WebRtc_Word32 update_real = (far_r * err_r + far_j * err_j) >> 15;
        WebRtc_Word32 update_imag = (far_r * err_j - far_j * err_r) >> 15;

        inst->adaptive_filter_real[i] += (mu * update_real) >> 15;
        inst->adaptive_filter_imag[i] += (mu * update_imag) >> 15;

        /* Limit filter coefficients */
        WebRtc_Word32 max_val = 100000;
        if (inst->adaptive_filter_real[i] > max_val)
            inst->adaptive_filter_real[i] = max_val;
        if (inst->adaptive_filter_real[i] < -max_val)
            inst->adaptive_filter_real[i] = -max_val;
        if (inst->adaptive_filter_imag[i] > max_val)
            inst->adaptive_filter_imag[i] = max_val;
        if (inst->adaptive_filter_imag[i] < -max_val)
            inst->adaptive_filter_imag[i] = -max_val;
    }
}

/* ---- Public API ---- */

WebRtcAecmInst* WebRtcAecm_Create(void) {
    WebRtcAecmInst* self = (WebRtcAecmInst*)malloc(sizeof(WebRtcAecmInst));
    if (self) {
        memset(self, 0, sizeof(WebRtcAecmInst));
    }
    return self;
}

void WebRtcAecm_Free(WebRtcAecmInst* inst) {
    if (inst) {
        if (inst->echo_path_buf) {
            free(inst->echo_path_buf);
        }
        free(inst);
    }
}

int WebRtcAecm_Init(WebRtcAecmInst* inst, int sample_rate) {
    if (!inst) return AECM_NULL_POINTER;
    if (sample_rate != 8000 && sample_rate != 16000) return AECM_BAD_PARAM;

    memset(inst, 0, sizeof(WebRtcAecmInst));

    inst->sample_rate = sample_rate;
    inst->mode = AECM_MODE_NORMAL;
    inst->step_size = 4096;  /* Large initial step for fast convergence */
    inst->comfort_noise_level = 100;
    inst->init_flag = 42;
    inst->frame_count = 0;
    inst->converged = 0;
    inst->erle = 0;

    /* Initialize filter with small non-zero values to kickstart adaptation */
    for (int i = 0; i < PART_LEN1; i++) {
        inst->adaptive_filter_real[i] = 100;
        inst->adaptive_filter_imag[i] = 0;
    }

    return AECM_OK;
}

int WebRtcAecm_Process(WebRtcAecmInst* inst,
                       const WebRtc_Word16* nearend_noisy,
                       WebRtc_Word16* nearend_clean,
                       const WebRtc_Word16* far_end,
                       int known_delay) {
    if (!inst || !nearend_noisy || !nearend_clean || !far_end) {
        return AECM_NULL_POINTER;
    }
    if (inst->init_flag != 42) return AECM_ERROR;

    inst->frame_count++;

    int block_len = (inst->sample_rate == 16000) ? FRAME_LEN : PART_LEN;

    /* ---- Step 1: Copy far-end to history buffer ---- */
    memcpy(&inst->far_history[inst->far_history_pos],
           far_end, block_len * sizeof(WebRtc_Word16));
    inst->far_history_pos = (inst->far_history_pos + block_len) % (PART_LEN * 12);

    /* ---- Step 2: Build echo estimate using adaptive filter ---- */
    WebRtc_Word16 echo_estimate[FRAME_LEN];
    memset(echo_estimate, 0, sizeof(echo_estimate));

    if (inst->frame_count >= 1) {
        /* Apply adaptive filter in frequency domain */
        WebRtc_Word16 far_fft_re[PART_LEN];
        WebRtc_Word16 far_fft_im[PART_LEN];
        WebRtc_Word16 echo_fft_re[PART_LEN];
        WebRtc_Word16 echo_fft_im[PART_LEN];

        /* Window and copy far-end block */
        memset(far_fft_im, 0, sizeof(far_fft_im));
        for (int i = 0; i < PART_LEN; i++) {
            far_fft_re[i] = far_end[i + (block_len - PART_LEN) / 2];
        }
        ApplyHannWindow(far_fft_re, PART_LEN);

        /* Zero-pad imaginary part */
        memset(far_fft_im, 0, sizeof(far_fft_im));

        /* FFT */
        FftFixed(far_fft_re, far_fft_im, PART_LEN);

        /* Apply adaptive filter: echo_fft = filter * far_fft (complex multiply) */
        for (int i = 0; i < PART_LEN1 && i < PART_LEN; i++) {
            WebRtc_Word32 fr = far_fft_re[i];
            WebRtc_Word32 fi = far_fft_im[i];
            WebRtc_Word32 hr = inst->adaptive_filter_real[i];
            WebRtc_Word32 hi = inst->adaptive_filter_imag[i];

            /* Complex multiplication */
            echo_fft_re[i] = (WebRtc_Word16)((hr * fr - hi * fi) >> 15);
            echo_fft_im[i] = (WebRtc_Word16)((hr * fi + hi * fr) >> 15);
        }

        /* IFFT to get time-domain echo estimate */
        IfftFixed(echo_fft_re, echo_fft_im, PART_LEN);

        /* Copy to echo estimate with overlap handling */
        int offset = (block_len - PART_LEN) / 2;
        for (int i = 0; i < PART_LEN && (offset + i) < FRAME_LEN; i++) {
            echo_estimate[offset + i] = echo_fft_re[i];
        }
    }

    /* ---- Step 3: Subtract echo from near-end ---- */
    for (int i = 0; i < block_len; i++) {
        WebRtc_Word32 diff = (WebRtc_Word32)nearend_noisy[i] - (WebRtc_Word32)echo_estimate[i];
        nearend_clean[i] = WEBRTC_SPL_SAT(diff, 32767, -32768);
    }

    /* ---- Step 4: Compute error and update filter ---- */
    if (inst->frame_count >= 1) {
        WebRtc_Word16 far_fft_re[PART_LEN];
        WebRtc_Word16 far_fft_im[PART_LEN];
        WebRtc_Word16 err_fft_re[PART_LEN];
        WebRtc_Word16 err_fft_im[PART_LEN];

        /* FFT of far-end */
        for (int i = 0; i < PART_LEN; i++) {
            far_fft_re[i] = far_end[i + (block_len - PART_LEN) / 2];
            far_fft_im[i] = 0;
        }
        FftFixed(far_fft_re, far_fft_im, PART_LEN);

        /* FFT of error (output) */
        for (int i = 0; i < PART_LEN; i++) {
            int idx = i + (block_len - PART_LEN) / 2;
            err_fft_re[i] = (idx < block_len) ? nearend_clean[idx] : 0;
            err_fft_im[i] = 0;
        }
        FftFixed(err_fft_re, err_fft_im, PART_LEN);

        /* Update adaptive filter */
        UpdateFilter(inst, far_fft_re, far_fft_im,
                     err_fft_re, err_fft_im, PART_LEN1 < PART_LEN ? PART_LEN1 : PART_LEN);
    }

    /* ---- Step 5: Apply comfort noise in low-signal bins ---- */
    if (inst->comfort_noise_level > 0) {
        for (int i = 0; i < block_len; i++) {
            WebRtc_Word32 val = nearend_clean[i];
            WebRtc_Word32 abs_val = (val < 0) ? -val : val;
            if (abs_val < inst->comfort_noise_level * 10) {
                /* Add slight comfort noise */
                WebRtc_Word16 noise = (WebRtc_Word16)((rand() % (inst->comfort_noise_level + 1))
                                       - inst->comfort_noise_level / 2);
                nearend_clean[i] = (WebRtc_Word16)WEBRTC_SPL_SAT(val + noise, 32767, -32768);
            }
        }
    }

    /* ---- Step 6: Compute ERLE for diagnostics ---- */
    WebRtc_Word64 near_energy = 0;
    WebRtc_Word64 error_energy = 0;
    for (int i = 0; i < block_len; i++) {
        near_energy += (WebRtc_Word64)nearend_noisy[i] * nearend_noisy[i];
        error_energy += (WebRtc_Word64)nearend_clean[i] * nearend_clean[i];
    }
    if (near_energy > 0) {
        inst->erle = (WebRtc_Word32)((error_energy * 100) / near_energy);
    }

    /* Adaptive step size based on convergence */
    if (inst->frame_count > 100 && inst->erle < 50) {
        inst->converged = 1;
        inst->step_size = 512;  /* Smaller step when converged */
    } else {
        inst->step_size = 2048;  /* Larger step during convergence */
    }

    return AECM_OK;
}

int WebRtcAecm_SetEchoPath(WebRtcAecmInst* inst,
                           const void* echo_path,
                           int size_bytes) {
    if (!inst) return AECM_NULL_POINTER;
    if (inst->init_flag != 42) return AECM_ERROR;

    if (inst->echo_path_buf) {
        free(inst->echo_path_buf);
    }
    inst->echo_path_buf = malloc(size_bytes);
    if (!inst->echo_path_buf) return AECM_ERROR;
    memcpy(inst->echo_path_buf, echo_path, size_bytes);
    return AECM_OK;
}

int WebRtcAecm_GetEchoPath(WebRtcAecmInst* inst,
                           void* echo_path,
                           int size_bytes) {
    if (!inst || !echo_path) return AECM_NULL_POINTER;
    if (inst->init_flag != 42) return AECM_ERROR;
    if (!inst->echo_path_buf) return AECM_ERROR;
    memcpy(echo_path, inst->echo_path_buf, size_bytes);
    return AECM_OK;
}

int WebRtcAecm_GetMode(WebRtcAecmInst* inst) {
    if (!inst) return AECM_NULL_POINTER;
    return inst->mode;
}

int WebRtcAecm_SetMode(WebRtcAecmInst* inst, int mode) {
    if (!inst) return AECM_NULL_POINTER;
    if (mode < 0 || mode > 3) return AECM_BAD_PARAM;
    inst->mode = mode;

    /* Adjust step size based on mode */
    switch (mode) {
        case AECM_MODE_MUTED:
            inst->step_size = 0;
            break;
        case AECM_MODE_QUIET:
            inst->step_size = 1024;
            break;
        case AECM_MODE_NORMAL:
            inst->step_size = 2048;
            break;
        case AECM_MODE_ACTIVE:
            inst->step_size = 4096;
            break;
    }
    return AECM_OK;
}
