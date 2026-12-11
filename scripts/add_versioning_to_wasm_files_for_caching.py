import os
import sys
import subprocess
import re
import gzip
import shutil

def get_commit_hash():
    """Get current git commit hash"""
    commit = subprocess.check_output('git show -s --format=%h', shell=True, text=True).strip()
    return commit

def rename_wasm_files(directory, commit_hash):
    """Rename SmileInspector and SmileInspectorViewer files (.js, .wasm, .data) with commit hash"""
    files_to_rename = [
        'SmileInspector.js',
        'SmileInspector.wasm',
        'SmileInspector.data',
        'SmileInspectorViewer.js',
        'SmileInspectorViewer.wasm',
        'SmileInspectorViewer.data',
        'SmileInspectorPatientViewer.js',
        'SmileInspectorPatientViewer.wasm',
        'SmileInspectorPatientViewer.data'
    ]

    renamed_files = {}

    for filename in files_to_rename:
        old_path = os.path.join(directory, filename)
        if os.path.exists(old_path):
            # Split filename and extension
            name, ext = os.path.splitext(filename)
            new_filename = f"{name}.{commit_hash}{ext}"
            new_path = os.path.join(directory, new_filename)

            os.rename(old_path, new_path)
            renamed_files[filename] = new_filename
            print(f"Renamed: {filename} -> {new_filename}")
        else:
            print(f"Warning: File not found: {old_path}")

    return renamed_files

def compress_wasm_files(directory, renamed_files):
    """Compress .wasm and .data files to .gz and update renamed_files dictionary"""
    compressed_files = {}
    
    for old_name, new_name in renamed_files.items():
        # Only compress .wasm and .data files
        if old_name.endswith(('.wasm', '.data')):
            file_path = os.path.join(directory, new_name)
            if os.path.exists(file_path):
                gz_path = f"{file_path}.gz"
                
                # Compress file using gzip
                with open(file_path, 'rb') as f_in:
                    with gzip.open(gz_path, 'wb', compresslevel=9) as f_out:
                        shutil.copyfileobj(f_in, f_out)
                
                # Keep original file, update dictionary with .gz extension
                gz_name = f"{new_name}.gz"
                compressed_files[old_name] = gz_name
                print(f"Compressed: {new_name} -> {gz_name}")
            else:
                print(f"Warning: File not found for compression: {file_path}")
        else:
            # Keep .js files as is
            compressed_files[old_name] = new_name
    
    return compressed_files

def update_js_file_references(directory, commit_hash, renamed_files):
    """Update references to .wasm and .data files in JavaScript files"""
    js_files_to_update = []
    
    # Add all renamed .js files to the list
    for old_name, new_name in renamed_files.items():
        if old_name.endswith('.js'):
            js_files_to_update.append(new_name)
    
    for js_file in js_files_to_update:
        js_path = os.path.join(directory, js_file)
        if not os.path.exists(js_path):
            continue
        
        with open(js_path, 'r', encoding='utf-8') as f:
            content = f.read()
        
        original_content = content
        
        # Update references for all renamed files (both SmileInspector and SmileInspectorViewer)
        for old_name, new_name in renamed_files.items():
            # Only update .wasm and .data references (not .js)
            if old_name.endswith(('.wasm', '.data')):
                # Replace original filename (e.g., "SmileInspector.wasm") with compressed version (e.g., "SmileInspector.{commit}.wasm.gz")
                content = content.replace(f'"{old_name}"', f'"{new_name}"')
                content = content.replace(f"'{old_name}'", f"'{new_name}'")
                # Also handle cases without quotes (but be careful with word boundaries)
                content = re.sub(r'\b' + re.escape(old_name) + r'\b', new_name, content)

        if content != original_content:
            with open(js_path, 'w', encoding='utf-8') as f:
                f.write(content)
            print(f"Updated references in {js_file}")
        else:
            print(f"No references to update in {js_file}")

def update_html_references(directory, commit_hash, renamed_files):
    """Update references to renamed files in index.html"""
    html_files = ['index.html', 'index_viewer.html', 'index_embedded_viewer.html', 'index_patient_viewer.html']

    for html_file in html_files:
        html_path = os.path.join(directory, html_file)
        if not os.path.exists(html_path):
            continue

        with open(html_path, 'r', encoding='utf-8') as f:
            content = f.read()

        original_content = content

        # Update references for all renamed .js files
        for old_name, new_name in renamed_files.items():
            if old_name.endswith('.js'):
                # Replace various possible formats: src=filename.js, src="filename.js", src='filename.js'
                content = content.replace(f'src={old_name}', f'src={new_name}')
                content = content.replace(f'src="{old_name}"', f'src="{new_name}"')
                content = content.replace(f"src='{old_name}'", f"src='{new_name}'")

        if content != original_content:
            with open(html_path, 'w', encoding='utf-8') as f:
                f.write(content)
            print(f"Updated references in {html_file}")
        else:
            print(f"No references to update in {html_file}")

if __name__ == "__main__":
    if len(sys.argv) < 2:
        print("Usage: python3 add_versioning_to_wasm_files_for_caching.py <directory>")
        sys.exit(1)

    directory = sys.argv[1]

    if not os.path.isdir(directory):
        print(f"Error: Directory does not exist: {directory}")
        sys.exit(1)

    commit_hash = get_commit_hash()
    print(f"Commit hash: {commit_hash}")
    print(f"Directory: {directory}")

    renamed_files = rename_wasm_files(directory, commit_hash)
    renamed_files = compress_wasm_files(directory, renamed_files)
    update_js_file_references(directory, commit_hash, renamed_files)
    update_html_references(directory, commit_hash, renamed_files)
