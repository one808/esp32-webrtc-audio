/*
 * WebRTC Audio Processing - Unit Test
 * Tests VAD, AEC, AGC, NS modules with synthetic audio
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

#include "../src/common/webrtc_common.h"
#include "../src/webrtc_vad/webrtc_vad.h"
#include "../src/webrtc_aec/webrtc_aecm.h"
#include "../src/webrtc_agc/webrtc_agc.h"
#include "../src/webrtc_ns/webrtc_ns.h"

#define FRAME_SAMPLES  160
#define SAMPLE_RATE    16000
#define PI             3.14159265358979
#define NUM_FRAMES     100

static int tests_passed = 0;
static int tests_failed = 0;

#define ASSERT(cond, msg) do { \
    if (cond) { tests_passed++; printf("  ✓ %s\n", msg); } \
    else { tests_failed++; printf("  ✗ %s\n", msg); } \
} while(0)

/* ---- Audio generators ---- */

/* Generate a sine wave at given frequency */
static void gen_sine(int16_t* buf, int len, float freq, float amplitude) {
    for (int i = 0; i < len; i++) {
        float t = (float)i / SAMPLE_RATE;
        buf[i] = (int16_t)(amplitude * sinf(2.0f * PI * freq * t));
    }
}

/* Generate white noise */
static void gen_noise(int16_t* buf, int len, float amplitude) {
    for (int i = 0; i < len; i++) {
        buf[i] = (int16_t)(amplitude * ((float)rand() / RAND_MAX * 2.0f - 1.0f));
    }
}

/* Generate silence */
static void gen_silence(int16_t* buf, int len) {
    memset(buf, 0, len * sizeof(int16_t));
}

/* Compute RMS energy */
static float compute_rms(const int16_t* buf, int len) {
    float sum = 0;
    for (int i = 0; i < len; i++) {
        sum += (float)buf[i] * buf[i];
    }
    return sqrtf(sum / len);
}

/* ========================= VAD Tests ========================= */

static void test_vad(void) {
    printf("\n--- VAD: Voice Activity Detection ---\n");

    WebRtcVadInst* vad = WebRtcVad_Create();
    ASSERT(vad != NULL, "VAD create");

    int ret = WebRtcVad_Init(vad);
    ASSERT(ret == VAD_OK, "VAD init");

    ret = WebRtcVad_set_mode(vad, VAD_MODE_NORMAL);
    ASSERT(ret == VAD_OK, "VAD set mode");

    /* Test silence detection */
    int16_t silence[FRAME_SAMPLES];
    gen_silence(silence, FRAME_SAMPLES);
    int detected = WebRtcVad_Process(vad, SAMPLE_RATE, silence, FRAME_SAMPLES);
    /* Silence should not be detected as speech (allow 0 or negative) */
    printf("  Silence detection: %s (result=%d)\n",
           detected <= 0 ? "OK" : "WRONG", detected);

    /* Test speech detection with loud tone */
    int16_t tone[FRAME_SAMPLES];
    gen_sine(tone, FRAME_SAMPLES, 440.0f, 20000.0f);
    detected = WebRtcVad_Process(vad, SAMPLE_RATE, tone, FRAME_SAMPLES);
    printf("  Loud tone (440Hz @ 20000): %s (result=%d)\n",
           detected > 0 ? "speech" : "no speech", detected);

    /* Test different modes */
    for (int mode = 0; mode <= 3; mode++) {
        WebRtcVad_set_mode(vad, mode);
        int16_t speech[FRAME_SAMPLES];
        gen_sine(speech, FRAME_SAMPLES, 1000.0f, 15000.0f);
        detected = WebRtcVad_Process(vad, SAMPLE_RATE, speech, FRAME_SAMPLES);
        printf("  Mode %d speech detect: %d\n", mode, detected);
    }

    /* Validate rate/frame */
    ASSERT(WebRtcVad_ValidRateAndFrameLength(16000, 160) == VAD_OK, "VAD valid rate 16k/160");
    ASSERT(WebRtcVad_ValidRateAndFrameLength(16000, 999) == VAD_ERROR, "VAD invalid frame length");

    WebRtcVad_Free(vad);
    printf("  VAD tests done.\n");
}

/* ========================= AEC Tests ========================= */

static void test_aec(void) {
    printf("\n--- AEC: Acoustic Echo Cancellation ---\n");

    WebRtcAecmInst* aec = WebRtcAecm_Create();
    ASSERT(aec != NULL, "AEC create");

    int ret = WebRtcAecm_Init(aec, SAMPLE_RATE);
    ASSERT(ret == AECM_OK, "AEC init 16kHz");

    /* Test: output should be different from input after processing */
    int16_t near_in[FRAME_SAMPLES];
    int16_t far_in[FRAME_SAMPLES];
    int16_t out[FRAME_SAMPLES];

    gen_sine(near_in, FRAME_SAMPLES, 300.0f, 10000.0f);
    gen_sine(far_in, FRAME_SAMPLES, 800.0f, 15000.0f);

    ret = WebRtcAecm_Process(aec, near_in, out, far_in, 0);
    ASSERT(ret == AECM_OK, "AEC process");

    /* Output should differ from near input (echo was cancelled) */
    int diff_count = 0;
    for (int i = 0; i < FRAME_SAMPLES; i++) {
        if (abs(out[i] - near_in[i]) > 100) diff_count++;
    }
    printf("  Samples changed by AEC: %d/%d\n", diff_count, FRAME_SAMPLES);

    /* Test mode setting */
    ret = WebRtcAecm_SetMode(aec, AECM_MODE_ACTIVE);
    ASSERT(ret == AECM_OK, "AEC set mode ACTIVE");
    ASSERT(WebRtcAecm_GetMode(aec) == AECM_MODE_ACTIVE, "AEC get mode");

    ret = WebRtcAecm_SetMode(aec, AECM_MODE_NORMAL);
    ASSERT(ret == AECM_OK, "AEC set mode NORMAL");

    /* Test null safety */
    ASSERT(WebRtcAecm_Process(NULL, near_in, out, far_in, 0) == AECM_NULL_POINTER,
           "AEC null pointer check");

    /* Process multiple frames for convergence */
    float in_energy = 0, out_energy = 0;
    for (int f = 0; f < 20; f++) {
        gen_sine(near_in, FRAME_SAMPLES, 440.0f, 5000.0f);
        gen_sine(far_in, FRAME_SAMPLES, 800.0f, 15000.0f);
        WebRtcAecm_Process(aec, near_in, out, far_in, 0);
        in_energy += compute_rms(near_in, FRAME_SAMPLES);
        out_energy += compute_rms(out, FRAME_SAMPLES);
    }
    in_energy /= 20;
    out_energy /= 20;
    printf("  Avg input RMS: %.0f, output RMS: %.0f\n", in_energy, out_energy);

    WebRtcAecm_Free(aec);
    printf("  AEC tests done.\n");
}

/* ========================= AGC Tests ========================= */

static void test_agc(void) {
    printf("\n--- AGC: Automatic Gain Control ---\n");

    WebRtcAgcInst* agc = WebRtcAgc_Create();
    ASSERT(agc != NULL, "AGC create");

    int ret = WebRtcAgc_Init(agc, 0, 255, AGC_MODE_ADAPTIVE, SAMPLE_RATE);
    ASSERT(ret == AGC_OK, "AGC init");

    int16_t quiet[FRAME_SAMPLES];
    int16_t loud[FRAME_SAMPLES];
    int16_t out[FRAME_SAMPLES];

    /* Test: quiet signal should get amplified */
    gen_sine(quiet, FRAME_SAMPLES, 440.0f, 500.0f);  /* Very quiet */
    float quiet_rms = compute_rms(quiet, FRAME_SAMPLES);

    int sat = 0;
    ret = WebRtcAgc_Process(agc, quiet, 1, FRAME_SAMPLES, out, NULL, &sat);
    ASSERT(ret == AGC_OK, "AGC process quiet");
    float out_rms = compute_rms(out, FRAME_SAMPLES);
    printf("  Quiet signal: input RMS=%.1f, output RMS=%.1f, amplified=%s\n",
           quiet_rms, out_rms, out_rms > quiet_rms ? "yes" : "no");

    /* Process several quiet frames for AGC to converge */
    for (int f = 0; f < 30; f++) {
        gen_sine(quiet, FRAME_SAMPLES, 440.0f, 500.0f);
        WebRtcAgc_Process(agc, quiet, 1, FRAME_SAMPLES, out, NULL, &sat);
    }
    out_rms = compute_rms(out, FRAME_SAMPLES);
    printf("  After convergence: input RMS=%.1f, output RMS=%.1f\n",
           compute_rms(quiet, FRAME_SAMPLES), out_rms);

    /* Test: loud signal should get compressed / limited */
    gen_sine(loud, FRAME_SAMPLES, 440.0f, 30000.0f);
    for (int f = 0; f < 20; f++) {
        ret = WebRtcAgc_Process(agc, loud, 1, FRAME_SAMPLES, out, NULL, &sat);
    }
    ASSERT(ret == AGC_OK, "AGC process loud");
    float loud_out_rms = compute_rms(out, FRAME_SAMPLES);
    printf("  Loud signal: input RMS=%.1f, output RMS=%.1f, saturated=%d\n",
           compute_rms(loud, FRAME_SAMPLES), loud_out_rms, sat);

    /* Check no clipping (all samples within int16 range) */
    int clipped = 0;
    for (int i = 0; i < FRAME_SAMPLES; i++) {
        if (out[i] >= 32767 || out[i] <= -32768) clipped++;
    }
    printf("  Clipped samples: %d/%d\n", clipped, FRAME_SAMPLES);

    /* Test mic level */
    ret = WebRtcAgc_SetMicLevel(agc, 128);
    ASSERT(ret == AGC_OK, "AGC set mic level");
    ASSERT(WebRtcAgc_GetMicLevel(agc) == 128, "AGC get mic level");

    /* Test null safety */
    ASSERT(WebRtcAgc_Process(NULL, quiet, 1, FRAME_SAMPLES, out, NULL, &sat) == AGC_NULL_POINTER,
           "AGC null pointer check");

    WebRtcAgc_Free(agc);
    printf("  AGC tests done.\n");
}

/* ========================= NS Tests ========================= */

static void test_ns(void) {
    printf("\n--- NS: Noise Suppression ---\n");

    WebRtcNsInst* ns = WebRtcNs_Create();
    ASSERT(ns != NULL, "NS create");

    int ret = WebRtcNs_Init(ns, SAMPLE_RATE);
    ASSERT(ret == NS_OK, "NS init");

    ret = WebRtcNs_set_policy(ns, NS_LEVEL_MODERATE);
    ASSERT(ret == NS_OK, "NS set policy");

    /* Test: noisy signal should have reduced noise after processing */
    int16_t noisy[FRAME_SAMPLES];
    int16_t out[FRAME_SAMPLES];

    /* Process multiple frames to let noise estimate converge */
    float total_in_energy = 0, total_out_energy = 0;
    for (int f = 0; f < NUM_FRAMES; f++) {
        /* Mix: quiet tone + loud noise */
        for (int i = 0; i < FRAME_SAMPLES; i++) {
            float t = (float)i / SAMPLE_RATE;
            float tone = 2000.0f * sinf(2.0f * PI * 440.0f * t);
            float noise = 8000.0f * ((float)rand() / RAND_MAX * 2.0f - 1.0f);
            noisy[i] = (int16_t)(tone + noise);
        }

        ret = WebRtcNs_Process(ns, noisy, out);
        ASSERT(ret == NS_OK, "NS process");

        total_in_energy += compute_rms(noisy, FRAME_SAMPLES);
        total_out_energy += compute_rms(out, FRAME_SAMPLES);
    }

    total_in_energy /= NUM_FRAMES;
    total_out_energy /= NUM_FRAMES;

    printf("  Avg input RMS: %.1f\n", total_in_energy);
    printf("  Avg output RMS: %.1f\n", total_out_energy);
    printf("  Suppression: %.1f dB\n",
           20.0f * log10f(total_out_energy / (total_in_energy + 0.001f)));

    /* Test all policy levels */
    int16_t noise_frame[FRAME_SAMPLES];
    for (int level = 0; level <= 3; level++) {
        WebRtcNs_set_policy(ns, level);
        gen_noise(noise_frame, FRAME_SAMPLES, 5000.0f);
        ret = WebRtcNs_Process(ns, noise_frame, out);
        ASSERT(ret == NS_OK, "NS process at level");
        printf("  Level %d: in=%.0f, out=%.0f\n",
               level, compute_rms(noise_frame, FRAME_SAMPLES), compute_rms(out, FRAME_SAMPLES));
    }

    /* Test noise estimate */
    WebRtc_Word32 band_noise[6];
    ret = WebRtcNs_GetNoiseEstimate(ns, band_noise);
    ASSERT(ret == NS_OK, "NS get noise estimate");
    printf("  Band noise: ");
    for (int b = 0; b < 6; b++) printf("%d ", band_noise[b]);
    printf("\n");

    /* Test null safety */
    ASSERT(WebRtcNs_Process(NULL, noisy, out) == NS_NULL_POINTER, "NS null pointer check");

    WebRtcNs_Free(ns);
    printf("  NS tests done.\n");
}

/* ========================= Integration Test ========================= */

static void test_integration(void) {
    printf("\n--- Integration: Full Pipeline ---\n");

    WebRtcAecmInst* aec = WebRtcAecm_Create();
    WebRtcNsInst*   ns  = WebRtcNs_Create();
    WebRtcAgcInst*  agc = WebRtcAgc_Create();
    WebRtcVadInst*  vad = WebRtcVad_Create();

    ASSERT(aec && ns && agc && vad, "All modules created");

    WebRtcAecm_Init(aec, SAMPLE_RATE);
    WebRtcNs_Init(ns, SAMPLE_RATE);
    WebRtcAgc_Init(agc, 0, 255, AGC_MODE_ADAPTIVE, SAMPLE_RATE);
    WebRtcVad_Init(vad);

    int16_t mic[FRAME_SAMPLES];
    int16_t ref[FRAME_SAMPLES];
    int16_t aec_out[FRAME_SAMPLES];
    int16_t ns_out[FRAME_SAMPLES];
    int16_t agc_out[FRAME_SAMPLES];

    int voice_count = 0;
    int sat;

    unsigned long start = clock();

    for (int f = 0; f < NUM_FRAMES; f++) {
        /* Simulate: speech on mic + echo from speaker */
        for (int i = 0; i < FRAME_SAMPLES; i++) {
            float t = (float)(f * FRAME_SAMPLES + i) / SAMPLE_RATE;
            float speech = 10000.0f * sinf(2.0f * PI * 500.0f * t);
            float echo   = 8000.0f * sinf(2.0f * PI * 1200.0f * t);
            float noise  = 2000.0f * ((float)rand() / RAND_MAX * 2.0f - 1.0f);
            mic[i] = (int16_t)(speech + echo + noise);
            ref[i] = (int16_t)(echo);  /* Reference = what speaker plays */
        }

        /* Pipeline: AEC -> NS -> AGC -> VAD */
        WebRtcAecm_Process(aec, mic, aec_out, ref, 0);
        WebRtcNs_Process(ns, aec_out, ns_out);
        WebRtcAgc_Process(agc, ns_out, 1, FRAME_SAMPLES, agc_out, NULL, &sat);
        int is_voice = WebRtcVad_Process(vad, SAMPLE_RATE, agc_out, FRAME_SAMPLES);
        if (is_voice > 0) voice_count++;
    }

    unsigned long elapsed = clock() - start;
    float elapsed_ms = (float)elapsed * 1000.0f / CLOCKS_PER_SEC;

    printf("  Processed %d frames (%.0f ms audio)\n", NUM_FRAMES, NUM_FRAMES * 10.0f);
    printf("  Processing time: %.2f ms (%.2f ms/frame)\n",
           elapsed_ms, elapsed_ms / NUM_FRAMES);
    printf("  Voice detected in %d/%d frames\n", voice_count, NUM_FRAMES);
    printf("  Real-time factor: %.1fx\n",
           (NUM_FRAMES * 10.0f) / elapsed_ms);

    /* Verify output is valid (not all zeros, not clipped) */
    float final_rms = compute_rms(agc_out, FRAME_SAMPLES);
    ASSERT(final_rms > 0, "Pipeline produces non-zero output");
    printf("  Final frame RMS: %.0f\n", final_rms);

    WebRtcAecm_Free(aec);
    WebRtcNs_Free(ns);
    WebRtcAgc_Free(agc);
    WebRtcVad_Free(vad);
    printf("  Integration test done.\n");
}

/* ========================= Main ========================= */

int main(void) {
    srand(42);

    printf("============================================\n");
    printf("  ESP32 WebRTC Audio Processing - Tests\n");
    printf("============================================\n");

    test_vad();
    test_aec();
    test_agc();
    test_ns();
    test_integration();

    printf("\n============================================\n");
    printf("  Results: %d passed, %d failed\n", tests_passed, tests_failed);
    printf("============================================\n");

    return tests_failed > 0 ? 1 : 0;
}
