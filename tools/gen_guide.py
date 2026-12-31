#!/usr/bin/env python3
"""Write cpp/guide.hpp from GUIDE.md, so that `tersel guide` prints it. Run after editing GUIDE.md."""
from pathlib import Path
root = Path(__file__).resolve().parent.parent
text = (root / "GUIDE.md").read_text(encoding="utf-8")
assert ')GUIDE"' not in text
(root / "cpp" / "guide.hpp").write_text(
    "#pragma once\n// Generated from GUIDE.md by tools/gen_guide.py. Do not edit.\nnamespace ailang {\n"
    'inline constexpr const char* guide_text = R"GUIDE(' + text + ')GUIDE";\n}\n', encoding="utf-8", newline="\n")
