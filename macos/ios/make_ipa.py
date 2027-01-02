#!/usr/bin/env python3
"""Package the iPhone build as an unsigned .ipa for sideloading.

The .ipa holds only the executable, Info.plist, the icon (icon1024.png, drawn by
make_icon.swift) and the Settings app's page. The game's
files are copied into the app's Documents afterwards (Finder or iTunes file sharing,
or the Files app). Sideloading tools sign the app with their own certificate.
"""
import argparse
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile
import zipfile

here = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("exe", type=Path)
parser.add_argument("ipa", type=Path)
args = parser.parse_args()


def xcrun(*cmd):
    return subprocess.run(["xcrun", *cmd], check=True, capture_output=True, text=True).stdout.strip()


with tempfile.TemporaryDirectory() as tmp:
    app = Path(tmp) / "Payload" / "Mafia.app"
    app.mkdir(parents=True)
    exe = app / "Mafia"
    shutil.copy2(args.exe, exe)
    # The linker signs arm64 output ad hoc; the .ipa is to be unsigned.
    subprocess.run(["codesign", "--remove-signature", str(exe)], check=False, capture_output=True)
    subprocess.run(["xcrun", "strip", "-x", str(exe)], check=True)

    # The icon: an asset catalog compiled by actool, which also names it in Info.plist.
    catalog = Path(tmp) / "Assets.xcassets"
    icons = catalog / "AppIcon.appiconset"
    icons.mkdir(parents=True)
    shutil.copyfile(here / "icon1024.png", icons / "icon1024.png")
    (catalog / "Contents.json").write_text('{"info":{"author":"xcode","version":1}}')
    (icons / "Contents.json").write_text(
        '{"images":[{"filename":"icon1024.png","idiom":"universal","platform":"ios","size":"1024x1024"}],'
        '"info":{"author":"xcode","version":1}}')
    partial = Path(tmp) / "partial.plist"
    subprocess.run(["xcrun", "actool", str(catalog), "--compile", str(app), "--platform", "iphoneos",
                    "--minimum-deployment-target", "17.0", "--app-icon", "AppIcon",
                    "--target-device", "iphone", "--target-device", "ipad",
                    "--output-partial-info-plist", str(partial), "--errors", "--warnings"],
                   check=True, capture_output=True)

    subprocess.run(["xcrun", "ibtool", str(here / "Launch.storyboard"), "--compile", str(app / "Launch.storyboardc"),
                    "--target-device", "iphone", "--target-device", "ipad", "--minimum-deployment-target", "12.0"],
                   check=True, capture_output=True)

    info = plistlib.loads((here / "Info.plist").read_bytes())
    info.update(plistlib.loads(partial.read_bytes()))
    sdk_version = xcrun("--sdk", "iphoneos", "--show-sdk-version")
    info.update({
        "DTPlatformName": "iphoneos",
        "DTPlatformVersion": sdk_version,
        "DTSDKName": "iphoneos" + sdk_version,
        "DTSDKBuild": xcrun("--sdk", "iphoneos", "--show-sdk-build-version"),
    })
    with (app / "Info.plist").open("wb") as f:
        plistlib.dump(info, f, fmt=plistlib.FMT_BINARY)
    (app / "PkgInfo").write_text("APPL????")
    shutil.copytree(here / "Settings.bundle", app / "Settings.bundle")

    allowed = {"Mafia", "Info.plist", "PkgInfo", "Assets.car", "Settings.bundle", "Settings.bundle/Root.plist"}
    present = {str(p.relative_to(app)) for p in app.rglob("*")}
    present = {p for p in present if not (p.startswith("AppIcon") and p.endswith(".png"))
               and not p.startswith("Launch.storyboardc")}
    if present - allowed:
        raise SystemExit(f"Unexpected files in the bundle: {sorted(present - allowed)}")

    args.ipa.parent.mkdir(parents=True, exist_ok=True)
    out = args.ipa.with_suffix(".ipa.tmp")
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for path in sorted((Path(tmp) / "Payload").rglob("*")):
            rel = path.relative_to(tmp)
            info = zipfile.ZipInfo.from_file(path, str(rel))
            if path.is_dir():
                z.writestr(info, "")
            else:
                info.compress_type = zipfile.ZIP_DEFLATED
                z.writestr(info, path.read_bytes())
    out.replace(args.ipa)
print(f"Built {args.ipa} ({args.ipa.stat().st_size // 1024 // 1024} MB, unsigned, no game data)")
