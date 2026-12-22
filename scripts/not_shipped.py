"""What the build puts into its folder and the distribution leaves there.

Read by build_installer_folder.py, which fills the zip and the installer, and by sbom/generate_sbom.py, which
describes what they hold.
"""

# source/common.props copies every DLL of vcpkg into the build folder. These are for the test programs alone.
NOT_SHIPPED = {'gtest.dll', 'gtest_main.dll', 'gmock.dll', 'gmock_main.dll'}


def is_shipped(file_name):
    return file_name.lower() not in NOT_SHIPPED
