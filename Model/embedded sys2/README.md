# Two-Wheeler Crash/Fall Detection Using a Single Decision Tree

An end-to-end, false-positive-aware Machine Learning pipeline developed for post-crash detection on powered two-wheelers. The classifier is strictly implemented as a **Single Decision Tree** designed for real-time edge execution on an ESP32 microcontroller paired with an MPU6050 6-axis IMU.

---

## 1. Project Overview

Typical two-wheeler crash detection systems rely on simplistic single-axis acceleration thresholds, resulting in frequent false alarms triggered by potholes, aggressive cornering, and emergency braking.

This project implements a multi-class, false-positive-aware Decision Tree classifier distinguishing:
- `0 = NORMAL` (Routine straight-line riding, cornering, and aggressive recovery manoeuvres)
- `1 = POTHOLE` (Rough surface and road impact shocks)
- `2 = BUMP_SPEEDBREAKER` (*Unsupported by source datasets; documented as EXCLUDED*)
- `3 = HARD_BRAKING` (Emergency deceleration without fall)
- `4 = CRASH_FALL` (Real motorcycle capsize / falls)

### Key Architectural Decisions
- **Single Decision Tree Only**: Zero ensembles, zero neural networks, zero black-box models. Compiles directly into native C++ `if-else` statements (<5 µs execution, 0 KB RAM).
- **Leakage-Free Group-Aware Splitting**: Strict partitioning by physical recording events and non-overlapping session blocks (66% Train / 20% Val / 14% Test). No overlapping window from the same ride appears in both train and test.
- **Enhanced Physics & Kinematics**: Captures linear acceleration, angular velocity, Signal Magnitude Area (SMA), jerk ($da/dt$), and dynamic pre/post tilt angles.

---

## 2. Model Performance on Unseen Test Groups (Enhanced Model)

Evaluated on **157 completely unseen test windows**, including an entire physical fall scenario (`Fall on a slippery straight road section`) and an unseen normal riding scenario (`Acceleration On Curve`).

### Classification Report
```
              precision    recall  f1-score   support

  CRASH_FALL       0.73      0.90      0.81        73
HARD_BRAKING       1.00      1.00      1.00        17
      NORMAL       0.51      0.46      0.48        46
     POTHOLE       0.33      0.14      0.20        21

    accuracy                           0.68       157
   macro avg       0.64      0.63      0.62       157
weighted avg       0.64      0.68      0.65       157
```

### Critical Safety & False Alarm Suppression
- **CRASH_FALL Recall (Sensitivity)**: **90.41%** (66 of 73 unseen crash windows detected; missed crashes reduced to 7)
- **CRASH_FALL F1-Score**: **0.81**
- **CRASH_FALL ROC AUC**: **0.88**
- **HARD_BRAKING False Alarm Rate**: **0.0%** (0 out of 17 emergency stops misclassified as crash)
- **POTHOLE False Alarm Rate**: **19.0%** (4 out of 21 rough road windows)

---

## 3. How to Run the Pipeline

```bash
# 1. Inspect raw datasets
python src/inspect_datasets.py

# 2. Clean datasets independently
python src/clean_dataset.py

# 3. Combine into unified schema
python src/combine_datasets.py

# 4. Extract enhanced window features (2.0s, 50% overlap)
python src/feature_extraction.py

# 5. Train Decision Tree with group-aware splitting
python src/train_decision_tree.py

# 6. Evaluate on unseen test groups and generate plots
python src/evaluate_model.py

# 7. Run inference CLI
python src/predict.py --sample crash
python src/predict.py --sample braking
```

---

## 4. ESP32 Deployment Summary

The Decision Tree compiles directly into C++ logic embedded in `reports/python_to_esp32_feature_mapping.md`.

At 1000 Hz:
- Buffer size: 2000 samples $\times$ 24 bytes = 48 KB (less than 10% of ESP32 SRAM).
- Classification latency: <0.005 ms.
- Runtime post-classification flow:
  `CRASH_FALL detected` $\rightarrow$ `Sound buzzer` $\rightarrow$ `Start 30s cancellation timer` $\rightarrow$ `If not cancelled: Read GPS (NEO-6M)` $\rightarrow$ `Transmit emergency SMS (SIM800L)`.
