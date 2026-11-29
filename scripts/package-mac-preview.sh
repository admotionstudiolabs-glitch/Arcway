#!/bin/sh
set -eu
root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root"

app=build/Arcway.app
browser="$app/Contents/Helpers/Arcway Web.app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources/assets" "$browser/Contents/MacOS"
install -m 0755 build/arcway "$app/Contents/MacOS/Arcway.new"
mv -f "$app/Contents/MacOS/Arcway.new" "$app/Contents/MacOS/Arcway"
install -m 0755 build/arcway-browser "$browser/Contents/MacOS/arcway-browser.new"
mv -f "$browser/Contents/MacOS/arcway-browser.new" "$browser/Contents/MacOS/arcway-browser"
install -m 0644 build/assets/*.bmp build/assets/*.txt "$app/Contents/Resources/assets/"

python3 - "$app" "$browser" <<'PY'
import plistlib
import sys
from pathlib import Path

for path, title, executable, bundle_id in (
    (sys.argv[1], "Arcway", "Arcway", "local.arcway.preview"),
    (sys.argv[2], "Arcway Web", "arcway-browser", "local.arcway.preview.browser"),
):
    with (Path(path) / "Contents/Info.plist").open("wb") as output:
        plistlib.dump({
            "CFBundleDisplayName": title,
            "CFBundleExecutable": executable,
            "CFBundleIdentifier": bundle_id,
            "CFBundleName": title,
            "CFBundlePackageType": "APPL",
            "CFBundleShortVersionString": "1.4",
            "CFBundleVersion": "5",
            "NSHighResolutionCapable": True,
        }, output)
PY

codesign --force --sign - "$browser"
codesign --force --sign - "$app"
codesign --verify --deep --strict "$app"
