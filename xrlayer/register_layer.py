#!/usr/bin/env python3
"""Registers (or removes) the TTWVR OpenXR layer in the game's Proton prefix.

TTWVR's built-in OpenXR loader only finds layers in the registry (HKLM, 32-bit view):
  HKLM\\Software\\Wow6432Node\\Khronos\\OpenXR\\1\\ApiLayers\\Implicit  "<manifest path>" = dword:0
Under Wine, XR_API_LAYER_PATH is ignored and Proton drops XR_* variables, so the registry is the only way.
The manifest path points into the game's Data folder, so the layer is only active while the mod is
deployed; a missing manifest is skipped by the loader and by TTWVR.

This edits system.reg directly (with a timestamped backup next to it) instead of running Wine:
Wine started outside Steam's runtime container rewrites unrelated font and device entries.
The game and every wineserver must be closed.

Normally not needed: the mod's xNVSE plugin 00_TTWVR_Linux.dll registers the layer at game start.
This script is the fallback, and 'remove' cleans the entry up after uninstalling (every path spelling).

Usage:  python3 xrlayer/register_layer.py add|remove [--prefix PFX] [--game GAME_DIR]
  PFX      default ~/.local/share/Steam/steamapps/compatdata/22380/pfx  (the folder with system.reg)
  GAME_DIR default ~/.local/share/Steam/steamapps/common/Fallout New Vegas
Kill switch without removing: Steam launch option DISABLE_TTWVR_SHARED_SWAPCHAIN=1
"""
import re, shutil, subprocess, sys, time
from pathlib import Path

PARENT = '[Software\\\\Wow6432Node\\\\Khronos\\\\OpenXR\\\\1] '
KEY = '[Software\\\\Wow6432Node\\\\Khronos\\\\OpenXR\\\\1\\\\ApiLayers\\\\Implicit] '
MANIFEST = 'Data/NVSE/Plugins/TTWVR/xrlayer/XR_APILAYER_TTWVR_shared_swapchain.json'


def arg(name, default):
    a = sys.argv
    return Path(a[a.index(name) + 1]).expanduser() if name in a else default


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else ''
    if mode not in ('add', 'remove'):
        sys.exit(__doc__)
    steam = Path.home() / '.local/share/Steam/steamapps'
    prefix = arg('--prefix', steam / 'compatdata/22380/pfx')
    game = arg('--game', steam / 'common/Fallout New Vegas')
    reg = prefix / 'system.reg'
    if not reg.is_file():
        sys.exit(f'{reg} not found (--prefix must be the folder that contains system.reg)')
    if subprocess.run(['pgrep', '-x', 'wineserver'], capture_output=True).returncode == 0:
        sys.exit('A wineserver is running (game or another Wine program open?) - close it and try again.')
    if mode == 'add' and not (game / MANIFEST).is_file():
        sys.exit(f'{game / MANIFEST} not found - deploy the mod first (README 6.2) '
                 'or pass --game with your game folder.')
    # Windows path of the manifest, escaped the way system.reg stores it
    win = 'Z:' + str(game.resolve() / MANIFEST).replace('/', '\\')
    value = '"%s"=dword:00000000' % win.replace('\\', '\\\\')

    lines = reg.read_text(encoding='utf-8', errors='surrogateescape').split('\n')
    at = [i for i, l in enumerate(lines) if l.startswith(KEY)]
    if mode == 'add':
        if at:
            j = at[0] + 1
            while j < len(lines) and not lines[j].startswith('['):
                if lines[j] == value:
                    print('Already registered:', win); return
                j += 1
            while j - 1 > at[0] and lines[j - 1] == '':   # keep the blank line before the next key
                j -= 1
            new = lines[:j] + [value] + lines[j:]
        else:
            p = [i for i, l in enumerate(lines) if l.startswith(PARENT)]
            if len(p) != 1:
                sys.exit('OpenXR key not found in the 32-bit registry view - is this a Proton prefix that ran an OpenXR game?')
            i = p[0] + 1
            while i < len(lines) and not lines[i].startswith('['):
                i += 1
            new = lines[:i] + [KEY + str(int(time.time())), value, ''] + lines[i:]
    else:
        # every value of the Implicit key that points to a TTWVR layer manifest, whatever the path spelling
        ours = re.compile(r'^".*\\\\XR_APILAYER_TTWVR_shared_swapchain\.json"=dword:[0-9a-fA-F]{8}$', re.I)
        drop = set()
        for i in at:
            j = i + 1
            while j < len(lines) and not lines[j].startswith('['):
                if ours.match(lines[j]):
                    drop.add(j)
                j += 1
        if not drop:
            print('Not registered - nothing to do.'); return
        new = [l for k, l in enumerate(lines) if k not in drop]
    backup = reg.with_name('system.reg.ttwvr-backup-' + time.strftime('%Y%m%d-%H%M%S'))
    shutil.copy2(reg, backup)
    reg.write_text('\n'.join(new), encoding='utf-8', errors='surrogateescape')
    print(f'{mode}: {win}\nBackup: {backup}')


if __name__ == '__main__':
    main()
