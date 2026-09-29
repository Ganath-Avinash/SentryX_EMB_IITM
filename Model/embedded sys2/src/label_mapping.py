"""
Phase 5 & 6: Label Validation and Mapping
Defines the mapping from original recording scenario labels to standardized
project classes, documenting evidence and inclusion/exclusion decisions.
"""

import pandas as pd

# Mapping definition table
LABEL_MAPPING = {
    # Dataset 1
    ("dataset_1", "Acceleration On Straight Line"): {
        "project_label": "NORMAL",
        "class_id": 0,
        "included": True,
        "reason": "Standard motorcycle straight-line acceleration without hazards or impacts."
    },
    ("dataset_1", "Acceleration On Curve"): {
        "project_label": "NORMAL",
        "class_id": 0,
        "included": True,
        "reason": "Routine motorcycle cornering and curve acceleration."
    },
    ("dataset_1", "Fall Like manoeuvre 1"): {
        "project_label": "NORMAL",
        "class_id": 0,
        "included": True,
        "reason": "Extreme near-fall / swerve recovery manoeuvre without crash. Included as negative class for false-positive suppression."
    },
    ("dataset_1", "Fall Like manoeuvre 2"): {
        "project_label": "NORMAL",
        "class_id": 0,
        "included": True,
        "reason": "Extreme near-fall / swerve recovery manoeuvre without crash. Included as negative class for false-positive suppression."
    },
    ("dataset_1", "Fall Like manoeuvre 3"): {
        "project_label": "NORMAL",
        "class_id": 0,
        "included": True,
        "reason": "Extreme near-fall / swerve recovery manoeuvre without crash. Included as negative class for false-positive suppression."
    },
    ("dataset_1", "Harsh breaking On Straight Line"): {
        "project_label": "HARD_BRAKING",
        "class_id": 3,
        "included": True,
        "reason": "High deceleration emergency braking without fall or crash."
    },
    ("dataset_1", "Much degraded track"): {
        "project_label": "POTHOLE",
        "class_id": 1,
        "included": True,
        "reason": "Degraded road surface / track roughness with transient road-impact shocks."
    },
    # Speedbreaker check
    ("dataset_1", "Speed breaker / Bump"): {
        "project_label": "BUMP_SPEEDBREAKER",
        "class_id": 2,
        "included": False,
        "reason": "UNSUPPORTED / EXCLUDED: No speed bump / speed breaker scenario exists in Dataset 1 or Dataset 2."
    },
    # Dataset 2
    ("dataset_2", "Fall in a curve"): {
        "project_label": "CRASH_FALL",
        "class_id": 4,
        "included": True,
        "reason": "Real motorcycle capsize / fall during cornering."
    },
    ("dataset_2", "Fall in the roundabout"): {
        "project_label": "CRASH_FALL",
        "class_id": 4,
        "included": True,
        "reason": "Real motorcycle fall / crash in roundabout."
    },
    ("dataset_2", "Fall on a slippery straight road section"): {
        "project_label": "CRASH_FALL",
        "class_id": 4,
        "included": True,
        "reason": "Real motorcycle fall on low-friction straight road."
    },
    ("dataset_2", "Fall with leaning of the motorcycle"): {
        "project_label": "CRASH_FALL",
        "class_id": 4,
        "included": True,
        "reason": "Real motorcycle fall with severe lean capsize."
    },
}

CLASS_NAMES = {
    0: "NORMAL",
    1: "POTHOLE",
    2: "BUMP_SPEEDBREAKER",
    3: "HARD_BRAKING",
    4: "CRASH_FALL"
}

def get_mapping(source_dataset, original_label):
    key = (source_dataset, original_label)
    if key in LABEL_MAPPING:
        return LABEL_MAPPING[key]
    raise ValueError(f"Unknown label '{original_label}' in dataset '{source_dataset}'")

def get_mapping_dataframe():
    rows = []
    for (src, orig), info in LABEL_MAPPING.items():
        rows.append({
            "source_dataset": src,
            "original_label": orig,
            "project_label": info["project_label"],
            "class_id": info["class_id"],
            "included": info["included"],
            "reason": info["reason"]
        })
    return pd.DataFrame(rows)

if __name__ == "__main__":
    df_map = get_mapping_dataframe()
    print("=== LABEL MAPPING TABLE ===")
    print(df_map.to_string(index=False))
