# SPDX-License-Identifier: MPL-2.0
"""Checks that every package spells the same release, and that a tag names it.

    python scripts/check_version.py [v2.0.0-rc.1] [--cli path/to/sigil]

A tag is vMAJOR.MINOR.PATCH, optionally followed by -alpha.N, -beta.N or
-rc.N. Each package spells the tag its own way:

    tag            v2.0.0-rc.1
    CMakeLists.txt 2.0.0        project() takes numbers only
    pyproject.toml 2.0.0rc1     PEP 440
    uv.lock        2.0.0rc1     the editable argosy-sigil package's entry
    pubspec.yaml   2.0.0-rc.1   semver
    Kotlin AAR     2.0.0-rc.1   semver

A pre-release carries the version it leads to in CMake, so sigil_version()
and the CLI report 2.0.0 for v2.0.0-rc.1. Without a tag, the packages are
checked against pubspec.yaml's version. With --cli, the version the built
CLI prints in its --help banner is checked against CMake's spelling.

Exits 0 when everything matches, 1 on a mismatch, 2 on a malformed tag or
version.
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

TAG = re.compile(r"v(?P<core>\d+\.\d+\.\d+)(?:-(?P<label>alpha|beta|rc)\.(?P<number>\d+))?")
PEP440_LABEL = {"alpha": "a", "beta": "b", "rc": "rc"}
CLI_BANNER = re.compile(r"^sigil (\S+)\. ")


@dataclass(frozen=True)
class Package:
    name: str
    path: str
    pattern: str
    spelling: str


PACKAGES = (
    Package("cmake", "CMakeLists.txt", r"^project\(sigil VERSION (\S+)", "numeric"),
    Package("python", "bindings/python/pyproject.toml", r'^version = "([^"]+)"', "pep440"),
    Package(
        "python-lock",
        "bindings/python/uv.lock",
        r'^name = "argosy-sigil"\nversion = "([^"]+)"',
        "pep440",
    ),
    Package("dart", "bindings/dart/pubspec.yaml", r"^version:\s*(\S+)", "semver"),
    Package("kotlin", "bindings/android/build.gradle.kts", r'^version = "([^"]+)"', "semver"),
)


@dataclass(frozen=True)
class Release:
    core: str
    label: str | None
    number: int | None

    @classmethod
    def from_tag(cls, tag: str) -> Release:
        match = TAG.fullmatch(tag)
        if not match:
            raise ValueError(f"{tag!r} is not vMAJOR.MINOR.PATCH[-alpha.N|-beta.N|-rc.N]")
        number = match["number"]
        return cls(match["core"], match["label"], int(number) if number else None)

    def spell(self, spelling: str) -> str:
        if spelling == "numeric" or self.label is None:
            return self.core
        if spelling == "pep440":
            return f"{self.core}{PEP440_LABEL[self.label]}{self.number}"
        return f"{self.core}-{self.label}.{self.number}"


def read_versions(root: Path = ROOT) -> dict[str, str | None]:
    """Each package's version as its manifest spells it, or None when the manifest names none."""
    found = {}
    for package in PACKAGES:
        match = re.search(package.pattern, (root / package.path).read_text(), re.M)
        found[package.name] = match.group(1) if match else None
    return found


def mismatches(found: dict[str, str | None], release: Release) -> list[str]:
    """One line per package whose version doesn't spell `release`."""
    problems = []
    for package in PACKAGES:
        expected = release.spell(package.spelling)
        if found[package.name] != expected:
            problems.append(f"{package.path}: expected {expected}, found {found[package.name]}")
    return problems


def cli_version(cli: Path) -> str | None:
    """The version in the CLI's --help banner, or None when the banner has none."""
    run = subprocess.run([str(cli), "--help"], capture_output=True, text=True, check=False)
    match = CLI_BANNER.match(run.stderr)
    return match.group(1) if match else None


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("tag", nargs="?", help="release tag, such as v2.0.0 or v2.0.0-rc.1")
    parser.add_argument("--cli", type=Path, help="built sigil CLI whose reported version to check")
    args = parser.parse_args(argv)

    found = read_versions()
    reference = args.tag or f"v{found['dart']}"
    try:
        release = Release.from_tag(reference)
    except ValueError as error:
        source = "tag" if args.tag else "pubspec.yaml's version"
        print(f"{source}: {error}", file=sys.stderr)
        return 2

    problems = mismatches(found, release)
    if args.cli:
        expected = release.spell("numeric")
        reported = cli_version(args.cli)
        if reported != expected:
            problems.append(f"{args.cli} --help: expected {expected}, found {reported}")

    for problem in problems:
        print(problem, file=sys.stderr)
    if problems:
        return 1
    print(f"{reference}: every package matches")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
