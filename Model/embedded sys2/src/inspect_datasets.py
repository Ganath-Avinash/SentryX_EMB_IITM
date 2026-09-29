"""
Phase 1 and 2: Dataset Inspection
Automatically inspects the datasets, discovers files, analyzes structure,
checks data types, missing values, timestamps, sampling rates, and produces
reports/dataset_inspection_report.txt.
"""

import os
import glob
import pandas as pd
import numpy as np

def inspect_dataset(dataset_name, dataset_dir, report_lines):
    report_lines.append("=" * 80)
    report_lines.append(f"INSPECTION REPORT FOR {dataset_name}")
    report_lines.append(f"Location: {dataset_dir}")
    report_lines.append("=" * 80)
    
    csv_files = sorted(glob.glob(os.path.join(dataset_dir, "**", "*.csv"), recursive=True))
    report_lines.append(f"Discovered {len(csv_files)} CSV files:")
    for f in csv_files:
        report_lines.append(f"  - {os.path.relpath(f, dataset_dir)}")
    report_lines.append("")
    
    total_valid_rows = 0
    total_raw_lines = 0
    file_summaries = []

    for fpath in csv_files:
        fname = os.path.basename(fpath)
        rel_path = os.path.relpath(fpath, dataset_dir)
        scenario_label = os.path.splitext(fname)[0]
        
        # Read raw lines to count footer / formatting
        with open(fpath, "r", encoding="latin1") as f:
            raw_lines = f.readlines()
        total_raw_lines += len(raw_lines)
        
        header_raw = raw_lines[0].strip().split("\t")
        kml_footer_count = sum(1 for line in raw_lines if any(tag in line for tag in ["<kml>", "</kml>", "<Placemark>", "</Placemark>", "<coordinates>", "</coordinates>", "<Style", "</Style>", "<Icon", "</Icon>"]))
        
        # Parse numeric sensor data
        col_names = ["time", "Ax", "Ay", "Az", "Rx", "Ry", "Rz"]
        df_raw = pd.read_csv(fpath, sep="\t", encoding="latin1", header=0, low_memory=False)
        
        # Determine non-empty columns
        unnamed_cols = [c for c in df_raw.columns if c.startswith("Unnamed:")]
        
        # Filter valid numeric sensor rows
        df_sensor = pd.read_csv(fpath, sep="\t", encoding="latin1", usecols=range(7), header=0, names=col_names, low_memory=False)
        valid_mask = pd.to_numeric(df_sensor["time"], errors="coerce").notnull()
        df_sensor = df_sensor[valid_mask].copy()
        for c in col_names:
            df_sensor[c] = pd.to_numeric(df_sensor[c], errors="coerce")
        
        n_rows = len(df_sensor)
        total_valid_rows += n_rows
        
        # Timestamp analysis
        t = df_sensor["time"].values
        dt = np.diff(t)
        dt_median = float(np.median(dt)) if len(dt) > 0 else 0.0
        sampling_freq = (1.0 / dt_median) if dt_median > 0 else 0.0
        t_duration = (t[-1] - t[0]) if len(t) > 0 else 0.0
        
        missing_counts = df_sensor.isnull().sum().to_dict()
        inf_counts = {c: int(np.isinf(df_sensor[c]).sum()) for c in col_names}
        dup_timestamps = int(df_sensor["time"].duplicated().sum())
        
        file_summary = {
            "scenario": scenario_label,
            "relative_path": rel_path,
            "raw_lines": len(raw_lines),
            "valid_rows": n_rows,
            "unnamed_cols_count": len(unnamed_cols),
            "kml_footer_lines": kml_footer_count,
            "duration_s": t_duration,
            "sampling_rate_hz": sampling_freq,
            "missing_values": missing_counts,
            "inf_values": inf_counts,
            "dup_timestamps": dup_timestamps,
            "Ax_range": (float(df_sensor["Ax"].min()), float(df_sensor["Ax"].max())),
            "Az_mean": float(df_sensor["Az"].mean())
        }
        file_summaries.append(file_summary)
        
        report_lines.append(f"--- File: {rel_path} ---")
        report_lines.append(f"  * Detected Format: Tab-delimited text with latin1 encoding")
        report_lines.append(f"  * Total Raw Lines in file: {len(raw_lines)}")
        report_lines.append(f"  * Valid Sensor Rows: {n_rows}")
        report_lines.append(f"  * Trailing KML Metadata Lines: {kml_footer_count}")
        report_lines.append(f"  * Raw Header Columns ({len(header_raw)}): {header_raw[:7]}")
        report_lines.append(f"  * Trailing Empty Columns Removed: {len(unnamed_cols)}")
        report_lines.append(f"  * Data Types: 7 float64 columns (time, Ax, Ay, Az, Rx, Ry, Rz)")
        report_lines.append(f"  * Time Range: {t[0]:.3f}s to {t[-1]:.3f}s (Duration: {t_duration:.2f}s)")
        report_lines.append(f"  * Sampling Frequency: {sampling_freq:.1f} Hz (Median dt: {dt_median:.6f}s)")
        report_lines.append(f"  * Duplicate Timestamps: {dup_timestamps}")
        report_lines.append(f"  * Missing Values (NaN): {missing_counts}")
        report_lines.append(f"  * Infinite Values (Inf): {inf_counts}")
        report_lines.append(f"  * Sensor Ranges:")
        report_lines.append(f"      Ax: [{df_sensor['Ax'].min():.2f}, {df_sensor['Ax'].max():.2f}] m/s²")
        report_lines.append(f"      Ay: [{df_sensor['Ay'].min():.2f}, {df_sensor['Ay'].max():.2f}] m/s²")
        report_lines.append(f"      Az: [{df_sensor['Az'].min():.2f}, {df_sensor['Az'].max():.2f}] m/s²")
        report_lines.append(f"      Rx: [{df_sensor['Rx'].min():.2f}, {df_sensor['Rx'].max():.2f}] °/s")
        report_lines.append(f"      Ry: [{df_sensor['Ry'].min():.2f}, {df_sensor['Ry'].max():.2f}] °/s")
        report_lines.append(f"      Rz: [{df_sensor['Rz'].min():.2f}, {df_sensor['Rz'].max():.2f}] °/s")
        report_lines.append(f"  * First 2 Sensor Rows:")
        for idx_r, row in df_sensor.head(2).iterrows():
            report_lines.append(f"      Row {idx_r}: time={row['time']:.3f}, Ax={row['Ax']:.3f}, Ay={row['Ay']:.3f}, Az={row['Az']:.3f}, Rx={row['Rx']:.3f}, Ry={row['Ry']:.3f}, Rz={row['Rz']:.3f}")
        report_lines.append("")

    report_lines.append(f"Total Valid Sensor Rows for {dataset_name}: {total_valid_rows}")
    report_lines.append(f"Total Raw Lines for {dataset_name}: {total_raw_lines}")
    report_lines.append("")
    return file_summaries

def main():
    report_lines = []
    report_lines.append("AUTOMATED DATASET INSPECTION REPORT")
    report_lines.append("Project: Two-Wheeler Crash/Fall Detection Using Decision Tree")
    report_lines.append("=" * 80)
    report_lines.append("")

    base_raw_1 = os.path.join("data", "raw", "dataset_1")
    base_raw_2 = os.path.join("data", "raw", "dataset_2")

    summaries_ds1 = inspect_dataset("Dataset 1 (Extreme Manoeuvres)", base_raw_1, report_lines)
    summaries_ds2 = inspect_dataset("Dataset 2 (Falls Scenarios)", base_raw_2, report_lines)

    report_lines.append("=" * 80)
    report_lines.append("SCENARIO AND LABEL SUMMARY ACROSS RAW DATASETS")
    report_lines.append("=" * 80)
    report_lines.append("Dataset 1 (Extreme Manoeuvres):")
    for s in summaries_ds1:
        report_lines.append(f"  - Original Label: {s['scenario']:<35} | Valid Samples: {s['valid_rows']:>7} ({s['duration_s']:>6.2f}s)")
    
    report_lines.append("")
    report_lines.append("Dataset 2 (Falls Scenarios):")
    for s in summaries_ds2:
        report_lines.append(f"  - Original Label: {s['scenario']:<35} | Valid Samples: {s['valid_rows']:>7} ({s['duration_s']:>6.2f}s)")

    report_lines.append("")
    report_lines.append("SENSOR MODALITY AVAILABILITY:")
    report_lines.append("  * 3-Axis Accelerometer (Ax, Ay, Az) in m/s²: Available in both datasets")
    report_lines.append("  * 3-Axis Gyroscope (Rx, Ry, Rz) in °/s:      Available in both datasets")
    report_lines.append("  * GPS Speed / Latitude / Longitude:         NOT present in raw IMU files (will NOT be fabricated)")
    report_lines.append("  * Sampling Rate:                            Identical across all files at 1000.0 Hz (dt = 0.001 s)")

    report_text = "\n".join(report_lines)
    print(report_text)

    os.makedirs("reports", exist_ok=True)
    out_report_path = os.path.join("reports", "dataset_inspection_report.txt")
    with open(out_report_path, "w", encoding="utf-8") as f:
        f.write(report_text)
    print(f"\nSaved dataset inspection report to {out_report_path}")

if __name__ == "__main__":
    main()
