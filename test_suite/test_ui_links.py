from pathlib import Path

import requests
import pytest
from .constants import SI_APP_DIR
import json

def extract_helplinks_from_json():
    """Extracts HelpLink entries from 'Items' in the provided JSON object."""
    json_data = json.load(open(Path(SI_APP_DIR) / "SmileInspectorItems.json"))
    return [item["HelpLink"] for item in json_data.get("Items", []) if "HelpLink" in item]

@pytest.mark.parametrize("test_link", extract_helplinks_from_json())
def test_valid_web_links(test_link):
    """Tests if a web link is reachable and does not lead to a 404 or other error using extracted HelpLinks."""

    response = requests.get(test_link)
    print(f"Testing {test_link}...")
    assert response.status_code < 400, f"Link {test_link} returned status code {response.status_code}"


def test_nonexistent_page(si_website):
    """Tests if accessing a clearly non-existent page returns a 404 error."""
    url = f"https://{si_website}/thispagedoesnotexistasdfa"
    response = requests.get(url)
    assert response.status_code == 404, f"Non-existent page {url} did not return status 404, it returned {response.status_code}"
