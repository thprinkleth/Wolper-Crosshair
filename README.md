# Crosshair

Draw your crosshair on a canvas. A preset puts a plain crosshair on it, sliders
change its measures, and everything else is drawn, square by square.

## The canvas

The canvas has 65 by 65 squares, and its middle square sits on the middle of the
screen. It always shows the crosshair as it is in game, with its outline, and the
picture beside it shows the crosshair in its real size over a map.

**Presets** holds ten plain crosshairs: cross, T, double cross, X, dot, circle,
brackets, corners, arrow and chevron. A click replaces what is on the canvas and
keeps the chosen color. **Save as preset** adds the crosshair on the canvas to the
row, up to 23 of them. While one of those is on the canvas the button takes it off
the row again, and it stays on the canvas.

**Shape** has the length (or radius), gap, thickness and center dot of the preset
on the canvas, in squares. The page reads them off the drawing, so they also work
for a plain crosshair that was drawn by hand, pasted as a code or brought back by
undo. They rest while the canvas shows anything else.

Every tool has a key, shown beside it:

| Key | Does |
| --- | --- |
| 1 to 8 | Draw, erase, line, box, circle, fill, pick color, move |
| Ctrl+Z, Ctrl+Y | Undo and redo, for the last 100 changes of any kind |
| Ctrl+V | Paste picture: a copied picture or picture file becomes a drawing |
| Del | Clear the canvas |
| Left mouse button | The chosen tool |
| Right mouse button | Erase, with any tool |
| Mouse wheel | Zoom |
| Middle mouse button, held | Moves the view while zoomed in |
| Shift | Keeps a line straight and a box square |

The page takes these keys while it is open and no text is typed, and the game does
not see them. Every other key is still the game's.

**Mirror** repeats every stroke 2, 4 or 8 ways around the middle. There are 15
colors, each with its own opacity. **Edit color** changes the chosen one and
everything drawn in it, **Color all** gives the whole crosshair the chosen one.
Fill recolors a drawn part or fills a closed area, and leaves the open space around
the crosshair alone. Pasting a picture removes a plain background and merges its
colors until they fit.

## In game

**Size** makes each square 1 to 4 screen pixels wide, whatever the interface size.
From 2x up, smooth edges round off the steps between squares; straight edges stay
sharp. The outline has a soft or solid style, a thickness, a color and an opacity.

The charge ring shows the shrinking ring while charging shots on Sha Lin, Atlas and
Imani's fire stance. It is one setting for every crosshair.

## Champions

Default is the crosshair for every champion without one of their own. The button
beside **Crosshair for** lists Default, the champions that have their own, and
every other champion under **Add a champion**; choosing one of those starts it as a
copy of Default. Hovering a champion shows an X that returns them to Default once
it is held for a moment, and **Reset to Default** appears while the chosen
champion's crosshair differs from it. The crosshair switches with your champion in
a match. Settings save when the menu closes.

**Use the game's crosshair** leaves the chosen champion with the crosshair and charge
ring of the game. The crosshair you made for them comes back when it is turned off.

**Saved data** at the end of the settings deletes all your own presets, or the
crosshairs of all champions.

## Crosshairs from earlier versions

Earlier versions built crosshairs from lines, a circle and a dot in any fraction of
a pixel. Such a crosshair stays exactly as it is, in game and in its share code,
until something is changed. The canvas shows it as the squares it covers, with
partly covered ones see-through, and the first change goes on from those.

## Share codes

The code field always shows the code of the crosshair on the canvas. Paste a valid
code into it to use that crosshair. A code holds the whole look and no other
setting, so it can be used for Default or any champion. Damaged or unsupported
codes show an error and change nothing.

Codes are written without separators using letters, digits and
`!#$%&()+,./;<=>?@[]^{}`. Quotes, backslash, `-` and the characters chat apps
turn into formatting or emoji are left out. Earlier builds wrote dash-separated
base58 codes such as `WOLPER-439AJ4-x4LE5p-45PZcb`; those still work.

Drawings use format 3, which holds the drawing with its colors, size, edges and
outline. Its length depends on the drawing: about 30 to 50 characters for a
mirrored crosshair, a few hundred for a pasted picture, and never more than 4,096.
Crosshairs from earlier versions use the 24-character format 1, or the 53-character
format 2 once one of the settings added after it was changed. In those, legacy T
shapes become a cross with the top arm disabled, and retired rotation and
separate-axis settings are discarded.

Inside is a 16-bit checksum, a format byte, and the packed settings. Older builds
need an update to read formats 2 and 3. The layout is documented in
`src/CrosshairShareCode.cpp`; never change a shipped format, add a new one.

## About

Champion portraits are read from the game's own UI package (`GameUI_SF.upk`) in
your Paladins installation. Crosshair is a product of
[Wolper](https://github.com/thprinkleth/Wolper), at `runtime/products/crosshair`
there. Its settings are kept in `%APPDATA%\Wolper\crosshair.json`.

## License

The code is published to be read. [`LICENSE`](LICENSE) does not allow using,
changing or redistributing it without the author's permission. The map pictures
in `assets/maps` show Paladins, which belongs to its owners.
