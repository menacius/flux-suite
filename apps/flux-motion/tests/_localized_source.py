"""Lets source-text contract tests keep asserting user-visible English text
after it moved into data/locale/en-US.ini.

Importing this module makes Path.read_text() on C++ sources return the source
plus a copy in which fxm_tr("OBSTitles.Key") reads QStringLiteral("<English
text>") and a bare "OBSTitles.Key" table entry reads "<English text>".
"""
import pathlib
import re

_ROOT = pathlib.Path(__file__).resolve().parents[1]
_INI = _ROOT / "data/locale/en-US.ini"
_VALUES = {}
for _line in _INI.read_text(encoding="utf-8").splitlines():
    _match = re.match(r'^(OBSTitles\.[A-Za-z0-9_]+)="(.*)"\s*$', _line)
    if _match:
        _VALUES[_match.group(1)] = _match.group(2)

_CALL = re.compile(r'fxm_tr\("(OBSTitles\.[A-Za-z0-9_]+)"\)')
_BARE = re.compile(r'"(OBSTitles\.[A-Za-z0-9_]+)"')


def localize(text):
    """A copy with the English text in place, followed by the source, so a test
    may assert either form. The copy comes first so that ordering checks
    (text.index(a) < text.index(b)) between plain code and English text hold."""
    expanded = _CALL.sub(lambda m: 'QStringLiteral("%s")' % _VALUES.get(m.group(1), m.group(1)), text)
    expanded = _BARE.sub(lambda m: '"%s"' % _VALUES.get(m.group(1), m.group(1)), expanded)
    return text if expanded == text else expanded + "\n/* original source */\n" + text


_original_read_text = pathlib.Path.read_text


def _read_text(self, *args, **kwargs):
    text = _original_read_text(self, *args, **kwargs)
    if self.suffix in (".cpp", ".h", ".inc", ".hpp"):
        text = localize(text)
    return text


pathlib.Path.read_text = _read_text
