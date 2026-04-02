/*
 * WebRTC AECM - Acoustic Echo Cancellation for Mobile (Fixed-Point)
 * Extracted from WebRTC project for ESP32
 *
 * Uses frequency-domain adaptive filtering (block LMS)
 * Optimized for 16kHz, 10ms frames
 */

#ifndef WEBRTC_AECM_H
#define WEBRTC_AECM_H

#include "../common/webrtc_common.h"

#ifdef __cplusplus
extern "C" {
#endif

/* AECM configuration */
#define AECM_BLOCK_LEN       160     /* 10ms at 16kHz */
#define AECM_FFT_LEN         256     /* FFT length */
#define AECM_PART_LEN        64      /* Partition length */
#define AECM_NUM_PARTITIONS  12      /* Number of filter partitions */
#define AECM_DELAY_SEARCH_LEN 64     /* Max delay search range */
#define AECM_DELAY_DEFAULT   0       /* Default far-end delay in samples */

/* AECM modes */
#define AECM_MODE_MUTED      0       /* Muted / disabled */
#define AECM_MODE_QUIET      1       /* Low activity */
#define AECM_MODE_NORMAL     2       /* Normal operation */
#define AECM_MODE_ACTIVE     3       /* Active / high echo */

/* Return codes */
#define AECM_OK              0
#define AECM_NULL_POINTER   -1
#define AECM_BAD_PARAM      -2
#define AECM_ERROR          -3

/* AECM instance handle */
typedef struct WebRtcAecmInst WebRtcAecmInst;

/**
 * Create an AECM instance
 * @return  Pointer to new instance, or NULL on failure
 */
WebRtcAecmInst* WebRtcAecm_Create(void);

/**
 * Free an AECM instance
 * @param inst  Instance to free
 */
void WebRtcAecm_Free(WebRtcAecmInst* inst);

/**
 * Initialize AECM instance
 * @param inst    Instance to init
 * @param sample_rate  Sample rate (must be 8000 or 16000)
 * @return AECM_OK on success
 */
int WebRtcAecm_Init(WebRtcAecmInst* inst, int sample_rate);

/**
 * Process echo cancellation
 * @param inst           AECM instance
 * @param nearend_noisy  Near-end microphone signal (160 samples @ 16kHz)
 * @param nearend_clean  Output: echo-cancelled signal (160 samples)
 * @param far_end        Far-end (reference/playback) signal (160 samples)
 * @param known_delay    Known delay in samples (0 = auto-detect)
 * @return AECM_OK on success
 */
int WebRtcAecm_Process(WebRtcAecmInst* inst,
                       const WebRtc_Word16* nearend_noisy,
                       WebRtc_Word16* nearend_clean,
                       const WebRtc_Word16* far_end,
                       int known_delay);

/**
 * Set echo path (for echo path change detection)
 * @param inst          AECM instance
 * @param echo_path     External echo path estimate
 * @param size_bytes    Size in bytes
 * @return AECM_OK on success
 */
int WebRtcAecm_SetEchoPath(WebRtcAecmInst* inst,
                           const void* echo_path,
                           int size_bytes);

/**
 * Get current echo path
 * @param inst          AECM instance
 * @param echo_path     Output buffer
 * @param size_bytes    Size in bytes
 * @return AECM_OK on success
 */
int WebRtcAecm_GetEchoPath(WebRtcAecmInst* inst,
                           void* echo_path,
                           int size_bytes);

/**
 * Get current echo mode
 * @param inst  AECM instance
 * @return Current AECM mode (AECM_MODE_*)
 */
int WebRtcAecm_GetMode(WebRtcAecmInst* inst);

/**
 * Set routing mode (affects echo suppression aggressiveness)
 * @param inst  AECM instance
 * @param mode  0=muted, 1=quiet, 2=normal, 3=active
 * @return AECM_OK on success
 */
int WebRtcAecm_SetMode(WebRtcAecmInst* inst, int mode);

#ifdef __cplusplus
}
#endif

#endif /* WEBRTC_AECM_H */
