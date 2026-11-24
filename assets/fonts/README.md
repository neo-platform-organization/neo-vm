# Launcher font

Lato Regular is bundled under the SIL Open Font License in OFL-Lato.txt.
Source: https://github.com/google/fonts/tree/main/ofl/lato

Lato-Regular.ttf SHA-256:
D636E4683231F931EDA222D588E944D082BFD3BDBA02F928BEE461C0F185B251

tools/vendor/stb_truetype.h is the font baker's rasterizer. Its MIT/public-domain
license is included in the header. Source: https://github.com/nothings/stb
Header SHA-256:
428CFE93520F2AED5E413A220B0DB5BBA5B17E2EBE5A64E4A8EFA9EEEB67EC5F

The Makefile's font-assets target compiles tools/bake-font.c and generates
neo-vm/common/ui_font.inc from this exact font. The checked-in data contains
grayscale glyph masks and proportional metrics at 16, 20, 28, and 32 pixels.
It currently covers printable ASCII. Runtime text retains UTF-8 but displays
fallback glyphs for codepoints outside that atlas.

The runtime does not load fonts from host directories or parse user-supplied
fonts. Font baking is a development operation, using the bundled trusted font.
The regular build needs neither network access nor a platform font service.
