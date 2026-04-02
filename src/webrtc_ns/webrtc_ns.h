/*
 * WebRTC NS - Noise Suppression (Fixed-Point)
 * Extracted from WebRTC project for ESP32
 *
 * Frequency-domain noise suppression using Wiener filtering
 */

#ifndef WEBRTC_NS_H
#define WEBRTC_NS_H

#include "../common/webrtc_common.h"

#ifdef __cplusplus
extern "C" {
#endif

/* NS configuration */
#define NS_FRAME_LEN         160   /* 10ms at 16kHz */
#define NS_BLOCK_LEN         128   /* Processing block length */
#define NS_ANAL_BLOCK_SHIFT  7     /* log2(128) */
#define NS_NUM_BANDS         6     /* Number of sub-bands */
#define NS_NUM_MODELS        4     /* Noise estimation models */

/* NS aggressiveness levels */
#define NS_LEVEL_LOW         0     /* 6dB suppression */
#define NS_LEVEL_MODERATE    1     /* 12dB suppression */
#define NS_LEVEL_HIGH        2     /* 18dB suppression */
#define NS_LEVEL_VERY_HIGH   3     /* 21dB suppression */

/* Return codes */
#define NS_OK                0
#define NS_NULL_POINTER     -1
#define NS_BAD_PARAM        -2
#define NS_ERROR            -3

/* NS instance */
typedef struct WebRtcNsInst WebRtcNsInst;

/**
 * Create an NS instance
 * @return Pointer to new instance, or NULL on failure
 */
WebRtcNsInst* WebRtcNs_Create(void);

/**
 * Free an NS instance
 * @param inst  Instance to free
 */
void WebRtcNs_Free(WebRtcNsInst* inst);

/**
 * Initialize NS instance
 * @param inst         Instance to init
 * @param fs           Sample rate (must be 8000 or 16000)
 * @return NS_OK on success
 */
int WebRtcNs_Init(WebRtcNsInst* inst, int fs);

/**
 * Set noise suppression level
 * @param inst   NS instance
 * @param level  NS_LEVEL_* constant
 * @return NS_OK on success
 */
int WebRtcNs_set_policy(WebRtcNsInst* inst, int level);

/**
 * Process audio frame for noise suppression
 * @param inst          NS instance
 * @param in_near       Input noisy audio (160 samples @ 16kHz)
 * @param out           Output: noise-suppressed audio (160 samples)
 * @return NS_OK on success
 */
int WebRtcNs_Process(WebRtcNsInst* inst,
                     const WebRtc_Word16* in_near,
                     WebRtc_Word16* out);

/**
 * Get current noise estimate (for diagnostics)
 * @param inst      NS instance
 * @param bands     Output: noise estimate per band (6 bands)
 * @return NS_OK on success
 */
int WebRtcNs_GetNoiseEstimate(WebRtcNsInst* inst, WebRtc_Word32* bands);

#ifdef __cplusplus
}
#endif

#endif /* WEBRTC_NS_H */
