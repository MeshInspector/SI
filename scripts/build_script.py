import os
import subprocess
import sys


def find_msbuild():
    """Locate MSBuild.exe via vswhere, which is bundled with every VS Installer.

    Hardcoding `…\\Microsoft Visual Studio\\2022\\Community\\…` is brittle: newer
    VS versions bump the major-version folder past 2022 (e.g. VS2026), so any
    literal year breaks. vswhere returns the installation path of whatever VS is
    actually installed.
    """
    program_files_x86 = os.environ.get('ProgramFiles(x86)', r'C:\Program Files (x86)')
    vswhere = os.path.join(program_files_x86, 'Microsoft Visual Studio', 'Installer', 'vswhere.exe')
    if not os.path.exists(vswhere):
        return None
    try:
        install_path = subprocess.check_output(
            [vswhere, '-latest', '-prerelease', '-products', '*',
             '-requires', 'Microsoft.Component.MSBuild',
             '-property', 'installationPath'],
            text=True,
        ).strip()
    except subprocess.CalledProcessError:
        return None
    if not install_path:
        return None
    msbuild = os.path.join(install_path, 'MSBuild', 'Current', 'Bin', 'MSBuild.exe')
    return msbuild if os.path.exists(msbuild) else None


if __name__ == '__main__':
    configuration = 'Release'
    solution = 'SmileInspectorDental.sln'
    if len(sys.argv) > 1 and sys.argv[1] == 'Debug':
        configuration = 'Debug'

    if len(sys.argv) > 2:
        solution = sys.argv[2]

    msbuild_path = find_msbuild()
    if msbuild_path is None:
        print("MSBuild not found via vswhere. Make sure Visual Studio (or Build Tools) with the MSBuild component is installed.")
        sys.exit(1)

    build_cmd = f'"{msbuild_path}" source\\{solution} -m -p:Configuration={configuration}'

    print(build_cmd)
    res = os.system(build_cmd)

    sys.exit(res)
