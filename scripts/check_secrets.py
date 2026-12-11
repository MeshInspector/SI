#!/usr/bin/env python3

"""
Checks that the commits of a branch add no credential: no key, token or password written into a file.

Usage:
    python scripts/check_secrets.py BASE [HEAD]    # every commit in BASE..HEAD, HEAD by default

Exits 1 when an added line looks like a credential, printing one `commit path:line: what` per match -
never the value itself, the log of CI is read by more people than the code.

Every commit is read, not the sum of the branch: a key added in one commit and removed in the next is
still in the history that was pushed, and has to be revoked all the same. Of a merge commit only what
the merge itself writes is read - a resolved conflict, a line added while merging - and not what it
brings from the branches it merges, which their own commits show.

Only added lines are read, so what is in the tree already blocks nobody. A line that matches and is not
a secret - a test vector, a documented example - is let through by `secret-scan: allow` on it. A file
named as a key (*.key, *.p12, *.pfx, id_rsa, ...) is refused whatever is in it, a binary one included.
"""

import math
import re
import sys

import git_added_lines

ALLOW_MARK = 'secret-scan: allow'

# (pattern, what to say). Each matches the credential itself, whatever surrounds it.
SHAPED = [
    (re.compile(r'-----BEGIN (?:[A-Z0-9]+ )*PRIVATE KEY(?: BLOCK)?-----'), 'a private key'),
    (re.compile(r'\beyJ[A-Za-z0-9_-]{10,}\.eyJ[A-Za-z0-9_-]{10,}\.[A-Za-z0-9_-]{10,}'), 'a JWT'),
    (re.compile(r'\b(?:AKIA|ASIA)[0-9A-Z]{16}\b'), 'an AWS access key id'),
    (re.compile(r'\b(?:gh[pousr]_[A-Za-z0-9]{36,}|github_pat_[A-Za-z0-9_]{50,})'), 'a GitHub token'),
    (re.compile(r'\bxox[abposr]-[A-Za-z0-9-]{10,}'), 'a Slack token'),
    (re.compile(r'\bAIza[0-9A-Za-z_-]{35}\b'), 'a Google API key'),
    (re.compile(r'\bAT[AC]TT3[A-Za-z0-9_=-]{20,}'), 'an Atlassian API token'),
    (re.compile(r'\bsk-(?:ant-|proj-)?[A-Za-z0-9_-]{32,}'), 'an API secret key (sk-...)'),
    (re.compile(r'\b(?:Basic|Bearer)\s+[A-Za-z0-9+/._-]{16,}={0,2}(?![A-Za-z0-9+/=._-])'),
     'a literal Authorization value'),
    (re.compile(r'\b[a-z][a-z0-9+.-]*://[^/\s:@"\'<>{}$]+:[^/\s:@"\'<>{}$]{3,}@'), 'a password in a URL'),
]

# A name that says it holds a secret, then = : , ( or { and a string literal. The value is judged apart.
SECRET_NAME = r'[\w.-]*(?:token|secret|passw(?:or)?d|passwd|pwd|api[_-]?key|apikey|credential)[\w.-]*'  # secret-scan: allow
NAMED = re.compile(
    r'(?i)\b(' + SECRET_NAME + r')["\']?\s*(?:=|:|,|\(|\{)\s*[{(\s]*(?:[rRuUbBL]|u8)?(["\'])([^"\'\s]{6,})\2')
# The same name with nothing after = or :, and the literal alone on the next line
NAMED_AT_END = re.compile(r'(?i)\b(' + SECRET_NAME + r')["\']?\s*(?:=|:)\s*$')
LITERAL_ALONE = re.compile(r'^\s*(?:[rRuUbBL]|u8)?(["\'])([^"\'\s]{6,})\1\s*[;,)]?\s*(?://.*)?$')
PASSWORD_NAME = re.compile(r'(?i)passw(?:or)?d|passwd|pwd')
PLACEHOLDER = re.compile(
    r'(?i)^[$<{%]|x{4,}|\*{4,}|example|changeme|placeholder|dummy|your[_-]|redacted|masked|\.\.\.')

# A file that is a key by its name, whatever is in it: binary ones show no lines to read
KEY_FILE = re.compile(r'(?i)(?:^|/)(?:[^/]+\.(?:key|p12|pfx|jks|keystore)|id_(?:rsa|dsa|ecdsa|ed25519))$')

# What is not ours or not text a person writes a key into
SKIPPED = [':!thirdparty', ':!*.po', ':!*.pot', ':!scripts/js/eruda.js']


def entropy(value):
    """Shannon entropy of the characters, bits per character."""
    counts = {c: value.count(c) for c in set(value)}
    return -sum(n / len(value) * math.log2(n / len(value)) for n in counts.values())


def looks_secret(name, value):
    """Whether the literal given to a secret-named field is a value and not a name, a key or a stub."""
    if PLACEHOLDER.search(value):
        return False
    # a password may be a plain word, though not the name of its own field
    if PASSWORD_NAME.search(name):
        return len(value) >= 8 and value.lower().strip('_-') not in name.lower()
    # a token is random: a name, a header, an option or a key of json is words and separators
    if re.fullmatch(r'-*[A-Za-z]+(?:[_.:/-][A-Za-z]+)*', value):
        return False
    return len(value) >= 12 and entropy(value) >= 3.0


def added(base, head):
    """AddedLine of every commit of the range; of a merge, what the merge itself writes."""
    return git_added_lines.added_lines(
        ['log', '-p', '--diff-merges=remerge', f'{base}..{head}', '--', '.', *SKIPPED], per_commit=True)


def findings(text, name_before=None):
    """What in the line looks like a credential; name_before is a secret name the line before ends with."""
    if ALLOW_MARK in text:
        return []
    found = [what for pattern, what in SHAPED if pattern.search(text)]
    for match in NAMED.finditer(text):
        if looks_secret(match.group(1), match.group(3)):
            found.append(f'a literal value of "{match.group(1)}"')
    if name_before and (alone := LITERAL_ALONE.match(text)) and looks_secret(name_before, alone.group(2)):
        found.append(f'a literal value of "{name_before}"')
    return found


def main():
    if len(sys.argv) not in (2, 3):
        print(__doc__)
        return 2
    # a path may be Cyrillic, and the console of a Windows runner is cp1252
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    base, head = sys.argv[1], sys.argv[2] if len(sys.argv) == 3 else 'HEAD'
    count = 0
    previous = None
    for line in added(base, head):
        if line.number is None:
            if KEY_FILE.search(line.path):
                print(f'{line.commit} {line.path}: a key file')
                count += 1
            continue
        name_before = None
        if previous and (previous.commit, previous.path, previous.number + 1) == (line.commit, line.path, line.number):
            if at_end := NAMED_AT_END.search(previous.text):
                name_before = at_end.group(1)
        for what in findings(line.text, name_before):
            print(f'{line.commit} {line.path}:{line.number}: {what}')
            count += 1
        previous = line
    if count:
        print(f'{count} possible credential(s) added. A key in a pushed commit is public: revoke it, '
              f'then take it out of the branch. Not a secret? Put "{ALLOW_MARK}" on the line.')
    else:
        print('no credentials added')
    return 1 if count else 0


if __name__ == '__main__':
    sys.exit(main())
