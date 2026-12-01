#!/usr/bin/env python3
r"""Set up a fresh checkout from your own Skate 3 files (research/DEV_SETUP.md).

  SETUP.cmd                      (same as: python -B tools/setup/setup.py)
  python -B tools/setup/setup.py [--files DIR] [--no-build] [--preset game] [--allow-unknown] [--allow-modified]

Put your files in "skate 3 files" first:
  ISO\            your Skate 3 Xbox 360 disc image (.iso), or an extracted disc folder with default.xex
  Title Update\   the TU3 package (TU_12K2276_000000C000000.00000000000O3) or a bare default.xexp
  DLC\            the Xbox DLC packages as copied off the console (files named by hash), or folders of
                  extracted DLC .big files (Xenia's content folder works)

Setup then
  1. checks the tools (Visual Studio 2022 C++, CMake, the Vulkan SDK, Python),
  2. identifies your files by SHA-256 (tools/setup/known_files.json),
  3. takes the game files out of the ISO / TU / DLC containers UNCHANGED into "skate 3 files/prepared"
     (game/, tu3/default.xexp, dlc/<package>/<name>.big); nothing is converted,
  4. downloads the pinned ReXGlue disassembler source into .deps (tools/setup/deps.json),
  5. writes "skate 3 files/prepared/setup.json" (the receipt CMake checks),
  6. configures, builds and tests the CMake preset (default "game") unless --no-build.
Re-running is cheap: unchanged files are not copied or hashed again.

Only Python 3.10+ is needed (no packages). Nothing here deletes your input files.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.request
import zipfile
from pathlib import Path, PurePosixPath

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))
from stfs import StfsError, StfsPackage, looks_like  # noqa: E402
from xdvdfs import XdvdfsError, XdvdfsImage  # noqa: E402

SETUP_VERSION = 1
TITLE_ID = 0x454108E6
CONTENT_DLC = 0x00000002
CONTENT_TITLE_UPDATE = 0x000B0000
VS_COMPONENT = "Microsoft.VisualStudio.Component.VC.Tools.x86.x64"
VULKAN_TOOLS = ("glslc", "spirv-cross", "spirv-dis", "spirv-val")


class SetupError(Exception):
    pass


def say(msg: str = "") -> None:
    print(msg, flush=True)


def sha256_file(path: Path, hasher=None) -> str:
    h = hasher or hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(8 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def human(n: int) -> str:
    for unit in ("B", "KB", "MB", "GB"):
        if n < 1024 or unit == "GB":
            return f"{n:.1f} {unit}" if unit != "B" else f"{n} B"
        n /= 1024
    return str(n)


# ---------------------------------------------------------------- receipt / file cache

class Receipt:
    """prepared/setup.json: what setup found and made. Its "files" map caches each prepared file's
    size, mtime and SHA-256 so a re-run skips unchanged files."""

    def __init__(self, path: Path):
        self.path = path
        try:
            self.data = json.loads(path.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            self.data = {}
        self.cache: dict = self.data.get("files", {}) if self.data.get("setup_version") == SETUP_VERSION else {}

    def cached_sha(self, rel: str, path: Path) -> str | None:
        entry = self.cache.get(rel)
        if not entry or not path.is_file():
            return None
        st = path.stat()
        return entry[2] if entry[0] == st.st_size and entry[1] == st.st_mtime_ns else None

    def remember(self, rel: str, path: Path, sha: str) -> None:
        st = path.stat()
        self.cache[rel] = [st.st_size, st.st_mtime_ns, sha]

    def save(self, summary: dict) -> None:
        out = dict(summary)
        out["setup_version"] = SETUP_VERSION
        out["files"] = dict(sorted(self.cache.items()))
        self.path.parent.mkdir(parents=True, exist_ok=True)
        tmp = self.path.with_suffix(".json.part")
        tmp.write_text(json.dumps(out, indent=1), encoding="utf-8", newline="\n")
        tmp.replace(self.path)


def link_or_copy(src: Path, dest: Path) -> None:
    """Hard link when source and destination share a volume (no extra disk space), else copy."""
    dest.parent.mkdir(parents=True, exist_ok=True)
    part = dest.with_name(dest.name + ".part")
    if part.exists():
        part.unlink()
    try:
        os.link(src, part)
    except OSError:
        shutil.copyfile(src, part)
    part.replace(dest)


# ---------------------------------------------------------------- tools on this PC

def vswhere() -> Path | None:
    base = os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")
    p = Path(base) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    return p if p.is_file() else None


def find_visual_studio() -> str | None:
    vw = vswhere()
    if not vw:
        return None
    out = subprocess.run([str(vw), "-latest", "-products", "*", "-requires", VS_COMPONENT, "-property",
                          "installationPath"], capture_output=True, text=True).stdout.strip()
    return out.splitlines()[0] if out else None


def find_cmake() -> Path | None:
    on_path = shutil.which("cmake")
    if on_path:
        return Path(on_path)
    vs = find_visual_studio()
    if vs:
        p = Path(vs) / "Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe"
        if p.is_file():
            return p
    return None


def cmake_version(cmake: Path) -> tuple[int, ...]:
    out = subprocess.run([str(cmake), "--version"], capture_output=True, text=True).stdout
    try:
        return tuple(int(x) for x in out.split()[2].split("-")[0].split(".")[:2])
    except (IndexError, ValueError):
        return (0, 0)


def check_tools(need_build: bool) -> dict:
    found, problems, notes = {}, [], []
    if sys.version_info < (3, 10):
        problems.append(f"Python 3.10 or newer (this is {sys.version.split()[0]}): https://www.python.org/downloads/")
    vs = find_visual_studio()
    found["visual_studio"] = vs
    if not vs:
        problems.append("Visual Studio 2022 (or Build Tools) with 'Desktop development with C++': "
                        "https://visualstudio.microsoft.com/downloads/")
    cmake = find_cmake()
    found["cmake"] = str(cmake) if cmake else None
    if not cmake:
        problems.append("CMake 3.25+ (comes with Visual Studio's C++ workload, or https://cmake.org/download/)")
    elif cmake_version(cmake) < (3, 25):
        problems.append(f"CMake 3.25+ for the build presets ({cmake} is older)")
    sdk = os.environ.get("VULKAN_SDK")
    found["vulkan_sdk"] = sdk
    missing_vk = [t for t in VULKAN_TOOLS if not sdk or not (Path(sdk) / "Bin" / f"{t}.exe").is_file()]
    if missing_vk:
        problems.append("the Vulkan SDK 1.3+ with " + ", ".join(missing_vk) +
                        " (https://vulkan.lunarg.com/sdk/home; reopen the terminal after installing so VULKAN_SDK is set)")
    if not shutil.which("ffmpeg"):
        notes.append("ffmpeg.exe is not on PATH: the game plays its intro movies through it (optional)")
    for n in notes:
        say(f"  note: {n}")
    if problems:
        head = "Missing tools (needed to build):" if need_build else "Missing tools (needed later to build):"
        say(head)
        for p in problems:
            say(f"  - {p}")
        if need_build:
            raise SetupError("install the tools above, then run SETUP again (or use --no-build to only prepare the game files)")
    return found


# ---------------------------------------------------------------- finding your files

def find_inputs(files: Path) -> dict:
    iso_dir, tu_dir, dlc_dir = files / "ISO", files / "Title Update", files / "DLC"
    for d in (iso_dir, tu_dir, dlc_dir):
        d.mkdir(parents=True, exist_ok=True)

    def walk(d: Path, depth: int = 6):
        for p in sorted(d.rglob("*")):
            if len(p.relative_to(d).parts) <= depth:
                yield p

    isos = [p for p in walk(iso_dir) if p.is_file() and p.suffix.lower() == ".iso"]
    folders = [p.parent for p in walk(iso_dir) if p.is_file() and p.name.lower() == "default.xex"]
    tu_packages = [p for p in walk(tu_dir) if p.is_file() and looks_like(p)]
    xexps = [p for p in walk(tu_dir) if p.is_file() and p.name.lower() == "default.xexp"]
    dlc_packages = [p for p in walk(dlc_dir) if p.is_file() and looks_like(p)]
    dlc_bigs = [p for p in walk(dlc_dir) if p.is_file() and p.suffix.lower() == ".big"]
    return {"isos": isos, "folders": folders, "tu_packages": tu_packages, "xexps": xexps,
            "dlc_packages": dlc_packages, "dlc_bigs": dlc_bigs}


# ---------------------------------------------------------------- the disc

def edition_of(xex_sha: str, known: dict) -> dict | None:
    return known["editions"].get(xex_sha)


def expected_disc_files(known: dict, xex_sha: str) -> dict:
    exp = dict(known["game_data"])
    exp.update(known["editions"][xex_sha]["files"])
    return exp


def prepare_game(inputs: dict, prepared: Path, known: dict, receipt: Receipt, args) -> dict:
    sources = [("iso", p) for p in inputs["isos"]] + [("folder", p) for p in inputs["folders"]]
    if not sources:
        raise SetupError('No game found. Put your Skate 3 .iso (or an extracted disc folder with default.xex) in '
                         f'"{prepared.parent / "ISO"}".')
    # Identify each candidate by its default.xex; prefer a known edition whose TU3 image is verified.
    candidates = []
    for kind, path in sources:
        try:
            if kind == "iso":
                with XdvdfsImage(path) as img:
                    xex = next((f for f in img.files() if f.path.lower() == "default.xex"), None)
                    if xex is None:
                        raise SetupError(f"{path.name}: no default.xex on this disc")
                    sha = hashlib.sha256(img.read(xex)).hexdigest()
            else:
                sha = sha256_file(path / "default.xex")
        except XdvdfsError as e:
            say(f"  skipped {path}: {e}")
            continue
        candidates.append((kind, path, sha))
    if not candidates:
        raise SetupError("None of the files in ISO\\ is a readable Xbox 360 disc image")
    rank = lambda c: (edition_of(c[2], known) is None, c[2] not in known["tu3_verified"])  # noqa: E731
    candidates.sort(key=rank)
    kind, path, xex_sha = candidates[0]
    for other in candidates[1:]:
        say(f"  also found {other[1]} (default.xex {other[2][:12]}...): not used")
    edition = edition_of(xex_sha, known)
    if edition is None:
        msg = (f"Unknown Skate 3 edition: default.xex SHA-256 {xex_sha} ({path}). Send this line to the project "
               "so the edition can be checked and added to tools/setup/known_files.json.")
        if not args.allow_unknown:
            raise SetupError(msg + " (--allow-unknown continues anyway)")
        say("  WARNING " + msg)
    else:
        say(f"  game: {path.name} ({'disc image' if kind == 'iso' else 'extracted folder'}), "
            f"media ID {edition['media_id']}, version {edition['version']}"
            + ("" if xex_sha in known["tu3_verified"] else " (TU3 image from this edition not verified yet)"))

    expected = expected_disc_files(known, xex_sha) if edition else {}
    dest_root = prepared / "game"
    wrote, total, mismatched = 0, 0, []

    def check(rel: str, size: int, sha: str):
        want = expected.get(rel)
        if want and (want[0] != size or want[1] != sha):
            mismatched.append(rel)

    if kind == "iso":
        with XdvdfsImage(path) as img:
            files = img.files()
            for i, f in enumerate(files, 1):
                dest = dest_root / PurePosixPath(f.path)
                rel = "game/" + f.path
                total += f.size
                sha = receipt.cached_sha(rel, dest)
                if sha is None or dest.stat().st_size != f.size:
                    say(f"  [{i}/{len(files)}] {f.path} ({human(f.size)})")
                    h = hashlib.sha256()
                    img.copy_to(f, dest, h)
                    sha = h.hexdigest()
                    receipt.remember(rel, dest, sha)
                    wrote += f.size
                check(f.path, f.size, sha)
            disc_paths = {f.path for f in files}
    else:
        disc_paths = set()
        for src in sorted(p for p in path.rglob("*") if p.is_file()):
            relp = src.relative_to(path).as_posix()
            if relp.lower() == "default.xexp":
                continue  # a TU file left in the game folder; the TU comes from Title Update\
            dest = dest_root / relp
            rel = "game/" + relp
            size = src.stat().st_size
            total += size
            sha = receipt.cached_sha(rel, dest)
            if sha is None or dest.stat().st_size != size:
                say(f"  {relp} ({human(size)})")
                link_or_copy(src, dest)
                sha = sha256_file(dest)
                receipt.remember(rel, dest, sha)
                wrote += size
            check(relp, size, sha)
            disc_paths.add(relp)
    missing = sorted(p for p in expected if p not in disc_paths)
    say(f"  game files: {len(disc_paths)} ({human(total)}), {human(wrote)} written this run")
    if missing or mismatched:
        lines = [f"missing: {p}" for p in missing] + [f"different from the retail file: {p}" for p in mismatched]
        msg = "Your game files are not the retail Skate 3 files:\n    " + "\n    ".join(lines[:20])
        if len(lines) > 20:
            msg += f"\n    ... and {len(lines) - 20} more"
        if not args.allow_modified:
            raise SetupError(msg + "\n  (--allow-modified continues with them, e.g. for a modded game)")
        say("  WARNING " + msg)
    return {"source": str(path), "kind": kind, "default_xex_sha256": xex_sha,
            "media_id": edition["media_id"] if edition else None, "known_edition": edition is not None,
            "tu3_verified_edition": xex_sha in known["tu3_verified"],
            "modified_files": mismatched, "missing_files": missing,
            "game_dir": "game", "data_dir": "game/data"}


# ---------------------------------------------------------------- the title update

def prepare_tu3(inputs: dict, prepared: Path, known: dict, receipt: Receipt, args) -> dict:
    tu = known["title_update"]
    dest = prepared / "tu3" / "default.xexp"
    source, package_sha = None, None
    for p in inputs["tu_packages"]:
        try:
            with StfsPackage(p) as pkg:
                if pkg.title_id != TITLE_ID or pkg.content_type != CONTENT_TITLE_UPDATE:
                    continue
                entry = pkg.find("default.xexp")
                if entry is None:
                    continue
                h = hashlib.sha256()
                pkg.copy_to(entry, dest, h)
                source, xexp_sha = p, h.hexdigest()
                package_sha = sha256_file(p)
                break
        except StfsError as e:
            say(f"  skipped {p.name}: {e}")
    if source is None and inputs["xexps"]:
        source = inputs["xexps"][0]
        link_or_copy(source, dest)
        xexp_sha = sha256_file(dest)
    if source is None:
        raise SetupError("No title update found. Put the TU3 package (TU_12K2276_000000C000000.00000000000O3) or "
                         f'default.xexp in "{prepared.parent / "Title Update"}".')
    receipt.remember("tu3/default.xexp", dest, xexp_sha)
    if xexp_sha != tu["default.xexp"]:
        msg = f"{source.name} is not Skate 3 Title Update 3 (default.xexp SHA-256 {xexp_sha})"
        if not args.allow_unknown:
            dest.unlink()
            raise SetupError(msg + " (--allow-unknown continues anyway)")
        say("  WARNING " + msg)
    say(f"  title update: {source.name} -> default.xexp ({'TU3 verified' if xexp_sha == tu['default.xexp'] else 'unverified'})")
    return {"source": str(source), "package_sha256": package_sha, "xexp_sha256": xexp_sha,
            "verified": xexp_sha == tu["default.xexp"], "xexp": "tu3/default.xexp",
            "package": str(source) if package_sha else None}


# ---------------------------------------------------------------- DLC

def prepare_dlc(inputs: dict, prepared: Path, known: dict, receipt: Receipt) -> list[dict]:
    by_sha = {d["sha256"]: d for d in known["dlc"]}
    out, seen = [], set()
    root = prepared / "dlc"

    def add(rel: str, dest: Path, sha: str, src: Path, name: str | None):
        info = by_sha.get(sha)
        if sha in seen:
            say(f"  DLC {dest.name}: duplicate of one already added, skipped")
            dest.unlink()
            return
        seen.add(sha)
        receipt.remember(rel, dest, sha)
        label = info["name"] if info else (name or dest.stem)
        say(f"  DLC {label}: {dest.name}" + ("" if info else " (not a DLC pack setup knows; used anyway)"))
        out.append({"name": label, "big": rel, "source": str(src), "known": info is not None})

    for p in inputs["dlc_packages"]:
        try:
            with StfsPackage(p) as pkg:
                if pkg.title_id != TITLE_ID:
                    say(f"  skipped {p.name}: not a Skate 3 package (title {pkg.title_id:08X})")
                    continue
                if pkg.content_type != CONTENT_DLC:
                    say(f"  skipped {p.name}: not DLC (content type {pkg.content_type:08X})")
                    continue
                for f in pkg.files():
                    if not f.name.lower().endswith(".big"):
                        continue
                    rel = f"dlc/{p.name}/{f.name}"
                    dest = prepared / rel
                    sha = receipt.cached_sha(rel, dest)
                    if sha is None:
                        h = hashlib.sha256()
                        pkg.copy_to(f, dest, h)
                        sha = h.hexdigest()
                    add(rel, dest, sha, p, pkg.display_name)
        except StfsError as e:
            say(f"  skipped {p.name}: {e}")
    for big in inputs["dlc_bigs"]:
        rel = f"dlc/{big.parent.name}/{big.name}"
        dest = prepared / rel
        sha = receipt.cached_sha(rel, dest)
        if sha is None:
            link_or_copy(big, dest)
            sha = sha256_file(dest)
        add(rel, dest, sha, big, None)
    # Drop prepared packs whose input is gone.
    keep = {Path(prepared / d["big"]).resolve() for d in out}
    if root.is_dir():
        for stale in root.rglob("*.big"):
            if stale.resolve() not in keep:
                stale.unlink()
                receipt.cache.pop(stale.relative_to(prepared).as_posix(), None)
    missing = [d["name"] for d in known["dlc"] if d["sha256"] not in seen]
    say(f"  DLC: {len(out)} pack(s)" + (f"; not found: {', '.join(missing)}" if missing else ""))
    return out


# ---------------------------------------------------------------- pinned downloads

def folder_digest(folder: Path) -> str:
    h = hashlib.sha256()
    for p in sorted(folder.rglob("*"), key=lambda q: q.relative_to(folder).as_posix()):
        if p.is_file():
            h.update(p.relative_to(folder).as_posix().encode() + b"\0" + sha256_file(p).encode() + b"\n")
    return h.hexdigest()


def safe_extract(z: zipfile.ZipFile, dest: Path, subfolder: str | None) -> None:
    dest_r = dest.resolve()
    members = z.infolist()
    prefix = ""
    if subfolder:
        top = {m.filename.split("/", 1)[0] for m in members}
        if len(top) != 1:
            raise SetupError("unexpected source archive layout")
        prefix = f"{top.pop()}/{subfolder.strip('/')}/"
    for m in members:
        name = m.filename
        if prefix:
            if not name.startswith(prefix):
                continue
            name = name[len(prefix):]
        if not name or name.endswith("/"):
            continue
        target = (dest / name).resolve()
        if not target.is_relative_to(dest_r):
            raise SetupError(f"unsafe path in download: {m.filename}")
        target.parent.mkdir(parents=True, exist_ok=True)
        with z.open(m) as src, target.open("wb") as out:
            shutil.copyfileobj(src, out)


def fetch_deps(deps_dir: Path) -> dict:
    pins = json.loads((HERE / "deps.json").read_text(encoding="utf-8"))
    result = {}
    for name, pin in pins.items():
        if name == "comment":
            continue
        dest = deps_dir / pin["dest"]
        stamp = dest / ".setup-complete"
        want = pin.get("sha256") or pin.get("content_sha256") or ""
        if stamp.is_file() and stamp.read_text().strip() == want and want:
            result[name] = str(dest)
            continue
        say(f"  downloading {name}: {pin['url']}")
        deps_dir.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=deps_dir) as tmp:
            archive = Path(tmp) / "download.zip"
            req = urllib.request.Request(pin["url"], headers={"User-Agent": "skate3-setup"})
            with urllib.request.urlopen(req, timeout=120) as r, archive.open("wb") as out:
                shutil.copyfileobj(r, out, 1 << 20)
            if pin.get("sha256"):
                got = sha256_file(archive)
                if got != pin["sha256"]:
                    raise SetupError(f"{name}: download does not match its pinned SHA-256 ({got})")
            staging = Path(tmp) / "out"
            with zipfile.ZipFile(archive) as z:
                safe_extract(z, staging, pin.get("subfolder"))
            if "content_sha256" in pin:
                got = folder_digest(staging)
                if pin["content_sha256"] is None:
                    raise SetupError(f"{name}: no content_sha256 pinned in tools/setup/deps.json; this download "
                                     f"gives {got} (check it, then pin it)")
                if got != pin["content_sha256"]:
                    raise SetupError(f"{name}: downloaded source does not match its pinned content hash ({got})")
            if dest.exists():
                shutil.rmtree(dest)
            shutil.move(str(staging), str(dest))
        stamp.write_text(want)
        result[name] = str(dest)
    return result


# ---------------------------------------------------------------- build

def build(preset: str, cmake: Path, env: dict) -> None:
    ctest = cmake.with_name("ctest.exe" if cmake.suffix.lower() == ".exe" else "ctest")
    for cmd in ([str(cmake), "--preset", preset], [str(cmake), "--build", "--preset", preset],
                [str(ctest), "--preset", preset]):
        say("> " + " ".join(f'"{c}"' if " " in c else c for c in cmd))
        if subprocess.run(cmd, cwd=ROOT, env=env).returncode != 0:
            raise SetupError(f"'{' '.join(cmd[1:])}' failed (output above)")


# ---------------------------------------------------------------- main

def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--files", type=Path, help='the "skate 3 files" folder (default: env SKATE3_FILES, else <repo>/skate 3 files)')
    ap.add_argument("--no-build", action="store_true", help="only prepare the game files and downloads")
    ap.add_argument("--preset", default="game", help="CMake preset to build and test (default: game)")
    ap.add_argument("--allow-unknown", action="store_true", help="continue with a disc edition or title update setup does not know")
    ap.add_argument("--allow-modified", action="store_true", help="continue when game files differ from retail (a modded game)")
    args = ap.parse_args()

    files = (args.files or Path(os.environ.get("SKATE3_FILES") or ROOT / "skate 3 files")).resolve()
    prepared = files / "prepared"
    known = json.loads((HERE / "known_files.json").read_text(encoding="utf-8"))
    started = time.time()
    try:
        say(f"Skate 3 setup: {files}")
        say("Checking tools")
        tools = check_tools(need_build=not args.no_build)
        say("Finding your files")
        inputs = find_inputs(files)
        receipt = Receipt(prepared / "setup.json")
        say("Game disc")
        game = prepare_game(inputs, prepared, known, receipt, args)
        say("Title update")
        tu3 = prepare_tu3(inputs, prepared, known, receipt, args)
        say("DLC")
        dlc = prepare_dlc(inputs, prepared, known, receipt)
        say("Downloads")
        deps = fetch_deps(ROOT / ".deps")
        summary = {"files_root": str(files), "game": game, "title_update": tu3, "dlc": dlc, "deps": deps,
                   "tools": tools, "prepared_at": time.strftime("%Y-%m-%d %H:%M:%S")}
        receipt.save(summary)
        say(f"Prepared in {time.time() - started:.0f} s: {prepared}")
        if not args.no_build:
            env = dict(os.environ, SKATE3_FILES=str(files))
            build(args.preset, Path(tools["cmake"]), env)
            say("Setup finished: built and tested.")
        else:
            say('Setup finished. Build with: cmake --preset game, cmake --build --preset game, ctest --preset game')
        return 0
    except SetupError as e:
        say(f"\nSETUP STOPPED: {e}")
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
