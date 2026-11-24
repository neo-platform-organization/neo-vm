# Nightash theme reference

This directory preserves the theme kit supplied by the user:
nightash-os-kit.zip from Desktop/nightash.net. The JSON, screenshots, HTML, and
design prompt are reference material. The preview script is not executed by neo,
and its sample applications are not part of the launcher implementation.

colors.json is the canonical palette for the current preOS theme. The root
Makefile generates neo-vm/common/ui_theme.inc through tools/theme.mjs. Normal
builds regenerate it when the palette changes; make theme-assets also regenerates
it explicitly. Both appearance palettes, alpha values, and all four task accents
are preserved. The only additional palette color is the error/status red.

The portable renderer implements satin vertical gradients, single control edges,
inner highlight lips, recessed active/pressed states, warm paper, task-colored
document icons, broad wallpaper gradients, and tinted alpha panels. It does not
use background blur, photographic texture, grain, or native widget styling.

The launcher keeps its image-management layout. The kit's Files/Notes/Focus/dock
composition is a desktop reference for later neo image work, not a request to
create those applications in C. This adoption changes only the preOS GUI.
