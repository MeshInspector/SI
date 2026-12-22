# The Windows installers

One MSI project, `source/Installer/SmileInspectorInstaller/SmileInspectorWix.wixproj`. OraCAD's, built the
same way, moved with it to the OraCad repository.

## `Assembly.wxs` is generated - never edit it

It is checked in, but it is the output of the build, not its input. The `BeforeBuild` target of each
`.wixproj` does two things:

1. `scripts/build_installer_folder.py` wipes `build/temp/InstallerFolder` and copies into it what
   `build/Release_x64` holds under these patterns: `*.dll`, `*.exe`, `meshlib/`, `resource/`, `locale/`,
   the fonts (`*.ttf`, `*.otf`, `*.ttc`), `*.json`, `*.zip` - without the DLLs `scripts/not_shipped.py` names,
   gtest and gmock: the build folder has them for the test programs.
2. `HeatDirectory` harvests that folder and writes `Assembly.wxs` over the checked-in one.

So:

- **A file added to or removed from `resource/`** - an svg icon, a png going away - needs no change to
  any installer file. It is installed if the build put it into `Release_x64`, and gone if it did not.
- **The checked-in `Assembly.wxs` is stale and says nothing.** It lists only part of `resource/svg`, for
  instance; that does not mean the rest is missing from the MSI. Don't read it to answer "is this file
  installed", and don't clean entries out of it - the next build rewrites it anyway, so such a diff is
  only noise in a PR.
- **A new kind of file outside those patterns** is added to `files_to_install` in
  `build_installer_folder.py`; it and the exceptions in `not_shipped.py` decide what goes in.

`Product.wxs` is the hand-written part - the product, the features, the shortcuts - and is edited as
code.
