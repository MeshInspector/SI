"""Auth API of the environment the build was made for, read from
source/Settings/GeneralConfig.json the way the app resolves it (WebSettings.cpp).

Used by scripts/devops/auth-for-tests.py: it signs in through the same auth-api the app uses, so
the tokens it hands over are the ones the app can renew.
"""
from pathlib import Path

import json5

CONFIG_PATH = Path(__file__).resolve().parents[2] / "source" / "Settings" / "GeneralConfig.json"


def load_auth_api_url(config_path: Path = CONFIG_PATH) -> tuple[str, str]:
    """Return (environment name, base url of auth-api: WebApiUrl + "/auth")."""
    with open(config_path, encoding="utf-8") as config_file:
        services = json5.load(config_file)["technical"]["WebServices"]
    env_name = services["Environment"]
    environment = services.get(env_name)
    if not environment:
        raise SystemExit(f"{config_path}: no technical.WebServices.{env_name} block")
    return env_name, environment["WebApiUrl"].rstrip("/") + "/auth"
