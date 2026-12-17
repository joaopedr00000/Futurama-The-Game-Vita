# PlayStation button prompts

Original art: Kenney, Input Prompts 1.5A (CC0-1.0), https://kenney.nl/assets/input-prompts. PNG files sourced from the CC0 asset mirror in https://github.com/euuuuuuan/moonshard-warden-public/tree/main/src/assets/kenney-input-prompts (see its CREDITS.md). These are not Sony-provided assets.

Xbox A -> Cross; B -> Circle; X -> Square; Y -> Triangle. Shoulder prompts must follow the actual Vita control mapping. The original game stores its button glyphs in the Latin1 NIF/FNT atlas and localization data; the code-point mapping is not verified without the original user-supplied game files. These PNGs are staged assets only, not active in the game's UI. Do not replace arbitrary Latin glyphs. Next step: inspect user-owned font atlas and map exact glyph rectangles.

## 00.31 — verified Latin1 NTSC control row

The automatic mapping checks the 512×256 atlas and all ten glyph rectangles
before replacing any control codes. Codes 10–13 (hex) are A/B/X/Y, 14–15
are White/Black and 16–19 are the smaller Y/X/A/B series. The letter glyphs
are unchanged. Both menu and gameplay mappings use the original advances.
See `ux0:data/futurama/prompts_0031.log` for the two replacement counts.
A matching atlas with no overrides should report `retail=1 mapped=10` twice.

The optional `button_map.txt` file in that directory overrides individual
entries using one hex code and one semantic label per line. The
`original_buttons` flag disables replacement. The `dump_buttons` flag
exports the local atlas and glyph rectangles. Game files remain unchanged.

## 00.11 — physical Vita controls
Use semantic original Xbox labels in the verified mapping: `a b x y lt rt white black l3 r3 back start`. White and Black become D-pad left/right during active gameplay and SELECT+L/R in menus. R3/L3 become D-pad up/down during gameplay only; outside gameplay their original glyph remains because no physical mapping exists there. Literal `dpad_up`, `dpad_down`, `dpad_left`, `dpad_right` are available for normal D-pad navigation. New D-pad, L/R, START/SELECT and combo PNGs are original simple monochrome Vita prompt art generated for this project, not downloaded Kenney art; previous face glyphs remain Kenney CC0. The external Kenney D-pad mirror was located but binary download was unavailable. Font atlases switch only when the same gameplay predicate as input changes. Exact original glyph codes remain user-verified; no default is guessed.

## 00.26 — automatic face-button recognition
The executable attempts identification on the actual decoded Xbox atlas, no external mapping required for a unique group of four saturated round face-button glyphs (A green, B red, X blue, Y yellow). Reject ambiguous or aliased cells; retain originals when recognition fails. Automatically export the original atlas and glyph table when no manual map exists. A manual map can override the detected entries, including shoulder and D-pad prompts. Create original_buttons to disable all replacements. The source game atlas is not bundled, and automatic recognition on a retail atlas is not yet verified.
