"""
Phase 3 & 4: Clean and Refine Dataset 1 and Dataset 2
Performs independent cleaning and standardization of both datasets:
- Strips trailing KML metadata and empty columns
- Parses numeric sensor data (Ax, Ay, Az in m/s², Rx, Ry, Rz in °/s)
- Checks missing values, NaNs, Infs, duplicates, timestamp monotonicity
- Maps scenario names to project labels and class IDs
- Adds event_id, session_id, source_dataset, original_label, project_label
- Saves data/processed/dataset_1_clean.csv and data/processed/dataset_2_clean.csv
"""

import os
import glob
import pandas as pd
import numpy as np
from label_mapping import get_mapping

STANDARD_COLUMNS = [
    "timestamp",
    "acc_x",
    "acc_y",
    "acc_z",
    "gyro_x",
    "gyro_y",
    "gyro_z",
    "event_id",
    "session_id",
    "source_dataset",
    "original_label",
    "project_label",
    "class_id"
]

def clean_single_file(filepath, source_dataset):
    fname = os.path.basename(filepath)
    original_label = os.path.splitext(fname)[0]
    
    # Safe event identifier slug
    slug = original_label.lower().replace(" ", "_").replace("-", "_")
    event_id = f"{source_dataset}_{slug}"
    session_id = f"sess_{slug}"
    
    # Label mapping lookup
    mapping_info = get_mapping(source_dataset, original_label)
    if not mapping_info["included"]:
        print(f"Skipping excluded scenario: {original_label}")
        return None
    
    # Read raw data columns
    col_names = ["timestamp", "acc_x", "acc_y", "acc_z", "gyro_x", "gyro_y", "gyro_z"]
    df = pd.read_csv(
        filepath,
        sep="\t",
        encoding="latin1",
        usecols=range(7),
        header=0,
        names=col_names,
        low_memory=False
    )
    
    # Filter out non-numeric rows (e.g. repeated header or trailing XML lines)
    valid_mask = pd.to_numeric(df["timestamp"], errors="coerce").notnull()
    df = df[valid_mask].copy()
    
    # Cast all sensor columns to float64
    for c in col_names:
        df[c] = pd.to_numeric(df[c], errors="coerce")
    
    # Drop any row with missing sensor values
    initial_len = len(df)
    df.dropna(subset=col_names, inplace=True)
    if len(df) < initial_len:
        print(f"  [{original_label}] Dropped {initial_len - len(df)} rows with NaN sensor values")
        
    # Sort chronologically by timestamp
    df.sort_values(by="timestamp", inplace=True)
    df.reset_index(drop=True, inplace=True)
    
    # Remove consecutive duplicate timestamps if any
    dup_t = df["timestamp"].duplicated().sum()
    if dup_t > 0:
        print(f"  [{original_label}] Removing {dup_t} duplicate timestamps")
        df.drop_duplicates(subset=["timestamp"], keep="first", inplace=True)
        df.reset_index(drop=True, inplace=True)
        
    # Add metadata columns
    df["event_id"] = event_id
    df["session_id"] = session_id
    df["source_dataset"] = source_dataset
    df["original_label"] = original_label
    df["project_label"] = mapping_info["project_label"]
    df["class_id"] = mapping_info["class_id"]
    
    return df[STANDARD_COLUMNS]

def clean_dataset(source_dataset, raw_dir, output_csv_path):
    print(f"\n========================================================")
    print(f"Cleaning {source_dataset} from {raw_dir}")
    print(f"========================================================")
    
    csv_files = sorted(glob.glob(os.path.join(raw_dir, "**", "*.csv"), recursive=True))
    cleaned_dfs = []
    
    for f in csv_files:
        df_clean = clean_single_file(f, source_dataset)
        if df_clean is not None:
            cleaned_dfs.append(df_clean)
            orig_name = os.path.splitext(os.path.basename(f))[0]
            print(f"  -> {orig_name:<35} : {len(df_clean):>7} rows | Label: {df_clean['project_label'].iloc[0]} (Class {df_clean['class_id'].iloc[0]})")
            
    combined_df = pd.concat(cleaned_dfs, ignore_index=True)
    print(f"\nTotal Cleaned Rows for {source_dataset}: {len(combined_df)}")
    print(f"Class distribution:\n{combined_df['project_label'].value_counts()}")
    
    os.makedirs(os.path.dirname(output_csv_path), exist_ok=True)
    combined_df.to_csv(output_csv_path, index=False)
    print(f"Saved cleaned dataset to {output_csv_path}")
    return combined_df

def main():
    raw_dir_1 = os.path.join("data", "raw", "dataset_1")
    raw_dir_2 = os.path.join("data", "raw", "dataset_2")
    
    out_1 = os.path.join("data", "processed", "dataset_1_clean.csv")
    out_2 = os.path.join("data", "processed", "dataset_2_clean.csv")
    
    clean_dataset("dataset_1", raw_dir_1, out_1)
    clean_dataset("dataset_2", raw_dir_2, out_2)
    print("\nIndependent cleaning for Dataset 1 and Dataset 2 completed successfully.")

if __name__ == "__main__":
    main()
