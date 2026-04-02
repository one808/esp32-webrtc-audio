/*
 * ESP32 WebRTC Audio Processing - Basic Example
 *
 * Demonstrates the full audio pipeline:
 *   AEC -> NS -> AGC -> VAD
 *
 * Hardware: ESP32 + I2S microphone (INMP441) + I2S speaker (MAX98357A)
 * Framework: Arduino via PlatformIO
 *
 * Wiring (default I2S pins for ESP32):
 *   I2S Mic (INMP441):
 *     SCK  -> GPIO 14
 *     WS   -> GPIO 15
 *     SD   -> GPIO 32
 *     L/R  -> GND (left channel)
 *
 *   I2S Speaker (MAX98357A):
 *     BCLK -> GPIO 26
 *     LRC  -> GPIO 25
 *     DIN  -> GPIO 22
 */

#include <Arduino.h>
#include <driver/i2s.h>
#include <WebRTC_Audio.h>

/* ---- Pin Configuration ---- */
#define I2S_MIC_BCK_PIN    14
#define I2S_MIC_WS_PIN     15
#define I2S_MIC_DATA_PIN   32

#define I2S_SPK_BCK_PIN    26
#define I2S_SPK_WS_PIN     25
#define I2S_SPK_DATA_PIN   22

/* ---- Audio Configuration ---- */
#define SAMPLE_RATE        16000
#define FRAME_SAMPLES      160    /* 10ms at 16kHz */
#define I2S_BUFFER_SIZE    512

/* ---- Global Objects ---- */
WebRtcAudioPipeline audioPipeline;

/* Audio buffers */
int16_t micBuffer[FRAME_SAMPLES];
int16_t refBuffer[FRAME_SAMPLES];    /* Reference/playback signal */
int16_t outBuffer[FRAME_SAMPLES];

/* ---- I2S Configuration ---- */
void setupI2S() {
    /* I2S Microphone (RX) */
    i2s_config_t mic_config = {
        .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX),
        .sample_rate = SAMPLE_RATE,
        .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
        .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count = 4,
        .dma_buf_len = I2S_BUFFER_SIZE,
        .use_apll = false,
        .tx_desc_auto_clear = false,
        .fixed_mclk = 0
    };

    i2s_pin_config_t mic_pins = {
        .bck_io_num = I2S_MIC_BCK_PIN,
        .ws_io_num = I2S_MIC_WS_PIN,
        .data_out_num = I2S_PIN_NO_CHANGE,
        .data_in_num = I2S_MIC_DATA_PIN
    };

    i2s_driver_install(I2S_NUM_0, &mic_config, 0, NULL);
    i2s_set_pin(I2S_NUM_0, &mic_pins);

    /* I2S Speaker (TX) */
    i2s_config_t spk_config = {
        .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
        .sample_rate = SAMPLE_RATE,
        .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
        .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count = 4,
        .dma_buf_len = I2S_BUFFER_SIZE,
        .use_apll = false,
        .tx_desc_auto_clear = true,
        .fixed_mclk = 0
    };

    i2s_pin_config_t spk_pins = {
        .bck_io_num = I2S_SPK_BCK_PIN,
        .ws_io_num = I2S_SPK_WS_PIN,
        .data_out_num = I2S_SPK_DATA_PIN,
        .data_in_num = I2S_PIN_NO_CHANGE
    };

    i2s_driver_install(I2S_NUM_1, &spk_config, 0, NULL);
    i2s_set_pin(I2S_NUM_1, &spk_pins);
}

/* ---- Arduino Setup ---- */
void setup() {
    Serial.begin(115200);
    Serial.println("\n=== ESP32 WebRTC Audio Pipeline ===");

    /* Initialize I2S */
    setupI2S();
    Serial.println("I2S initialized");

    /* Initialize audio pipeline */
    if (!audioPipeline.begin(SAMPLE_RATE)) {
        Serial.println("ERROR: Failed to initialize audio pipeline!");
        while (1) delay(1000);
    }
    Serial.println("Audio pipeline initialized (AEC + NS + AGC + VAD)");

    /* Configure modules */
    audioPipeline.setAecMode(AECM_MODE_NORMAL);
    audioPipeline.setNsLevel(NS_LEVEL_MODERATE);
    audioPipeline.setVadMode(VAD_MODE_NORMAL);

    Serial.println("Processing audio... (10ms frames at 16kHz)");
}

/* ---- Main Loop ---- */
void loop() {
    size_t bytesRead = 0;

    /* Read microphone */
    i2s_read(I2S_NUM_0, micBuffer, FRAME_SAMPLES * sizeof(int16_t), &bytesRead, portMAX_DELAY);

    /* Read reference signal (what's playing on speaker) */
    /* In a real application, this would be the audio you're sending to the speaker.
     * For echo cancellation to work, the reference signal must be the exact audio
     * being played through the speaker so the AEC can subtract the echo. */
    /* TODO: Fill refBuffer with your playback/reference signal */

    /* Process through pipeline */
    unsigned long startUs = micros();
    audioPipeline.process(micBuffer, refBuffer, outBuffer);
    unsigned long elapsedUs = micros() - startUs;

    /* Write processed audio to speaker (or send elsewhere) */
    size_t bytesWritten = 0;
    i2s_write(I2S_NUM_1, outBuffer, FRAME_SAMPLES * sizeof(int16_t), &bytesWritten, portMAX_DELAY);

    /* Print diagnostics every 500ms */
    static unsigned long lastPrint = 0;
    if (millis() - lastPrint > 500) {
        Serial.printf("Voice: %s | Level: %d | Process time: %lu us\n",
                      audioPipeline.hasVoice() ? "YES" : "no ",
                      audioPipeline.getSignalLevel(),
                      elapsedUs);
        lastPrint = millis();
    }
}
