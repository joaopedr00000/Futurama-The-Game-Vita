# PlayStation button prompts

Original art: Kenney, Input Prompts 1.5A (CC0-1.0), https://kenney.nl/assets/input-prompts. PNG files sourced from the CC0 asset mirror in https://github.com/euuuuuuan/moonshard-warden-public/tree/main/src/assets/kenney-input-prompts (see its CREDITS.md). These are not Sony-provided assets.

Xbox A -> Cross; B -> Circle; X -> Square; Y -> Triangle. Shoulder prompts must follow the actual Vita control mapping. The original game stores its button glyphs in the Latin1 NIF/FNT atlas and localization data; the code-point mapping is not verified without the original user-supplied game files. These PNGs are staged assets only, not active in the game's UI. Do not replace arbitrary Latin glyphs. Next step: inspect user-owned font atlas and map exact glyph rectangles.

The Vita executable now supports an opt-in atlas substitution. Create `ux0:data/futurama/dump_buttons` to export `font_atlas.png` and `font_glyphs.tsv` on startup. After inspecting the actual glyph rectangles, create `button_map.txt` in the same folder with lines `HEX_CODE icon_name` (no guessed code points). The atlas replacement is disabled until a map is provided; PNGs are packaged in app0:prompts. Existing NIF/FNT assets are never edited. If the original atlas cannot be decoded as RGBA, the code retains the original.
