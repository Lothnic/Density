"""WCAG contrast of the 2.1 theme (app/qml/Theme.qml) in both colour sets. Prints a Markdown table per
set; exits 1 on a failing pair.

    python3 tools/contrast.py
"""
import re
import sys
from pathlib import Path

theme = (Path(__file__).resolve().parent.parent / "app/qml/Theme.qml").read_text()
sets = {"light": {}, "dark": {}}
for name, value in re.findall(r'property color (\w+): (dark \? "#\w{6}" : "#\w{6}"|"#\w{6}"|\w+)', theme):
    pair = re.findall(r'#\w{6}', value)
    if len(pair) == 2:
        sets["dark"][name], sets["light"][name] = pair
    elif pair:
        sets["dark"][name] = sets["light"][name] = pair[0]
    else:  # an alias of another token
        for s in sets.values():
            s[name] = s[value]


def lum(hex_):
    c = [int(hex_[i:i + 2], 16) / 255 for i in (1, 3, 5)]
    c = [v / 12.92 if v <= 0.03928 else ((v + 0.055) / 1.055) ** 2.4 for v in c]
    return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]


# (foreground, background, minimum): 4.5 for body text, 3 for UI parts and large text.
surfaces = ("window", "panel", "raised", "hover")
pairs = [(fg, bg, 4.5) for fg in ("text", "muted", "faint", "accentInk", "heading", "warning", "error", "success")
         for bg in surfaces]
pairs += [("text", "accentSoft", 4.5), ("accentInk", "accentSoft", 4.5), ("canvasText", "canvas", 4.5),
          ("secondaryText", "secondary", 4.5)]
# Glyphs on the sage fill (check marks, pressed handle); text never sits on it: selected items use accentSoft.
pairs += [("accentText", "accent", 3.0)]
# UI parts (WCAG 1.4.11, 3:1): the slider fill and focus ring, control outlines, selected outlines,
# and the changed dot.
pairs += [(fg, bg, 3.0) for fg in ("accent", "line", "copper", "secondaryInk") for bg in ("panel", "window")]
pairs += [("accent", "raised", 3.0), ("line", "raised", 3.0)]
# Hard shadows and the dither are decoration: every control is identified by its outline or fill.

failed = 0
for mode, c in sets.items():
    print(f"\n{mode.capitalize()}\n")
    print("| Foreground | Background | Ratio | Needs | |")
    print("|---|---|---|---|---|")
    for fg, bg, need in pairs:
        la, lb = sorted((lum(c[fg]), lum(c[bg])), reverse=True)
        r = (la + 0.05) / (lb + 0.05)
        ok = r >= need
        failed += not ok
        print(f"| {fg} `{c[fg]}` | {bg} `{c[bg]}` | {r:.2f} | {need} | {'pass' if ok else 'FAIL'} |")
sys.exit(1 if failed else 0)
