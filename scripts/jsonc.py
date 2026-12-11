"""The json of our configs, which jsoncpp reads with comments and trailing commas and json.loads does not."""

import re


def plain(text):
    """The text without // and /* */ comments and trailing commas."""
    out, i, in_string, escaped = [], 0, False, False
    while i < len(text):
        c = text[i]
        if in_string:
            if escaped:
                escaped = False
            elif c == '\\':
                escaped = True
            elif c == '"':
                in_string = False
            out.append(c)
        elif c == '"':
            in_string = True
            out.append(c)
        elif c == '/' and i + 1 < len(text) and text[i + 1] == '*':
            end = text.find('*/', i + 2)
            i = len(text) if end < 0 else end + 2
            continue
        elif c == '/' and i + 1 < len(text) and text[i + 1] == '/':
            end = text.find('\n', i)
            i = len(text) if end < 0 else end
            continue
        else:
            out.append(c)
        i += 1
    return re.sub(r',(\s*[}\]])', r'\1', ''.join(out))
