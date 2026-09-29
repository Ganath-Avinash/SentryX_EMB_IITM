#ifndef CRASH_MODEL_H
#define CRASH_MODEL_H

#include <stdint.h>
#include <stdbool.h>

/**
 * ============================================================================
 * TWO-WHEELER CRASH DETECTION TINYML CLASSIFIER
 * ============================================================================
 * Model Architecture: Interpretable Single Decision Tree (max_depth = 4)
 * Hardware Target: ESP32 DevKit v1 (Xtensa dual-core 32-bit LX6 @ 240 MHz)
 * Dependencies: None (pure C/C++, 0 KB heap memory, no TFLM runtime required)
 * Inference Latency: < 0.005 ms (< 5 microseconds on ESP32 @ 240 MHz)
 * RAM Footprint: 0 bytes heap, 0 bytes global state (pure re-entrant functions)
 *
 * Training Dataset: 1,140,201 raw sensor samples across 11 driving scenarios
 * (EMB-Dataset: Extreme Manoeuvres & Real Falls)
 *
 * Binary Classifier Metrics (CRASH vs NON_CRASH):
 *   - Test Accuracy:    83.44%
 *   - Crash Precision:  85.07%
 *   - Crash Recall:     78.08%
 *   - Specificity:      89.99% (Non-crash rejection)
 *   - ROC AUC:          0.9317
 *
 * Multi-Class Classifier Metrics:
 *   - Overall Accuracy: 68.15%
 *   - Crash Recall:     90.41%
 * ============================================================================
 */

#ifdef __cplusplus
extern "C" {
#endif

// ============================================================================
// Class Enumerations
// ============================================================================

typedef enum {
    CLASS_NON_CRASH = 0,
    CLASS_CRASH     = 1
} BinaryCrashClass;

typedef enum {
    CLASS_CRASH_FALL   = 0,
    CLASS_HARD_BRAKING = 1,
    CLASS_NORMAL       = 2,
    CLASS_POTHOLE      = 3
} MultiCrashClass;

// ============================================================================
// Feature Structures
// ============================================================================

/**
 * Features required for the 6-feature Binary Crash Classifier.
 * Extracted over a 2.0-second sliding window.
 */
typedef struct {
    float roll_mean;             // Mean roll angle in degrees (atan2(Ay, Az) * 180 / PI)
    float sma;                   // Signal Magnitude Area in m/s^2 (mean(|Ax| + |Ay| + |Az|))
    float mean_acceleration;     // Mean acceleration vector magnitude in m/s^2
    float post_stillness_ratio;  // Fraction of post-event window in stillness [0.0 - 1.0]
    float jerk_mean;             // Mean rate of change of acceleration in m/s^3
    float pitch_mean;            // Mean pitch angle in degrees (atan2(-Ax, hypot(Ay, Az)) * 180 / PI)
} BinaryCrashFeatures;

/**
 * Features required for the 9-feature Multi-Class Classifier.
 * Extracted over a 2.0-second sliding window.
 */
typedef struct {
    float peak_acceleration;     // Max acceleration magnitude in m/s^2
    float min_acceleration;      // Min acceleration magnitude in m/s^2
    float mean_acceleration;     // Mean acceleration magnitude in m/s^2
    float sma;                   // Signal Magnitude Area in m/s^2
    float jerk_mean;             // Mean jerk in m/s^3
    float roll_mean;             // Mean roll angle in degrees
    float pitch_mean;            // Mean pitch angle in degrees
    float pitch_std;             // Standard deviation of pitch angle
    float pre_tilt;              // Mean tilt angle in first 500 ms (degrees)
} MultiCrashFeatures;

// ============================================================================
// Classifier 1: Binary Decision Tree (Optimized for Crash/Non-Crash Detection)
// ============================================================================
/**
 * @brief Classifies a 2.0s sensor window as CRASH (1) or NON_CRASH (0).
 *
 * Trained strictly on group-aware splits.
 * Uses 6 kinematic and posture features.
 *
 * @param roll_mean             Mean roll angle in degrees
 * @param sma                   Signal Magnitude Area (m/s^2)
 * @param mean_acceleration     Mean acceleration magnitude (m/s^2)
 * @param post_stillness_ratio  Post-event stillness ratio [0.0 - 1.0]
 * @param jerk_mean             Mean jerk (m/s^3)
 * @param pitch_mean            Mean pitch angle in degrees
 * @return BinaryCrashClass     CLASS_CRASH (1) or CLASS_NON_CRASH (0)
 */
static inline BinaryCrashClass classify_crash_binary(
    float roll_mean,
    float sma,
    float mean_acceleration,
    float post_stillness_ratio,
    float jerk_mean,
    float pitch_mean
) {
    if (sma <= 9.79500771f) {
        return CLASS_CRASH;
    } else {
        if (roll_mean <= 0.36366887f) {
            if (mean_acceleration <= 9.69898939f) {
                return CLASS_NON_CRASH;
            } else {
                if (post_stillness_ratio <= 0.97996792f) {
                    if (jerk_mean <= 35.09357071f) {
                        return CLASS_NON_CRASH;
                    } else {
                        return CLASS_CRASH;
                    }
                } else {
                    // post_stillness_ratio > 0.98
                    // Both sub-branches lead to CRASH:
                    // if (roll_mean <= 0.33668295f) return CLASS_CRASH;
                    // else return CLASS_CRASH;
                    return CLASS_CRASH;
                }
            }
        } else {
            // roll_mean > 0.36366887f
            if (roll_mean <= 0.40835382f) {
                if (pitch_mean <= 0.28970776f) {
                    if (mean_acceleration <= 10.72741890f) {
                        return CLASS_CRASH;
                    } else {
                        return CLASS_NON_CRASH;
                    }
                } else {
                    return CLASS_NON_CRASH;
                }
            } else {
                // roll_mean > 0.40835382f
                return CLASS_NON_CRASH;
            }
        }
    }
}

/**
 * @brief Convenience wrapper for Binary Classifier taking feature struct.
 */
static inline BinaryCrashClass classify_crash_binary_struct(const BinaryCrashFeatures* f) {
    return classify_crash_binary(
        f->roll_mean,
        f->sma,
        f->mean_acceleration,
        f->post_stillness_ratio,
        f->jerk_mean,
        f->pitch_mean
    );
}

// ============================================================================
// Classifier 2: Multi-Class Decision Tree (NORMAL, POTHOLE, HARD_BRAKING, CRASH)
// ============================================================================
/**
 * @brief Classifies a 2.0s window into one of 4 operational classes.
 *
 * @param peak_acceleration  Max acceleration magnitude (m/s^2)
 * @param min_acceleration   Min acceleration magnitude (m/s^2)
 * @param mean_acceleration  Mean acceleration magnitude (m/s^2)
 * @param sma                Signal magnitude area (m/s^2)
 * @param jerk_mean          Mean jerk (m/s^3)
 * @param roll_mean          Mean roll angle in degrees
 * @param pitch_mean         Mean pitch angle in degrees
 * @param pitch_std          Standard deviation of pitch angle
 * @param pre_tilt           Pre-event tilt angle in degrees
 * @return MultiCrashClass   CLASS_CRASH_FALL (0), CLASS_HARD_BRAKING (1),
 *                           CLASS_NORMAL (2), or CLASS_POTHOLE (3)
 */
static inline MultiCrashClass classify_crash_multiclass(
    float peak_acceleration,
    float min_acceleration,
    float mean_acceleration,
    float sma,
    float jerk_mean,
    float roll_mean,
    float pitch_mean,
    float pitch_std,
    float pre_tilt
) {
    if (peak_acceleration <= 16.57333469f) {
        if (pitch_mean <= 0.28975266f) {
            if (sma <= 10.36007595f) {
                return CLASS_CRASH_FALL;
            } else {
                if (roll_mean <= 0.40835382f) {
                    return CLASS_CRASH_FALL;
                } else {
                    return CLASS_NORMAL;
                }
            }
        } else {
            // pitch_mean > 0.28975266f
            if (jerk_mean <= 28.64598083f) {
                if (mean_acceleration <= 9.96840477f) {
                    return CLASS_HARD_BRAKING;
                } else {
                    return CLASS_NORMAL;
                }
            } else {
                if (pitch_std <= 7.57224560f) {
                    return CLASS_NORMAL;
                } else {
                    return CLASS_POTHOLE;
                }
            }
        }
    } else {
        // peak_acceleration > 16.57333469f
        if (pre_tilt <= 8.37655067f) {
            return CLASS_CRASH_FALL;
        } else {
            if (min_acceleration <= 7.02358484f) {
                return CLASS_POTHOLE;
            } else {
                return CLASS_NORMAL;
            }
        }
    }
}

/**
 * @brief Convenience wrapper for Multi-Class Classifier taking feature struct.
 */
static inline MultiCrashClass classify_crash_multiclass_struct(const MultiCrashFeatures* f) {
    return classify_crash_multiclass(
        f->peak_acceleration,
        f->min_acceleration,
        f->mean_acceleration,
        f->sma,
        f->jerk_mean,
        f->roll_mean,
        f->pitch_mean,
        f->pitch_std,
        f->pre_tilt
    );
}

// ============================================================================
// String Formatter Helpers
// ============================================================================

static inline const char* get_binary_class_name(BinaryCrashClass cls) {
    switch (cls) {
        case CLASS_CRASH:     return "CRASH";
        case CLASS_NON_CRASH: return "NON_CRASH";
        default:              return "UNKNOWN";
    }
}

static inline const char* get_multiclass_name(MultiCrashClass cls) {
    switch (cls) {
        case CLASS_CRASH_FALL:   return "CRASH_FALL";
        case CLASS_HARD_BRAKING: return "HARD_BRAKING";
        case CLASS_NORMAL:       return "NORMAL";
        case CLASS_POTHOLE:      return "POTHOLE";
        default:                 return "UNKNOWN";
    }
}

#ifdef __cplusplus
}
#endif

#endif // CRASH_MODEL_H
