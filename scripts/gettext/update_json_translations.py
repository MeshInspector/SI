#!/usr/bin/env python3
import json
import sys
from pathlib import Path


POT_HEADER = '''#, fuzzy
msgid ""
msgstr ""
"Language: \\n"
"Content-Type: text/plain; charset=UTF-8\\n"
"Content-Transfer-Encoding: 8bit\\n"

'''


if __name__ == "__main__":
    if len(sys.argv) < 3:
        print("Usage: update_json_translations.py POT_FILE ITEMS_JSON [ITEMS_JSON...]")
        sys.exit(0)

    pot_file = Path(sys.argv[1])
    input_jsons = [Path(p) for p in sys.argv[2:]]

    domain_name = pot_file.stem

    # Contextless records from .items.json (captions, tooltips). Aggregated
    # across all input JSONs into a single .pot so viewer-only items schemas
    # (SmileInspectorViewerAppItems.json) also contribute
    # msgid entries — previously only SmileInspectorItems.json was extracted
    # and viewer-only strings (Split View, Quad View, etc.) never reached
    # the catalog.
    records = []
    def add_record(s):
        if s and s not in records:
            records.append(s)

    # Aggregate tab name records too (with "Tab name" context) from each
    # paired .ui.json (auto-detected next to the items.json).
    tab_name_records = []
    def add_tab_name(s):
        if s and s not in tab_name_records:
            tab_name_records.append(s)

    for input_json in input_jsons:
        with open(input_json, 'r') as f:
            doc = json.load(f)
            for item in doc['Items']:
                # TODO: support line numbers
                if 'Name' not in item:
                    continue
                if 'Caption' in item:
                    add_record(item['Caption'])
                else:
                    add_record(item['Name'])
                if 'Tooltip' in item:
                    add_record(item['Tooltip'])

        ui_json_path = input_json.with_suffix('').with_suffix('.ui.json')
        if ui_json_path.exists():
            with open(ui_json_path, 'r') as f:
                ui_doc = json.load(f)
                for tab in ui_doc.get('Tabs', []):
                    if name := tab.get('Name'):
                        add_tab_name(name)

    with open(pot_file, 'w') as f:
        f.write(POT_HEADER)
        for rec in records:
            rec = rec.replace('\n', "\\n")
            # TODO: support line numbers
            #f.write(f"#: {input_json}:{rec.lineno}\n")
            f.write(f'msgid "{rec}"\n')
            f.write('msgstr ""\n')
            f.write('\n')
        for name in tab_name_records:
            f.write('msgctxt "Tab name"\n')
            f.write(f'msgid "{name}"\n')
            f.write('msgstr ""\n')
            f.write('\n')
