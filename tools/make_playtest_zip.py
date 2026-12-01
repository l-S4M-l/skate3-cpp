"""Zip a playtest folder (game_data / run.bat / run_with_living_world.bat / controller_config.bat / config.ini / _internal
layout) for testers: a clean copy, whatever this machine has played.
Usage: python make_playtest_zip.py [PLAYTEST_DIR [ZIP_PATH]]   (the playtest folder's pak.bat runs it)
Defaults: build-dist/Skate3Native-playtest -> <its parent>/Skate3Native-playtest-<BUILD_ID>.zip (BUILD_ID from _internal/launch.bat).
In: the game data (game_data/installations/<id>, _internal/private/game-data), so testers only unzip and run, and a config.ini
with the game's defaults (tools/deck_viewer/playtest_config.hpp default_text, what the game writes when the file is missing).
Left out: the saves (game_data/profile), this machine's config.ini, save and career progress, controller settings
(_internal/input_configs/*.yml), Vulkan pipeline caches, its own Create-A-Skater skater, the pros' and teammates' skaters it built
(rebuilt from the game files on demand), the local recordings, its last run's log, pak.bat and any zip in the folder."""
import os
import re
import sys
import zipfile
from pathlib import Path

repo = Path(__file__).resolve().parents[1]
list_only = '--list' in sys.argv  # dry run: print what would be left out and the totals, write nothing
args = [a for a in sys.argv[1:] if a != '--list']
dist = Path(args[0]).resolve() if args else repo / 'build-dist/Skate3Native-playtest'


def build_id() -> str:
    launch = dist / '_internal/launch.bat'
    match = re.search(r'set "BUILD_ID=(\d+)"', launch.read_text(encoding='utf-8', errors='replace')) if launch.is_file() else None
    return match.group(1) if match else 'unknown'


zip_path = Path(args[1]).resolve() if len(args) > 1 else dist.parent / f'{dist.name}-{build_id()}.zip'


def wanted(rel: Path) -> bool:
    parts = rel.parts
    if len(parts) == 1 and (rel.name in ('config.ini', 'pak.bat') or rel.suffix == '.zip'):
        return False  # this machine's settings (the default config.ini is written below), the packer itself, earlier zips
    if parts[0] == 'game_data':
        return rel.as_posix() == 'game_data/HOW_TO_ADD_GAME_DATA.txt' or parts[:2] == ('game_data', 'installations')
    if parts[:2] == ('_internal', 'recordings'):
        return False
    if parts[:2] == ('_internal', 'private') and len(parts) == 3 and rel.name.startswith('vulkan-') and rel.suffix == '.cache':
        return False  # this machine's driver pipeline caches (vulkan-pipeline.cache, vulkan-map-*.cache)
    # this machine's own Create-A-Skater skater and team (testers start from the default one, see DEFAULT_PROFILE) and the pre-CAS backups
    if parts[:3] == ('_internal', 'private', 'cas') and (
            rel.name in ('record.txt', 'profile.txt', 'team.txt') or rel.name.startswith('custom.') or 'preview' in parts):
        return False
    if parts[:4] in (('_internal', 'private', 'cas', 'marquee'), ('_internal', 'private', 'cas', 'teammates')):
        return False  # skaters this machine built at run time: the pros (marquee.big) and its save's teammates
    if parts[:3] == ('_internal', 'private', 'profile'):
        return False  # this machine's save (the testers' saves live in game_data\profile, launch.bat --profile-dir)
    if rel.as_posix() == '_internal/private/career-progress.s3host':
        return False  # this machine's mission progress (launch.bat passes no --career-progress-save; missing = the catalogue defaults)
    if rel.as_posix() == '_internal/last_run.log':
        return False  # this machine's last run (launch.bat writes a new one each run)
    if parts[:2] == ('_internal', 'input_configs') and rel.suffix in ('.yml', '.tmp'):
        return False  # this machine's controller settings (controller_config.bat / RPCS3 files); the folder's README.txt goes in
    if '.before-cas.' in rel.name:
        return False
    return True


def default_config() -> bytes:
    """playtest_config.hpp's default_text, as the game writes it when config.ini is missing (text mode: CRLF)."""
    source = (repo / 'tools/deck_viewer/playtest_config.hpp').read_text(encoding='utf-8')
    # Up to the statement's own ';', not one inside the text (the debug camera's comment has one: before 2026-11-18 the zip's
    # config.ini stopped there).
    block = re.search(r'inline const char\* default_text =((?:\s*"(?:[^"\\]|\\.)*")+)\s*;', source, re.S)
    if not block:
        raise SystemExit('default_text not found in tools/deck_viewer/playtest_config.hpp')
    escapes = {'n': '\n', 't': '\t', '\\': '\\', '"': '"'}
    text = ''.join(re.sub(r'\\(.)', lambda m: escapes[m.group(1)], s)
                   for s in re.findall(r'"((?:[^"\\]|\\.)*)"', block.group(1)))
    if 'max_fps' not in text or '[dev]' not in text or not text.endswith('\n'):
        raise SystemExit('default_text in playtest_config.hpp did not parse')
    return text.replace('\n', '\r\n').encode('utf-8')


# Create-A-Skater seeds a new record from private/cas/profile.txt (CasSession::ensure_loaded): the testers get the default
# skater's profile (kept as profile.before-cas.txt when this machine's skater was first edited), not this machine's skater.
DEFAULT_PROFILE = ('_internal/private/cas/profile.before-cas.txt', '_internal/private/cas/profile.txt')

# launch.bat finds the installation by its animation banks (the maps come from private/game-data's world files).
installations = list((dist / 'game_data/installations').glob('*/assets/private/stock/data/state/ActionGraph_OnBoard.stategraph'))
if not installations:
    raise SystemExit(f'no game_data/installations/<id>/assets/private/stock/data/state under {dist}: the testers would have no game data')
default = dist / DEFAULT_PROFILE[0]
if not default.is_file():
    raise SystemExit(f'missing {default}: the testers would start Create-A-Skater with no skater')

top = Path('Skate3Native-playtest')
count = size = 0
if list_only:
    kept = left = 0
    for path in sorted(dist.rglob('*')):
        if not path.is_file():
            continue
        rel = path.relative_to(dist)
        if wanted(rel):
            kept += path.stat().st_size
            count += 1
        elif not rel.parts[:2] == ('game_data', 'profile') or len(rel.parts) <= 3:
            print('  left out:', rel.as_posix())
            left += 1
    print(f'would zip {count} files + profile.txt + a default config.ini, {kept / 1e6:.0f} MB, to {zip_path}; {left} left out')
    print('--- the default config.ini:')
    print(default_config().decode('utf-8'))
    raise SystemExit(0)
partial = zip_path.with_name(zip_path.name + '.partial')
with zipfile.ZipFile(partial, 'w', zipfile.ZIP_DEFLATED, compresslevel=6) as z:
    for path in sorted(dist.rglob('*')):
        rel = path.relative_to(dist)
        if path.is_file() and wanted(rel):
            z.write(path, top / rel)
            count += 1
            size += path.stat().st_size
            if count % 2000 == 0:
                print(f'  {count} files, {size / 1e9:.1f} GB ...', flush=True)
    z.write(default, top / DEFAULT_PROFILE[1])
    z.writestr(str((top / 'config.ini').as_posix()), default_config())
    count += 2
os.replace(partial, zip_path)
print(f'{zip_path}: {count} files, {size / 1e6:.0f} MB before compression, {zip_path.stat().st_size / 1e6:.0f} MB zipped')
