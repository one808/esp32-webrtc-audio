/*
 * WebRTC Audio Processing - Common Types
 * Extracted from WebRTC project for ESP32 embedded use
 *
 * Based on: https://chromium.googlesource.com/external/webrtc
 * License: BSD-3-Clause
 */

#ifndef WEBRTC_COMMON_H
#define WEBRTC_COMMON_H

#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Sample rate / frame config ---- */
#define WEBRTC_SAMPLE_RATE       16000
#define WEBRTC_FRAME_MS          10
#define WEBRTC_FRAME_SAMPLES     (WEBRTC_SAMPLE_RATE * WEBRTC_FRAME_MS / 1000)  /* 160 */
#define WEBRTC_AEC_BLOCK_SIZE    160
#define WEBRTC_AECM_BLOCK_MS     10

/* ---- Fixed-point types ---- */
typedef int16_t  WebRtc_Word16;
typedef int32_t  WebRtc_Word32;
typedef uint16_t WebRtc_UWord16;
typedef uint32_t WebRtc_UWord32;
typedef int64_t  WebRtc_Word64;
typedef uint64_t WebRtc_UWord64;

/* ---- Basic operations ---- */
static inline WebRtc_Word32 WEBRTC_SPL_MUL_16_16(WebRtc_Word16 a, WebRtc_Word16 b) {
    return (WebRtc_Word32)a * (WebRtc_Word32)b;
}

static inline WebRtc_Word32 WEBRTC_SPL_MUL_16_32_RSFT16(WebRtc_Word16 a, WebRtc_Word32 b) {
    return (WebRtc_Word32)(((WebRtc_Word32)a * b) >> 16);
}

static inline WebRtc_Word16 WEBRTC_SPL_SAT(WebRtc_Word32 value32, WebRtc_Word16 hi, WebRtc_Word16 lo) {
    if (value32 > hi) return hi;
    if (value32 < lo) return lo;
    return (WebRtc_Word16)value32;
}

static inline WebRtc_Word32 WEBRTC_SPL_SAT_W32(WebRtc_Word64 value64, WebRtc_Word32 hi, WebRtc_Word32 lo) {
    if (value64 > hi) return hi;
    if (value64 < lo) return lo;
    return (WebRtc_Word32)value64;
}

/* Inline saturating add */
static inline WebRtc_Word16 WebRtcSpl_AddSatW16(WebRtc_Word16 a, WebRtc_Word16 b) {
    WebRtc_Word32 sum = (WebRtc_Word32)a + (WebRtc_Word32)b;
    return WEBRTC_SPL_SAT(sum, 32767, -32768);
}

static inline WebRtc_Word32 WebRtcSpl_AddSatW32(WebRtc_Word32 a, WebRtc_Word32 b) {
    WebRtc_Word64 sum = (WebRtc_Word64)a + (WebRtc_Word64)b;
    return WEBRTC_SPL_SAT_W32(sum, 2147483647LL, -2147483648LL);
}

/* Subtraction with saturation */
static inline WebRtc_Word16 WebRtcSpl_SubSatW16(WebRtc_Word16 a, WebRtc_Word16 b) {
    WebRtc_Word32 diff = (WebRtc_Word32)a - (WebRtc_Word32)b;
    return WEBRTC_SPL_SAT(diff, 32767, -32768);
}

static inline WebRtc_Word32 WebRtcSpl_SubSatW32(WebRtc_Word32 a, WebRtc_Word32 b) {
    WebRtc_Word64 diff = (WebRtc_Word64)a - (WebRtc_Word64)b;
    return WEBRTC_SPL_SAT_W32(diff, 2147483647LL, -2147483648LL);
}

/* Shift left with saturation */
static inline WebRtc_Word16 WebRtcSpl_ShiftW32ToW16(WebRtc_Word32 value32, int shift) {
    WebRtc_Word32 out = value32 << shift;
    return WEBRTC_SPL_SAT(out, 32767, -32768);
}

/* Leading zeros */
static inline int WebRtcSpl_NormW32(WebRtc_Word32 value32) {
    if (value32 == 0) return 0;
    int zeros = 0;
    if (value32 < 0) value32 = ~value32;
    while ((value32 & 0x80000000) == 0) {
        zeros++;
        value32 <<= 1;
    }
    return zeros;
}

static inline int WebRtcSpl_NormU32(WebRtc_UWord32 value32) {
    if (value32 == 0) return 0;
    int zeros = 0;
    while ((value32 & 0x80000000) == 0) {
        zeros++;
        value32 <<= 1;
    }
    return zeros;
}

/* Min/Max for Word16 */
static inline WebRtc_Word16 WebRtcSpl_MaxAbsValueW16(const WebRtc_Word16* vector, int length) {
    WebRtc_Word16 maximum = 0;
    for (int i = 0; i < length; i++) {
        WebRtc_Word16 absolute = (vector[i] >= 0) ? vector[i] : (vector[i] == -32768 ? 32767 : -vector[i]);
        if (absolute > maximum) maximum = absolute;
    }
    return maximum;
}

/* Dot product */
static inline WebRtc_Word32 WebRtcSpl_DotProductWithScale(
    const WebRtc_Word16* vector1, const WebRtc_Word16* vector2, int length, int right_shift) {
    WebRtc_Word64 sum = 0;
    for (int i = 0; i < length; i++) {
        sum += (WebRtc_Word64)vector1[i] * (WebRtc_Word64)vector2[i];
    }
    return (WebRtc_Word32)(sum >> right_shift);
}

#ifdef __cplusplus
}
#endif

#endif /* WEBRTC_COMMON_H */
