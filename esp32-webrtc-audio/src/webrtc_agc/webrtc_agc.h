/*
 * WebRTC AGC - Automatic Gain Control (Fixed-Point)
 * Extracted from WebRTC project for ESP32
 *
 * Adjusts microphone gain to maintain consistent signal level
 */

#ifndef WEBRTC_AGC_H
#define WEBRTC_AGC_H

#include "../common/webrtc_common.h"

#ifdef __cplusplus
extern "C" {
#endif

/* AGC configuration */
#define AGC_FRAME_LEN        160   /* 10ms at 16kHz */
#define AGC_NUM_BANDS        6     /* Number of sub-bands */
#define AGC_MAX_GAIN_DB      30    /* Max gain in dB */
#define AGC_MIN_GAIN_DB     -20    /* Min gain in dB */
#define AGC_TARGET_LEVEL     3     /* Target level (dBFS, negative) */
#define AGC_COMP_THRESHOLD   -5    /* Compression threshold */

/* AGC modes */
#define AGC_MODE_UNCHANGED   0     /* Don't change gain */
#define AGC_MODE_ADAPTIVE    1     /* Adaptive analog + digital */
#define AGC_MODE_FIXED_DIGITAL 2   /* Fixed digital gain only */

/* Return codes */
#define AGC_OK              0
#define AGC_NULL_POINTER   -1
#define AGC_BAD_PARAM      -2
#define AGC_ERROR          -3

/* AGC instance */
typedef struct WebRtcAgcInst WebRtcAgcInst;

/**
 * Create an AGC instance
 * @return Pointer to new instance, or NULL on failure
 */
WebRtcAgcInst* WebRtcAgc_Create(void);

/**
 * Free an AGC instance
 * @param inst  Instance to free
 */
void WebRtcAgc_Free(WebRtcAgcInst* inst);

/**
 * Initialize AGC instance
 * @param inst         Instance to init
 * @param min_level    Minimum mic level (0-255)
 * @param max_level    Maximum mic level (0-255)
 * @param mode         AGC mode (AGC_MODE_*)
 * @param fs           Sample rate (8000 or 16000)
 * @return AGC_OK on success
 */
int WebRtcAgc_Init(WebRtcAgcInst* inst,
                   int min_level,
                   int max_level,
                   int mode,
                   int fs);

/**
 * Process audio frame with AGC
 * @param inst            AGC instance
 * @param in_near         Input audio (160 samples @ 16kHz)
 * @param num_bands       Number of frequency bands (1 for mono)
 * @param samples         Number of samples
 * @param out             Output: gain-adjusted audio (160 samples)
 * @param in_near_low     Low-pass filtered input (optional, can be NULL)
 * @param saturationWarning  Output: 1 if clipping detected
 * @return AGC_OK on success
 */
int WebRtcAgc_Process(WebRtcAgcInst* inst,
                      const WebRtc_Word16* in_near,
                      int num_bands,
                      int samples,
                      WebRtc_Word16* out,
                      const WebRtc_Word16* in_near_low,
                      int* saturationWarning);

/**
 * Set virtual mic level
 * @param inst       AGC instance
 * @param level      Mic level (0-255)
 * @return AGC_OK on success
 */
int WebRtcAgc_SetMicLevel(WebRtcAgcInst* inst, int level);

/**
 * Get current mic level
 * @param inst  AGC instance
 * @return Current mic level (0-255)
 */
int WebRtcAgc_GetMicLevel(WebRtcAgcInst* inst);

/**
 * Get additional gain increase (for analog AGC)
 * @param inst  AGC instance
 * @return Recommended gain change
 */
int WebRtcAgc_GetAddMicLevel(WebRtcAgcInst* inst);

#ifdef __cplusplus
}
#endif

#endif /* WEBRTC_AGC_H */
