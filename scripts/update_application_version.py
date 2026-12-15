import os
import sys
import subprocess

base_path = os.path.dirname(os.path.abspath(__file__))
base_path = os.path.join(base_path,"..")
viewer_path =  os.path.join(base_path,"source/SmileInspectorViewer")
patient_viewer_path = os.path.join(base_path,"source/SmileInspectorPatientViewer")
console_path = os.path.join(base_path,"source/SmileInspectorConsole")
base_path = os.path.join(base_path,"source/SmileInspectorApp")

version = str(sys.argv[1])
version ="".join(c for c in version if (c.isalnum() or (c.count('.') > 0)))
commit = subprocess.check_output('git show -s --format=%h', shell=True, text=True).strip()

print(version)
print(commit)

version_template = '''
#ifdef APP_VERSION
#undef APP_VERSION
#define APP_VERSION "{}"
#endif

#ifdef SOURCE_BASE
#undef SOURCE_BASE
#define SOURCE_BASE "{}"
#endif
'''

commit = subprocess.check_output('git show -s --format=%h', shell=True, text=True).strip()

def generateVersionHeader(path, version, commit):
  versionFilePath = os.path.join(path,"si_generated_version.h")
  versionFile = open(versionFilePath,"w")
  versionFile.write(version_template.format(version, commit))
  versionFile.write("\n")
  versionFile.close()

generateVersionHeader(base_path, version, commit)
generateVersionHeader(viewer_path, version, commit)
generateVersionHeader(patient_viewer_path, version, commit)
generateVersionHeader(console_path, version, commit)
