from pathlib import Path
import sys as _sys
_sys.path.insert(0, str(__import__('pathlib').Path(__file__).resolve().parent))
import _localized_source  # noqa: F401  (user-visible text lives in en-US.ini)
root = Path(__file__).resolve().parents[1]
h = (root / "src/text/title-rich-text.h").read_text(encoding="utf-8")
cpp = (root / "src/text/title-rich-text.cpp").read_text(encoding="utf-8")
ui = (root / "src/editor/properties-panel/construction-gradient-image-signals.inc").read_text(encoding="utf-8")
sync = (root / "src/editor/properties-panel/property-synchronization.inc").read_text(encoding="utf-8")
for token in ["generalization_mode", "prevent_duplicates", "allow_multiple_cases"]: assert token in h
assert "rich_text_merge_auto_style_rules" in cpp
assert "Smart merge equivalent examples" in ui
assert "Skip exact duplicate rules" in ui
assert "First match only" in ui
assert 'rule.allow_multiple_cases = rule.match_mode == "all_matches";' in sync
assert "rich_text_merge_auto_style_rules" in sync
print("auto styling rule generalization contract passed")
