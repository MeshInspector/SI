import os
import re
import sys

base_path = os.path.dirname(os.path.abspath(__file__))
base_path = os.path.join(base_path,"..")

def writeVersionInfo(basePath, wixPath, bundlePath):
  si_path = os.path.join(basePath, wixPath)
  bandle_path = os.path.join(basePath, bundlePath)

  # MSI/Burn need a plain numeric version, so take only the numeric part of the tag:
  # 'v1.15.1.8' -> '1.15.1.8'. A non-numeric ProductVersion breaks FindRelatedProducts,
  # the previous product is not recognized and never removed on upgrade.
  match = re.search(r"\d+(?:\.\d+){0,3}", str(sys.argv[1]))
  if not match:
    sys.exit("Cannot parse a version out of '{}'".format(sys.argv[1]))
  version = match.group(0)

  print(version)
  versionFilePath = os.path.join(si_path,"Version.wxi")
  versionFile = open(versionFilePath,"w")
  versionFile.write("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n")
  versionFile.write(" <Include>\n")
  versionFile.write("   <?define ProductVersion=\""+version+"\" ?>\n")
  versionFile.write(" </Include>\n")

  bundleFilePath = os.path.join(bandle_path,"Version.wxi")
  bundleFile = open(bundleFilePath,"w")
  bundleFile.write("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n")
  bundleFile.write(" <Include>\n")
  bundleFile.write("   <?define ProductVersion=\""+version+"\" ?>\n")
  bundleFile.write(" </Include>\n")

writeVersionInfo(base_path, "source\\Installer\\SmileInspectorInstaller", "source\\Installer\\Bundle")
