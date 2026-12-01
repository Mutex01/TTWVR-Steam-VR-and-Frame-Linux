#!/usr/bin/env python3
"""Builds the Linux mod for TTWVR 1.2 (SteamVR / Steam Frame): FSR, Frame Gen and Ray Tracing.
(TTWVR 1.1.9: use the repo state of commit 512eb89.)

Only reads your original TTWVR files and writes into out/ (and reference/). Changes nothing in the game.
Every input and output is checked against a known SHA-256 (see VERSIONS).

Output:
  out/TTWVR <version> Linux.zip  the whole mod as one archive. Amethyst: Install Mod -> the installer asks for the
                             ray tracing sun-shadow level (FOMOD) -> the mod lands on top, enabled (it must
                             stay ABOVE TTWVR) -> Deploy. Nothing goes into the game folder.
  out/TTWVR <version> Linux/     the archive's content as a folder

What the mod contains (see README):
  NVSE/Plugins/TTWVR.dll                 ethanfel's three Linux patch sites (re-implemented here per version):
                                         bundled DXVK d3d9, winevulkan lookup, shared output for the helper
  NVSE/Plugins/d3d11.dll                 ethanfel's patched 32-bit DXVK (shared fences)
  NVSE/Plugins/00_TTWVR_Linux.dll        small xNVSE plugin: loads TTWVR/linux/*.dll early by full path and
                                         registers the OpenXR layer (xrlayer/ttwvr_linux_plugin.cpp)
  NVSE/Plugins/TTWVR/linux/dxgi.dll      DXVK dxgi matching d3d11.dll (same DXVK build)
  NVSE/Plugins/TTWVR/linux/d3dcompiler_47.dll  Microsoft's 32-bit shader compiler
  NVSE/Plugins/TTWVR/ttwvr_dlss_host.exe uses FSR 3.1.5 instead of 4.1.1 (FSR 4 stalls on Linux)
  NVSE/Plugins/TTWVR/ttwvr_rt_host.exe   Ray Tracing with TTWVR's built-in RELAX denoiser
                                         (only without an NVIDIA card; NVIDIA keeps Ray Reconstruction)
  NVSE/Plugins/TTWVR/xrlayer/            OpenXR layer: shareable headset images for Frame Gen
Without an NVIDIA card the archive holds three sun-shadow levels (fomod/ModuleConfig.xml, files in shadows/,
pictures in fomod/images/ copied from images/):
  off (default)       TTWVR.dll unchanged composite + RELAX helper with test bit 27: no RT sun shadows, no blotches
  balanced            TTWVR.dll with gain 3 on the sun visibility + RELAX helper: shadows, few blotches
  full                TTWVR.dll unchanged composite + RELAX helper: all RT sun shadows, dark blotches on AMD

Usage:  python3 build_mod.py [TTWVR mod folder] [--rt-relax auto|on|off] [--diagnose]
        TTWVR mod folder = the folder with NVSE/Plugins/TTWVR.dll (default: Amethyst's "TTWVR 1.2" or "TTWVR")
"""
import hashlib, os, shutil, subprocess, sys, tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
OUT = HERE / 'out'
REF_URL = 'https://github.com/ethanfel/ttwvr-linux.git'
REF_COMMIT = '07e9ec271b6d10aa4be0880db0e83bb8cd57f973'   # DXVK build + d3dcompiler_47 (setup_linux.prepare)
REF = HERE / 'reference' / 'ttwvr-linux'

# Per TTWVR release: original file checksums, TTWVR.dll file offsets of the patch sites and the expected
# results. (1.1.9 had the same helper patch sites; its TTWVR.dll sites were 0x5c3dbc/0xd5c1e0/0x5d85e5/0xD7058E/0xd5d4c0.)
VERSIONS = {
    '1.2': dict(
        dll='31625212d1d9e9a70f427d18435bdc1cf38b7f7c6c5079795f9b21b3fdfc6950',
        dlss='2904e1a6cfc2dfd7ad714ab5f5a5bc661a8f27e0f1bf2fb8e9ac49225cd69a2d',
        rt='e95d92575c41bf7211aadb99d9ce704d55efa81670c187f8cba746ab7ec1fc73',
        renderer=0x5ee85c, loader=0xdb5df0, capability=0x603b75, shadow=0xdca1de, cmdline=0xdb70d0,
        out_full='a965327c208a9cb5e47a8df6476078e72df24ca9c775f21574d390007e0c16e4',
        out_balanced='98f804e354e412d4af18802653bf250e2c748e38813f126bc982a0f50e094ec6',
        out_dlss='59ba1629238f1103b7296fbbc24c13606f66db9f362891125000f101fe65aeb8',
        out_rt_relax='9041c70c6ede821a842ac4ae86d3d5027f89a289e0a2e65966d5bd731aed4347',
        out_rt_off='3cb6bd37c62bde99d3ccb650285eabfcb3f236b63992df454f73ff9b1b116434'),
}
PLUGIN = '00_TTWVR_Linux.dll'   # must sort before CrashLogger.dll etc. (xNVSE preloads alphabetically)

# Sun-shadow levels offered by the FOMOD installer (RELAX builds only):
#   (key, title, TTWVR.dll variant, rt_host variant, description)
# "off" must use the original composite: with bit 27 the sun visibility l.a is a constant sun dimmer,
# and the gain would brighten the sun term.
LEVELS = (  # the first one is preselected ("Recommended"); images/<image> is shown in the installer
    ('off', 'Off (recommended)', 'full', 'off', 'shadows-off.jpg',
     'No dark blotches on the ground - but also no ray traced sun shadows: columns, walls and roofs cast no '
     'sun shadow. The other ray traced light stays, and it is a little faster. Good for playing.'),
    ('balanced', 'Balanced', 'balanced', 'relax', 'shadows-balanced-installer.jpg',
     'Ray traced sun shadows: in the upper picture the columns and the roof cast their shadows onto the floor and '
     'the steps. Most dark blotches are gone, a few remain - lower picture: the dark smudge on the big flat stone, '
     'lower right. In VR they stand out more than in a screenshot. Tested in daylight only. Good for playing.'),
    ('full', 'Full (for testing)', 'full', 'relax', 'shadows-full-installer.jpg',
     'All ray traced sun shadows as TTWVR draws them (upper picture: strong column shadows), but clearly visible '
     'dark blotches on the ground and on rocks - the dark spots on the stone block at the lower left, and on the '
     'road in the lower picture. Distracting in VR - only for development or testing.'),
)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def put(buf, offset, before, after, what):
    if bytes(buf[offset:offset + len(before)]) != before or len(before) != len(after):
        sys.exit(f'{what}: unexpected bytes at file offset {offset:#x} - stopping.')
    buf[offset:offset + len(after)] = after


def rel32(src_next, target):
    return (target - src_next).to_bytes(4, 'little', signed=True)


def patch_dlss_host(data):
    """ttwvr_dlss_host.exe: never pick FSR 4.x (first frame ~5 s = TTWVR declares the helper stalled,
    then ~16 ms per frame on RDNA3/vkd3d-proton). Skip the default attempt and any version named "4...";
    the helper's own version loop then takes 3.1.5."""
    b = bytearray(data)
    text = lambda va: va - 0x140001000 + 0x400
    put(b, text(0x14000e6b7), bytes.fromhex('488b87301600004533c0488d55a8ffd0'),
        bytes.fromhex('b804000000660f1f8400000000006690'), 'dlss host')       # default: "refused (4)"
    cave = 0x1400426d0                                                         # zero padding at the end of .text
    put(b, text(0x14000e8fd), bytes.fromhex('48898db0000000'),
        b'\xe9' + rel32(0x14000e902, cave) + bytes.fromhex('6690'), 'dlss host')
    code = (bytes.fromhex('488b034885c0740a8038347505') + b'\xe9' + rel32(cave + 0x12, 0x14000e986) +
            bytes.fromhex('48898db0000000') + b'\xe9' + rel32(cave + 0x1e, 0x14000e904))
    put(b, text(cave), bytes(len(code)), code, 'dlss host')
    put(b, 0x218, (0x416ce).to_bytes(4, 'little'), (0x41700).to_bytes(4, 'little'), 'dlss host .text size')
    old = b'FSR: the default version refused eye %d (%u) at %ux%u -> %ux%u - trying each version the loader offers'
    new = b'FSR: [Linux] FSR 4 skipped for eye %d (%u) at %ux%u -> %ux%u - trying each version the loader offers'
    put(b, 0x14004d380 - 0x140043000 + 0x41c00, old + b'\0', new.ljust(len(old) + 1, b'\0'), 'dlss host string')
    return bytes(b)


def patch_rt_host(data, sun_off=False):
    """ttwvr_rt_host.exe: without NVIDIA Ray Reconstruction the helper hands over the light at half the
    size TTWVR expects (light shrunk into the upper left, noisy). Force helper test bit 30 = TTWVR's
    built-in "RELAX (NRD)" path, which delivers the expected size and denoises. Same as the runtime
    command "rt debug 1073741824": after mov ecx,[r8+0xAE0] insert bts ecx,30.
    sun_off: also bit 27 (= "rt debug 1207959552"): the SunFull/SunTaa passes are skipped, so no RT sun
    shadows and no blotches: mov r8d,[r8+0xAE0]; mov [rsp+0x6C],r8d; or byte [rsp+0x6F],0x48; nop; jmp."""
    b = bytearray(data)
    if sun_off:
        put(b, 0x13CD4, bytes.fromhex('418b88e00a0000894c246c488bc8440fb600eb08'),
            bytes.fromhex('458b80e00a0000448944246c804c246f4890eb04'), 'rt host')
    else:
        put(b, 0x13CDB, bytes.fromhex('894c246c488bc8440fb600eb08'),
            bytes.fromhex('0fbae91e894c246c488bc8eb04'), 'rt host')
    return bytes(b)


def patch_ttwvr_dll(data, v):
    """TTWVR.dll: ethanfel's three Linux changes (tools/experimental_author_dlss.py, native_fsr=False),
    re-implemented with per-version offsets (for 1.1.9 this gave exactly ethanfel's 312423a1).
      renderer:   NOP the "d3d9 is already DXVK" early-out -> TTWVR loads its bundled ttwvr_dxvk_d3d9.dll
      loader:     look up winevulkan.dll instead of vulkan-1.dll (UTF-16, same 32-byte slot)
      capability: call eax (direct headset-image output getter) -> xor eax,eax = full-size shared output"""
    b = bytearray(data)
    put(b, v['renderer'], bytes.fromhex('0f8589010000'), b'\x90' * 6, 'TTWVR.dll renderer')
    put(b, v['loader'], 'vulkan-1.dll'.encode('utf-16le').ljust(32, b'\0'),
        'winevulkan.dll'.encode('utf-16le').ljust(32, b'\0'), 'TTWVR.dll loader')
    put(b, v['capability'], bytes.fromhex('ffd0'), bytes.fromhex('31c0'), 'TTWVR.dll capability')
    return bytes(b)


def patch_rt_shadow(data, offset):
    """TTWVR.dll: with RELAX (no Ray Reconstruction) the RT sun visibility l.a darkens too much - dark soft
    blotches on the ground. The composite shader is HLSL text compiled at runtime; gain 3 on l.a keeps the
    real sun shadows and removes most blotches (tested in game on an RX 7800 XT). Same length."""
    b = bytearray(data)
    put(b, offset, b'float v = saturate(l.a);', b'float v=saturate(l.a*3);', 'rt shadow')
    return bytes(b)


def nvidia_present():
    for v in Path('/sys/class/drm').glob('card*/device/vendor'):
        if v.read_text().strip().lower() == '0x10de':
            return True
    return False


def build_layer(dest):
    """Compile the 32-bit OpenXR layer (needs i686-w64-mingw32-g++ and OpenXR headers in /usr/include/openxr)."""
    src = HERE / 'xrlayer'
    if not Path('/usr/include/openxr/openxr_loader_negotiation.h').is_file():
        sys.exit('OpenXR headers missing (/usr/include/openxr). Arch: pacman -S openxr; Debian/Ubuntu: libopenxr-dev')
    with tempfile.TemporaryDirectory() as tmp:
        os.symlink('/usr/include/openxr', Path(tmp) / 'openxr')  # not -I/usr/include: glibc would shadow MinGW
        subprocess.run(['i686-w64-mingw32-g++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Wno-cast-function-type',
                        '-shared', '-static', '-static-libgcc', '-static-libstdc++', '-I', tmp,
                        '-DXR_USE_PLATFORM_WIN32', '-DXR_USE_GRAPHICS_API_D3D11', '-DWIN32_LEAN_AND_MEAN', '-DNOMINMAX',
                        '-o', str(dest / 'ttwvr_xr_layer.dll'), str(src / 'ttwvr_xr_layer.cpp'),
                        '-ld3d11', '-ldxgi', '-ldxguid', '-Wl,--kill-at', '-s'], check=True)
    shutil.copy2(src / 'XR_APILAYER_TTWVR_shared_swapchain.json', dest)


def build_plugin(plugins):
    """Compile the small xNVSE plugin: early full-path load of TTWVR/linux/*.dll + OpenXR layer registration."""
    out = plugins / PLUGIN
    subprocess.run(['i686-w64-mingw32-g++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-shared', '-static',
                    '-static-libgcc', '-static-libstdc++', '-DWIN32_LEAN_AND_MEAN', '-DNOMINMAX',
                    '-o', str(out), str(HERE / 'xrlayer' / 'ttwvr_linux_plugin.cpp'), '-ladvapi32', '-s'], check=True)
    exports = subprocess.run(['i686-w64-mingw32-objdump', '-p', str(out)], check=True, capture_output=True, text=True).stdout
    if not all(e in exports for e in ('NVSEPlugin_Preload', 'NVSEPlugin_Query', 'NVSEPlugin_Load')):
        sys.exit(f'{PLUGIN}: NVSE exports missing - stopping.')


def fomod_config(version):
    """FOMOD installer (fomod/ModuleConfig.xml): everything under NVSE/ plus one sun-shadow level."""
    plugins = ''.join(f'''
          <plugin name="{title}">
            <description>{desc}</description>
            <image path="fomod/images/{image}"/>
            <files>
              <file source="shadows/{dll}/TTWVR.dll" destination="NVSE/Plugins/TTWVR.dll"/>
              <file source="shadows/{rt}/ttwvr_rt_host.exe" destination="NVSE/Plugins/TTWVR/ttwvr_rt_host.exe"/>
            </files>
            <typeDescriptor><type name="{'Recommended' if key == LEVELS[0][0] else 'Optional'}"/></typeDescriptor>
          </plugin>''' for key, title, dll, rt, image, desc in LEVELS)
    return f'''<?xml version="1.0" encoding="UTF-8"?>
<config xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xsi:noNamespaceSchemaLocation="http://qconsulting.ca/fo3/ModConfig5.0.xsd">
  <moduleName>TTWVR {version} Linux</moduleName>
  <requiredInstallFiles>
    <folder source="NVSE" destination="NVSE"/>
  </requiredInstallFiles>
  <installSteps order="Explicit">
    <installStep name="Ray Tracing">
      <optionalFileGroups order="Explicit">
        <group name="Sun shadows (only with Ray Tracing on)" type="SelectExactlyOne">
          <plugins order="Explicit">{plugins}
          </plugins>
        </group>
      </optionalFileGroups>
    </installStep>
  </installSteps>
</config>
'''


def git(*args):
    return subprocess.run(['git', '-C', str(REF), *args], check=True, capture_output=True, text=True).stdout.strip()


def fetch_reference():
    try:
        if not (REF / '.git').exists():
            print(f'Downloading reference project {REF_URL} @ {REF_COMMIT[:7]} ...')
            REF.mkdir(parents=True, exist_ok=True)
            git('init', '-q')
            git('fetch', '-q', '--depth', '1', REF_URL, REF_COMMIT)
            git('checkout', '-q', 'FETCH_HEAD')
        head, dirty = git('rev-parse', 'HEAD'), git('status', '--porcelain')
    except (subprocess.CalledProcessError, FileNotFoundError) as e:
        sys.exit(f'Could not download the reference project ({e}). Delete {REF} and try again.')
    if head != REF_COMMIT or dirty:
        sys.exit(f'{REF} is not the unmodified commit {REF_COMMIT[:7]}. Delete it and try again.')


def main():
    args = sys.argv[1:]
    relax = 'auto'
    if '--rt-relax' in args:
        i = args.index('--rt-relax'); relax = args[i + 1]; del args[i:i + 2]
    diagnose = '--diagnose' in args
    args = [a for a in args if a != '--diagnose']
    mods = Path.home() / 'Games/Amethyst/Fallout New Vegas/mods'
    known = {v['dll']: name for name, v in VERSIONS.items()}
    if args:
        src = Path(args[0]).expanduser()
    else:
        cands = [mods / 'TTWVR 1.2', mods / 'TTWVR']
        src = next((p for p in cands if (p / 'NVSE/Plugins/TTWVR.dll').is_file()
                    and sha((p / 'NVSE/Plugins/TTWVR.dll').read_bytes()) in known), cands[0])
    files = {'TTWVR.dll': src / 'NVSE/Plugins/TTWVR.dll',
             'ttwvr_dlss_host.exe': src / 'NVSE/Plugins/TTWVR/ttwvr_dlss_host.exe',
             'ttwvr_rt_host.exe': src / 'NVSE/Plugins/TTWVR/ttwvr_rt_host.exe'}
    data = {}
    for name, path in files.items():
        if not path.is_file():
            sys.exit(f'Not found: {path}\nPass your original TTWVR 1.2 mod folder as the first argument.')
        data[name] = path.read_bytes()
    version = known.get(sha(data['TTWVR.dll']))
    if not version:
        sys.exit(f'{files["TTWVR.dll"]} is not an original TTWVR {" or ".join(VERSIONS)} file (or already patched) - stopping.')
    v = VERSIONS[version]
    for name, key in (('ttwvr_dlss_host.exe', 'dlss'), ('ttwvr_rt_host.exe', 'rt')):
        if sha(data[name]) != v[key]:
            sys.exit(f'{files[name]} is not the original TTWVR {version} file - stopping.')
    print(f'TTWVR {version} found in {src}')
    MOD = OUT / f'TTWVR {version} Linux'
    use_relax = relax == 'on' or (relax == 'auto' and not nvidia_present())

    fetch_reference()
    sys.path.insert(0, str(REF / 'tools'))
    import setup_linux                                  # reference tool, unmodified (DXVK, d3dcompiler_47)

    full = patch_ttwvr_dll(data['TTWVR.dll'], v)
    dlss = patch_dlss_host(data['ttwvr_dlss_host.exe'])
    checks = [('TTWVR.dll', full, v['out_full']), ('ttwvr_dlss_host.exe', dlss, v['out_dlss'])]
    if use_relax:  # three sun-shadow levels; NVIDIA keeps Ray Reconstruction and the original helper
        dll = {'full': full, 'balanced': patch_rt_shadow(full, v['shadow'])}
        rt = {'relax': patch_rt_host(data['ttwvr_rt_host.exe']),
              'off': patch_rt_host(data['ttwvr_rt_host.exe'], sun_off=True)}
        checks += [('TTWVR.dll (balanced)', dll['balanced'], v['out_balanced']),
                   ('ttwvr_rt_host.exe', rt['relax'], v['out_rt_relax']),
                   ('ttwvr_rt_host.exe (sun off)', rt['off'], v['out_rt_off'])]
    else:
        dll, rt = {'full': full}, {}
    for name, blob, want in checks:
        if sha(blob) != want:
            sys.exit(f'Patched {name} does not have the expected checksum - stopping.')
    if diagnose:  # helper writes its verbose log into TTWVR.log ('"%s" %lu "%s" 0' -> ... 1)
        for key in dll:
            b = bytearray(dll[key])
            put(b, v['cmdline'], b'"%s" %lu "%s" 0\0', b'"%s" %lu "%s" 1\0', 'diagnose')
            dll[key] = bytes(b)

    if MOD.exists():
        shutil.rmtree(MOD)
    plugins = MOD / 'NVSE/Plugins'
    (plugins / 'TTWVR/xrlayer').mkdir(parents=True)
    (plugins / 'TTWVR/linux').mkdir()
    (plugins / 'TTWVR/ttwvr_dlss_host.exe').write_bytes(dlss)
    if use_relax:
        for key, blob in dll.items():
            (MOD / 'shadows' / key).mkdir(parents=True, exist_ok=True)
            (MOD / 'shadows' / key / 'TTWVR.dll').write_bytes(blob)
        for key, blob in rt.items():
            (MOD / 'shadows' / key).mkdir(parents=True, exist_ok=True)
            (MOD / 'shadows' / key / 'ttwvr_rt_host.exe').write_bytes(blob)
        (MOD / 'fomod/images').mkdir(parents=True)
        (MOD / 'fomod/ModuleConfig.xml').write_text(fomod_config(version), encoding='utf-8')
        for level in LEVELS:
            shutil.copy2(HERE / 'images' / level[4], MOD / 'fomod/images' / level[4])
    else:
        (plugins / 'TTWVR.dll').write_bytes(dll['full'])
    build_layer(plugins / 'TTWVR/xrlayer')
    build_plugin(plugins)

    setup_linux.prepare({'fixes': OUT})                 # builds DXVK, fetches d3dcompiler_47 (own checks)
    deps = OUT / 'dependencies'
    shutil.copy2(deps / 'dxvk/d3d11.dll', plugins / 'd3d11.dll')
    # Loaded early by full path from 00_TTWVR_Linux.dll. Not in NVSE/Plugins/TTWVR itself: the 64-bit
    # helpers there search their own folder first and must not find these 32-bit files.
    shutil.copy2(deps / 'dxvk/dxgi.dll', plugins / 'TTWVR/linux/dxgi.dll')
    shutil.copy2(deps / 'compiler32.dll', plugins / 'TTWVR/linux/d3dcompiler_47.dll')
    archive = shutil.make_archive(str(MOD), 'zip', root_dir=MOD)  # NVSE/ (+ fomod/, shadows/) at the top

    print('\n=== SHA-256 ===')
    for p in sorted(MOD.rglob('*')):
        if p.is_file():
            print(f'{str(p.relative_to(MOD)):52}', sha(p.read_bytes()))
    print('\nRay Tracing:', 'RELAX denoiser; sun-shadow level chosen in the installer (off = default, balanced, full)'
          if use_relax else 'original helper kept (NVIDIA: Ray Reconstruction)')
    print(f'Done: {archive}\nNext: Amethyst -> Install Mod -> '
          + ('choose the sun-shadow level -> ' if use_relax else '') + f'keep it above TTWVR {version} -> Deploy   (see README)')


if __name__ == '__main__':
    main()
