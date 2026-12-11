import os
import sys
import json5
import json

base_path = os.path.dirname(os.path.abspath(__file__))
base_path = os.path.join(base_path,"..")
base_config = os.path.join(base_path,"source/Settings/GeneralConfig.json")
viewer_config = os.path.join(base_path,"source/SmileInspectorViewer/SmileInspectorViewerAppConfig.json")
patient_viewer_config = os.path.join(base_path,"source/SmileInspectorPatientViewer/SmileInspectorPatientViewerAppConfig.json")

NEXT_ENV_URLS = {
  "WebAppUrl": "https://app-next.smileinspector.io/",
  "WebAuthorizationParams": {
    "BrowserAuthorizationUrl": "https://app-next.smileinspector.io/",
  },
  "WebViewerUrl": "https://viewer-next.smileinspector.io/",
}

STARSMILE_ENV_OVERRIDES = {
  "WebApiUrl": "https://api.architech-ortho.ru/v1",
  "WebPermissionsUrl": "https://api.architech-ortho.ru/v1/users/current/permissions",
  "WebConfigurationServiceUrl": "https://api.architech-ortho.ru/",
  "WebLogger": {
    "url": "https://api.architech-ortho.ru/v1/logs",
    "urlMetric": "https://api.architech-ortho.ru/v1/metrics",
  },
  "WebAuthorizationParams": {
    "UseBrowserAuthorization": False,
    "AllowSignUp": False,
    "AllowPasswordRecovery": False,
  },
}

# build targets that are the production environment with some of its fields replaced
PRODUCTION_OVERRIDES = {
  "next": NEXT_ENV_URLS,
  "starsmile": STARSMILE_ENV_OVERRIDES,
}

def authEnv(deployEnv):
  if deployEnv in PRODUCTION_OVERRIDES:
    return "production"
  return deployEnv;
  # outdated, remove soon 
  # if deployEnv == "production":
  #  return "production";
  # return "dev";

def applyOverrides(block, overrides):
  # only keys the block already has are replaced; nested objects are merged key by key
  for key, value in overrides.items():
    if key not in block:
      continue
    if isinstance(value, dict):
      if isinstance(block[key], dict):
        applyOverrides(block[key], value)
    else:
      block[key] = value

def updateConfig(config_path, auth_env):
  configFile = open(config_path, "r") 
  data = json5.load(configFile)
  configFile.close()
  try:
    # do not patch desktip auth. At least now.
    data["technical"]["WebServices"]["Environment"]=auth_env
    data["technical"]["WebServices"]["EnvironmentWasm"]=auth_env
    if deploy_env in PRODUCTION_OVERRIDES:
      production = data["technical"]["WebServices"]["production"]
      applyOverrides(production, PRODUCTION_OVERRIDES[deploy_env])
    configFile = open(config_path, "w+")
    configFile.write(json.dumps(data, indent=2))
    configFile.close()
    print(config_path, " patched")
  except:
    print('cannot patch config by path: ' + config_path )

deploy_env = str(sys.argv[1])
print("input env:", deploy_env)
target_auth_env = authEnv(deploy_env)

print("target authorization environment:", target_auth_env)

updateConfig(base_config, target_auth_env)
updateConfig(viewer_config, target_auth_env)
updateConfig(patient_viewer_config, target_auth_env)
