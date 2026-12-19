# Crosshair

Build a crosshair from five shapes, an optional outer-line layer and a center dot.
Adjust length, gap and thickness, and toggle individual Cross or X arms. Turn off
the top Cross arm to make a T shape. Outer lines have their own length, gap,
thickness, arm toggles, color and opacity. The dot can be round or square and use its own
color and opacity. Outlines offer color, opacity, thickness and soft edges.
Edges are anti-aliased in both the preview and overlay.
The live menu preview reflects the selected profile as you edit it.

Default is the fallback crosshair for every champion. Existing saved crosshair
settings remain Default; the settings file still stores it as `general`. The
profile dropdown on the **Style** line lists Default, your champion profiles, and
every other champion under **Add champion**. Selecting one of those creates an
independent copy of Default. Hovering a champion profile shows a delete button
that returns that champion to Default. **Reset to Default** appears beside the
**Style** label while the selected champion differs from Default.

The code field under the preview always shows the selected profile's code. Paste
a valid code into it to apply it to that profile immediately. A code shares the
complete style, shape and color, so it can be used for Default or any champion.
It does not change the overlay toggle or any other profile. Damaged or
unsupported codes show an inline error and change nothing; leaving the field
restores the current code.

Codes are written without separators using letters, digits and
`!#$%&()+,./;<=>?@[]^{}`. Quotes, backslash, `-` and the characters chat apps
turn into formatting or emoji are left out. Earlier builds wrote dash-separated
base58 codes such as `WOLPER-439AJ4-x4LE5p-45PZcb`; those still work, but earlier
builds cannot read the new codes. Legacy T shapes
become Cross with the top arm disabled. Retired rotation and separate-axis
settings are discarded when importing old profiles or codes.
Profiles using only the original controls use the 24-character format 1.
Changing any added setting uses the 53-character format 2, which preserves all
current shape, outer-line, arm, dot and outline settings.
Shape values are stored in tenths, colors in 8 bits per channel.
Inside is a 16-bit checksum, a format byte, and the packed settings. Older builds
need an update to read format 2. Unknown formats ask for an update, and malformed
codes leave the selected profile unchanged. The layout is documented in
`src/CrosshairShareCode.cpp`; never change a shipped format, add a new one.

The crosshair switches automatically with your local champion. Editing another
profile only changes the menu preview. The page toggle enables or disables the
whole overlay, and profiles can be edited while it is disabled. Settings save
when the menu closes. Champion portraits are read from the game's own UI
package (`GameUI_SF.upk`) in your Paladins installation.

Crosshair is a product of [Wolper](https://github.com/thprinkleth/Wolper), at
`runtime/products/crosshair` there. Its settings are kept in
`%APPDATA%\Wolper\crosshair.json`.

## License

The code is published to be read. [`LICENSE`](LICENSE) does not allow using,
changing or redistributing it without the author's permission. The map pictures
in `assets/maps` show Paladins, which belongs to its owners.
