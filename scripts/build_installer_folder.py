import sys
import os
import enum
import shutil
import glob
from pathlib import Path
from pathlib import PureWindowsPath

from not_shipped import is_shipped

print ('Number of arguments:', len(sys.argv), 'arguments.')
print ('Argument List:', str(sys.argv))

# Configuration
files_to_install = []
files_to_install.append('\\*.dll')
files_to_install.append('\\*.exe')
files_to_install.append('\\meshlib')
files_to_install.append('\\resource')  # html_template of the case summary report included
files_to_install.append('\\locale')  # compiled gettext catalogs, without them the app has no translations
files_to_install.append('\\*.ttf')
files_to_install.append('\\*.otf')
files_to_install.append('\\*.ttc')
files_to_install.append('\\*.json')
files_to_install.append('\\*.zip')

# make pathes
source_folder = os.path.normpath(os.path.join(os.path.dirname(sys.argv[1]), '..\\..\\build\\Release_x64') )
assemblies_folder = os.path.normpath( os.path.join( os.path.dirname(sys.argv[1]), '..\\..\\build\\temp\\InstallerFolder') )

if (len(sys.argv) >= 3):
  assemblies_folder = str(sys.argv[2])
# the build of another repository (OraCAD) names its own: its binaries are not under its installer's ..\..\build
if (len(sys.argv) >= 4):
  source_folder = os.path.normpath(str(sys.argv[3]))

print ('Installer assembly directory: ', assemblies_folder)
print ('Source directory: ', source_folder)


if os.path.exists(assemblies_folder):
  print ('Assembly folder is''t empty, cleaning it')
  shutil.rmtree(assemblies_folder)

os.makedirs( assemblies_folder)
  

print ('Assembly files:')
for entry in files_to_install:
  print(entry)
 
for file_pattern in files_to_install:
  #  entry = os.path.join(source_folder, file_pattern)
  entry = source_folder + file_pattern
  copyCount = 0  
  print(entry) 
  if os.path.isdir(entry):
    shutil.copytree(entry, os.path.join(assemblies_folder, os.path.basename(entry)), dirs_exist_ok=True)
    copyCount = 1
  else:
    for file in glob.glob(entry):  # to deal with wildcards
      if not is_shipped(os.path.basename(file)):
        print('Not shipped: ', file)
        continue
      copyCount+=1
      shutil.copy2(file, assemblies_folder)
  if copyCount == 0:
    print("Warning: source file {} is absent here. Is it still required?".format(entry))

print('Installer prebuild step done')


 