"""Version lookup shared by the Python contract tests.

VERSION.txt is the single source of the Editor's release and development
versions; tests must not parse them out of CMake files or headers.
"""

import re
from pathlib import Path

VERSION_FILE = Path(__file__).resolve().parents[2] / "VERSION.txt"


def development_version() -> int:
    text = VERSION_FILE.read_text(encoding="utf-8")
    match = re.search(r"^Development Version ([0-9]+)\s*$", text, re.M)
    if not match:
        raise ValueError(f"no 'Development Version <number>' line in {VERSION_FILE}")
    return int(match.group(1))
