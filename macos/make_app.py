#!/usr/bin/env python3
"""Assemble Mafia.app from the native executable.

The bundle carries copies of the non-system libraries the executable links, so it keeps
working after Homebrew upgrades. It never contains game data: the app looks for an
installation beside itself, or asks for one on first start.
"""
import argparse
import os
from pathlib import Path
import plistlib
import shutil
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("exe", type=Path)
parser.add_argument("app", type=Path)
parser.add_argument("--version", default="0.2.23")
parser.add_argument("--icon", type=Path, help="1024x1024 PNG for the app icon")
parser.add_argument("--licenses", type=Path, help="licence texts of the bundled libraries, from deps.sh")
args = parser.parse_args()

SYSTEM = ("/usr/lib/", "/System/")


def run(*cmd):
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)


def links(binary):
    out = subprocess.run(["otool", "-L", str(binary)], check=True, capture_output=True, text=True).stdout
    return [line.strip().split(" (")[0] for line in out.splitlines()[1:]]


def rpaths(binary):
    out = subprocess.run(["otool", "-l", str(binary)], check=True, capture_output=True, text=True).stdout.splitlines()
    return [out[i + 2].split()[1] for i, line in enumerate(out) if line.strip() == "cmd LC_RPATH"]


app = args.app.resolve()
tmp = app.with_name(app.name + ".tmp")
shutil.rmtree(tmp, ignore_errors=True)
contents = tmp / "Contents"
macos, frameworks = contents / "MacOS", contents / "Frameworks"
for d in (macos, frameworks, contents / "Resources"):
    d.mkdir(parents=True)
exe = macos / "Mafia"
shutil.copy2(args.exe, exe)

# The macOS the executable was built for
load = subprocess.run(["otool", "-l", str(args.exe)], check=True, capture_output=True, text=True).stdout.split()
minimum = load[load.index("minos") + 1] if "minos" in load else "11.0"

with (contents / "Info.plist").open("wb") as f:
    plistlib.dump({
        "CFBundleDevelopmentRegion": "en",
        "CFBundleDisplayName": "Mafia",
        "CFBundleExecutable": "Mafia",
        "CFBundleIdentifier": "org.mafia-re.Mafia",
        "CFBundleInfoDictionaryVersion": "6.0",
        "CFBundleName": "Mafia",
        "CFBundlePackageType": "APPL",
        "CFBundleShortVersionString": args.version,
        "CFBundleVersion": args.version,
        **({"CFBundleIconFile": "AppIcon"} if args.icon else {}),
        "LSApplicationCategoryType": "public.app-category.action-games",
        "LSArchitecturePriority": subprocess.run(["lipo", "-archs", str(args.exe)], check=True,
                                                 capture_output=True, text=True).stdout.split(),
        "LSMinimumSystemVersion": minimum,
        "NSHighResolutionCapable": True,
        "NSSupportsAutomaticGraphicsSwitching": True,
        "GCSupportsGameMode": True,
    }, f)
(contents / "PkgInfo").write_text("APPL????")

if args.icon:
    iconset = tmp.with_name("AppIcon.iconset")
    shutil.rmtree(iconset, ignore_errors=True)
    iconset.mkdir()
    for points in (16, 32, 128, 256, 512):
        for scale in (1, 2):
            name = f"icon_{points}x{points}{'@2x' if scale == 2 else ''}.png"
            run("sips", "-z", str(points * scale), str(points * scale), str(args.icon), "--out", str(iconset / name))
    run("iconutil", "-c", "icns", str(iconset), "-o", str(contents / "Resources" / "AppIcon.icns"))
    shutil.rmtree(iconset)

# Copy every non-system dependency, then point all references at the bundled copies.
def resolve(ref, origin):
    """The file a load command names, for a binary whose original lives at origin."""
    if not ref.startswith("@"):
        return ref
    here = os.path.dirname(origin)
    if ref.startswith(("@loader_path/", "@executable_path/")):
        return os.path.normpath(os.path.join(here, ref.split("/", 1)[1]))
    rest = ref.split("/", 1)[1]
    for path in rpaths(origin):
        path = path.replace("@loader_path", here).replace("@executable_path", here)
        if os.path.exists(os.path.join(path, rest)):
            return os.path.normpath(os.path.join(path, rest))
    for prefix in (here, "/opt/homebrew/lib", "/usr/local/lib"):  # here: a library's own @rpath install name
        if os.path.exists(os.path.join(prefix, rest)):
            return os.path.join(prefix, rest)
    raise SystemExit(f"Cannot resolve {ref} for {origin}")


origin = {exe: os.path.realpath(args.exe)}
names = {}          # (binary, load command) -> bundled file name
todo = [exe]
while todo:
    binary = todo.pop()
    for ref in links(binary):
        if ref.startswith(SYSTEM):
            continue
        source = os.path.realpath(resolve(ref, origin[binary]))
        name = os.path.basename(ref)
        if os.path.realpath(source) == origin[binary]:
            continue  # the library's own install name
        names[(binary, ref)] = name
        dest = frameworks / name
        if not dest.exists():
            shutil.copyfile(source, dest)
            os.chmod(dest, 0o755)
            origin[dest] = source
            todo.append(dest)

for binary in origin:
    for path in rpaths(binary):
        run("install_name_tool", "-delete_rpath", path, str(binary))
    cmd = ["install_name_tool"]
    if binary != exe:
        cmd += ["-id", "@rpath/" + binary.name]
    for ref in links(binary):
        if (binary, ref) in names:
            cmd += ["-change", ref, "@rpath/" + names[(binary, ref)]]
    cmd += ["-add_rpath", "@executable_path/../Frameworks" if binary == exe else "@loader_path"]
    run(*cmd, str(binary))

leftover = [(b.name, r) for b in [exe, *frameworks.iterdir()] for r in links(b)
            if not r.startswith(SYSTEM) and not (r.startswith("@rpath/") and (frameworks / r[7:]).exists())]
if leftover:
    raise SystemExit(f"Unbundled references remain: {leftover}")

if args.licenses:
    dest = contents / "Resources" / "Licenses"
    shutil.copytree(args.licenses, dest)
    (dest / "README.txt").write_text(
        "Mafia.app bundles these libraries, unmodified apart from build options:\n\n"
        "  FFmpeg 9.1        LGPL 2.1 or later  https://ffmpeg.org/releases/ffmpeg-9.1.tar.xz\n"
        "                    (only the Bink, Indeo, ADPCM, PCM and MP3 decoders; no GPL parts)\n"
        "  OpenAL Soft 1.25.2  LGPL 2.0 or later  https://openal-soft.org/openal-releases/openal-soft-1.25.2.tar.bz2\n"
        "  SDL 3.4.22        zlib (SDL3/)       https://github.com/libsdl-org/SDL/releases/tag/release-3.4.22\n"
        "  libogg 1.3.6      BSD                https://downloads.xiph.org/releases/ogg/libogg-1.3.6.tar.gz\n"
        "  libvorbis 1.3.7   BSD                https://downloads.xiph.org/releases/vorbis/libvorbis-1.3.7.tar.gz\n\n"
        "FFmpeg and OpenAL Soft are separate libraries in Contents/Frameworks, so they can be replaced with\n"
        "other builds of the same versions. macos/ios/deps.sh (SDK=macosx) in the source repository builds them.\n")

# FFmpeg records its configure line, which names the builder's folders: write over them, keeping the length
private = [os.fsencode(path) for path in (Path(__file__).resolve().parents[1], Path.home())]
for binary in [exe, *frameworks.iterdir()]:
    data = binary.read_bytes()
    clean = data
    for path in private:
        clean = clean.replace(path, b"/" + b"_" * (len(path) - 1))
    if clean != data:
        binary.write_bytes(clean)

# install_name_tool invalidates signatures. Apple Silicon needs at least an ad-hoc one.
for lib in frameworks.iterdir():
    run("codesign", "--force", "--sign", "-", str(lib))
run("codesign", "--force", "--sign", "-", str(tmp))
run("codesign", "--verify", "--strict", str(tmp))

shutil.rmtree(app, ignore_errors=True)
tmp.rename(app)
print(f"Built {app} with {len(origin) - 1} bundled libraries")
