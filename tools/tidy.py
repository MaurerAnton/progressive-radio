# SPDX-License-Identifier: AGPL-3.0-only
"""Repository hygiene checks: SPDX headers, English-only text, no leftovers.

Checked across every tracked text file (or the working tree when the git
index is empty, as before the first commit):
  (a) every source/cmake/script/workflow/doc file carries
      "SPDX-License-Identifier: AGPL-3.0-only";
  (b) no Cyrillic script characters appear anywhere;
  (c) no leftover template identifiers from the reference repositories.
"""
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SPDX = 'SPDX-License-Identifier: AGPL-3.0-only'
CYRILLIC = re.compile(r'[\u0400-\u04FF\u0500-\u052F]')
LEFTOVERS = re.compile(r'(?i)\b(' + 'p' + 'chat' + '|' + 'mux' + '_main|progressive-' + 'chat' + r')\b')
TEXT_SUFFIXES = {
    '.cc', '.cpp', '.c', '.h', '.hpp', '.cmake', '.txt', '.md', '.py',
    '.yml', '.yaml', '.xml', '.html', '.js', '.mjs', '.json', '.sh', '.bash',
    '.map', '.patch', '.css', '.svg', '.desktop', '.in', '.tsv',
}
TEXT_NAMES = {
    'CMakeLists.txt', 'LICENSE', 'Makefile', 'Dockerfile', '.gitignore',
    '.nojekyll', 'OFL',
}
BINARY_SUFFIXES = {
    '.png', '.jpg', '.jpeg', '.webp', '.ico', '.ttf', '.otf', '.woff',
    '.woff2', '.p12', '.pem', '.keystore', '.wasm', '.o', '.a', '.so',
    '.dll', '.exe', '.dylib', '.zip', '.gz', '.zst', '.xz', '.apk',
}
# JSON has no comment syntax and both Python's json module and most tooling
# reject comments; its license is covered by the repository LICENSE.
NO_SPDX_SUFFIXES = {'.json'}
EXCLUDED_DIRS = {'.git', '.cache', '__pycache__', 'build', 'node_modules'}


def tracked_files():
    try:
        result = subprocess.run(
            ['git', '-C', str(ROOT), 'ls-files'],
            capture_output=True, text=True, check=True)
        files = [line for line in result.stdout.splitlines() if line.strip()]
        if files:
            return [ROOT / f for f in files if (ROOT / f).is_file()]
    except (OSError, subprocess.CalledProcessError):
        pass
    found = []
    for path in ROOT.rglob('*'):
        if not path.is_file():
            continue
        rel = path.relative_to(ROOT)
        if any(part in EXCLUDED_DIRS or part.startswith('build-') for part in rel.parts):
            continue
        found.append(path)
    return sorted(found)


def is_binary(path):
    if path.suffix.lower() in BINARY_SUFFIXES:
        return True
    try:
        chunk = path.read_bytes()[:4096]
    except OSError:
        return True
    return b'\x00' in chunk


def needs_spdx(path):
    rel = path.relative_to(ROOT).as_posix()
    if rel == 'LICENSE' or rel.startswith('fonts/'):
        return False
    if path.suffix.lower() in NO_SPDX_SUFFIXES:
        return False
    if is_binary(path):
        return False
    return path.suffix.lower() in TEXT_SUFFIXES or path.name in TEXT_NAMES


def main():
    failures = []
    files = tracked_files()
    for path in files:
        rel = path.relative_to(ROOT).as_posix()
        if is_binary(path):
            continue
        try:
            text = path.read_text(encoding='utf-8')
        except UnicodeDecodeError:
            failures.append(f'{rel}: not valid UTF-8 text')
            continue
        if needs_spdx(path):
            lines = text.splitlines()
            # XML and HTML documents may carry a declaration or doctype on
            # the first line; every other file starts with the SPDX header.
            probe = lines[:6]
            if not any(SPDX in line for line in probe):
                failures.append(f'{rel}: missing {SPDX} header near the top')
        match = CYRILLIC.search(text)
        if match:
            line_no = text[:match.start()].count('\n') + 1
            failures.append(f'{rel}:{line_no}: Cyrillic character found: {match.group(0)!r}')
        for line_no, line in enumerate(text.splitlines(), 1):
            leftover = LEFTOVERS.search(line)
            if leftover:
                failures.append(f'{rel}:{line_no}: leftover template name {leftover.group(0)!r}')
    if failures:
        for failure in failures:
            print(failure, file=sys.stderr)
        print(f'tidy: {len(failures)} problem(s) found', file=sys.stderr)
        return 1
    print(f'tidy: {len(files)} file(s) checked, all clean')
    return 0


if __name__ == '__main__':
    sys.exit(main())
