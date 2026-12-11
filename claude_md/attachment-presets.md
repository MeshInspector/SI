# The attachment preset

Which activator goes on which tooth, by the movement planned for it. The preset lives in the
configuration, under `technical.Attachments.AutoPlacement`, and has two halves:

* `activators` — what to place: the library, the shape, how it is turned and where on the crown it sits.
  Written by hand, and **per account**: the same `rootCorrectionHorizontal` takes `Root tip` from
  `0_active` in our default and from `Attachments` in the StarSmile configuration. A shape the loaded
  libraries do not hold is reported by activator when the run ends, not swallowed.
* `teeth` — the rules: by FDI, a `priorities` list of any length, the first whose conditions hold wins.

  The list replaced three fields named `first`, `second` and `third`, which a configuration written
  before it still holds and the reader still takes. They are read-only and they win: an account lays
  its diff over ours, so a tooth carrying both carries ours as the list and theirs as the three, and
  the ones the account wrote are the ones to answer. `validate` reports a tooth that carries both.
  Our own default is the list alone, which is what makes that rule unambiguous - keep it that way.

  The list is an array, and a diff replaces an array whole. That is the point of it: removing a rule
  of ours used to take an explicit `"third": null` on every tooth of the table.

## A mirrored pair follows the movement, not the number

`shapeBySign` names an axis and two shapes, one for each direction: a rotation clockwise and one
counterclockwise. A shape is one body on every tooth, so what picks it is the physical movement of the tooth
in its own axes - the unsigned decomposition, `XfUtils::extractXf` - and never the number of the teeth
movement table. That number is the signed one (`XfUtils::extractXfSigned`): mirrored between the sides of a
jaw by `technical.XfValuesSigns`, and flipped whole by `technical.InvertRotationSign`. -6 of rotation on 13
and on 23 turns the two teeth opposite ways, and the same turn reads +6 in one convention and -6 in the other.

`AttachmentPlacement::shapeOf` therefore takes the sign of the quadrant back off the movement before it looks
at its direction. For rotation `positive` is a clockwise turn seen from the occlusal side, which is why both
our preset and StarSmile's name the clockwise shape there; for any other axis it is the positive direction of
the tooth's own axis.

Before SI-4586 the number was taken as it stood. Under either convention that was right on one side of each
jaw and wrong on the other - which side depended on `InvertRotationSign`: with it on, as StarSmile has it,
13 and 33 were right and 23 and 43 wrong; with it off, the other way round. The shapes of the two libraries
are the same files under two names, so one rule serves both.

## The round trip

No table is kept in the repository. The configuration is the original, and the spreadsheet an
orthodontist reads is written out of it. Both ends live in the attachments plugin, under developer mode:

1. **Save presets** writes the preset in effect as a CSV.
2. The customer edits the thresholds and sends it back.
3. **Load presets** reads it and writes the whole `AutoPlacement` section beside it as JSON — the
   rules from the table, the activators from the preset the table was read against, since a table names
   an activator and says nothing of the shape behind it. A line that cannot be read stops the run: the
   dialog lists what is wrong and no half-preset is written.
4. That JSON goes into the `AppConfigDiff.json` of that account. Never into the default: the default is
   ours, and an account brings its own.

Our own preset is not in this repository: `GeneralConfig.json` holds an empty `AutoPlacement`, which
places nothing. Ours is `AppConfigDiff.json` of the closed `LibrarySmileInspector`, deployed by
`scripts/deploy_default_configuration.py`; the sample attachment library its activators name lies there
too, in `attachments/`. `AttachmentAutoPlacementTest` reads both from a checkout of it next to this
repository and skips its case tests without one.

The file is semicolon-separated with a BOM, so a spreadsheet in any locale opens it as a table. A tooth
carries both numberings the way the customer table writes it — `2 (17)`, universal first and FDI in
parentheses — and the parentheses are what is read back, since the configuration is keyed by FDI.
Whatever numbering the screen shows does not reach the file: Palmer is drawn with glyphs of our own font
(`U+E900` and up) and would arrive in Excel as empty boxes.

Words in the file are the words on screen — the axis labels under the `Teeth movement` context, the
priorities, `at least one condition` / `all conditions`, `ignored` for an axis a rule leaves out — so a
change of translation moves both ends at once. Reading them back builds a regex out of the very format
string that wrote them, which is why nothing has to be kept in step by hand.

## Why a tooth got its attachment, or did not

Every automatic placement writes the reasoning into the log, for support to answer a customer from: a
line per rule of every tooth, then one `Result` line with what the run actually did. Search the log for
`AutoAttachmentPlacement`:

```
AutoAttachmentPlacement: Tooth 13 (UNS 6) -> Check 1 "Root correction, vertical" (at least one condition) -> Fail -> Problem: Rotation 7.00° not match (<= -10 or >= 10); Angulation 0.00° not match (<= -3 or >= 3) => Skip attachment "Root correction, vertical"
AutoAttachmentPlacement: Tooth 13 (UNS 6) -> Check 2 "Rotational" (all conditions) -> Pass -> Occlusal 0.0 mm match (< 0.2); Mesial 0.0 mm match (> -0.6 and < 0.6); Rotation 7.00° match (<= -6 or >= 6); Angulation 0.00° match (> -3 and < 3) => Setup attachment "Rotational"
AutoAttachmentPlacement: Tooth 13 (UNS 6) -> Check 3 "Extrusion" -> Not checked: check 2 already passed => Skip attachment "Extrusion"
AutoAttachmentPlacement: Tooth 13 (UNS 6) -> Result -> Setup attachment "Rotational": shape "Rotation" of library "0_active"
```

A failed rule names the conditions that broke it, a passed one those that carried it. A value is shown
at the precision of the teeth movement table unless that would round it onto a threshold; the dialog that
explains an attachment shows the same number, and writes a condition through the same `boundsText`, in
translated words. The log is in English whatever the interface language.

`technical.Attachments.autoPlacementLogLevel` says at which level it is written: `info` by default,
`debug` or `trace` to keep it out of an ordinary log, `off` for none. A `warn` or an `error` would only
hide it, so they write it at `info`. Below the level the application logs at, the lines are not even built.

The lines come out of `chooseActivator` itself, given a `trace`, so the log cannot tell another story than
the choice. A rule's `Setup` is what the preset asks for; the `Result` line is what the run did, and it may
still skip the tooth.

## The profile is for foreign tables only

`scripts/attachments/profiles/*.json` have nothing to do with what the application displays. They serve
one case: a table that did **not** come out of the plugin — the customer's own spreadsheet, in their own
language and layout, like the Google sheet StarSmile keeps. The profile says how that table spells its
column titles, its priorities, its activators and its "any", so that
`scripts/attachments/presets_from_csv.py` can turn it into the `teeth` section.

Priorities are spelled twice there. `priorities` is a word per number — `второй приоритет` — and goes
only as far as somebody wrote the words down, which is to the third; `priorityPattern` is a regex whose
first group is the number, and goes as far as a table counts. The words are tried first, so a table
already read keeps reading the way it did.

```sh
py -3.12 scripts/attachments/presets_from_csv.py their_table.csv \
         --profile scripts/attachments/profiles/ru.json --indent 8
```

It maps names to ids and nothing else: no shapes, no libraries, no titles for the screen. Those live in
`activators`, per account.

When every customer works through the plugin, the profiles and the converter become unnecessary — one
format, one vocabulary, taken from the translations.

## Where a threshold ends

A condition asks an axis to fall `inside` an interval or `outside` one, either end open when it is null.
The two carry the strictness as well as the geometry:

| the table says | the configuration holds | holds for |
| --- | --- | --- |
| `> -6 and < 6` | `{ "inside": [ -6.0, 6.0 ] }` | strictly between |
| `<= -6 or >= 6` | `{ "outside": [ -6.0, 6.0 ] }` | the ends included |
| `> 0.2` | `{ "inside": [ 0.2, null ] }` | strictly greater |
| `>= 0.2` | `{ "outside": [ null, 0.2 ] }` | 0.2 and more |

The asymmetry is deliberate. A table writes a pair of priorities as "> 6" above "< 6", and only this
combination — a strict `inside` against an inclusive `outside` — answers every movement exactly once. Two
strict rules leave the 6 itself to nobody, which is what the customer table did to eight premolars and to
every extrusion of exactly 0.2 mm; two inclusive ones answer twice. The threshold goes to the rule that
asks for the larger movement.

The cost is that `inside` and `outside` cannot be strict or inclusive independently: "strictly outside"
and "inclusive inside" are unreachable. Should a clinical case ever need one, the configuration would
have to write the sign itself (`{ "gt": 6 }` against `{ "ge": 6 }`), which is a format change and a new
case format version.
