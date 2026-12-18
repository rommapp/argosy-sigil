# SPDX-License-Identifier: MPL-2.0
"""Writes THIRD_PARTY_LICENSES: the license of every third-party source linked into libsigil.

    python scripts/third_party_licenses.py          # rewrite THIRD_PARTY_LICENSES
    python scripts/third_party_licenses.py --check  # exit 1 when it is out of date

Each text is read from the license file its source ships with, so updating a
submodule and rerunning this keeps the file current. The list follows the
libraries CMakeLists.txt links into sigil: sigil_chdr (with the dr_flac decoder
libchdr_flac.c includes), sigil_zstd, sigil_zlib, sigil_lzma and sigil_aes, and
the code under src/ that licenses/ covers. zstd is dual-licensed; sigil takes
its BSD license.
"""

from __future__ import annotations

import sys
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / "THIRD_PARTY_LICENSES"
DEPS = "third_party/libchdr/deps"


@dataclass(frozen=True)
class Notice:
    name: str
    path: str
    start: str | None = None
    end: str | None = None

    def text(self) -> str:
        text = (ROOT / self.path).read_text(encoding="utf-8")
        if self.start:
            text = text[text.index(self.start) :]
        if self.end:
            text = text[: text.index(self.end)]
        return text.strip()


NOTICES = (
    Notice("libchdr", "third_party/libchdr/LICENSE.txt"),
    Notice(
        "dr_flac (in libchdr)",
        "third_party/libchdr/include/dr_libs/dr_flac.h",
        start="This software is available as a choice of the following licenses.",
        end="*/",
    ),
    Notice("Zstandard 1.5.6", f"{DEPS}/zstd-1.5.6/LICENSE"),
    Notice("zlib 1.3.1", f"{DEPS}/zlib-1.3.1/LICENSE"),
    Notice("LZMA SDK 24.05", f"{DEPS}/lzma-24.05/LICENSE"),
    Notice("tiny-AES-c", "third_party/tiny-AES-c/unlicense.txt"),
    Notice("buram", "licenses/buram-MIT.txt"),
    Notice("cabinetos", "licenses/cabinetos-MIT.txt"),
)


def render() -> str:
    rule = "=" * 79
    sections = [
        "sigil links the following third-party code. Each section gives its license.",
        *(f"{rule}\n{notice.name}\n{rule}\n\n{notice.text()}" for notice in NOTICES),
    ]
    return "\n\n".join(sections) + "\n"


def main(argv: list[str]) -> int:
    text = render()
    if argv == ["--check"]:
        if OUTPUT.read_text(encoding="utf-8") != text:
            print(f"{OUTPUT.name} is out of date: run scripts/third_party_licenses.py", file=sys.stderr)
            return 1
        return 0
    if argv:
        print(__doc__, file=sys.stderr)
        return 2
    OUTPUT.write_text(text, encoding="utf-8", newline="\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
