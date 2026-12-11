# Branding an account

An account gets its own colours by naming a few, not by editing eighty. The names live in the theme, in
a `Palette` section of its own, and everything else - the rest of the theme, every style - refers to them
instead of spelling a colour out again. A whole rebranding is a file of these seven lines:

```json
{
  "ImGuiPreset": "SmileInspector",
  "Palette": {
    "Accent":     [ 122, 46, 230 ],
    "Hover":      [ 244, 234, 255 ],
    "Background": [ 29, 18, 50 ]
  }
}
```

The file is a difference rather than a copy: `loadTheme()` reads ours and lays the account's over it
section by section, so the ribbon, the scene and every colour a portal does not collect stay ours. A
colour is taken whole - half of ours under half of theirs would be no colour at all, our `ref` left
standing beside their components - and a section, the `Palette` above all, is merged entry by entry.

What an account does not name falls back to a colour of ours compiled in, so a theme that carries no
palette at all - one written before any of this - paints what it always painted. And what follows from
the accent is worked out from it: an account that names an `Accent` and no more gets `Hover` washed
over `FrameBackground`, and the main button at that accent, hovered at 204 and pressed at 233.

All four are washed opaque rather than left translucent, since an entry of the theme carries an opacity
of its own - the gradient button says `a: 255` - which would flatten the three states of a button into
the one accent underneath. Washed over the ground they come out lighter than the accent, so a
rebranded button lightens under the mouse where ours darkens: our own `ButtonMain` ramp is the accent
taken 20 and 29 per cent towards black, and the two rules disagree. The lighter one stays, because it
is what the accounts branded this way already look like, and a rule is not worth a change of their
design; an account that wants the darker ramp names the three colours itself.

## What the portal writes

The customization page of the portal collects four colours, and each goes into the palette under the
name the page itself uses:

| field of the page | what it says there | palette |
| --- | --- | --- |
| Background | Main app/viewer background | `Background` |
| Accent | Buttons, active states, selected items | `Accent` |
| Hover | Hover and soft selected states | `Hover` |
| Text | Primary interface text | `Text` |

The first of them is the ground of the **viewport**, not of the interface: what the portal means by the
background of the application is the surface the scene stands on, and that is the only one of the four
an account brands that a dialog never shows. The ground a dialog, a card or a field stands on is
`FrameBackground`, which the page does not collect and which stays white unless a designer says
otherwise. The two were one entry until the portal said which it meant.

Everything else in the palette is a designer's business rather than an account's, and is left out of an
account's file unless somebody deliberately sets it.

## What each name is responsible for

| name | ours | what it paints |
| --- | --- | --- |
| `Accent` | `#1C9C01` | the brand: the active ribbon tab, a plugin button, a selected object, a check mark, a progress bar |
| `Hover` | `#BBE1B3` | the same brand as a wash: a hovered tab, a Header Quick Access icon, the viewport border |
| `AccentBlue` | `#2877D7` | the swatch that marks what is not the main thing: the icon of a zone taking a folder rather than a file, the Optional badge beside a field |
| `SecondaryGray` | `#D6D8E0` | the swatch an empty checkbox is filled with while it cannot be ticked |
| `AccentWash` | `#E9F3DB` | the soft ground under a pressed light button of the new case screen |
| `White` | `#FFFFFF` | the swatch: a caption on a filled button, the fill of an outlined one - whatever is white because it is white |
| `FrameBackground` | `#FFFFFF` | the ground a thing of the interface sits on and stands for white: a dialog, a modal, the top panel, a card, a field |
| `Background` | `#EEF0F5` | the ground the scene stands on, and the one of the four an account brands by that no dialog shows |
| `Surface` | `#F1F3F7` | the ground a field sits on: the new case screen, a disabled input, a hovered light button |
| `Tertiary` | `#DBDDE5` | a button outlined at rest, the fields of the new case screen, and the separators of the ribbon |
| `BasicBlack` | `#181A1D` | the swatch of the design; `Text` stands for it, and so does the wash a disabled button over the viewport is filled with, at 51 |
| `Text` | `#181A1D` | the text of the interface at large: a caption, a Tertiary button, the disabled one at 77, a zone of the new case screen at 204 |
| `ButtonMuted` | `#98A2B3` | a disabled caption and its icon, and the outline of a hovered Tertiary |
| `Gray` | `#797979` | the caption and the icon of a disabled button over the viewport, on the wash of `Text` at 51 |
| `ButtonTertiaryTextActive` | `#344054` | the caption of a Tertiary once the mouse is on it, and while it is held |
| `ButtonMain`, `…Hovered`, `…Pressed` | `#46AD32`, `#388E3C`, `#2E7D32` | the main button, the gradient button of MeshLib, and the caption of an option in a list, which is the same three by state |
| `ButtonSecondary`, `…Hovered`, `…Pressed` | `#2979FF`, `#2962FF`, `#1C54B2` | the secondary button |
| `ButtonDestructiveText`, `ButtonDestructive` | `#B00000`, `#D32F2F` | the caption of a destructive button, at rest and under the cursor |
| `ButtonDestructiveHovered`, `…Pressed`, `…Disabled` | `#B71C1C`, `#FFEBEE`, `#E57373` | its outline, the fill it is pressed with, the caption it wears when off |
| `ButtonOptionHovered` | `#F3F6F9` | the fill of an option in a list under the cursor |
| `ButtonDisabled` | `#F1F4F8` | a button that is switched off - its fill when it is a filled role, its outline when it is an outlined one - and the fill of a pressed Tertiary |

The blue and the red mean a secondary and a destructive action rather than a brand, and are the same in
every account - but they are named all the same, because a colour can fail against an account's
background: StarSmile's secondary button had to be repainted by hand for exactly that. Named, such a fix
is one line of that account's palette instead of four styles.

## A name says what a colour does, not what it looks like

The design calls `#F1F3F7` *Soft Gray* and `#98A2B3` *Gray*, and naming the palette after that would be
a trap: an account rebrands, the same entry comes out lilac, and the configuration goes on calling it
grey. So an entry is named for the part it plays - except where the design's own name is about the part
already: its *Tertiary* is the third colour of the application rather than a description of that grey, and
it is taken as it stands. The table below carries the design's name beside ours either way, for whoever
reads a swatch sheet and looks for it here.

Two swatches are called *Gray*, one in each set, and they are two colours: the Basic one is `Gray`, what
a disabled button over the viewport is captioned with, and the Button one is `ButtonMuted`, what a
disabled button of a dialog is captioned with.

| design | set | palette | ours |
| --- | --- | --- | --- |
| Accent green Main, 80%, 20% | Basic | `Accent`, and it at 204 and 51 | `#1C9C01` |
| Selected green | Basic | `Hover` | `#BBE1B3` |
| Accent blue | Basic | `AccentBlue` | `#2877D7` |
| Secondary Grey | Basic | `SecondaryGray` | `#D6D8E0` |
| Bright selected green | Basic | the accent at 185 over `FrameBackground` | `#5AB747` |
| White | Basic | `White`, `FrameBackground` standing for it | `#FFFFFF` |
| Basic Black, 80%, 60%, 20% | Basic | `BasicBlack`, `Text` standing for it, and it at 204, 153 and 51 | `#181A1D` |
| Soft Gray | Basic | `Surface` | `#F1F3F7` |
| Gray | Basic | `Gray` | `#797979` |
| Tertiary | both | `Tertiary` | `#DBDDE5` |
| Gray | Button | `ButtonMuted` | `#98A2B3` |
| Dark blue | Button | `ButtonTertiaryTextActive` | `#344054` |
| Light gray | Button | `ButtonDisabled` | `#F1F4F8` |
| Main button: Default, Hover, Active | Button | `ButtonMain`, `…Hovered`, `…Pressed` | `#46AD32`, `#388E3C`, `#2E7D32` |
| Secondary: Default, Hover, Active | Button | `ButtonSecondary`, `…Hovered`, `…Pressed` | `#2979FF`, `#2962FF`, `#1C54B2` |
| Destructive: Dark Red, Red, Red Medium, Soft Red, Light Red | Button | `ButtonDestructiveText`, `…Hovered`, `ButtonDestructive`, `…Disabled`, `…Pressed` | `#B00000`, `#B71C1C`, `#D32F2F`, `#E57373`, `#FFEBEE` |

*Bright selected green* is the one swatch of the set that is no entry of the palette and should not be:
`#5AB648` is the accent washed to 185 over the ground, so the stage the player stands on is written
`{ "ref": "Accent", "a": 185, "over": "FrameBackground" }` and comes out a point from the swatch with our own
green and at the brand's own with anybody else's. An entry would have to be repainted by hand instead.

One swatch of the Basic set is in no palette because nothing uses it: Accent red `#E24344`. Accent blue
and Secondary Grey were two more until what draws them turned up - the folder icon of the new case
screen and the Optional badge, painting `#4A7FD4` beside the first of them, and the empty checkbox of
a row that cannot be clicked. Both are named for the swatch rather than for a part, as `White`,
`BasicBlack` and `Gray` are: two roles already share the blue, and neither colour is any more of a
brand than the blue of a secondary button - they are the same in every account.

## The four spellings of a reference

| written as | where it fits |
| --- | --- |
| `"Accent"` | the colour is the whole value |
| `[ "Accent", 204 ]` | the same colour at another opacity |
| `{ "ref": "Accent", "a": 77 }` | the colour is an entry of components, and keeps its own opacity and its comment |
| `{ "ref": "Accent", "a": 77, "over": "FrameBackground" }` | the same tint, worked out against that ground and written opaque |

The theme uses the third: its entries carry a `comment` saying what each colour paints, and that is worth
more than the brevity of the other two. A style, having nothing else to keep, uses the first two.

The palette itself takes them as well, and one entry may stand for another: the design names a swatch,
`BasicBlack`, and a role, `Text`, and the role is written `"Text": "BasicBlack"`. An account then
repaints the swatch and every role over it follows. Which of the two the file declares first does not
matter - they resolve until nothing moves, and a circle resolves nothing and says so in the log.

The fourth is for an element whose background is not the one the opacity was chosen against. `TabHovered`
is the case to remember: `MRRibbonButtonDrawer` paints the hovered tabs **and** the Header Quick Access
icons with it, and the strip behind them is nearly black - a translucent accent comes out dark green
there instead of the pale tint it is on white.

## Where it is resolved

`ColorPalette::resolveReferences` does the substitution, and `loadTheme()` calls it once the account's
theme has been laid over ours, before the pair reaches `MR::ColorTheme` - which knows nothing of any
palette and is handed plain colours, the resolved copy being what lands in the user themes directory. A
style resolves later still, when it is applied: the styles are read before the theme, and the theme can
change while the application runs.

An account's styles are a difference as well. `StyleManager::readStyles` reads ours first and the
account's over them, and a style that bears a name read before continues it instead of replacing it - so
a file that repaints the button of `StageSlider` and says nothing about its text keeps the text ours.
Written the other way round it is a style of three keys against our five, and the two missing ones are
asked for at every frame: `the style StageSlider says nothing about the colour 0`, eleven thousand times
in a log.

A name the palette does not hold is no reference. A theme carries strings of its own - the `ImGuiPreset`
above all - and mistaking one for a colour once left the application entirely black, since
`ColorTheme::setupFromJson` asks `isString()` of that member before it reads anything else.

## `colorOf` in code

A call to `ColorPalette::colorOf` in a drawing is barely better than the number it replaced: it names
the swatch but not the element, so nothing can be repainted without recompiling, and the only way to
find out what an account's brand reaches is to read the code. **A colour that paints a named element
belongs in a style.** Two exceptions, and they are the whole list:

- the bridge into ImGui - `fixImGuiStyle_` of the three applications, which hands `MR::ColorTheme` the
  accent before any style exists;
- the sign-in screen (`bigAuthButton` of `AuthorizationPlugin`), drawn by hand and reached in the patient
  viewer, which never calls `initStyles`.

Reading a style costs nothing and is the same at every call: `SI::UI::styleColor( style, ImGuiCol_… )`
for a colour ImGui has a slot for, `SI::UI::styleColor( style, "IconColor" )` for one it has not. The
second form takes a name from `Style::ourColorKeyMap` in `UIStyle.h` - an icon, the disc under it, a
link - and extending that list is how a style learns to say something the ImGui vocabulary cannot.
`styleFloat` and `styleFloatUnscaled` do the same for the geometry, scaled and as the json writes it.

Whether the style is pushed or read is a separate question, and the drawing decides: a `WithStyle` guard
where ImGui draws the element, a read where the element is painted onto a draw list by hand. Say which
one it is in the comment above the style in the json, since a style that is only read never shows in a
search for its name.

## What stays a number

Only what the brand does not reach: the colours of the scene (back faces, labels, measurements, selected
meshes), the semantic greens of the occlusal contacts, and the greys the design has not named. Those are
the same in every account.

Everything a rebranding has to touch should be a reference. The rule is worth keeping because breaking it
is silent: StarSmile's theme, recoloured by hand, kept our green in eleven entries nobody thought to
change - the hovered tab, the clicked tab, the quick access background, the whole second gradient button
- and its styles in twenty-seven more.

## The check

`scripts/check_style_names.py` reads the theme and the styles and says what nothing carries: a name no
palette holds, in any of the four spellings; a key no style knows, which is read by nobody; a font we do
not have; a colour of "Ribbon Colors" `MR::ColorTheme` does not name; the same key written twice, where
json keeps one value and a `std::map` the other. The vocabularies come out of the code - `sDefaults` of
`ColorPalette.cpp`, the maps of `UIStyle.h`, `getRibbonColorTypeName` of MeshLib - so the check follows
a rename instead of having to be told about it. It runs on every pull request, beside the format checks -
where the submodules are not checked out, so there the names of "Ribbon Colors" go unchecked and the run
says as much.

An account's own pair is checked the same way, with its palette:

```
python scripts/check_style_names.py --palette UserTheme.json UserTheme.json UserStyles.json
```

## The look is a style, not a config key

What an element looks like - a padding, a rounding, an outline, the spacing between rows, a font, the
size of a control - belongs in `SmileInspectorStyles.json`, never in `GeneralConfig.json`. The config is
for behaviour: what a tool computes, which keys it reads, what it does on start. The two are told apart
by who changes them - a designer and an account change the look, through their own theme and styles; the
config an account may not touch at all.

The colours went first; the sizes followed on 2026-09-29. `DialogBaseStyle` is what a plugin dialog is
drawn under - its `WindowPadding`, `WindowRounding`, `WindowBorderSize` and `ItemSpacing` - and
`SmileBasePlugin::drawDialog` holds it over the whole dialog, so `Begin` takes the padding and the
rounding from it and the rows take the spacing. The keys it replaced - `windowRoundingRadius`,
`windowBorder` - are gone from the config, and a number nobody reads is left behind in the configuration
of an account until that file is next updated.

A dialog that needs its own look names its style instead of carrying a number: `BaseDialogStyle::styleName()`
returns `DialogBaseStyle` unless a dialog overrides it, and the style it names extends the base one -

```json
"CaseInfoDialogWindow": { "extends": "DialogBaseStyle", "WindowBorderSize": 0.0 }
```

Two things to keep in mind when moving a number across. A size a style applies is scaled as it is applied,
so a caller that used to scale the config value itself must stop - that is what `beginCustomStatePlugin`
does with the border it measures the title bar by. And a style is applied for as long as its guard lives:
a value ImGui reads once, at `Begin`, needs the guard only around it, while `ItemSpacing`, read as every
row is laid out, needs it over the whole dialog.

Where a number has to stay in code - a default for a helper that may be called with no style around it -
it lives in one place, and everything that needs it asks there: `SI::UI::getSegmentedSwitcherHeightUnscaled()`
is the height of a segmented switcher, the jaw switchers and the mode switchers of the dialogs alike.

## The measures a dialog shares

A few numbers are the same all through a dialog, and each of them lives in one place:

- **The corner of a button is 8.** `ButtonBaseStyle` says it once and every role extends it - Main, Secondary,
  Tertiary, Destructive, Option, Standard and the rest - so a button of a dialog is never rounded by hand. The
  styles that say otherwise are the ones the design asks for by name: the buttons of New Case are 24, a
  segmented switcher is 16 because it is a capsule, the analysis panel of the doctor viewer is 12.
- **The height of a button is `technical.BaseDialogStyle.buttonHeight`**, 32, read through
  `BaseDialogStyle::buttonHeight()`. A dialog that needs another height for a control of its own hides it with
  a height of its own; none of the three dialogs drawn to the design does.
- **The width of a button is not a number at all.** A row of buttons is a table -
  `ImGuiHelpers::calcButtonColumnWidths` for two that share a row, `ImGuiTableFlags_SizingStretchSame` for a
  grid of equal cells - so the buttons follow the width of the dialog and no config key holds a width.
- **The plate of a hints panel is `InfoFrame`**, and its `FrameRounding` of 8 is both the corner and the room
  the content keeps from the edge. `SmileBasePlugin::drawInfoPanel_` draws it; a plugin writes only
  `drawInfoPanelContent_` and gets the ground, the outline and the font of the panel with it.

## One switch, two places to show it

The jaw the tools work on is one choice of the application, `ActiveJaw`. The button of the quick access panel is
where it is shown by default; `technical.Plugins.ActiveJaw.switchersInPlugins` adds the second place, the switcher
inside a dialog, for a customer who would rather have it there. It is the same switch with the same three states
and the same restrictions - nothing a switcher can do the button cannot, and the two never disagree.

That is why a plugin says how it uses the jaw rather than what it draws. `SmileBasePlugin::jawUsage_()` returns
`Single` for a plugin that takes one jaw, `Both` for one that takes both and `Fixed` for one that picks the jaw
itself - Occlusal Facial Setup takes the lower one - and while a `Fixed` plugin is on the button only says which
jaw it is. Showing the switcher makes that plugin `Single` instead: what the user may choose in the dialog, they
may choose in the panel. The base class remembers the answer it was given as the plugin was enabled, so a setting
changed under an open plugin cannot leave the count of them uneven.
