// On-device parity, latency and memory test for the emlearn RF model.
// Output is line-based so tools/read_results.py can parse it:
//   CASE,<i>,<expected>,<got>,<true>,<us>
//   SUMMARY,<key>=<value>,...
//   DONE
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>

#include "vectors.h"

extern "C" {
int32_t rf_t32_d8_predict(const float *features, int32_t features_length);
int rf_t32_d8_predict_proba(const float *features, int32_t features_length, float *out, int out_length);
}

static void run_test() {
  // Warm-up call so the first timing is not a cache miss on flash.
  volatile int32_t warm = rf_t32_d8_predict(VEC_X[0], VEC_FEATURES);
  (void)warm;

  int match = 0, correct_true = 0;
  int64_t total_us = 0, max_us = 0, min_us = INT64_MAX;
  size_t heap_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  size_t min_heap_before = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);

  for (int i = 0; i < VEC_COUNT; ++i) {
    int64_t t0 = esp_timer_get_time();
    int32_t got = rf_t32_d8_predict(VEC_X[i], VEC_FEATURES);
    int64_t dt = esp_timer_get_time() - t0;
    float proba[MODEL_CLASSES] = {0};
    rf_t32_d8_predict_proba(VEC_X[i], VEC_FEATURES, proba, MODEL_CLASSES);
    total_us += dt;
    if (dt > max_us) max_us = dt;
    if (dt < min_us) min_us = dt;
    if (got == VEC_EXPECTED[i]) match++;
    if (got == VEC_TRUE[i]) correct_true++;
    Serial.printf("CASE,%d,%d,%ld,%d,%lld,%.4f,%.4f,%.4f\n", i, VEC_EXPECTED[i], (long)got,
                  VEC_TRUE[i], (long long)dt, proba[0], proba[1], proba[2]);
  }

  // Repeat the whole set to get a stable mean latency.
  const int reps = 20;
  int64_t t0 = esp_timer_get_time();
  for (int r = 0; r < reps; ++r)
    for (int i = 0; i < VEC_COUNT; ++i) (void)rf_t32_d8_predict(VEC_X[i], VEC_FEATURES);
  int64_t bulk_us = esp_timer_get_time() - t0;

  Serial.printf("SUMMARY,count=%d,match=%d,true_match=%d,mean_us=%.1f,min_us=%lld,max_us=%lld,"
                "bulk_mean_us=%.2f\n",
                VEC_COUNT, match, correct_true, (double)total_us / VEC_COUNT, (long long)min_us,
                (long long)max_us, (double)bulk_us / (reps * VEC_COUNT));
  Serial.printf("SUMMARY,cpu_mhz=%u,chip=%s,rev=%d,flash_bytes=%u,sketch_bytes=%u,free_sketch_bytes=%u\n",
                (unsigned)getCpuFrequencyMhz(), ESP.getChipModel(), (int)ESP.getChipRevision(),
                (unsigned)ESP.getFlashChipSize(), (unsigned)ESP.getSketchSize(),
                (unsigned)ESP.getFreeSketchSpace());
  Serial.printf("SUMMARY,heap_free_internal=%u,heap_min_free_internal=%u,heap_free_after=%u,psram_bytes=%u\n",
                (unsigned)heap_before, (unsigned)min_heap_before,
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)ESP.getPsramSize());
  Serial.println("DONE");
}

void setup() {
  Serial.begin(115200);
  // Native USB CDC: wait up to 5 s for the host to open the port.
  uint32_t start = millis();
  while (!Serial && millis() - start < 5000) delay(10);
  delay(500);
  Serial.println("BEGIN model_test rf_t32_d8");
  run_test();
}

void loop() {
  // Re-run when the host sends 'r', so results can be read without a reset.
  if (Serial.available() && Serial.read() == 'r') {
    Serial.println("BEGIN model_test rf_t32_d8");
    run_test();
  }
  delay(20);
}
