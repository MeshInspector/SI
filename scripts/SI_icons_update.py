#!/usr/bin/env python3

"""
Usage:
python3 SI_icons_update.py ~/Downloads/UGS.zip /mnt/z/Geminga/SmileInspector/source/SmileInspectorBasicUtils/resource "Upper Gingiva Scan"

Original Request:
Write a Python script SI_icons_update.py that:
1) Takes input arguments:
    - Path to zip file with icons [ZIP]
    - Path to resources directory of the application [RES]
    - Icon name to rename all found PNGs into [NAME]
2) Unzips the archive and finds all PNG files inside (including subdirectories)
3) For each PNG file:
    3a) Renames it to [NAME].png
    3b) Determines the image size and maps it to a target directory name:
        - 16x16   -> icons/X0_5
        - 24x24   -> icons/X0_75
        - 32x32   -> icons/X1
        - 96x96   -> icons/X3
        - Otherwise: print error and skip
    3c) Copies the renamed PNG into [RES]/[DIR_NAME]
    3d) Prints the final destination directory for the file
"""

import sys
import os
import zipfile
import tempfile
import shutil
from PIL import Image

# Supported height -> directory mapping
HEIGHT_TO_DIR = {
    16: "icons/X0_5",
    24: "icons/X0_75",
    32: "icons/X1",
    96: "icons/X3",
}

def main():
    if len(sys.argv) != 4:
        print("Usage: python SI_icons_update.py <ZIP> <RES> <NAME>")
        sys.exit(1)

    zip_path = sys.argv[1]
    res_path = sys.argv[2]
    icon_name = sys.argv[3]

    if not os.path.isfile(zip_path):
        print(f"Error: ZIP file does not exist: {zip_path}")
        sys.exit(1)
    if not os.path.isdir(res_path):
        print(f"Error: RES directory does not exist: {res_path}")
        sys.exit(1)

    # Create temporary directory to extract ZIP
    with tempfile.TemporaryDirectory() as temp_dir:
        with zipfile.ZipFile(zip_path, 'r') as zip_ref:
            zip_ref.extractall(temp_dir)

        # Walk through extracted files
        for root, _, files in os.walk(temp_dir):
            for file in files:
                if file.lower().endswith('.png'):
                    full_path = os.path.join(root, file)

                    try:
                        with Image.open(full_path) as img:
                            width, height = img.size
                    except Exception as e:
                        print(f"Failed to open image {file}: {e}")
                        continue

                    # Use only height to determine target directory
                    target_subdir = HEIGHT_TO_DIR.get(height)
                    if not target_subdir:
                        print(f"Unsupported image height {height} (file: {file}), skipping.")
                        continue

                    # Final target path
                    target_dir = os.path.join(res_path, target_subdir)
                    os.makedirs(target_dir, exist_ok=True)

                    # Target file path
                    renamed_file = os.path.join(target_dir, f"{icon_name}.png")

                    # Copy and rename
                    shutil.copy(full_path, renamed_file)
                    print(f"Copied to: {renamed_file}")

if __name__ == "__main__":
    main()