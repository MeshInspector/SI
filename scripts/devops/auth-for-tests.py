"""Write the test account's refresh token to %APPDATA%/SmileInspector/Token/.token
so the UI autotests start signed in.

The token comes from auth-api of the environment selected by
technical.WebServices.Environment in source/Settings/GeneralConfig.json - the
same endpoint the app renews it through, so whichever identity provider stands
behind it, the app accepts the token instead of hanging on the Relogin dialog.
"""
import json
import os
import sys
from pathlib import Path

import requests
from dotenv import load_dotenv

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'test_suite'))
from utils.app_auth_config import load_auth_api_url  # noqa: E402

load_dotenv()

USERNAME = os.getenv('TESTUSER_NAME')
PASSWORD = os.getenv('TESTUSER_PASSWORD')

if not USERNAME or not PASSWORD:
    raise SystemExit('TESTUSER_NAME / TESTUSER_PASSWORD are not set')

ENV_NAME, AUTH_API_URL = load_auth_api_url()
print(f'environment: {ENV_NAME}, auth-api: {AUTH_API_URL}')

response = requests.post(
    f'{AUTH_API_URL}/login',
    json={'login': USERNAME, 'password': PASSWORD},
    timeout=30,
)
if response.status_code != 200:
    raise SystemExit(f'Sign-in failed: {response.status_code} {response.text}')
refresh_token = response.json()['refreshToken']

token_dir = os.path.join(os.environ['APPDATA'], 'SmileInspector', 'Token')
Path(token_dir).mkdir(parents=True, exist_ok=True)
token_file_path = os.path.join(token_dir, '.token')
print('token path:', token_file_path)
with open(token_file_path, 'w') as token_file:
    json.dump({'endpoint': '', 'login': USERNAME, 'token': refresh_token}, token_file, indent=1)
