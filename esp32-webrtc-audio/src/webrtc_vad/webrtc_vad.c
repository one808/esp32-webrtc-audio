/*
 * WebRTC VAD - Voice Activity Detection (Fixed-Point)
 * Simplified implementation based on WebRTC's GMM-based VAD
 * Optimized for ESP32 (16kHz, 10ms frames)
 */

#include "webrtc_vad.h"
#include <string.h>

/* ---- Internal constants ---- */
#define NUM_CHANNELS         6
#define NUM_GMM_MODELS       2     /* 0=noise, 1=voice */
#define NUM_FEATURES         6
#define DETECTOR_LENGTH      24    /* Number of frames for decision smoothing */

/* Log-likelihood table dimensions */
#define TABLE_DIM            64

/* ---- Gaussian Mixture Model state ---- */
typedef struct {
    WebRtc_Word32 noise_mean[NUM_CHANNELS][NUM_FEATURES];
    WebRtc_Word32 voice_mean[NUM_CHANNELS][NUM_FEATURES];
    WebRtc_Word32 noise_variance[NUM_CHANNELS][NUM_FEATURES];
    WebRtc_Word32 voice_variance[NUM_CHANNELS][NUM_FEATURES];
} VadGmmState;

/* ---- VAD Instance ---- */
struct WebRtcVadInst {
    int       init_flag;
    int       mode;               /* Aggressiveness mode */
    WebRtc_Word16 downsample_filter[4]; /* Anti-aliasing filter for downsampling */

    /* Feature state */
    WebRtc_Word32 log_energy;
    WebRtc_Word32 prev_log_energy;
    WebRtc_Word32 spectral_features[NUM_CHANNELS];

    /* GMM state */
    VadGmmState gmm;

    /* Decision smoothing */
    WebRtc_Word16 over_hang[DETECTOR_LENGTH];
    WebRtc_Word16 num_of_speech;

    /* Frame counter */
    int frame_counter;

    /* Downsampling state for 16kHz */
    WebRtc_Word16 downsampling_state[6];
};

/* ---- Default GMM parameters (tuned for 16kHz) ---- */
static const WebRtc_Word32 kNoiseMeanInit[NUM_CHANNELS][NUM_FEATURES] = {
    { 6738, 7342, 7012, 6612, 6912, 7212 },
    { 7568, 7534, 7501, 7451, 7512, 7582 },
    { 7890, 7810, 7760, 7720, 7780, 7850 },
    { 8100, 8050, 8010, 7980, 8030, 8080 },
    { 8300, 8260, 8230, 8200, 8240, 8280 },
    { 8500, 8470, 8450, 8430, 8460, 8490 }
};

static const WebRtc_Word32 kVoiceMeanInit[NUM_CHANNELS][NUM_FEATURES] = {
    { 8306, 9012, 8512, 8112, 8612, 8912 },
    { 9206, 9212, 9112, 9012, 9112, 9212 },
    { 9512, 9412, 9362, 9312, 9382, 9452 },
    { 9712, 9662, 9612, 9582, 9632, 9682 },
    { 9900, 9860, 9830, 9800, 9840, 9880 },
    {10100,10070,10050,10030,10060,10090}
};

static const WebRtc_Word32 kNoiseVarInit[NUM_CHANNELS][NUM_FEATURES] = {
    { 3000, 3200, 3100, 2900, 3050, 3150 },
    { 2800, 2900, 2850, 2750, 2830, 2880 },
    { 2600, 2700, 2650, 2550, 2630, 2680 },
    { 2400, 2500, 2450, 2350, 2430, 2480 },
    { 2200, 2300, 2250, 2150, 2230, 2280 },
    { 2000, 2100, 2050, 1950, 2030, 2080 }
};

static const WebRtc_Word32 kVoiceVarInit[NUM_CHANNELS][NUM_FEATURES] = {
    { 4000, 4500, 4200, 3800, 4100, 4400 },
    { 3800, 4000, 3900, 3700, 3850, 3950 },
    { 3600, 3800, 3700, 3500, 3650, 3750 },
    { 3400, 3600, 3500, 3300, 3450, 3550 },
    { 3200, 3400, 3300, 3100, 3250, 3350 },
    { 3000, 3200, 3100, 2900, 3050, 3150 }
};

/* Thresholds for different modes (lower = more sensitive) */
static const WebRtc_Word16 kModeThresholds[4] = {
    256,   /* Normal */
    192,   /* Low bit rate */
    128,   /* Aggressive */
    64     /* Very aggressive */
};

/* ---- Helper functions ---- */

/* Compute log2 of energy (simplified integer version) */
static WebRtc_Word32 ComputeLogEnergy(const WebRtc_Word16* data, int length) {
    WebRtc_Word64 energy = 0;
    for (int i = 0; i < length; i++) {
        energy += (WebRtc_Word64)data[i] * (WebRtc_Word64)data[i];
    }
    if (energy <= 0) return 0;
    /* Approximate log2: count leading bits */
    int norm = WebRtcSpl_NormU32((WebRtc_UWord32)(energy >> 32));
    if (norm == 32) {
        norm = WebRtcSpl_NormU32((WebRtc_UWord32)(energy & 0xFFFFFFFF)) + 32;
    }
    WebRtc_Word32 log_val = (63 - norm) * 100;  /* Scaled log approximation */
    return log_val;
}

/* Compute spectral features using DCT-like energy in sub-bands */
static void ComputeSpectralFeatures(const WebRtc_Word16* frame, int frame_length,
                                     WebRtc_Word32 features[NUM_CHANNELS]) {
    int band_size = frame_length / NUM_CHANNELS;
    if (band_size < 1) band_size = 1;

    for (int ch = 0; ch < NUM_CHANNELS; ch++) {
        int start = ch * band_size;
        int end = start + band_size;
        if (end > frame_length) end = frame_length;

        WebRtc_Word64 energy = 0;
        for (int i = start; i < end; i++) {
            energy += (WebRtc_Word64)frame[i] * (WebRtc_Word64)frame[i];
        }
        /* Normalize and convert to log scale */
        energy /= (end - start);
        if (energy > 0) {
            int norm = 0;
            WebRtc_Word64 tmp = energy;
            while (tmp > 1 && norm < 30) { tmp >>= 1; norm++; }
            features[ch] = (WebRtc_Word32)(norm * 100);
        } else {
            features[ch] = 0;
        }
    }
}

/* Gaussian log-likelihood (simplified integer math) */
static WebRtc_Word32 GaussianLogLikelihood(const WebRtc_Word32* feature,
                                            const WebRtc_Word32* mean,
                                            const WebRtc_Word32* variance,
                                            int num_features) {
    WebRtc_Word32 log_likelihood = 0;
    for (int i = 0; i < num_features; i++) {
        WebRtc_Word32 diff = feature[i] - mean[i];
        WebRtc_Word32 diff_sq = (diff * diff) >> 10;  /* Scale to avoid overflow */
        WebRtc_Word32 var_val = variance[i];
        if (var_val < 1) var_val = 1;
        log_likelihood -= diff_sq / var_val;
    }
    return log_likelihood;
}

/* ---- Public API ---- */

WebRtcVadInst* WebRtcVad_Create(void) {
    WebRtcVadInst* self = (WebRtcVadInst*)malloc(sizeof(WebRtcVadInst));
    if (self) {
        memset(self, 0, sizeof(WebRtcVadInst));
    }
    return self;
}

void WebRtcVad_Free(WebRtcVadInst* inst) {
    if (inst) {
        free(inst);
    }
}

int WebRtcVad_Init(WebRtcVadInst* inst) {
    if (!inst) return VAD_NULL_POINTER;

    memset(inst, 0, sizeof(WebRtcVadInst));

    /* Initialize GMM parameters */
    for (int ch = 0; ch < NUM_CHANNELS; ch++) {
        for (int f = 0; f < NUM_FEATURES; f++) {
            inst->gmm.noise_mean[ch][f] = kNoiseMeanInit[ch][f];
            inst->gmm.voice_mean[ch][f] = kVoiceMeanInit[ch][f];
            inst->gmm.noise_variance[ch][f] = kNoiseVarInit[ch][f];
            inst->gmm.voice_variance[ch][f] = kVoiceVarInit[ch][f];
        }
    }

    inst->mode = VAD_MODE_NORMAL;
    inst->init_flag = 42;
    inst->frame_counter = 0;

    return VAD_OK;
}

int WebRtcVad_set_mode(WebRtcVadInst* inst, int mode) {
    if (!inst) return VAD_NULL_POINTER;
    if (inst->init_flag != 42) return VAD_ERROR;
    if (mode < 0 || mode > 3) return VAD_BAD_PARAM;
    inst->mode = mode;
    return VAD_OK;
}

int WebRtcVad_Process(WebRtcVadInst* inst,
                      int fs,
                      const WebRtc_Word16* audio_frame,
                      int frame_length) {
    if (!inst || !audio_frame) return VAD_NULL_POINTER;
    if (inst->init_flag != 42) return VAD_ERROR;

    /* Validate rate and frame length */
    if (WebRtcVad_ValidRateAndFrameLength(fs, frame_length) < 0) {
        return VAD_ERROR;
    }

    inst->frame_counter++;

    /* Compute energy features */
    WebRtc_Word32 log_energy = ComputeLogEnergy(audio_frame, frame_length);

    /* Compute spectral features */
    WebRtc_Word32 features[NUM_CHANNELS];
    ComputeSpectralFeatures(audio_frame, frame_length, features);

    /* Add energy as an additional feature dimension (replace last) */
    features[NUM_CHANNELS - 1] = log_energy >> 8;

    /* Compute GMM log-likelihoods for noise and voice */
    WebRtc_Word32 noise_ll = 0;
    WebRtc_Word32 voice_ll = 0;

    for (int ch = 0; ch < NUM_CHANNELS; ch++) {
        noise_ll += GaussianLogLikelihood(features,
                                           inst->gmm.noise_mean[ch],
                                           inst->gmm.noise_variance[ch],
                                           NUM_FEATURES);
        voice_ll += GaussianLogLikelihood(features,
                                           inst->gmm.voice_mean[ch],
                                           inst->gmm.voice_variance[ch],
                                           NUM_FEATURES);
    }

    /* Log-likelihood ratio */
    WebRtc_Word32 ll_ratio = voice_ll - noise_ll;

    /* Energy-based detection as primary indicator */
    WebRtc_Word32 energy_threshold = 500;  /* RMS threshold */
    int energy_speech = (log_energy > energy_threshold) ? 1 : 0;

    /* Compare against mode-specific threshold */
    WebRtc_Word16 threshold = kModeThresholds[inst->mode];

    /* Decision: combine energy and GMM */
    int is_speech;
    if (energy_speech || ll_ratio > threshold) {
        is_speech = 1;
        inst->num_of_speech++;
    } else {
        /* Apply hangover: keep speech for a few frames after detection */
        if (inst->num_of_speech > 0) {
            inst->num_of_speech--;
            is_speech = 1;
        } else {
            is_speech = 0;
        }
    }

    /* Update GMM (simple exponential moving average for noise) */
    if (!is_speech && inst->frame_counter > 10) {
        /* Update noise model with slow adaptation */
        for (int ch = 0; ch < NUM_CHANNELS; ch++) {
            for (int f = 0; f < NUM_FEATURES; f++) {
                WebRtc_Word32 diff = features[ch] - inst->gmm.noise_mean[ch][f];
                inst->gmm.noise_mean[ch][f] += diff >> 7;   /* alpha = 1/128 */
                WebRtc_Word32 var_update = (diff * diff) >> 10;
                if (var_update > 100 && var_update < 100000) {
                    inst->gmm.noise_variance[ch][f] =
                        (inst->gmm.noise_variance[ch][f] * 127 + var_update) >> 7;
                }
            }
        }
    }

    return is_speech;
}

int WebRtcVad_ValidRateAndFrameLength(int rate, int frame_length) {
    if (rate == 8000) {
        return (frame_length == 80 || frame_length == 160 ||
                frame_length == 240 || frame_length == 320) ? VAD_OK : VAD_ERROR;
    }
    if (rate == 16000) {
        return (frame_length == 160 || frame_length == 320 ||
                frame_length == 480) ? VAD_OK : VAD_ERROR;
    }
    if (rate == 32000 || rate == 48000) {
        return (frame_length == 320 || frame_length == 480 ||
                frame_length == 640 || frame_length == 960) ? VAD_OK : VAD_ERROR;
    }
    return VAD_ERROR;
}
