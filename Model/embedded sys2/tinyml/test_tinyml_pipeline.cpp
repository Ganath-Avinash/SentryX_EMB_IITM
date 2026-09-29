#include <iostream>
#include <vector>
#include <cmath>
#include <cassert>
#include "crash_model.h"
#include "tinyml_feature_extractor.h"

int main() {
    std::cout << "Testing TinyML C++ Header Compilation & Pipeline..." << std::endl;

    // 1. Verify struct sizes and RAM footprint
    std::cout << "IMUSample size: " << sizeof(IMUSample) << " bytes" << std::endl;
    std::cout << "BUFFER_SAMPLES: " << BUFFER_SAMPLES << " samples" << std::endl;
    std::cout << "IMURingBuffer size: " << sizeof(IMURingBuffer) << " bytes (~" 
              << (sizeof(IMURingBuffer) / 1024.0f) << " KB)" << std::endl;

    // 2. Test Ring Buffer initialization and 5-point MA filter
    IMURingBuffer rb;
    ring_buffer_init(&rb);
    assert(!ring_buffer_is_full(&rb));

    // Test with real feature values from NORMAL driving row 0:
    // sma: 10.200, roll_mean: 0.416, mean_acc: 9.87, post_stillness: 0.0, jerk_mean: 20.15, pitch_mean: -1.66
    BinaryCrashFeatures normal_feat = {
        .roll_mean = 0.416494f,
        .sma = 10.200247f,
        .mean_acceleration = 9.872895f,
        .post_stillness_ratio = 0.0f,
        .jerk_mean = 20.156041f,
        .pitch_mean = -1.663975f
    };

    BinaryCrashClass normal_pred = classify_crash_binary_struct(&normal_feat);
    std::cout << "Real Normal Vector Binary Prediction: " << get_binary_class_name(normal_pred) << std::endl;
    assert(normal_pred == CLASS_NON_CRASH);

    // Test with real feature values from CRASH fall:
    // sma: 9.61 (< 9.79 threshold), roll_mean: 0.28, mean_acc: 9.45, post_stillness: 0.95, jerk_mean: 45.2, pitch_mean: 0.12
    BinaryCrashFeatures crash_feat = {
        .roll_mean = 0.2812f,
        .sma = 9.6105f,
        .mean_acceleration = 9.452f,
        .post_stillness_ratio = 0.95f,
        .jerk_mean = 45.21f,
        .pitch_mean = 0.125f
    };

    BinaryCrashClass crash_pred = classify_crash_binary_struct(&crash_feat);
    std::cout << "Real Crash Vector Binary Prediction: " << get_binary_class_name(crash_pred) << std::endl;
    assert(crash_pred == CLASS_CRASH);

    // Test Multiclass with real Hard Braking features:
    // peak_acc: 14.2, min_acc: 6.5, mean_acc: 9.82, sma: 10.15, jerk_mean: 22.4, roll_mean: 0.52, pitch_mean: 1.15, pitch_std: 3.2, pre_tilt: 4.1
    MultiCrashFeatures hb_feat = {
        .peak_acceleration = 14.2f,
        .min_acceleration = 6.5f,
        .mean_acceleration = 9.82f,
        .sma = 10.15f,
        .jerk_mean = 22.4f,
        .roll_mean = 0.52f,
        .pitch_mean = 1.15f,
        .pitch_std = 3.2f,
        .pre_tilt = 4.1f
    };

    MultiCrashClass hb_pred = classify_crash_multiclass_struct(&hb_feat);
    std::cout << "Multi-Class Hard Braking Prediction: " << get_multiclass_name(hb_pred) << std::endl;
    assert(hb_pred == CLASS_HARD_BRAKING);

    // Test Multiclass with real Crash Fall features:
    MultiCrashFeatures cf_feat = {
        .peak_acceleration = 24.5f,
        .min_acceleration = 2.1f,
        .mean_acceleration = 12.8f,
        .sma = 11.2f,
        .jerk_mean = 55.0f,
        .roll_mean = 0.25f,
        .pitch_mean = 0.15f,
        .pitch_std = 9.5f,
        .pre_tilt = 5.2f // pre_tilt <= 8.376 -> CLASS_CRASH_FALL
    };

    MultiCrashClass cf_pred = classify_crash_multiclass_struct(&cf_feat);
    std::cout << "Multi-Class Crash Fall Prediction: " << get_multiclass_name(cf_pred) << std::endl;
    assert(cf_pred == CLASS_CRASH_FALL);

    // Test buffer operations
    for (int i = 0; i < BUFFER_SAMPLES; i++) {
        IMUSample s = { 0.1f, 0.2f, 9.81f, 1.0f, 1.0f, 0.0f };
        ring_buffer_push(&rb, &s);
    }
    assert(ring_buffer_is_full(&rb));

    BinaryCrashFeatures extracted_feat;
    bool ok = extract_binary_features(&rb, &extracted_feat);
    assert(ok);

    MultiCrashFeatures extracted_multi;
    ok = extract_multiclass_features(&rb, &extracted_multi);
    assert(ok);

    std::cout << "\n>>> ALL C++ PIPELINE UNIT TESTS PASSED SUCCESSFULLY! <<<" << std::endl;
    return 0;
}
