"""WCAG contrast of the 2.1 palette (app/qml/Theme.qml). Prints a Markdown table; exits 1 on a failing pair.

    python3 tools/contrast.py
"""
import re
import sys
from pathlib import Path

theme = Path(__file__).resolve().parent.parent / "app/qml/Theme.qml"
colours = dict(re.findall(r'property color (\w+): "(#[0-9a-fA-F]{6})"', theme.read_text()))


def lum(hex_):
    c = [int(hex_[i:i + 2], 16) / 255 for i in (1, 3, 5)]
    c = [v / 12.92 if v <= 0.03928 else ((v + 0.055) / 1.055) ** 2.4 for v in c]
    return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]


def ratio(a, b):
    la, lb = sorted((lum(colours[a]), lum(colours[b])), reverse=True)
    return (la + 0.05) / (lb + 0.05)


# (foreground, background, minimum): 4.5 for body text, 3 for UI parts and large text.
pairs = [(fg, bg, 4.5) for fg in ("text", "muted", "faint") for bg in ("window", "panel", "raised", "hover")]
pairs += [("text", "canvas", 4.5), ("muted", "canvas", 4.5), ("text", "accentSoft", 4.5), ("accent", "accentSoft", 4.5)]
pairs += [(fg, bg, 4.5) for fg in ("accent", "success", "warning", "error") for bg in ("window", "panel", "raised")]
pairs += [("accentText", "accent", 4.5)]
# Slider: the amber fill (vs panel, above) and the handle identify it; the groove only needs to be
# visible on the panel and distinct from the fill.
pairs += [("line", "panel", 2.0), ("accent", "line", 3.0), ("text", "line", 4.5)]

failed = 0
print("| Foreground | Background | Ratio | Needs | |")
print("|---|---|---|---|---|")
for fg, bg, need in pairs:
    r = ratio(fg, bg)
    ok = r >= need
    failed += not ok
    print(f"| {fg} `{colours[fg]}` | {bg} `{colours[bg]}` | {r:.2f} | {need} | {'pass' if ok else 'FAIL'} |")
sys.exit(1 if failed else 0)
