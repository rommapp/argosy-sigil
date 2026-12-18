# SPDX-License-Identifier: MPL-2.0
"""Writes a release tag's version into every package, spelled as check_version.py expects.

    python scripts/set_version.py v2.0.0-rc.1

Each file named in check_version.PACKAGES gets the tag's spelling for that
package, uv.lock's argosy-sigil entry included, so the result passes
`python scripts/check_version.py <tag>`. Nothing else in a file changes.

Exits 0 after writing, 1 when a file holds no version or more than one,
2 on a malformed tag.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

from check_version import PACKAGES, ROOT, Release


def set_versions(release: Release, root: Path = ROOT) -> list[str]:
    """Rewrites each package's version to spell `release`; returns one line per file it can't place."""
    planned = {}
    problems = []
    for package in PACKAGES:
        path = root / package.path
        text = path.read_text()
        matches = list(re.finditer(package.pattern, text, re.M))
        if len(matches) != 1:
            problems.append(f"{package.path}: expected one version, found {len(matches)}")
            continue
        start, end = matches[0].span(1)
        planned[path] = text[:start] + release.spell(package.spelling) + text[end:]
    if problems:
        return problems
    for path, text in planned.items():
        path.write_text(text)
    return []


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("tag", help="release tag, such as v2.0.0 or v2.0.0-rc.1")
    args = parser.parse_args(argv)
    try:
        release = Release.from_tag(args.tag)
    except ValueError as error:
        print(f"tag: {error}", file=sys.stderr)
        return 2
    problems = set_versions(release)
    for problem in problems:
        print(problem, file=sys.stderr)
    if problems:
        return 1
    for package in PACKAGES:
        print(f"{package.path}: {release.spell(package.spelling)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
