import os
import sys
import shutil
from pathlib import Path
from pathlib import PureWindowsPath

from build_script import find_msbuild

base_path = os.path.dirname(os.path.abspath(__file__))
base_path = os.path.join(base_path,"..")

installer_home = "source\\Installer\\SmileInspectorInstaller.sln"
target = ''

if len(sys.argv) > 1:
    installer_home = sys.argv[1]
if len(sys.argv) > 2:
    target = sys.argv[2]

# Locate MSBuild via vswhere instead of a hardcoded VS2022 path, so any
# installed Visual Studio version (e.g. VS2026) works. See build_script.py.
msbuild_path = find_msbuild()

# Suppress WiX ICE (Internal Consistency Evaluators) validation. ICE actions
# require the Windows Installer service, which is not accessible on headless /
# service-account build runners ("The Windows Installer Service could not be
# accessed" -> WIX0217 for ICE01, ICE02, ...). -sval maps to this MSBuild property.
suppress_ice = "-p:SuppressValidation=true"

if msbuild_path is not None:
    if len(target) > 1:
        build_cmd = f'"{msbuild_path}" {installer_home} /target:{target} -m -p:Configuration=Release -p:Platform=x64 {suppress_ice} -Restore'
    else:
        build_cmd = f'"{msbuild_path}" {installer_home} -m -p:Configuration=Release -p:Platform=x64 {suppress_ice} -Restore'
else:
    print("MSBuild not found via vswhere. Make sure Visual Studio (or Build Tools) with the MSBuild component is installed.")
    sys.exit(1)

print(build_cmd)
res = os.system(build_cmd)

# wix issue - some tempopary files are written into /obj anyway
# obj_temp_folder = os.path.join(base_path,"source\\Installer\\SmileInspectorInstaller\\obj")
# obj_temp_bundle_folder = os.path.join(base_path,"source\\Installer\\Bundle\\obj")
#
# if os.path.exists(obj_temp_folder):
#  shutil.rmtree(obj_temp_folder)
#
# if os.path.exists(obj_temp_bundle_folder):
#  shutil.rmtree(obj_temp_bundle_folder)

sys.exit(res)
