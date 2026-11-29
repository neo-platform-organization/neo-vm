"""Bake the supplied color document into the portable C theme table."""
import json
import re
import sys
from pathlib import Path


def generate(source, output):
    document = json.loads(Path(source).read_text(encoding="utf-8"))
    lines = ["/* Generated from Nightash colors.json by make theme-assets. */"]
    for name in ("light", "dark"):
        theme = document[name]
        accents, wallpaper = theme["accents"], theme["wallpaper"]
        fields = dict(ink=theme["ink"], muted=theme["muted"], paper=theme["paper"],
                      highlight=theme["highlight"], edge=theme["edge"], top=theme["metalTop"],
                      bottom=theme["metalBottom"], shadow=theme["shadow"], glass=theme["translucentPanel"],
                      blue=accents["filesAndNavigation"], green=accents["researchAudioAndFocus"],
                      purple=accents["creative"], amber=accents["notesAndPersonal"],
                      wall_top=wallpaper["baseStart"], wall_bottom=wallpaper["baseEnd"],
                      wall_cool=wallpaper["upperRight"], wall_warm=wallpaper["lowerLeft"])
        lines.append(f"const neo_ui_theme neo_theme_{name}={{")
        for key, value in fields.items():
            if not re.fullmatch(r"#[a-fA-F0-9]{6}(?:[a-fA-F0-9]{2})?", value):
                raise ValueError("Invalid theme color")
            lines.append(f"    .{key}=0x{value[1:7]},")
        for key in ("highlight", "shadow", "glass"):
            value = fields[key]
            lines.append(f"    .{key}_alpha={int(value[7:], 16) if len(value) == 9 else 255},")
        lines.extend([f'    .error={"0xeea28f" if name == "dark" else "0x9d4b39"}', "};"])
    Path(output).write_text("\n".join(lines) + "\n", encoding="utf-8")


if __name__ == "__main__":
    generate(*sys.argv[1:])
