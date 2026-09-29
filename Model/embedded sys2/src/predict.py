"""
Phase 21: Python Inference Script
Accepts a sensor feature vector, loads the trained Decision Tree and feature list,
and performs prediction, returning class ID, class name, and prediction probabilities.
"""

import os
import json
import joblib
import argparse
import numpy as np
import pandas as pd

def load_inference_artifacts(model_path="models/decision_tree_model.joblib",
                             features_path="models/feature_names.json"):
    if not os.path.exists(model_path):
        raise FileNotFoundError(f"Model file not found at: {model_path}")
    if not os.path.exists(features_path):
        raise FileNotFoundError(f"Feature names file not found at: {features_path}")
        
    clf = joblib.load(model_path)
    with open(features_path, "r", encoding="utf-8") as f:
        feature_names = json.load(f)
        
    return clf, feature_names

def predict(feature_input, model_path="models/decision_tree_model.joblib",
            features_path="models/feature_names.json"):
    """
    feature_input: can be a dict of {feature_name: value}, a pandas Series, or a list/array of values
    matching the order in feature_names.json.
    """
    clf, feature_names = load_inference_artifacts(model_path, features_path)
    
    if isinstance(feature_input, dict):
        # Extract features in exact required order
        try:
            vector = [float(feature_input[f]) for f in feature_names]
        except KeyError as e:
            raise KeyError(f"Missing required feature in input dict: {e}")
    elif isinstance(feature_input, (pd.Series, pd.DataFrame)):
        if isinstance(feature_input, pd.DataFrame):
            feature_input = feature_input.iloc[0]
        vector = [float(feature_input[f]) for f in feature_names]
    elif isinstance(feature_input, (list, tuple, np.ndarray)):
        if len(feature_input) != len(feature_names):
            raise ValueError(f"Expected vector of length {len(feature_names)}, got {len(feature_input)}")
        vector = [float(v) for v in feature_input]
    else:
        raise TypeError(f"Unsupported feature_input type: {type(feature_input)}")

    X = np.array(vector).reshape(1, -1)
    
    # Predict class
    pred_label = clf.predict(X)[0]
    
    # Predict probabilities
    probs = None
    prob_dict = {}
    if hasattr(clf, "predict_proba"):
        probs = clf.predict_proba(X)[0]
        for cls_name, p in zip(clf.classes_, probs):
            prob_dict[cls_name] = float(p)
            
    # Class ID mapping
    class_id_map = {
        "NORMAL": 0,
        "POTHOLE": 1,
        "BUMP_SPEEDBREAKER": 2,
        "HARD_BRAKING": 3,
        "CRASH_FALL": 4
    }
    class_id = class_id_map.get(pred_label, -1)
    
    return {
        "predicted_label": pred_label,
        "class_id": class_id,
        "probabilities": prob_dict,
        "input_features": dict(zip(feature_names, vector))
    }

def main():
    parser = argparse.ArgumentParser(description="Run inference using trained Decision Tree crash detector.")
    parser.add_argument("--test_row", type=int, default=None, help="Row index from test set to predict")
    parser.add_argument("--sample", type=str, default=None, choices=["normal", "crash", "braking", "pothole"],
                        help="Run predefined test sample")
    args = parser.parse_args()
    
    clf, feature_names = load_inference_artifacts()
    
    if args.test_row is not None:
        split_path = "data/combined/final_features_with_splits.csv"
        df = pd.read_csv(split_path)
        test_df = df[df["split"] == "test"].reset_index(drop=True)
        if args.test_row >= len(test_df):
            print(f"Error: test_row {args.test_row} out of bounds (max: {len(test_df)-1})")
            return
        row = test_df.iloc[args.test_row]
        print(f"--- Predicting Test Set Row {args.test_row} (True Label: {row['project_label']}) ---")
        result = predict(row)
    elif args.sample is not None:
        split_path = "data/combined/final_features_with_splits.csv"
        df = pd.read_csv(split_path)
        test_df = df[df["split"] == "test"].reset_index(drop=True)
        
        lbl_target = {
            "normal": "NORMAL",
            "crash": "CRASH_FALL",
            "braking": "HARD_BRAKING",
            "pothole": "POTHOLE"
        }[args.sample]
        sample_rows = test_df[test_df["project_label"] == lbl_target]
        if len(sample_rows) == 0:
            print(f"No sample found for label {lbl_target}")
            return
        row = sample_rows.iloc[0]
        print(f"--- Predicting Sample [{lbl_target}] from Unseen Test Set ---")
        result = predict(row)
    else:
        # Run test demonstration across all classes
        split_path = "data/combined/final_features_with_splits.csv"
        df = pd.read_csv(split_path)
        test_df = df[df["split"] == "test"].reset_index(drop=True)
        print("Running demonstration inference on sample test windows from each class:")
        for cls_target in ["NORMAL", "HARD_BRAKING", "POTHOLE", "CRASH_FALL"]:
            sample_sub = test_df[test_df["project_label"] == cls_target]
            if len(sample_sub) > 0:
                row = sample_sub.iloc[0]
                res = predict(row)
                prob_str = ", ".join([f"{k}: {v:.2f}" for k, v in res["probabilities"].items()])
                status = "MATCH" if res["predicted_label"] == cls_target else "MISMATCH"
                print(f"  True: {cls_target:<12} -> Predicted: {res['predicted_label']:<12} (Class {res['class_id']}) | [{status}] | Probs: {prob_str}")
        return

    print(f"\nPredicted class: {result['predicted_label']} (Class ID: {result['class_id']})")
    print("Class Probabilities:")
    for cls_name, p in result["probabilities"].items():
        print(f"  {cls_name:<15}: {p*100:>5.1f}%")

if __name__ == "__main__":
    main()
