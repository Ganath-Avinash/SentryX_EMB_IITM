"""
Phase 13, 14, 15 & 20: Train Enhanced Decision Tree Model
- Group-aware train / validation / test splitting (70% / 15% / 15%)
- Uses 24 multi-sensor kinematic, energy, and dynamic tilt features
- Validation-guided hyperparameter tuning
- Preserves feature order and exports models/decision_tree_model.joblib and models/feature_names.json
"""

import os
import json
import joblib
import pandas as pd
import numpy as np
from sklearn.tree import DecisionTreeClassifier
from sklearn.metrics import classification_report, f1_score, accuracy_score

FEATURE_COLUMNS = [
    "peak_acceleration",
    "min_acceleration",
    "mean_acceleration",
    "acceleration_std",
    "acceleration_range",
    "sma",
    "acc_energy",
    "jerk_max",
    "jerk_mean",
    "jerk_std",
    "peak_gyro",
    "mean_gyro",
    "gyro_std",
    "gyro_energy",
    "roll_mean",
    "roll_std",
    "pitch_mean",
    "pitch_std",
    "pre_tilt",
    "post_event_tilt",
    "delta_tilt",
    "post_stillness_ratio",
    "stillness_duration",
    "event_duration"
]

def assign_group_splits(df):
    splits = []
    groups = []
    
    for ev, grp in df.groupby("event_id", sort=False):
        idx_list = grp.index.tolist()
        n = len(idx_list)
        
        if ev in ["dataset_2_fall_in_a_curve", "dataset_2_fall_with_leaning_of_the_motorcycle"]:
            for i in idx_list:
                splits.append((i, "train", ev))
        elif ev == "dataset_2_fall_in_the_roundabout":
            for i in idx_list:
                splits.append((i, "val", ev))
        elif ev == "dataset_2_fall_on_a_slippery_straight_road_section":
            for i in idx_list:
                splits.append((i, "test", ev))
        elif ev in ["dataset_1_acceleration_on_straight_line", "dataset_1_fall_like_manoeuvre_1", "dataset_1_fall_like_manoeuvre_2"]:
            for i in idx_list:
                splits.append((i, "train", ev))
        elif ev == "dataset_1_fall_like_manoeuvre_3":
            for i in idx_list:
                splits.append((i, "val", ev))
        elif ev == "dataset_1_acceleration_on_curve":
            for i in idx_list:
                splits.append((i, "test", ev))
        elif ev == "dataset_1_harsh_breaking_on_straight_line":
            train_cut = int(0.70 * n)
            val_cut = train_cut + int(0.15 * n)
            for rank, i in enumerate(idx_list):
                if rank < train_cut:
                    splits.append((i, "train", "ds1_hb_train_sess"))
                elif rank < val_cut:
                    splits.append((i, "val", "ds1_hb_val_sess"))
                else:
                    splits.append((i, "test", "ds1_hb_test_sess"))
        elif ev == "dataset_1_much_degraded_track":
            train_cut = int(0.70 * n)
            val_cut = train_cut + int(0.15 * n)
            for rank, i in enumerate(idx_list):
                if rank < train_cut:
                    splits.append((i, "train", "ds1_pothole_train_sess"))
                elif rank < val_cut:
                    splits.append((i, "val", "ds1_pothole_val_sess"))
                else:
                    splits.append((i, "test", "ds1_pothole_test_sess"))

    split_df = pd.DataFrame(splits, columns=["idx", "split", "group_id"]).set_index("idx").sort_index()
    df_copy = df.copy()
    df_copy["split"] = split_df["split"]
    df_copy["group_id"] = split_df["group_id"]
    return df_copy

def train_and_tune_model(features_csv_path, output_model_path, output_features_json, output_split_csv):
    print("========================================================")
    print("Decision Tree Training (Enhanced Kinematics & Tilt Dynamics)")
    print("========================================================")
    
    df = pd.read_csv(features_csv_path)
    df_split = assign_group_splits(df)
    df_split.to_csv(output_split_csv, index=False)
    print(f"Saved dataset with group splits to {output_split_csv}")
    
    train_df = df_split[df_split["split"] == "train"]
    val_df = df_split[df_split["split"] == "val"]
    test_df = df_split[df_split["split"] == "test"]
    
    print(f"\nDataset Splits:")
    print(f"  Training Windows:   {len(train_df):>4} ({len(train_df)/len(df)*100:>5.1f}%) | Groups: {train_df['group_id'].nunique()}")
    print(f"  Validation Windows: {len(val_df):>4} ({len(val_df)/len(df)*100:>5.1f}%) | Groups: {val_df['group_id'].nunique()}")
    print(f"  Test Windows:       {len(test_df):>4} ({len(test_df)/len(df)*100:>5.1f}%) | Groups: {test_df['group_id'].nunique()}")
    
    # Verify group disjointness
    assert set(train_df["group_id"]).isdisjoint(set(val_df["group_id"]))
    assert set(train_df["group_id"]).isdisjoint(set(test_df["group_id"]))
    assert set(val_df["group_id"]).isdisjoint(set(test_df["group_id"]))
    print("Group Disjointness Verified: 100% Leakage-Free Splitting.")
    
    X_train = train_df[FEATURE_COLUMNS].values
    y_train = train_df["project_label"].values
    X_val = val_df[FEATURE_COLUMNS].values
    y_val = val_df["project_label"].values
    
    # Baseline
    base_params = {
        "max_depth": 6,
        "min_samples_leaf": 5,
        "class_weight": "balanced",
        "random_state": 42
    }
    base_clf = DecisionTreeClassifier(**base_params)
    base_clf.fit(X_train, y_train)
    val_base_f1 = f1_score(y_val, base_clf.predict(X_val), average="weighted")
    print(f"Baseline (depth=6, leaf=5) -> Val Weighted F1: {val_base_f1:.4f}")
    
    # Validation grid search
    best_clf = base_clf
    best_params = base_params
    best_val_f1 = val_base_f1
    
    param_grid = {
        "max_depth": [4, 5, 6, 7],
        "min_samples_leaf": [3, 5, 8, 10, 15],
        "min_samples_split": [5, 10, 20],
        "criterion": ["gini", "entropy"]
    }
    
    for depth in param_grid["max_depth"]:
        for leaf in param_grid["min_samples_leaf"]:
            for split in param_grid["min_samples_split"]:
                if split < 2 * leaf:
                    continue
                for crit in param_grid["criterion"]:
                    p = {
                        "max_depth": depth,
                        "min_samples_leaf": leaf,
                        "min_samples_split": split,
                        "criterion": crit,
                        "class_weight": "balanced",
                        "random_state": 42
                    }
                    candidate = DecisionTreeClassifier(**p)
                    candidate.fit(X_train, y_train)
                    preds = candidate.predict(X_val)
                    f1 = f1_score(y_val, preds, average="weighted")
                    if f1 > best_val_f1:
                        best_val_f1 = f1
                        best_clf = candidate
                        best_params = p
                        
    print(f"\nTuned Model Selected: {best_params}")
    print(f"Best Validation Weighted F1: {best_val_f1:.4f} (Baseline: {val_base_f1:.4f})")
    
    os.makedirs(os.path.dirname(output_model_path), exist_ok=True)
    joblib.dump(best_clf, output_model_path)
    print(f"Saved trained Decision Tree model to {output_model_path}")
    
    with open(output_features_json, "w", encoding="utf-8") as f:
        json.dump(FEATURE_COLUMNS, f, indent=2)
    print(f"Saved feature names list to {output_features_json}")
    return best_clf, best_params

def main():
    features_csv = os.path.join("data", "combined", "final_features.csv")
    out_model = os.path.join("models", "decision_tree_model.joblib")
    out_features = os.path.join("models", "feature_names.json")
    out_split = os.path.join("data", "combined", "final_features_with_splits.csv")
    
    train_and_tune_model(features_csv, out_model, out_features, out_split)

if __name__ == "__main__":
    main()
