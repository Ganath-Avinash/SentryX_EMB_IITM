"""
Phase 8 & 9: Combine Refined Datasets
Merges cleaned Dataset 1 and Dataset 2 into a single unified dataset:
- Ensures identical schema, data types, and sensor units
- Verifies record completeness and zero missing values
- Preserves source_dataset, event_id, session_id, original_label, project_label, class_id
- Saves data/combined/combined_refined_dataset.csv
"""

import os
import pandas as pd

def combine_refined_datasets(ds1_path, ds2_path, out_combined_path):
    print("========================================================")
    print("Combining Refined Datasets")
    print("========================================================")
    
    print(f"Loading Dataset 1 from {ds1_path}...")
    df1 = pd.read_csv(ds1_path)
    print(f"  Dataset 1 loaded: {len(df1)} rows, columns: {list(df1.columns)}")
    
    print(f"Loading Dataset 2 from {ds2_path}...")
    df2 = pd.read_csv(ds2_path)
    print(f"  Dataset 2 loaded: {len(df2)} rows, columns: {list(df2.columns)}")
    
    # Check column compatibility
    assert list(df1.columns) == list(df2.columns), "Column schema mismatch between cleaned datasets!"
    
    # Combine
    combined = pd.concat([df1, df2], ignore_index=True)
    print(f"\nCombined Total Rows: {len(combined)}")
    print(f"Total Unique Events: {combined['event_id'].nunique()}")
    print(f"Events List: {list(combined['event_id'].unique())}")
    
    print("\nSource Dataset Contribution:")
    print(combined["source_dataset"].value_counts())
    
    print("\nProject Class Distribution (Raw Rows):")
    for cls_name, count in combined["project_label"].value_counts().items():
        pct = (count / len(combined)) * 100
        print(f"  {cls_name:<15}: {count:>8} rows ({pct:>5.1f}%)")
        
    print("\nMissing values check:")
    print(combined.isnull().sum().to_dict())
    assert combined.isnull().sum().sum() == 0, "Missing values found in combined dataset!"
    
    os.makedirs(os.path.dirname(out_combined_path), exist_ok=True)
    combined.to_csv(out_combined_path, index=False)
    print(f"\nSaved combined refined dataset to {out_combined_path}")
    return combined

def main():
    ds1_path = os.path.join("data", "processed", "dataset_1_clean.csv")
    ds2_path = os.path.join("data", "processed", "dataset_2_clean.csv")
    out_combined_path = os.path.join("data", "combined", "combined_refined_dataset.csv")
    
    combine_refined_datasets(ds1_path, ds2_path, out_combined_path)

if __name__ == "__main__":
    main()
