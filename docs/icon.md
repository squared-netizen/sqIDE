# sqIDE's icon

## Vision

Jesse, Dec 24, 2026: "sqIDE need an icon now. i was thinking wrench and hammer
with sqterms logo between."

sqterm is the base every squared app is built on, so its mark (zsh's `%` and
a solid cursor block, lavender `#E6E1FF` and cyan `#05D9E8` on `#0B0719`)
stays as it is; the wrench and hammer say this one is for making things.

## What was drawn

"Between" can read two ways, so both were drawn, plus a colour variant:

1. Tools crossed behind sqterm's mark (on a small tile), dark background.
2. Wrench on the left, hammer on the right, mark in the middle, dark
   background. **Picked.**
3. As 1, on the green sqIDE used before.

All three were checked at launcher size (48 px) and against Android's
adaptive-icon safe zone: the circle of 66 units in the 108 unit canvas,
which a round launcher mask keeps.

## Where it lives

- `sq_android/res/drawable/ic_launcher_foreground.xml`: the source. Each tool
  is an upright path around 0,0, placed by its group; the mark is sqterm's
  own paths at 0.4 scale.
- `sq_android/res/values/colors.xml`: the background, sqterm's `#0B0719`.
- `sq_android/res/mipmap-hdpi/ic_launcher.png`: legacy fallback (API < 26),
  the vector rendered at 72 px.

## Extension options

- A monochrome layer (`<monochrome>`, Android 13 themed icons) from the same
  paths, if themed icons are wanted.
- A round legacy icon (`ic_launcher_round`) for old launchers that ask for
  one.
