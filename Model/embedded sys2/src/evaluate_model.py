"""
Phase 16, 17, 18, 19, 20 & 25: Model Evaluation, Visualizations & Metadata
- Evaluates on completely unseen test groups
- Computes multi-class metrics, confusion matrix, false-positive/negative rates
- Evaluates source-wise performance (Dataset 1 vs Dataset 2)
- Generates:
  - reports/confusion_matrix.png
  - reports/feature_importance.png
  - reports/decision_tree.png
  - reports/decision_tree_rules.txt
  - models/model_metadata.json
"""

import os
import json
import joblib
import datetime
import pandas as pd
import numpy as np
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import seaborn as sns
from sklearn.tree import plot_tree, export_text
from sklearn.metrics import classification_report, confusion_matrix, accuracy_score, precision_recall_fscore_support

def evaluate_and_generate_reports(model_path, split_csv_path, reports_dir, models_dir):
    print("========================================================")
    print("Model Evaluation on Unseen Test Groups")
    print("========================================================")
    
    clf = joblib.load(model_path)
    df = pd.read_csv(split_csv_path)
    
    with open(os.path.join(models_dir, "feature_names.json"), "r") as f:
        feature_cols = json.load(f)
        
    test_df = df[df["split"] == "test"].copy()
    train_df = df[df["split"] == "train"].copy()
    val_df = df[df["split"] == "val"].copy()
    
    X_test = test_df[feature_cols].values
    y_test = test_df["project_label"].values
    
    classes_present = sorted(list(np.unique(y_test)))
    
    # Predict
    y_pred = clf.predict(X_test)
    y_prob = clf.predict_proba(X_test) if hasattr(clf, "predict_proba") else None
    
    acc = accuracy_score(y_test, y_pred)
    prec_macro, rec_macro, f1_macro, _ = precision_recall_fscore_support(y_test, y_pred, average="macro", zero_division=0)
    prec_wt, rec_wt, f1_wt, _ = precision_recall_fscore_support(y_test, y_pred, average="weighted", zero_division=0)
    
    print(f"\nOverall Unseen Test Accuracy:    {acc * 100:.2f}%")
    print(f"Overall Weighted F1-score:      {f1_wt:.4f}")
    print(f"Overall Macro F1-score:         {f1_macro:.4f}")
    
    # Detailed classification report
    report_dict = classification_report(y_test, y_pred, output_dict=True, zero_division=0)
    report_text = classification_report(y_test, y_pred, zero_division=0)
    print("\n--- Per-Class Classification Report ---")
    print(report_text)
    
    # Confusion Matrix
    cm = confusion_matrix(y_test, y_pred, labels=classes_present)
    cm_df = pd.DataFrame(cm, index=classes_present, columns=classes_present)
    print("--- Confusion Matrix ---")
    print(cm_df)
    
    # False Alarm Analysis (Specifically for CRASH_FALL)
    crash_label = "CRASH_FALL"
    if crash_label in classes_present:
        crash_idx = classes_present.index(crash_label)
        tp_crash = cm[crash_idx, crash_idx]
        fn_crash = cm[crash_idx, :].sum() - tp_crash
        fp_crash = cm[:, crash_idx].sum() - tp_crash
        tn_crash = cm.sum() - (tp_crash + fn_crash + fp_crash)
        
        crash_recall = tp_crash / (tp_crash + fn_crash) if (tp_crash + fn_crash) > 0 else 0.0
        crash_precision = tp_crash / (tp_crash + fp_crash) if (tp_crash + fp_crash) > 0 else 0.0
        crash_fpr = fp_crash / (fp_crash + tn_crash) if (fp_crash + tn_crash) > 0 else 0.0
        crash_fnr = fn_crash / (fn_crash + tp_crash) if (fn_crash + tp_crash) > 0 else 0.0
        
        print("\n--- CRASH_FALL Critical Safety Analysis ---")
        print(f"  CRASH_FALL Total True Events (Support): {tp_crash + fn_crash}")
        print(f"  CRASH_FALL True Positives Detected:     {tp_crash}")
        print(f"  CRASH_FALL False Negatives (Missed):    {fn_crash} (FNR: {crash_fnr*100:.2f}%)")
        print(f"  CRASH_FALL Recall (Sensitivity):        {crash_recall*100:.2f}%")
        print(f"  CRASH_FALL Precision:                   {crash_precision*100:.2f}%")
        print(f"  Non-Crash Events False Alarms (FP):     {fp_crash} (FPR: {crash_fpr*100:.2f}%)")
        
        print("\n  False Alarm Breakdown by Non-Crash Class:")
        for non_crash_cls in classes_present:
            if non_crash_cls != crash_label:
                cls_idx = classes_present.index(non_crash_cls)
                fp_from_cls = cm[cls_idx, crash_idx]
                tot_cls = cm[cls_idx, :].sum()
                pct_fa = (fp_from_cls / tot_cls) * 100 if tot_cls > 0 else 0.0
                print(f"    - {non_crash_cls:<15}: {fp_from_cls:>2} of {tot_cls:>2} misclassified as CRASH_FALL ({pct_fa:>5.1f}%)")

    # Source-wise evaluation
    print("\n--- Source-Wise Evaluation ---")
    source_results = []
    for src in sorted(test_df["source_dataset"].unique()):
        sub = test_df[test_df["source_dataset"] == src]
        y_sub_true = sub["project_label"].values
        y_sub_pred = clf.predict(sub[feature_cols].values)
        sub_rep = classification_report(y_sub_true, y_sub_pred, output_dict=True, zero_division=0)
        for cls_name in sub_rep:
            if cls_name not in ["accuracy", "macro avg", "weighted avg"]:
                source_results.append({
                    "source_dataset": src,
                    "class": cls_name,
                    "precision": sub_rep[cls_name]["precision"],
                    "recall": sub_rep[cls_name]["recall"],
                    "f1": sub_rep[cls_name]["f1-score"],
                    "support": sub_rep[cls_name]["support"]
                })
    src_df = pd.DataFrame(source_results)
    print(src_df.to_string(index=False))

    # Feature Importance
    importances = clf.feature_importances_
    feat_imp_df = pd.DataFrame({
        "feature": feature_cols,
        "importance": importances
    }).sort_values(by="importance", ascending=False).reset_index(drop=True)
    
    print("\n--- Feature Importance Table ---")
    print(feat_imp_df.to_string(index=False))
    
    # 1. Save Confusion Matrix Plot
    plt.figure(figsize=(7, 6))
    sns.heatmap(cm_df, annot=True, fmt="d", cmap="Blues", cbar=False,
                annot_kws={"size": 13, "weight": "bold"})
    plt.title("Confusion Matrix - Unseen Test Groups\n(Single Decision Tree)", fontsize=13, fontweight="bold", pad=12)
    plt.xlabel("Predicted Class", fontsize=11, fontweight="bold")
    plt.ylabel("Ground Truth Class", fontsize=11, fontweight="bold")
    plt.tight_layout()
    cm_path = os.path.join(reports_dir, "confusion_matrix.png")
    plt.savefig(cm_path, dpi=300)
    plt.close()
    print(f"\nSaved confusion matrix plot to {cm_path}")
    
    # 2. Save Feature Importance Plot
    plt.figure(figsize=(8, 6))
    active_feat = feat_imp_df[feat_imp_df["importance"] > 0].sort_values(by="importance", ascending=True)
    colors = ["#2b5c8f" if i < len(active_feat)-1 else "#d95f02" for i in range(len(active_feat))]
    plt.barh(active_feat["feature"], active_feat["importance"], color=colors, edgecolor="black", alpha=0.85)
    plt.title("Decision Tree Feature Importance", fontsize=13, fontweight="bold", pad=12)
    plt.xlabel("Gini Importance (Normalized)", fontsize=11, fontweight="bold")
    plt.grid(axis="x", linestyle="--", alpha=0.7)
    plt.tight_layout()
    fi_path = os.path.join(reports_dir, "feature_importance.png")
    plt.savefig(fi_path, dpi=300)
    plt.close()
    print(f"Saved feature importance plot to {fi_path}")

    # 3. Save Decision Tree Visualization
    plt.figure(figsize=(20, 10))
    plot_tree(
        clf,
        feature_names=feature_cols,
        class_names=clf.classes_,
        filled=True,
        rounded=True,
        fontsize=9,
        precision=2
    )
    plt.title("Decision Tree Architecture (Max Depth = 4)", fontsize=16, fontweight="bold", pad=14)
    plt.tight_layout()
    tree_path = os.path.join(reports_dir, "decision_tree.png")
    plt.savefig(tree_path, dpi=300)
    plt.close()
    print(f"Saved decision tree plot to {tree_path}")
    
    # 4. Save Textual Tree Rules
    tree_rules = export_text(clf, feature_names=feature_cols)
    rules_path = os.path.join(reports_dir, "decision_tree_rules.txt")
    with open(rules_path, "w", encoding="utf-8") as f:
        f.write("DECISION TREE TEXTUAL RULES\n")
        f.write("=" * 60 + "\n")
        f.write(tree_rules)
    print(f"Saved decision tree textual rules to {rules_path}")
    
    # 5. Save Model Metadata
    metadata = {
        "model_type": "sklearn.tree.DecisionTreeClassifier",
        "model_parameters": clf.get_params(),
        "selected_hyperparameters": {
            "max_depth": int(clf.max_depth),
            "min_samples_leaf": int(clf.min_samples_leaf),
            "min_samples_split": int(clf.min_samples_split),
            "criterion": clf.criterion,
            "class_weight": clf.class_weight,
            "random_state": clf.random_state
        },
        "feature_names": feature_cols,
        "target_classes": list(clf.classes_),
        "training_dataset_sources": ["Dataset-1 (Extreme manoeuvres)", "Dataset-2 (Falls scenarios)"],
        "preprocessing_version": "1.0.0",
        "training_date": datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S"),
        "dataset_size_records": int(len(df)),
        "split_sizes_windows": {
            "train": int(len(train_df)),
            "validation": int(len(val_df)),
            "test": int(len(test_df))
        },
        "test_evaluation_metrics": {
            "accuracy": float(acc),
            "macro_f1": float(f1_macro),
            "weighted_f1": float(f1_wt),
            "per_class": report_dict,
            "crash_fall_safety": {
                "recall": float(crash_recall),
                "precision": float(crash_precision),
                "false_positive_rate": float(crash_fpr),
                "false_negative_rate": float(crash_fnr)
            }
        },
        "feature_importances": feat_imp_df.to_dict(orient="records")
    }
    
    meta_path = os.path.join(models_dir, "model_metadata.json")
    with open(meta_path, "w", encoding="utf-8") as f:
        json.dump(metadata, f, indent=2)
    print(f"Saved model metadata to {meta_path}")

def main():
    model_path = os.path.join("models", "decision_tree_model.joblib")
    split_csv = os.path.join("data", "combined", "final_features_with_splits.csv")
    reports_dir = "reports"
    models_dir = "models"
    
    evaluate_and_generate_reports(model_path, split_csv, reports_dir, models_dir)

if __name__ == "__main__":
    main()
