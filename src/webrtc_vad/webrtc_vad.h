/*
 * WebRTC VAD - Voice Activity Detection (Fixed-Point)
 * Extracted from WebRTC project for ESP32
 *
 * Based on Gaussian Mixture Model (GMM) approach
 * Supports 8kHz, 16kHz, 32kHz, 48kHz (we use 16kHz)
 */

#ifndef WEBRTC_VAD_H
#define WEBRTC_VAD_H

#include "../common/webrtc_common.h"

#ifdef __cplusplus
extern "C" {
#endif

/* VAD aggressiveness modes */
#define VAD_MODE_NORMAL     0   /* Least aggressive, fewest false positives */
#define VAD_MODE_LOW_BIT    1
#define VAD_MODE_AGGRESSIVE 2
#define VAD_MODE_VERY_AGGRESSIVE 3  /* Most aggressive, most speech detected */

/* Return codes */
#define VAD_OK              0
#define VAD_ERROR          -1
#define VAD_NULL_POINTER   -2
#define VAD_BAD_PARAM      -3

/* Frame sizes at different sample rates */
#define VAD_FRAME_LEN_8KHZ   80    /* 10ms at 8kHz */
#define VAD_FRAME_LEN_16KHZ  160   /* 10ms at 16kHz */

/* Internal state */
typedef struct WebRtcVadInst WebRtcVadInst;

/**
 * Create a VAD instance
 * @return Pointer to new instance, or NULL on failure
 */
WebRtcVadInst* WebRtcVad_Create(void);

/**
 * Free a VAD instance
 * @param inst  Instance to free
 */
void WebRtcVad_Free(WebRtcVadInst* inst);

/**
 * Initialize VAD instance
 * @param inst  Instance to init
 * @return VAD_OK on success
 */
int WebRtcVad_Init(WebRtcVadInst* inst);

/**
 * Set VAD aggressiveness mode
 * @param inst   VAD instance
 * @param mode   One of VAD_MODE_*
 * @return VAD_OK on success
 */
int WebRtcVad_set_mode(WebRtcVadInst* inst, int mode);

/**
 * Process a frame and detect voice activity
 * @param inst          VAD instance
 * @param fs            Sample rate (8000, 16000, 32000, or 48000)
 * @param audio_frame   Audio samples (10ms frame)
 * @param frame_length  Number of samples
 * @return 1 if voice detected, 0 if silence, negative on error
 */
int WebRtcVad_Process(WebRtcVadInst* inst,
                      int fs,
                      const WebRtc_Word16* audio_frame,
                      int frame_length);

/**
 * Valid rates and frame lengths
 */
int WebRtcVad_ValidRateAndFrameLength(int rate, int frame_length);

#ifdef __cplusplus
}
#endif

#endif /* WEBRTC_VAD_H */
