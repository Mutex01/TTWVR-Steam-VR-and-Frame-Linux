# TTWVR on Linux (Proton + SteamVR/OpenXR): technical handoff

For the **TTWVR developer and their AI coding assistant**, and for contributors' assistants. It assumes you know
Windows, D3D11/D3D12 and OpenXR. It explains the Linux/Proton/Wine/Amethyst side and our reverse-engineering results, so
that you can (1) see what Linux needs and why, (2) make TTWVR work on Linux with few or no third-party patches without
making Windows worse, and (3) reproduce, debug and test. The user guide is [README.md](README.md); this file is the "why".

Date: 2026-12-01. Machine: AMD RX 7800 XT 16 GB (Mesa RADV), Threadripper 2950X (Zen+, the game is CPU-bound), Steam Frame.

**How to read:** TTWVR developer: §0.3 → §0.4 (what 1.2 changed) → §4 (each R links its evidence in §3) → §5.1 and
§5.7. Contributors to this repo: §0.4, §2, §3.12, §5.3–5.6, §8.

## 0. Orientation

### 0.1 Versions

| Component | Version / identity |
|---|---|
| TTWVR | **1.2** (current; the package supports it since 2026-12-01, §0.4). Original `TTWVR.dll` sha256 `31625212…`, `ttwvr_dlss_host.exe` `2904e1a6…`, `ttwvr_rt_host.exe` `e95d9257…`; banner `TTWVR 1.2 loading … build 6DAA2967` (the patched DLL's id). **1.1.9** still supported (most findings in §1–§5 were made on it): `1cffc5d2…`, `2be55d16…`, `0628e8ab…`; its banner said `TTWVR 1.1.8 loading` |
| xNVSE | 6.4.9 (`nvse_1_4.dll`, `nvse_steam_loader.dll` with plugin preload) |
| SteamVR | 2.19.5, now 2.19.6 (`OpenXR: runtime 'SteamVR/OpenXR' 2.19.6`). Custom 100 %, 90 Hz. 2.19.3 drops the connection |
| Proton | Now Proton Experimental ≥ `experimental-11.0-20261123b` (recommended, §6.2; the 1.2 test ran on it). Most findings: `proton-cachyos-wineopenxr-fix` = cachyos-11.0-20261015-slr. Both run as WoW64 (`PROTON_USE_WOW64=1`). CachyOS: DXVK v3.1.1-97-pcos, vkd3d-proton 5656 |
| Our 32-bit DXVK | v3.1.1-188-gcf0a0d90 plus two patches from ethanfel/ttwvr-linux @ `07e9ec2` |
| Mod manager | Amethyst Mod Manager 2.6.4 (deploys by symlink here; the default is hardlink) |

### 0.2 Conventions

- Confidence: **[P]** proven (an address, a byte dump, a sha, a log line or a measurement is given), **[L]** likely,
  **[G]** guess. Where a later verification corrected a claim, only the corrected fact is given.
- Paths: `<game>` = the Fallout New Vegas folder; `<plugins>` = `<game>/Data/NVSE/Plugins`;
  `<prefix>` = `~/.local/share/Steam/steamapps/compatdata/22380/pfx`;
  `<logs>` = `<prefix>/drive_c/users/steamuser/Documents/My Games/FalloutNV`.
- Addresses: `TTWVR.dll` is 32-bit with image base `0x10000000`. At runtime it is relocated (seen at `0x752d0000` and
  `0x75fb0000`), so rebase live reads. File offset = VA − `0x10000C00` in `.text` and VA − `0x10001000` in `.rdata`.
  TTWVR.dll 1.1.9 `.data`: file = VA − `0x10001200` (e.g. `0x11377E58` ↔ file `0x1376C58`).
  The helpers are x64 with image base `0x140000000`, and file offset = VA − `0x140000C00` in `.text`. Helper `.rdata`:
  dlss host file = VA − `0x140001400`, rt host file = VA − `0x140001800`. "file 0x…" is a raw file offset.
- **Version of an address:** unless marked "1.2", every TTWVR.dll VA and file offset in §0.3 and §1–§5 is from
  **1.1.9**. §0.4 maps the important ones to 1.2. TTWVR.dll 1.2: file = VA − `0x10000C00` in `.text`, VA − `0x10001000`
  in `.rdata` **and** `.data`. The helpers' code and patch offsets are the same in both versions.
- shas are SHA-256 prefixes unless stated otherwise. Full values: `build_mod.py` (`VERSIONS`, one entry per TTWVR release).
- Evidence such as `framegen/research/*.md`, `fgwatch`, probes and test harnesses lives in the private working tree,
  **not** in this public repo (see §5.3).

### 0.3 TL;DR

**What a Linux (AMD) user needs today.** `build_mod.py` builds all of it from the user's own TTWVR 1.2 (or 1.1.9) files.
The list is the same for both versions; only TTWVR.dll's offsets differ (§0.4).
1. A Proton with 32-bit OpenXR **and** the wineopenxr layer-array fix (§3.3, §6). Proton Experimental ≥ 20261123b
   has the fix. It ran the package on 2026-12-01 in three short sessions with 1.1.9 (§6.2) and in the first 1.2 run
   (§0.4), and the README recommends it. The CachyOS "wineopenxr-fix" build is the fallback. Always run with `PROTON_USE_WOW64=1`.
2. `TTWVR.dll` with ethanfel's 22-byte patch (3 sites; `build_mod.py` re-implements it per version) and, only for the
   level "Balanced", our RT shader-text edit (24-byte span at file `0xdca1de` in 1.2, `0xD7058E` in 1.1.9; 15 bytes differ).
3. `ttwvr_dlss_host.exe`: 143 bytes that skip FSR 4.x. Its first dispatch takes about 5 s and trips TTWVR's 3 s stall guard.
4. `ttwvr_rt_host.exe` (same offsets in 1.2 and 1.1.9): a same-length patch that forces test bit 30 (RELAX): 12 bytes at file `0x13CDB` for the levels
   "Balanced" and "Full"; the default level "Off" uses a 20-byte span at file `0x13CD4` (14 bytes differ) that also
   sets bit 27 (no RT sun shadows). Without Ray Reconstruction, the light is otherwise delivered at half size and stays noisy.
5. An OpenXR API layer that gives TTWVR **shareable** copies of the swapchain images. Without it Frame Gen never starts.
   It is registered in Wine's registry by a small xNVSE plugin.
6. A patched 32-bit DXVK `d3d11.dll` (shared fences exported as OPAQUE_WIN32), a matching `dxgi.dll` and Microsoft's
   32-bit `d3dcompiler_47.dll`. The plugin loads them early by full path.
7. Launch options. Only `PROTON_USE_WOW64=1` is certainly needed (§6.3).

**Symptom → cause → workaround → developer fix.** All proposed fixes keep Windows behaviour unchanged by default: each
runs only when today's call fails, when a capability is missing or under Wine, or is a new setting whose default is
today's behaviour (R4's longer first-frame grace also applies on Windows, harmlessly). Addresses in the table are
1.1.9 VAs; the 1.2 equivalents are in §0.4.

| Linux symptom | Root cause (address) | Our workaround today | Developer fix |
|---|---|---|---|
| bundled game renderer skipped | DXVK-ordinal early-out `0x105c49bc` fires on Proton's DXVK d3d9 | NOP the `jnz` | R1(a) |
| log `[dlss] vulkan-1.dll is not loaded (is the game on DXVK?)` | lookup `0x10769570` accepts only `vulkan-1.dll` | string → `winevulkan.dll` | R1(b) |
| picture freezes if the image import fails | direct-output capability always true (vfunc +0x60) | force it to 0 | R1(c) |
| Frame Gen never starts | wineopenxr images have MiscFlags 0 → NULL KMT handle, silent failure in `0x108316f0` | OpenXR layer + registration plugin | R2 (+ R5 log line) |
| FSR and FG off after 3 s | FSR 4.1.1 first dispatch ~5 s > guard `0x1083e53c` | dlss_host skips FSR 4 | R4 |
| RT light shrunk to the top left, noisy | no RR → 1x light, DLL samples 2x (`0x105C7E55`) | rt_host forces bit 30 (RELAX) | R3 |
| dark RT blotches on sunlit ground | SunFull over-occlusion (cause open) | levels Off (bit 27) / Balanced (gain 3) | R6 |
| helper crash on the fence import | Wine WoW64 32→64-bit shared-fence import | patched DXVK d3d11 + matching dxgi | R8 |
| compiler crash on save load (ethanfel's tests; not re-tested on Wine 11) | Wine's builtin `d3dcompiler_47` (vkd3d-shader) | Microsoft's 32-bit compiler, loaded early | R7 |
| frames rejected with `XR_ERROR_POSE_INVALID` (SteamVR); black world after a save load (WiVRn) | wineopenxr layer-array bug (§3.3) | Proton Experimental ≥ 20261123b (tested, §6.2) or the CachyOS wineopenxr-fix build | Proton (R11 optional) |
| no 32-bit OpenXR, OpenVR fallback with twisted arms | Proton without WoW64 | `PROTON_USE_WOW64=1` | R5 hint line |

After R1–R4, `TTWVR.dll` and `ttwvr_dlss_host.exe` need no patches on Linux. `ttwvr_rt_host.exe` still needs the bit-27
patch for the default level "Off" until R6(a) adds an Off setting, and "Balanced" still patches `TTWVR.dll` until R6.
Still needed until R7, R8 and the Proton fix arrive: the patched DXVK d3d11/dxgi, the compiler DLL, the launch options
and a fixed Proton. Cross-play with Windows needs a byte-identical `TTWVR.dll` (§3.11).

### 0.4 TTWVR 1.2 port (2026-12-01)

TTWVR 1.2 needs **exactly the same Linux changes** as 1.1.9. Only TTWVR.dll's offsets moved; both helpers take the same
patches at the same offsets. Two independent adversarial verifiers checked the port [P]. One checked all five TTWVR.dll
sites by disassembly, cross-references and RTTI and reproduced all known 1.1.9 shas (312423a1, 7e93fec7, a5d0bca6 and
the three helper shas). Both checked the helper patch sites, and the second reproduced the 1.1.9 helper shas 10248443,
785e9203 and f23403e7. ethanfel's `experimental_author_dlss.build()`
accepts only the shas of 1.1.3–1.1.9 (otherwise `ValueError`), and his repo has no 1.2 support yet (latest commit
2026-11-30). So `build_mod.py` now applies his three TTWVR.dll edits itself (`patch_ttwvr_dll`, per-version table
`VERSIONS`); for 1.1.9 it reproduced his `312423a1` byte for byte. 1.1.9 support was then dropped from the builder
(1.1.9: repo state of commit `512eb89`). His repo is still fetched, but only for
`setup_linux.prepare` (DXVK build and `d3dcompiler_47`).

| Patch site (bytes) | 1.1.9 file | 1.2 file | Same code in 1.2? (1.1.9 VA → 1.2 VA) |
|---|---|---|---|
| renderer: `0f 85 89 01 00 00` → 6× `90` | `0x5c3dbc` | `0x5ee85c` | [P] the d3d9 ordinal-`0x6e61` early-out before `LoadLibraryA("ttwvr_dxvk_d3d9.dll")`, `0x105c49bc` → `0x105ef45c`, instruction-identical |
| loader: UTF-16 `vulkan-1.dll` → `winevulkan.dll` (32-byte slot) | `0xd5c1e0` | `0xdb5df0` | [P] the only UTF-16 `vulkan-1.dll`; its only reference is the Vulkan lookup `0x10769570` → `0x10606ab0` |
| capability: `ff d0` → `31 c0` | `0x5d85e5` | `0x603b75` | [P] `call eax` on OpenXRBackend vtable +0x60 (still `mov al,1; ret`: `0x1086a2b0` → `0x108a1170`), stored to `0x11ded219` → `0x11e4a2e1` |
| shadow gain ("Balanced"): `float v = saturate(l.a);` → `float v=saturate(l.a*3);` | `0xD7058E` | `0xdca1de` | [P] inside the byte-identical 2906-byte composite HLSL; its only reference is `.data` `0x11377e58` → `0x113d20a8` |
| `--diagnose`: `"%s" %lu "%s" 0` → `… 1` | `0xd5d4c0` | `0xdb70d0` | [P] used for both helper launches (1.2: `0x10604dc8` dlss, `0x106157f8` rt) |
| dlss host, FSR-4 skip (143 bytes) | `0xdab7`, `0xdcfd`, cave `0x41ad0`, `0x218`, string `0x4bf80` | same | [P] code-identical: the 13 differing bytes are the PE and debug-directory timestamps and the PDB age; the cave is still zero padding |
| rt host, bit 30 / bits 30+27 | `0x13CDB` / `0x13CD4` | same | [P] patch site and bit consumers (`0x140014b03` bit 30, `0x140014b0b` bit 27) identical |

| File (sha256 prefix) | 1.1.9 original → patched | 1.2 original → patched |
|---|---|---|
| `TTWVR.dll`, levels Off and Full | `1cffc5d2` → `312423a1` | `31625212` → `a965327c` |
| `TTWVR.dll`, level Balanced | → `7e93fec7` | → `98f804e3` |
| `ttwvr_dlss_host.exe` | `2be55d16` → `10248443` | `2904e1a6` → `59ba1629` |
| `ttwvr_rt_host.exe`, RELAX (Balanced, Full) | `0628e8ab` → `785e9203` | `e95d9257` → `9041c70c` |
| `ttwvr_rt_host.exe`, bits 30+27 (Off) | → `f23403e7` | → `3cb6bd37` |
| multiplayer build id (§3.11): original / Off+Full / Balanced | `E97EE8B9` / `031E4E57` / `85689AD1` | `3E57903B` / `6DAA2967` / `6C43405F` (Off+Full seen in the log; the other two computed as SHA-1 prefixes) |

**Still needed on 1.2:**
- The three TTWVR.dll edits (table above) [P].
- The FSR-4 skip: the 3000 ms guard is unchanged (`cmp eax,0xbb8` at `0x1060331c`; 1.1.9 `0x1083e53c`), and the
  bundled FidelityFX DLLs are byte-identical [P].
- RELAX: TTWVR.dll still sizes the RT light 2x unconditionally. The 18-byte pattern of 1.1.9 `0x105C7E55` occurs once
  in 1.2, at `0x105f64f5` [P]. The test bits still live at RT block `+0xAE0` (block still 0xB40 bytes, version 0xF). Its
  only writer is the `rt debug` setter (`0x105e84ae` → `0x1061466e`), so 1.2 does not set bit 30 by itself [L].
- The OpenXR layer: the headset-image export (vfunc +0x5c, `0x108316f0` → `0x10867430`) and the swapchain-create
  helper (`0x10866370`, 7 callers with the same arguments) match up to member offsets [L].
- The patched d3d11/dxgi and the compiler: imports (368), OpenXR function and extension names (87), D3D/DXGI IID
  references, UTF-16 strings and `NVVR_*` exports are identical. There are no new Wine, Vulkan, fence or
  shared-texture strings [L: "nothing new" is a diff result]. The bundled `ttwvr_dxvk_d3d9.dll`, `openvr_api.dll`,
  FidelityFX and DLSS DLLs are byte-identical [P].
- OneFrame is still the built-in default: table entry at file `0xaa229c` (VA `0x10aa329c`) [P]. `[Stereo]` is still not needed.

**Changed in 1.2 (relevant for Linux work):**
- **The `[fg] Frame Gen FILL, the last … s: … generated …` statistics line is gone** (1.1.9 string VA `0x10d83580`,
  xref `0x10861d97`; 13 instead of 14 `[fg]` strings) [P]. Count frames with SteamVR's `vrlink_aftm_*.csv` or the
  layer's `stats: … releases=` lines instead (§5.1). The fill start is visible as `[fg] the headset's Direct3D 11 device
  is used from two threads now (Frame Gen fill): its context made thread-safe` [P, 1.2 log].
- Built-in defaults: `Debug/bLogPerf`, `Debug/bLogShots` and `Hands/bLogSelfGeometry` changed from 1 to 0. Only
  without the ini key: `VR/fResolution` 2.00 → 1.50 and `VR/sUpscalerLevel` Quality → Performance [P]. With bLogPerf 0
  the `[perf]` lines (e.g. `[dlss host] [perf] frame gen: … GPU`) probably no longer appear: there were none in the 1.2
  test log [L]. `[Debug]` is not read from the ini, so turning them back on needs a table edit (entry VA `0x10aa3dac`) [L].
- The shipped `TTWVR.ini` has `Upscaler=DLSS` and `Upscaler Level=Performance`, so AMD users must pick FSR in the VR menu
  (README step 7). There are 20 `[VR]` keys (menu table VA `0x10aa4128`). Two are new: `Camera Tracking`
  (Body/bCameraTracking, Off) and `Drop Weapons` (VR/bDropWeapons, On). None was renamed or removed, and there is still
  no `[Stereo]` section [P].
- Submit: the xrEndFrame method (vtable +0x3c, `0x1082d000` → `0x10862d40`) builds 12 quad structs instead of 11. It
  creates no new swapchain and calls no new XR function [L]. This is fine with the fixed wineopenxr (Proton Experimental
  ≥ 20261123b). The static 17-layer maximum of §3.3 may now be 18 [G, not re-derived].
- RT god-ray ghosting fix: all 9 "brought up to the eye's size" compute shaders (SPIR-V) gained a new function
  `AirBtw`, switched on in 4 variants (`OpBranchConditional %true`) [P]. It reads `lightIn`, `histZIn` and the `second`
  push constant and assumes the 2x light (`block/2`). So on AMD it relies on RELAX like the rest of the up-sample [L].
  Its effect with the level Off is untested; bit 27 changes what the `second` slot holds [G].
- The "black borders on certain hardware" RT fix was not located. It is not in the helpers, the up-sample recorder, the
  crop code or the composite HLSL. `TTWVR.dat` (+3100 bytes) was not checked [G].
- rt host: three code changes, all for logging. The lamp line became verbose-only (`0x14000cc62`). The caps for "a job
  took … ms" (`0x14001acaa`) and "a job was slow on the card" (`0x14001af2c`) dropped from 40 and 60 lines to 10.
  `.rdata` (including the NRD/DXIL shaders) is identical apart from the PDB age [P].
- The banner now names the right version, with the build id: `TTWVR 1.2 loading (xNVSE 06040090), build 6DAA2967` [P].
- Moved globals, for memory readers such as fgwatch (§5.3):
  - [P] export counts `0x11ded750/754` → `0x11e4a818/81c`; generation and last indices → `0x11e4a820/824/828`;
    capability `0x11ded219` → `0x11e4a2e1`; direct output `0x11ded218` → `0x11e4a2e0`; fill start `0x10758ea0` → `0x106018f0`;
    OpenXRBackend members shifted by +0x1c0 (mutex `+0x2b84` → `+0x2d44`);
  - [L] settings `0x113840c0` → `0x113de3b0`; FG manager `0x1201bcd8` → `0x1207a5f8`; frame mode `+0xce0` → `+0xce4`.

**Test status on 1.2** [P]: one in-game run on 2026-12-01, 23:11–23:19, with the package at level Off (TTWVR.dll
`a965327c`, rt_host `3cb6bd37`), Proton Experimental and SteamVR 2.19.6 at 90 Hz. Results:
- `00_TTWVR_Linux.dll`: preload, query and layer registration OK;
- `VR backend: OpenXR`;
- FSR 3.1.5 on both eyes after the FSR-4 skip, at 150 % Quality (2944x2208 → 4480x3360);
- Frame Gen fill started (the line above). The layer counted ~77 releases/s per eye, averaged over the session
  including loading;
- 9 swapchains with shareable twins;
- VRAM peak ~12 GB, no error lines.

**Not yet tested on 1.2:** how Ray Tracing looks (a second run, 23:24–23:28, turned RT on for about 100 s with level
Off: helper ready without Ray Reconstruction, RELAX made for both eyes; no RT-specific visual report yet), the new AirBtw
path, the levels Balanced/Full (never ran on 1.2), multiplayer, long sessions, and a frame count from `vrlink_aftm_*.csv`.

### 0.5 Test status (2026-12-01)

| Item | Status |
|---|---|
| FSR 3.1.5, Frame Gen through our layer, RT with RELAX | [P] in game, many sessions, but with an earlier overlay mod, not this package: TTWVR.dll `a5d0bca6`/`57b78788` (= `312423a1`/`7e93fec7` + the verbose byte at file `0xd5d4ce`), dlss host `10248443` (same as now), the **original** rt_host `0628e8ab` with RELAX (later + bit 27) sent at runtime via `NVVR-cmd.txt` (`rt debug 1073741824`), d3d11 `f7907082` (same source as `6d1fa393`, 26 bytes differ), the old layer DLL `b30b58aa` (before the duplicate guard) registered by editing `system.reg`, dxgi/d3dcompiler_47 from the game folder (old guide). FG ≈ 90 frames/s to SteamVR |
| "Balanced" sun shadows (gain 3 at `0xD7058E`) | [P] in game, **daylight only**: shadows fine, blotches "much fewer, a few remain" (test DLL `57b78788` = same text + verbose byte, RELAX sent at runtime). As the package's file patch (`7e93fec7` + `785e9203`) it ran on 2026-12-01 for the screenshots only, no measurements |
| rt_host file patches `785e9203` (bit 30) / `f23403e7` (bits 30+27); the package's layer DLL with the duplicate guard | `f23403e7` and the layer DLL: [P] in game 2026-12-01 (row "Off" below). `785e9203`: ran in game on 2026-12-01 for the Balanced and Full screenshots (no measurements taken); shown equivalent to `rt debug 1073741824` by a native 200k-case run |
| `00_TTWVR_Linux.dll` early loading | [P] scratch Wine prefix with Proton 11's wine (§3.7) and [P] in game 2026-12-01: preload, query and layer registration OK (`TTWVR-linux.log`) |
| FOMOD package (3 levels) | [P] simulated with Amethyst 2.6.4's own parser/installer on the current zip: default selection = **Off (recommended)**; each option stages exactly 9 files with the expected shas (Off `312423a1` + `f23403e7`, Balanced `7e93fec7` + `785e9203`, Full `312423a1` + `785e9203`). A saved earlier choice for the same mod name would be preselected instead. [P] installed through Amethyst's Install Mod tab on 2026-12-01: choice saved, 9 files deployed as symlinks, nothing in the game folder. Level switches by Install Mod → **Replace** at 18:45 and 18:49 (Amethyst log: `Restored previous FOMOD selections`, `Replacing existing mod folder`) |
| "Off" as a file patch (`f23403e7`), the default level | [P] in game 2026-12-01 18:16–18:23 with the full package (TTWVR.dll `312423a1`, `00_TTWVR_Linux.dll` preload/query/registration, layer, d3d11, `TTWVR/linux/*`): no blotches, no RT sun shadows, RELAX on both eyes, FSR 3.1.5, Frame Gen FILL 12.7–25.2 game + 61.7–67.9 generated frames/s, frame end ~4 ms, VRAM peak ~14.5 GB. Earlier runs the same day were slow only because SteamVR had been running for ~2.5 h (see §5.6) |
| Proton Experimental 20261123b | [P] 3 short sessions with the package on a migrated prefix (§6.2); GE-Proton not tested |
| TTWVR 1.2 with the package (level Off: `a965327c` + `3cb6bd37`) | [P] one in-game run on 2026-12-01, 23:11–23:19, on Proton Experimental (§0.4): plugin, OpenXR, FSR 3.1.5, Frame Gen fill, 9 shareable swapchains, VRAM peak ~12 GB, no errors. **Ray Tracing and the levels Balanced/Full not yet run on 1.2.** Every row above was measured with 1.1.9 |

## 1. Stack overview

```
FalloutNV.exe (32-bit, Proton WoW64)
 ├─ xNVSE 6.4.9 ── <plugins>/00_TTWVR_Linux.dll  (ours: early DLL loads + layer registration)
 │              └─ <plugins>/TTWVR.dll  (patched; static Khronos OpenXR loader 1.1.36–1.1.49)
 │                   ├─ game renderer: <plugins>/TTWVR/ttwvr_dxvk_d3d9.dll (TTWVR's own 32-bit DXVK d3d9, full-path load)
 │                   ├─ headset D3D11 device: d3d11.dll = <plugins>/d3d11.dll (patched DXVK) + TTWVR/linux/dxgi.dll
 │                   ├─ OpenXR: loader → implicit layers from HKLM (32-bit view) → ttwvr_xr_layer.dll (ours)
 │                   │          → wineopenxr.dll (i386 PE) → WoW64 thunk → wineopenxr.so (x86_64 unix)
 │                   │          → native libopenxr_loader → SteamVR (vrclient)
 │                   ├─ ttwvr_dlss_host.exe (x64): motion vectors, upscaler (AMD: FSR via D3D12 on vkd3d-proton), FG pictures
 │                   └─ ttwvr_rt_host.exe   (x64): D3D12 DXR 1.1 inline RayQuery (SM 6.6) on vkd3d-proton, NRD 4.18.0
 └─ d3d9.dll import (only D3DPERF_SetOptions) → Proton's DXVK d3d9 in syswow64
    (or a left-over game-folder d3d9.dll from older guide versions; unused for rendering, §3.7)
```

- **Game ↔ helper channels** [P]:
  - a shared-memory block (pointer at `[0x11ded8fc]`);
  - shared D3D11 textures created in `0x105e8d20` with `MiscFlags 0x802` (SHARED|NTHANDLE) on the headset device
    `[0x11ded708]`, `CreateSharedHandle`, then `DuplicateHandle` into the helper. The AMD path opens them with
    `ID3D12Device::OpenSharedHandle` (`0x14000e51f`);
  - shared fences created SHARED by `0x105e8aa0`: the out fence at `0x11ded8cc` and the consumed fence at `0x11ded8d0`.
    The helper signals out = frame after all per-eye draws. TTWVR signals consumed = frame−1 after each submit, and the
    helper waits for frame−3. There is no keyed mutex anywhere.
- **wineopenxr** hands SteamVR DXVK's own VkInstance, VkDevice and queue (via `IDXGIVkInteropDevice2`), so SteamVR
  submits on DXVK's queue. SteamVR's swapchain images are VkImages (Vulkan format 50 = DXGI 91 `B8G8R8A8_UNORM_SRGB`,
  4480x3360, 3 per eye). wineopenxr wraps them as D3D11 textures with `CreateTexture2DFromVkImage` and **MiscFlags 0** [P].
- **Frame Gen data flow** (normal frames, then FG fill) [P, disassembly; notes not public]:
  1. The game draws the eyes at render size, e.g. 2944x2208 at "Resolution 150%".
  2. TTWVR copies colour, depth and velocity into the shared pictures. The helper computes motion vectors, upscales with
     FSR 3.1.5 to 4480x3360 and writes **directly into the exported headset images**. Those are the images TTWVR
     enumerated from its OpenXR swapchains (on Linux: our layer's MISC_SHARED twins, §3.1), exported as legacy KMT
     handles and opened with `OpenSharedResource`. Log:
     `[dlss host] the headset's pictures opened (generation 1: 3 + 3): the sharpened eyes are drawn straight into them`.
  3. Submit (vfunc +0x58 `0x1083efb0`, under the backend mutex +0x2b84): `xrAcquireSwapchainImage` → `xrWaitSwapchainImage`
     (infinite) → `ID3D11DeviceContext4::Wait(outFence, frame)` on the headset immediate context (`0x1083f1de`) → copy
     → `xrReleaseSwapchainImage` (`0x1083f4a1`) → `xrEndFrame` (the single call site `0x1082f832`).
  4. Fill: for frames the game misses, the helper generates pictures (8 per eye at render size). TTWVR draws them into
     the acquired headset image itself (vfunc +0x6c `0x1083f7d0`, RTV format 87), from a second thread. At fill start
     it calls `SetMultithreadProtected(TRUE)`.

## 2. What this Linux mod changes, file by file

The package is built by `build_mod.py` for TTWVR 1.2 (1.1.9: commit `512eb89`). It checks the original TTWVR.dll's sha and
writes `out/TTWVR <version> Linux.zip`. The zip has `NVSE/`, `fomod/` and `shadows/` at the top level and **puts
nothing in the game folder**. The table lists files relative to `Data/`. shas are given as 1.2 / 1.1.9; the offsets in
the patch details are 1.1.9's, with the 1.2 ones in brackets (all of them: §0.4).

| File | Change | sha before → after | Why |
|---|---|---|---|
| `NVSE/Plugins/TTWVR.dll` | ethanfel's three Linux edits (his `experimental_author_dlss.build(native_fsr=False)`), re-implemented in `build_mod.py` (`patch_ttwvr_dll`) with per-version offsets; 22 bytes in 3 sites [P] (details 1a–1c) | 1.2 `31625212` → `a965327c`; 1.1.9 `1cffc5d2` → `312423a1` (= ethanfel's own output) | the bundled renderer, the Vulkan lookup and the direct-output capability under Proton |
| same, level "balanced" | RT composite HLSL text, same length [P] (detail 2) | `a965327c` → `98f804e3`; `312423a1` → `7e93fec7` | fewer dark blotches on the non-RR RT path (§3.8.5) |
| same, optional `--diagnose` | verbose helper log, 1 byte (detail 3) | – | helper command line `"%s" %lu "%s" 0` (exe, parent pid, log dir, verbose flag) |
| `NVSE/Plugins/TTWVR/ttwvr_dlss_host.exe` | never use FSR 4.x, 143 changed bytes [P] (detail 4) | `2904e1a6` → `59ba1629`; `2be55d16` → `10248443` | FSR 4.1.1's first dispatch (~5 s) trips TTWVR's 3 s stall guard (§3.5) |
| `NVSE/Plugins/TTWVR/ttwvr_rt_host.exe` (levels balanced, full) | force test bit 30 = RELAX [P] (detail 5) | `e95d9257` → `9041c70c`; `0628e8ab` → `785e9203` | without RR the light arrives at 1x while TTWVR.dll samples 2x (§3.8.1) |
| same, level "off" (default) | force bits 30 + 27 [P] (detail 6) | `e95d9257` → `3cb6bd37`; `0628e8ab` → `f23403e7` | no SunFull/SunTaa = no RT sun shadows and no blotches; ships with the *original* composite text (§3.8.6) |
| `NVSE/Plugins/d3d11.dll` | DXVK `cf0a0d9` (v3.1.1-188) + `dxvk-ttwvr-opaque-fences.patch` + `dxvk-32bit-mapped-pool.patch` (detail 7) | build output `6d1fa393` (not byte-reproducible: the earlier test build `f7907082` differs in 26 bytes) | the 64-bit helper crashes on the 32-bit game's fence otherwise (§3.6); next to TTWVR.dll because of xNVSE's ALTERED search path |
| `NVSE/Plugins/TTWVR/linux/dxgi.dll` | DXVK dxgi from the same build | `d4d35070` | a dxgi that matches our d3d11 (§3.7) |
| `NVSE/Plugins/TTWVR/linux/d3dcompiler_47.dll` | Microsoft's 32-bit compiler (fetched via mozilla/fxc2, sha pinned) | `2ad0d498` | Wine's builtin (vkd3d-shader) crashed on save load in ethanfel's tests [L, not re-tested on Wine 11] |
| `NVSE/Plugins/00_TTWVR_Linux.dll` | our xNVSE plugin (`xrlayer/ttwvr_linux_plugin.cpp`) (detail 8) | build output | early DLL loads and the layer registration (§3.7, §3.2) |
| `NVSE/Plugins/TTWVR/xrlayer/ttwvr_xr_layer.dll` + `XR_APILAYER_TTWVR_shared_swapchain.json` | our implicit OpenXR API layer (`xrlayer/ttwvr_xr_layer.cpp`) | build output | shareable twin images for Frame Gen (§3.1); kill switch env `DISABLE_TTWVR_SHARED_SWAPCHAIN` |
| `fomod/ModuleConfig.xml`, `shadows/{balanced,full}/TTWVR.dll`, `shadows/{relax,off}/ttwvr_rt_host.exe` | FOMOD: one SelectExactlyOne group, "Sun shadows (only with Ray Tracing on)" (detail 9) | – | user choice of the RT sun-shadow level (§3.8.6) |

**Patch details** [P]:
1. ethanfel's three `TTWVR.dll` sites:
   - (a) file `0x5c3dbc` (VA `0x105c49bc`) [1.2: `0x5ee85c`, VA `0x105ef45c`] `0f 85 89 01 00 00` (jnz) → `90`×6. The "d3d9 is already DXVK" early-out
     (`GetModuleHandleW(L"d3d9")` + `GetProcAddress(ordinal 28257 = 0x6e61)`) fires under Proton, because Proton's d3d9
     *is* DXVK. TTWVR would then skip its bundled `ttwvr_dxvk_d3d9.dll`.
   - (b) file `0x5d85e5` (VA `0x105d91e5`) [1.2: `0x603b75`, VA `0x10604775`] `ff d0` (call eax → vfunc +0x60 = `0x1086a2b0` `mov al,1; ret`) → `31 c0`.
     The "direct headset output" capability is forced to 0. If the image import fails, the outputs become full size
     instead of 16x16 (with 16x16 the picture freezes).
   - (c) file `0xd5c1e0` [1.2: `0xdb5df0`, lookup `0x10606ab0`] UTF-16 `vulkan-1.dll` → `winevulkan.dll`. The lookup at `0x10769570` accepts only
     `vulkan-1.dll` (`GetModuleHandleW`). Under Proton the 32-bit DXVK has `winevulkan.dll` loaded. Without the patch:
     `[dlss] vulkan-1.dll is not loaded (is the game on DXVK?)`.
2. Level "balanced": file `0xD7058E` (VA `0x10D7158E`) [1.2: `0xdca1de`, VA `0x10dcb1de`] `float v = saturate(l.a);`
   → `float v=saturate(l.a*3);` (24-byte span, 15 bytes differ).
3. `--diagnose`: the changed byte is at file `0xd5d4ce` (the format string starts at `0xd5d4c0`) [1.2: `0xdb70de` /
   `0xdb70d0`], `… 0` → `… 1`. The last
   argv selects verbose logging (dlss host flag `0x140061f50`; the rt host reads it too).
4. dlss host (details 4–6: same offsets and code in 1.2): VA `0x14000e6b7`: `mov rax,[rdi+0x1630]; xor r8d,r8d; lea rdx,[rbp-0x58]; call rax` → `mov eax,4` + NOPs
   (the default attempt reports "refused (4)"). VA `0x14000e8fd`: `mov [rbp+0xb0],rcx` → `jmp 0x1400426d0`. Code cave
   `0x1400426d0` (0x1e bytes in the `.text` padding): skips any version whose name starts with `'4'` (`jmp 0x14000e986`),
   otherwise repeats the original instruction and `jmp 0x14000e904`. `.text` VirtualSize (file `0x218`) `0x416ce`→`0x41700`.
   String at VA `0x14004d380` → `FSR: [Linux] FSR 4 skipped for eye %d …`. Background: the first FSR 4.1.1 dispatch takes
   about 5 s on vkd3d-proton/RDNA3 > TTWVR's 3000 ms guard (`0x1083e53c`), so the helper is declared stalled; after that
   FSR 4 costs 16–19 ms per frame. The helper's own version loop then takes 3.1.5.
5. rt host, bit 30: file `0x13CDB` (VA `0x1400148DB`): `89 4C 24 6C 48 8B C8 44 0F B6 00 EB 08` →
   `0F BA E9 1E 89 4C 24 6C 48 8B C8 EB 04` (`bts ecx,30` after `mov ecx,[r8+0xAE0]`; 12 of 13 bytes differ). Verified
   equivalent to `rt debug 1073741824` by a native run over 200k cases (ran in game 2026-12-01 for the Balanced/Full screenshots, no measurements, §0.5).
6. rt host, bits 30 + 27: file `0x13CD4`, 20 bytes `418b88e00a0000894c246c488bc8440fb600eb08` →
   `458b80e00a0000448944246c804c246f4890eb04` (`or byte [rsp+0x6F],0x48`; 14 bytes differ). [P] in game 2026-12-01 (§0.5).
7. d3d11: `src/d3d11/d3d11_fence.cpp` exports shared fences as `VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT`;
   `dxvk_memory.cpp` mapped-pool divisor 16→8.
8. Plugin: `NVSEPlugin_Preload` loads `TTWVR/linux/dxgi.dll`. `NVSEPlugin_Query` loads `d3d11.dll` and
   `TTWVR/linux/d3dcompiler_47.dll` by full path. `NVSEPlugin_Load` registers the OpenXR layer. Log
   `<logs>/TTWVR-linux.log`. The "00_" name sorts before every other plugin.
9. FOMOD options (1.2 / 1.1.9): off = `a965327c` + `3cb6bd37` / `312423a1` + `f23403e7` (**Recommended**: first entry
   of `LEVELS`, listed first, preselected); balanced = `98f804e3` + `9041c70c` / `7e93fec7` + `785e9203`; full =
   `a965327c` + `9041c70c` / `312423a1` + `785e9203`. The module name is `TTWVR <version> Linux`.

- **NVIDIA builds**: `build_mod.py` looks for vendor `0x10de` in `/sys/class/drm/card*/device/vendor` (override:
  `--rt-relax on|off`). With NVIDIA it skips the FOMOD and the rt_host patch, and installs `TTWVR.dll` `a965327c`
  (1.2) or `312423a1` (1.1.9) directly. NVIDIA keeps Ray Reconstruction.
- **Pinning**: every input and every patched TTWVR binary (both TTWVR.dll variants, dlss_host, both rt_host variants) is
  sha-checked; `setup_linux` pins `d3dcompiler_47`. The DXVK build, the layer and the plugin come from pinned sources
  but are not sha-checked, and `--diagnose` patches after the checks. A new TTWVR version needs a new `VERSIONS` entry:
  the three original shas, the five TTWVR.dll file offsets (renderer, loader, capability, shadow, cmdline) and the five
  expected result shas. The helpers' offsets are fixed in the code, and `put()` checks the old bytes at every site.
- **No longer shipped**: the game-folder `d3d9.dll`, `dxgi.dll` and `d3dcompiler_47.dll` of older guide versions. Left-over
  copies are harmless (§3.7). We never ship a `TTWVR.ini` (§3.10).
- **Not patched or rejected**: TTWVR.dll 1.1.9 file `0xab2d4` (FullRate→OneFrame) has no effect, because OneFrame is the built-in
  default. Patching `IsHighIntegrityLevel` is rejected: a missing layer would then make `xrCreateInstance` fail.
  Native in-game FSR (ethanfel's 354/356-byte builds) is not used, because FG is gated on "native FSR not active" (`0x10060820`).

## 3. Findings by area

### 3.1 OpenXR under Wine: shareable swapchain images (why the layer exists)

- **Root cause** [P]: the headset-image export (vfunc +0x5c `0x108316f0`, called every frame) does
  `QI(IDXGIResource)` → `GetSharedHandle` (vtable +0x20 at `0x10831786`). It fails if hr < 0 **or the handle is NULL**
  (`0x1083179d` → `xor al,al`, **with no log line**). DXVK returns S_OK with a NULL handle for textures created with
  MiscFlags 0 (`d3d11_resource.cpp:223-249`). wineopenxr creates exactly those (`openxr_loader.c` ~1096-1131 at
  `f1dc0fd56e`; still `desc.MiscFlags = 0` at line 1291 of the experimental-11.0-20261123b tag; local i386 DLL
  `0x1000f93d`). Result: 0 exported images,
  so Frame Gen never starts.
- Setting MISC_SHARED inside wineopenxr would not help. Imported VkImages have no KMT export, so DXVK returns
  E_INVALIDARG (`dxvk_image.cpp:168-208`) [L].
- **Layer design** (`xrlayer/ttwvr_xr_layer.cpp`) [P]:
  - For every colour swapchain (sampleCount 1, faceCount 1, not depth), the layer creates **twins** on the session's D3D11
    device. They copy the runtime image's `GetDesc()`, with Usage DEFAULT, CPUAccess 0, minus KEYEDMUTEX, NTHANDLE,
    GDI_COMPATIBLE and TEXTURECUBE, plus `MISC_SHARED` (0x2) and bind RT|SRV.
  - `xrEnumerateSwapchainImages` hands out the twins. `xrAcquireSwapchainImage` pushes the index into a FIFO.
    `xrReleaseSwapchainImage` pops k and calls `CopyResource(runtime[k], twin[k])` on the immediate context **before**
    forwarding.
  - Ordering holds. TTWVR's `ctx4->Wait(outFence)` runs on the same immediate context before release. wineopenxr's
    release does `FlushRenderingCommands`, takes the queue lock and then calls the native release. `xrEndFrame` does
    **not** flush, so a copy after forwarding would miss the flush [P, disassembly; notes not public] (the flush moved
    to release in Proton commit e4b483c0).
  - Format: twins keep format 91. TTWVR's RTV/SRV in format 87 works on them because DXVK puts B8G8R8A8
    UNORM/SRGB/TYPELESS into one mutable family (`dxgi_format.cpp:768-787`). This was tested cross-process 32→64-bit.
    Real D3D11 on Windows would reject format-87 views on a format-91 texture; for a Windows-side fallback use the
    TYPELESS format 90.
  - Real game: `swapchain …: image 0 runtime … -> ours … (4480x3360 fmt 91 bind 0x28 misc 0x2, shared handle 40001e02)`,
    `3 shareable images in place of the runtime's`, `stats: … releases=9021 copies=9021` (≈86/s per eye swapchain).
  - Extra VRAM ≈ 344 MiB for the 6 eye twins at 4480x3360. The layer also twins the 2944x2208, 512x384 and 64x64 swapchains.
- **wineopenxr may overwrite the enumerate array** [P in source, L for the shipped DLL]: in source it memcpys whole
  cached entries whose `type`/`next` were never initialised (`openxr_loader.c:1114` malloc, `1229-1235` memcpy) over the
  caller's array; the local i386 disassembly (`0x1000f980-0x1000f9b7`) seemed to write only `.texture` (stride 0xc).
  The guard is cheap, so the layer decides "D3D11 or not" **before** the down-call (`images[0].type`), calls down with a
  scratch array and copies back only `.texture`.
  ethanfel's independent layer has the same guard. Without it, the type check after the call sees garbage and no
  substitution happens [L].
- **Rules for any code in this path** [P]:
  - Never call wineopenxr's Lock/ReleaseSubmissionQueue around a down-call; it takes the same non-recursive mutex.
  - Never call Flush or FlushRenderingCommands yourself.
  - Never hold a layer lock across a down-call.
  - Never wrap `XrSwapchain` handles: the unix thunk dereferences them as `wine_XrSwapchain*`.
- **Not done (known)**: the layer does not add `XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT` (copying into SteamVR's VkImage
  may technically be invalid Vulkan usage; it works). The images stay in DXVK's shared default layout.
- **Duplicate guard** [P]: the Khronos loader does not dedupe implicit manifests. If the same DLL is registered under
  two path spellings, the outer copy's "next" is itself, which recurses forever (the old layer DLL hung in a test). The
  guard: if `nextCreateApiLayerInstance == our own`, pass through. Log: `this layer is listed twice - the outer copy passes through`.

### 3.2 OpenXR loader, registry and environment under Wine

- TTWVR.dll contains a **static** Khronos loader, version 1.1.36–1.1.49 [P]: "Max supported version" pushes 1,1 at
  `0x1087c200`; the 1.1.50+ string is missing; the pre-1.1.60 string is present.
- `IsHighIntegrityLevel` (`0x108b4080`) uses TokenIntegrityLevel with `cmp rid,0x2000`. Wine always reports High
  (S-1-16-12288) [P]. So `XR_API_LAYER_PATH` and `XR_RUNTIME_JSON` are ignored, HKCU keys are ignored (`0x108bc2d4`), and
  only HKLM is read.
- The loader opens HKLM with KEY_QUERY_VALUE and no WOW64 flag (`0x108b41e3`). The 32-bit process therefore reads
  `HKLM\SOFTWARE\Wow6432Node\Khronos\OpenXR\1\ApiLayers\Implicit`. Value name = full Windows path of the manifest,
  REG_DWORD 0 = enabled [P].
- Proton's ntdll drops every Unix env var that starts with `XR_` (also `VK_`, `QT_`, …; `is_ignored_env_var`).
  `WINEXR_FOO=v` becomes `XR_FOO=v` in the Windows environment only [P]. Debug: `PROTON_LOG=1 WINEXR_LOADER_DEBUG=all %command%`.
  Never put a plain `XR_ENABLE_API_LAYERS` in the launch options: wineopenxr's native loader in the same process would
  see it and fail on the unknown layer [L].
- Manifest rules [P]: `file_format_version` exactly `1.0.0`. An implicit layer needs `disable_environment`.
  `library_path` must be `".\\name.dll"` or absolute; a bare name gives `xrCreateInstance` −32. Variable names must not
  start with `XR_`. Any layer load or negotiation failure makes the whole `xrCreateInstance` fail
  (`api_layer_interface.cpp:435-441`); a missing manifest file is skipped.
- 32-bit ABI [P]: `XRAPI_CALL` is `__stdcall`. The export must be undecorated (`-Wl,--kill-at`), otherwise MinGW exports
  `xrNegotiateLoaderApiLayerInterface@12`. Struct sizes are checked with static_assert (LoaderInfo 0x28,
  ApiLayerRequest 0x20, NextInfo 0x118, CreateInfo 0x214, XrSwapchainCreateInfo 56, XrSwapchainImageD3D11KHR 12).
- TTWVR pre-scans implicit layers (`0x108296c1..0x1082a0a2`). If a layer DLL is missing or not i386, TTWVR sets its
  `disable_environment` and logs `OpenXR: 32-bit layer '%s' (%s): %s - %s`. Our 32-bit layer passes [P].
- **Registration today**: `00_TTWVR_Linux.dll`, `NVSEPlugin_Load` [P in game 2026-12-01: `TTWVR-linux.log`
  (18:57) shows `layer manifest: …` and `layer: already registered`; a fresh write (`layer: registered`) is in no kept
  game log; earlier game sessions had the entry written into `system.reg` directly]:
  - `RegCreateKeyExW(HKLM, "SOFTWARE\Khronos\OpenXR\1\ApiLayers\Implicit", KEY_WOW64_32KEY)`.
  - After the enumeration it removes every *other* value ending in `\XR_APILAYER_TTWVR_shared_swapchain.json`.
  - It adds its own value. A non-zero (disabled) value of a removed duplicate is carried over.
  - The write happens from inside the game, through Wine's registry server.
  - `xrCreateInstance` comes about 11–13 s after TTWVR loads, so the registration is in time [P log].
  - Fallback and remover: `xrlayer/register_layer.py add|remove` edits `system.reg` text with a backup and refuses to
    run while a wineserver is running.

### 3.3 The wineopenxr layer-array bug, and what TTWVR submits

- **Bug** [P, disassembly]: stock wineopenxr's unix side (`x86_64-unix/wineopenxr.so`) converts the
  `XrFrameEndInfo.layers` pointer array in `convert_XrCompositionLayerBaseHeader_pointer_array_win32_to_host`. It reads
  the type of `layers[0]` **once** and gives every element a slot of that size: projection 0x30, quad 0x70, … The
  per-element converter still writes the full struct (a quad writes up to +0x6c).
  - With a projection first, quad n+1 overwrites quad n from byte 0x30 on (imageRect, orientation xyz, position, size;
    orientation.w survives). The last quad only spills into free pool space.
  - So `[projection, 1 quad]` works, `[projection, ≥2 quads]` corrupts every quad but the last, and a quad first is safe.
  - `layers[0]` is dereferenced with no NULL check.
  - Patterns (stock 11.0-3, sha `2e8bf9bd…`): win32 converter `0x4f6c0`, `c7 45 cc 30 00 00 00` at `0x4f714`; win64 at
    `0x50dd0`, pattern at `0x50e25`.
- **Symptom**: SteamVR rejects the frame with `XR_ERROR_POSE_INVALID` (−39) (Proton #10280: `[proj,quad,quad]` 0 ok /
  1347 fail; a tiny quad first: 1345 ok / 0 fail). On WiVRn the menu works but the world goes black after loading a save.
  TTWVR logs `OpenXR: xrEndFrame failed: …` only for the first 5 failures (`0x1082f906-0x1082f93b`, counter `0x1201bcd4`).
- **Fix status** [P]:

| Build | wineopenxr.so | Status |
|---|---|---|
| CachyOS wineopenxr-fix | `df84ffb2…` | fixed: per-element type (win32 `0x4fcf0`, per-element read `0x4fd60`), NULLs skipped. Otherwise identical to stock 20261001: PE `.text` identical [P]; unix differences are codegen or the same patch [L] |
| Upstream | commit `deacfbe4f83d` "wineopenxr: Size polymorphic pointer slots by the base union" (PR #10377, 2026-11-16) | slot = `sizeof(..._any)` |
| Proton Experimental `experimental-11.0-20261123b` | `d36d75f9…` | fixed in the binary (constant 0x78 slot for win32/win64, 0x68 for i386-unix) |
| Stable Proton 11.0-3 | `2e8bf9bd…` (= Proton-TF2VR 20261001) | **buggy**; the `proton_11.0` branch HEAD (2026-12-01) still has the `in[0]` code in source, so 11.0-4 needs a backport |
| GE-Proton11-13+ | – | [L] release notes "wineopenxr pointer slot sizing", "32-bit wineopenxr now actually ships"; the fix is in source at GE-Proton11-16; binary not checked |
| Proton 10 | – | no 32-bit wineopenxr at all |

- **TTWVR 1.1.9's layer list** [P]: one `xrEndFrame` call site, `0x1082f832`, in the backend method `0x1082d000`
  (vtable slot `.rdata 0x10d82c0c`). Real and generated FG frames therefore use the same list.
  - `XrFrameEndInfo` at `[ebp-0x4ab0]`: blend OPAQUE, layer pointer array at `ebp-0x4168` (memset 0x50).
  - `layers[0]` is the projection (type 0x23, 2 views, `layerFlags 0`) when `backend+0x2dbc && +0x2dbd`, or the
    FLAT-SCREEN quad (2D mode, `+0x2dbe`).
  - After that, only quads (type 0x24) are appended: the hud pair at `0x1082dd64/71`, scope, menu, 64x64 rects, and up
    to 6 more from the array at `ebp-0x46c8` (cap `cmp ebx,6` at `0x10828e5a`).
  - The static maximum is **1 + 10 + 6 = 17 layers**. SteamVR probably reports `maxLayerCount` 16 [L]. Whether all
    paths can run at once is unknown. Worth a check on Windows too.
  - No NULL entries, no cylinder, equirect or cube layers, no depth or colour-bias chains.
  - Gameplay frames are therefore `[projection, ≥2 quads]`: corrupted on stock Proton. Main-menu frames are quad-first
    and safe [L].
  - 1.2 (`0x10862d40`) builds 12 quad structs instead of 11 [L]; the count above was not re-derived for 1.2 (§0.4).

### 3.4 Frame Gen preconditions

Addresses are 1.1.9's; the 1.2 globals are listed in §0.4.

- Settings struct `0x113840c0` [P]: `+0x98` stereo, `+0x99` altEye, `+0x9a` OneFrame, `+0x130` Frame Gen (2 = On).
- **OneFrame is built in** [P]. The table entry at file `0xa6a24c` (VA `0x10a6b24c`; 1.2: file `0xaa229c`) points to "Stereo"/"sStereoMode"/"OneFrame".
  Only the 18 `[VR]` menu keys (20 in 1.2) are read from TTWVR.ini (table `0x10a6c0b0..0x10a6c1d0`,
  `GetPrivateProfileStringA('VR',…)` at `0x100ab1be`, getter `0x100b35f0`). Everything else comes from the built-in
  table `0x10a6b048..0x10a6c0b0`. The loader writes settings+0x9a at `0x100abf9f`; the FG gate on OneFrame is
  `0x10863140`. Log: `Settings: built in + the VR menu's choices in …\TTWVR.ini`. Adding `[Stereo] sStereoMode=OneFrame`
  never enabled FG; FG first ran once the layer existed.
- FG manager singleton `0x1201bcd8` [P]: `+0x210` running, `+0xce0` frame mode (4 while FG runs; 5 seen briefly, meaning unknown).
- Globals [P]:
  - `0x11ded218` direct output active, `0x11ded219` capability, `0x11ded290` upscaler, `0x11ded298/299` native FSR on/failed;
  - `0x11ded200/204` render W/H;
  - `0x11ded750/754` **exported headset image counts L/R (must be ≥ 3)**, `0x11ded758` export generation,
    `0x11ded75c/760` last acquired indices;
  - `0x11e20322` FG wanted/test, `0x11e20321` fill active, `0x11e1f0a8…` generated-picture set (count 8), `0x12020f48` "oneFrameSeen".
- **Fill start `0x10758ea0` requires** [P]:
  1. Frame Gen On (`0x1076db70`: settings+0x130 == 2 or test flag `0x11e20322`);
  2. OneFrame;
  3. direct output not active (FG On forces it off even in the unpatched DLL, `0x105ff2b6..0x105ff2d9`);
  4. export generation ≠ 0, both counts ≥ 3 (`0x10758ee8`), both last indices ≥ 0;
  5. the native-FSR path inactive (gate `0x10060820` on the export).
- Live snapshot while FG runs (read with ReadProcessMemory): `set.oneFrame=1 m.mode=4 g.fgWanted=1 g.e20321=1 g.genCount=8
  g.renderW=2944 g.renderH=2208 g.directOut=0 g.upscaler=2 g.cnt750=3 g.cnt754=3`.
- shm layout for the export [P]: handles at `+0x61fa8` (L) and `+0x61fc8` (R), 4×u64 each; counts `+0x61fe8/+0x61fec`;
  generation `+0x61ff0`; the helper writes back the index it used at `+0x61ff4 + slot*8 + eye*4`. KMT handles are
  written raw, without DuplicateHandle. Helper side `OpenHeadsetImages` `0x14000f360`: OpenSharedResource, then RTV and
  SRV, both in format 87.
- Eye swapchains are created lazily (`EnsureEyeSwapchain 0x108303f0`) and re-created on a size change, which starts a
  new export generation. Format preference (`0x1083e610`): 91 → 87 → 29 → 28. Usage 0x21.

### 3.5 FSR helper

- TTWVR switches DLSS to FSR by itself when NGX is missing: `[dlss] DLSS is not available on this card … the upscaler is set to FSR` [P].
- Stall guard [P]: a thread wakes every 250 ms (`0x1083e4b0`), reads the out fence's completed value and, after more
  than 3000 ms without progress (`cmp eax,0xbb8` at `0x1083e53c`), logs
  `the helper has finished nothing for 3 s (frame %llu done, %llu posted)` and sets the stall flag `0x11e206cc`. FSR and FG then go off.
- Measured with a probe under the game's Proton at 2944x2208→4480x3360 per eye on the RX 7800 XT [P]: FSR 4.1.1 takes
  about 5 s for the first dispatch, then 16–19 ms per frame. FSR 3.1.5 takes 16 ms for the first frame, then about 5 ms
  for both eyes. In game, motion vectors + FSR 3.1.5 for both eyes cost 6.6–7.1 ms on average.
- Caveats:
  - A community tester's **RX 7900 XT** ran helper FSR 4.1.1 at 150 % under Proton without a stall, so the slow first
    dispatch is not shown to be universal on RDNA3 [P for that report]. Our blanket skip may remove a usable FSR 4 on faster cards.
  - FSR 4.1.1 was refused at 5888x4416 (200 %) under Proton and made at 4480x3360. That the size is the cause is a guess.
  - Our log line `FSR: [Linux] FSR 4 skipped for eye 0 (4)` is printed **unconditionally** (the default attempt is
    replaced by `mov eax,4`). It shows that 3.1.5 was chosen, not that FSR 4 was offered.
- Why FSR 4 is offered at all: Proton's `amdxc64` shim offers FSR 4 on RDNA3, and `amdxcffx64.dll` is copied into
  `system32` by **both** the CachyOS build and Valve's Proton Experimental (identical sha `4e7dc37a…`).
  `PROTON_FSR4_UPGRADE=0` does not stop it [L: it only clears CachyOS's `fsr4` compat flag (proton:2590-2591); fsrprobe
  ran with the game's launch variables and was still offered FSR 4.1.1; in game our skip line is unconditional, so it
  cannot show this]. The skip patch is therefore needed on every Proton, as long as the helper takes FSR 4 by default.
  [G, untested] `WINEDLLOVERRIDES=…;amdxc64=d` might stop the FFX loader from offering FSR 4 and replace the dlss_host
  patch on our side; check it with fsrprobe in a scratch prefix first.
- Native in-game FSR excludes FG: the headset-image export is gated by "native-FSR path not active" (`0x10060820`) [P].

### 3.6 Cross-process fences and the patched DXVK

- With stock DXVK, D3D11 shared fences are exported as the `D3D11_FENCE` handle type. Under WoW64 the 64-bit helper's
  import crashes in `win32u_vkImportSemaphoreWin32HandleKHR` (`win32u.so+0x157974`, "d3d12 fence from other process") [P,
  ethanfel's docs]. Likely root cause: Wine's win32u D3D12-fence emulation keeps process-local metadata that a 64-bit
  importer cannot read from a 32-bit parent. That is a **Wine** issue, not a DXVK one [L].
- Fix: export shared fences as `OPAQUE_WIN32` (one line in `d3d11_fence.cpp`). It is valid only for fences whose values
  never go backwards. The consumed-fence signal (`0x105e406a..0x105e40a7`) is guarded by a high-water mark
  (`0x11dedd88/8c`) [P]; the per-submit signal path was not checked.
- The 32-bit DXVK mapped pool is 16 MiB, but one eye buffer is about 24.8 MiB, so every frame makes dedicated
  allocations. The patch sets 32 MiB (divisor 16→8). It applies to our headset d3d11. TTWVR's bundled game renderer
  `ttwvr_dxvk_d3d9.dll` probably does not have it [G, not measured].
- Not re-tested: whether Proton's current DXVK still crashes the helper. A scratch test with ethanfel's
  `tests/shared_fence_probe.cpp` would show whether `<plugins>/d3d11.dll` is still needed.
- The 64-bit helpers use **Proton's** DXVK and vkd3d-proton from `system32` (no overlay). Switching Proton changes them.

### 3.7 DLL loading: who loads d3d9, dxgi and d3dcompiler_47

- `FalloutNV.exe` imports only `D3DPERF_SetOptions` from `d3d9.dll`. It does not import dxgi or d3dcompiler [P].
  Its d3d9 resolves to Proton's DXVK d3d9 in syswow64. Rendering goes through TTWVR's bundled `ttwvr_dxvk_d3d9.dll`:
  - it is loaded by full path (LoadLibraryA at `0x105c4aac`, `Direct3DCreate9` → `0x11de930c`);
  - the hook at `0x105c2800` falls back to native D3D9 only when that returns NULL; the log line
    `D3D9: DXVK's Direct3DCreate9 returned nothing - falling back to native Direct3D 9` never appeared;
  - the block is gated by settings byte `[eax+0xa7]`, most likely the built-in Stereo/bUseDXVK default [L];
  - a hang dump showed 74 frames in `ttwvr_dxvk_d3d9.dll` and none in `d3d9.dll`.
  So a game-folder `d3d9.dll` is unused [P].
- `TTWVR.dll` imports `d3d11!D3D11CreateDevice` (IAT `0x12023908`) and `dxgi!CreateDXGIFactory1` (IAT `0x12023938`)
  statically. It also calls `LoadLibraryA("dxgi.dll")` at `0x100aae71` and `LoadLibraryA("d3dcompiler_47.dll")` at 10
  sites (string `0x10c45718`; e.g. `0x10590d5e`, `0x106b3e85` = RT composite, `0x1083330f`) [P]. The first compiler load
  happens at OpenXR start, after all plugins have loaded [L, hang-dump module order].
- xNVSE 6.4.9 (`nvse_1_4.dll`) [P, disassembly]:
  - **Pass 1** (`0x100ac680..0x100ac9c5`), per plugin: "checking plugin", a PE export pre-check (`call 0x100dab00` at
    `0x100ac6f9`; the "not an NVSE plugin" message is pushed at `0x100ac710`; a non-plugin such as `d3d11.dll` is
    rejected there *before* any load), `LoadLibraryExA(path, 0,
    LOAD_WITH_ALTERED_SEARCH_PATH)` at `0x100ac807`, then `NVSEPlugin_Query`.
  - **Pass 2**: `NVSEPlugin_Load` for each plugin, then "loaded correctly".
  - The order is case-insensitive with lowercase folding. xNVSE sorts the list itself; Wine's FindFirstFile returns
    upcase order. Hence `ttw_nvse.dll` < `TTWVR.dll`, and `00_…` sorts first.
- With ALTERED search, a plugin's static imports are looked up in the plugin folder, then `system32` (Proton's DXVK),
  and the game folder (cwd) only after that. A `dxgi.dll` in the game folder is therefore **not** used for TTWVR's import [P, scratch].
- `nvse_steam_loader.dll` preloads, before WinMain, every `Plugins\*.dll` that exports `NVSEPlugin_Preload`. It uses
  plain `LoadLibraryA(full path)` (`0x100023e6`), calls `NVSEPlugin_Preload` with no arguments and ignores the result, in
  alphabetical order. In this setup that was CrashLogger, mlf, nvse_stewie_tweaks and NVTF.
  - `CrashLogger.dll` imports `dxgi.dll`, and a plain LoadLibraryA searches the exe folder first. That was the *only*
    reason the old guide's game-folder `dxgi.dll` got used [P].
  - Without an early importer like this, TTWVR and our d3d11 bound to Proton's dxgi v3.1.1-97 next to our d3d11
    v3.1.1-188. That mixed pair created a device and a shared fence in a scratch test.
  - The pair is still unsupported: Proton's DXVK is a CachyOS-patched build, and `DxvkOptions.zeroShaderScratchMemory`
    is read from an uninitialised padding byte. This Proton can also switch to dxvk-sarek or dxvk-low-latency [L].
- The **first module loaded with a given base name wins** for later by-name loads and imports [P on Wine (scratch); on
  Windows per Microsoft's documented DLL search order, not tested].
- Wine's builtin `d3dcompiler_47` is marked PREFER_NATIVE (DllCharacteristics `0x150`), so a native one loaded by full
  path works with no override [P].
- The 64-bit helpers in `Plugins\TTWVR\` search their own folder first. 32-bit copies therefore go into `TTWVR\linux\`.
  `ttwvr_dlss_host.exe` loads its own 64-bit `d3dcompiler_47` by name and gets Wine's builtin, which works
  (`[dlss host] frame gen's shaders made`) [L]. ethanfel replaced both the 32- and the 64-bit `d3dcompiler_47`; this
  package covers only the 32-bit game process. The helpers' builtin compiler has not been checked against his
  save-load crash.
- **Today's solution** (`00_TTWVR_Linux.dll`): `Preload` loads `TTWVR/linux/dxgi.dll`. `Query` (the first plugin
  checked, before `TTWVR.dll` is loaded) loads `d3d11.dll` and `TTWVR/linux/d3dcompiler_47.dll`. If a module of the same
  name came from elsewhere it logs `… was already loaded from … - NOT the mod's copy`.
- **Scratch-prefix result, 2026-12-01** (Proton 11's wine, the built plugin) [P]:
  - With the steam-loader preload, a CrashLogger-like early dxgi importer, TTWVR-like ALTERED imports and by-name loads
    all bound to `TTWVR/linux/dxgi.dll`, `Plugins/d3d11.dll` and `TTWVR/linux/d3dcompiler_47.dll`, **even with a
    `dxgi.dll` in the game folder**.
  - Without the preload, Query still loaded d3d11 and the compiler, and logged where dxgi came from.
  - It worked with only Proton's default overrides (`d3d11,dxgi=n`).
  - In game on 2026-12-01 (full package, level Off): preload, query and layer registration OK (§0.5).

### 3.8 Ray tracing (AMD, no Ray Reconstruction)

#### 3.8.1 The 1x-vs-2x light bug and RELAX

- NGX fails on AMD [P, log]: `failed to load nvngx` → `NGX did not start (0xBAD00001): no Ray Reconstruction` → `ready: DXR
  1.1, NO Ray Reconstruction (the light is left noisy)`. The NGX-ready byte `[host+0x10D0]` is written only at
  `0x1400145D9`. The per-eye setup `0x140012070` skips the RR, SIGMA and LightTaa block (`0x14001351F cmp [r14+0x10D0],0; je 0x1400139BE`).
- Helper end of job (`0x14001A723..7EB`) [P]: `CopyTextureRegion` into the shared light texture at (0,0) with box
  W×H, or 2W×2H only if r15b is set. The no-RR path sets `r14=[rdi+0x78]` (1x noisy light, `0x140018845`) and `r15b=0`
  (`0x14001884D`).
- TTWVR.dll's upsampler (SPIR-V at `0x10C56580`) writes `lsize = 2·lit` **unconditionally** (`0x105C7E55..66`) and samples
  with h = 4. Result: half-scale light in the top-left quarter, noisy, and different per eye [P]. The code is
  OS-independent, and Windows AMD is affected too [P by community report: a Windows RX 7900 XT tester saw the
  off-centre light on stock 1.1.8, fixed it with texture-coordinate changes in six lighting shaders and found
  `rt debug 1073741824`; Intel not observed].
- **Fix**: helper test bit 30 (`0x40000000` in shared `Block+0xAE0`) selects the built-in "RELAX (NRD 4.18.0) … (a test)"
  path, which delivers 2x and denoised light. Setup args (built at `0x140014AFD..B3F`): arg5 = 0 always, arg6 = bit 29
  (SIGMA / second RR), arg7 = !bit 27 (own clean-size sun shadow), arg8 = bit 30 (RELAX). RELAX (NRD id 0xA, created at
  `0x1400139F3`) runs without NGX. With bit 6 clear the RELAX settings are weakened (prepass blur 8 instead of 30, 4
  à-trous passes instead of 5).
  - Success: `RELAX (NRD 4.18.0) made for eye N: 15 pipelines, 6 + 4 textures of its own, 321x276`.
  - Failure: `RELAX (NRD) could not be made for eye N`, or the generic `SIGMA (NRD): pipeline N was refused` texts, which
    RELAX also uses. It falls back to the shifted 1x light; no crash.
  - Cost: RELAX about 0.10–0.12 ms per job, denoise 0.23–0.28 ms per eye.
- The 1.1.9 release rt_host has **no** RELAX default and no FSR Ray Regeneration (0 "regen" strings) [P]. The author's
  2026-11-28 AMD-RT test host (`f6cd4225`) did RELAX by default and probed Ray Regeneration (RDNA4 only). It worked with the
  1.1.9 DLL, but it was not merged [P, community report].
- Lit size [P]: block 8 (`0x105e590b`), lit = ceil(lens-cropped eye/8), clamped to 736x552. The log shows 321x276; RELAX's
  2x textures are 642x552. `rt alt` (default 1, `0x11376EE7`) traces each eye only every other frame.

#### 3.8.2 Helper test bits (`Block+0xAE0`)

- The only writer is TTWVR.dll `0x105E84A0`, and only while the block is mapped. Its callers are `rt debug` (`0x106B10E9`,
  which also stores the value in `0x11FAE3DC`) and a re-send of value|1 for 6 frames after a measuring view. Parser:
  strtoul, base 10.
- The block (`Local\TTWVRRt_Block_…`, 0xB40 bytes, version 0xF) is **memset to 0 at every helper start**
  (`0x10705AC3`), and `0x11FAE3DC` is **not** re-sent [P]. RT OFF→ON in the menu does not restart the helper, so the bits survive that.
- The helper reads the bits once per job (`0x1400148D4` → `[rsp+0x6C]`) and copies them unmasked into cbuffer offset
  0x1F4 of every TTWVR shader. The only other direct read is bit 6 at `0x14001E7D2` [P]. TTWVR.dll itself reads
  +0xAE0 at `0x105E5FC5` (bit 30 && bit 5) and `0x105C724D/0x105C7EFD` (bits 10–11). The file patches set bits only
  in the helper's local copy, which is harmless [P].
- Measuring mask `0xF1EE18` (bits 3, 4, 9–11, 13–16, 20–23) switches the eye to a forward "measuring view".
- Changing bit 27, 29 or 30 rebuilds both eyes (check at `0x140012117..133`). On AMD that costs VRAM; set them before world load.

| Bit | `rt debug` value incl. bit 30 | Effect (verified readers) |
|---|---|---|
| 0 | 1073741825 | resets helper histories each job (SunTaa, OwnTaa, NRD RESTART, LightTaa); not TTWVR.dll's Hold(). That the value still holds at every use is plausible, not fully proven |
| 1 | – | "previous frame usable" = 0 in the cbuffer; do not use alone |
| 3, 4 (M) | 1073741832 | "Show": raw traced light pixel-doubled. Bit 3 also forces the one-pass Light |
| 5 | 1073741856 | lighting sample at the cell centre (DLL `0x105E5FC5`, only with bit 30) |
| 6 | 1073741888 | RELAX at NRD default strength (patch alternative: file `0x1DBD9` `75 14`→`EB 14`). Does not touch `l.a` |
| 7 | – | unused (free for a repurpose) |
| 12 | 1073745920 | skips the alpha test in all ray-query shaders (diagnostic) |
| 16 (M) | 1073807360 | skips one shadow-ray kind (probably lamp shadows) |
| 19 | 1074266112 | LightUp reads the RELAX input instead of its output (a "raw" view, mixed with a LightAir change) |
| **27** | **1207959552** | own sun shadow off: SunFull/SunTaa/SunPix are not made, `light.a = saturate(sunDim)`. **No RT sun shadows**; rebuilds |
| 29 | 1610612736 | SIGMA / second RR; on AMD it also kills the own sun pictures; rebuilds |
| **30** | **1073741824** | **RELAX**; rebuilds |

(M) = measuring-view bit. Bit 28 is tested at `0x140019CA4`, with an unknown effect. Other bits: 2 (inside the NGX RR
branch only; no effect on AMD), 8 (FarDepth), 9 (M; FarDepth/FarColour, with 6), 10–11 (M; DLL upsampler debug views,
11 forces the one-pass Light), 13–15 (M; one-pass Light, 14/15 force it), 17 (lamp shadow-ray grazing start offset),
18 (LightAir/MergeV air term, unverified), 20–23 (M; lamp grid off, 4-ray loop, bounce ray off, BounceA/B step),
24–26 (lamp shadow-ray start-offset variants), 31 (unused).

#### 3.8.3 Runtime command channel `NVVR-cmd.txt`

- The file is `<logs>/NVVR-cmd.txt`, in the folder of `TTWVR.log` [P]. A watcher thread (`0x100B6930`) calls
  `GetFileAttributesExA` every 250 ms. Dispatcher `0x10376660` runs every 15th frame: it reads up to 0x7FF bytes,
  **deletes the file**, and splits lines on CR/LF (several commands per file work). Pickup takes about 1 s. Prefixes
  include `rt `, console, mp, tab, hand, refresh and filllog.
- Write atomically: `printf 'rt debug 1073741824\r\n' > "$D/NVVR-cmd.tmp" && mv "$D/NVVR-cmd.tmp" "$D/NVVR-cmd.txt"`.
  A command sent before `[rt] the ray tracing helper is ready` is lost, and the file is still deleted.
- Useful `rt` subcommands: `debug N`, `alt 0/1`, `vbmesh 0/1`, `stereo 0-5`, `gain f` (scales only the indirect light
  `e`, `0x11376F28`), `seq`/`seqat`/`seqeye`, `shot`, `perf`/`stats`, `census`, `suncheck`, `on/off/none` (forced RT
  state; probably restarts the helper, so the bits are lost [L]).
- Captures: `rt seq` writes `NVVR-rtseq-<tag>-{F,L,A,R,Z,C,G,U}-NN.raw` (header magic `RTS1`, u32 width, u32 height,
  then RGBA16F), but **only while the headset is awake** and only after all frames are captured.

#### 3.8.4 The composite shader and the sun visibility `l.a`

- The composite is HLSL text in `.rdata`: one 2906-byte string at file `0xD70338..0xD70E92` (VA `0x10D71338`),
  pointed to by the writable `.data` pointer `0x11377E58` (relocated) [P].
  - Compile function `0x106B3E70`: a 2-pass loop. Pass 0 compiles `[0x11377E54]` (145 bytes, ps_2_0). Pass 1 compiles the
    composite (`ps_2_b`, `D3DCompile(…, "rt_composite", …, "main", "ps_2_b")`) into `0x11FAE3E8`.
  - It runs **once per process**, lazily, at the first RT composite draw. Text changes therefore need a restart.
  - A compile failure logs `the composite shader did not compile` → `Ray Tracing is off for this session` (flag `0x11FAE33E`).
  - Registers used: c0–c5 and c7–c13. **c6 is unused.**
- Relevant text (file `0xD7056E`, 56 bytes): `float3 e = max(l.rgb, 0) * G.x; float v = saturate(l.a);`. `v` is used exactly
  once: `float3 sun = Sun.rgb * v;`, which then enters as `nl * sun` and `hl * sun`. No runtime constant reaches `v` [P].
- What `l.a` is [P from DXIL]: MergeV writes `light.a = tags(+2/+4/+8) + saturate(vis · sunDim)`, with sunDim < 1 as a
  designed case (night, dusk or clouds is a guess). Which `vis` depends on the path:
  - **RELAX path, bit 27 off**: vis = SunFull → SunTaa, the helper's own "clean-size" sun shadow at 642x552 per eye.
    SunTaa uses a 3x3 tent, a min/max ±k clamp, n ≤ 16 (n ≤ 2 after a large difference) and a penumbra blur of up to
    ±4 texels. It can only average.
  - **Bit 27**: flags&1 keeps LightTaa's alpha (1.0), so `l.a = saturate(sunDim)`.
  - **1x-bug path (RELAX off on AMD)**: `l.a` = the Light pass's own sun ray, which a tester measured as clean and near-binary.
  - MergeV also has a SIGMA consumer (flag &4: a depth-weighted 2x upsample of NRD OUT `.x`, squared). The RELAX-path
    MergeV (`0x140018f65..f84`) never sets that flag [P].
- SunFull details [P from DXIL]:
  - The camera re-hit ray runs only when `cb0.w > 0.5`, i.e. when instances with `(flags & 0x2d4) == 0x200` exist
    (`host+0xCF4`). It is normally **off** [L: cb0.w = 1 only when `host+0xCF4` counts such instances
    (`0x140014dd6..df8`); those instances were not counted in our scenes]. Sun-ray origins then come from bracket
    rays or depth reconstruction, offset
    0.4 (+0.002·|p|) along the face-forwarded geometric normal. vis = 0 if N_geo·L ≤ 0.
  - Sun rays are **closest-hit** (RayQuery flags 512, TraceRayInline flags 0, CommittedRayT read). Only the *Light*
    pass's sun ray uses ACCEPT_FIRST_HIT (alloc 516, trace flags 4, mask 25). That ray feeds the existing SIGMA-IN path
    (65504 = miss).
  - Instance masks: player body flag 0x10 → mask 8, inside ground sun mask 25. Flag-0x80 objects → mask 16, seen only by
    sun rays (17/25). Decals cast no sun shadow.
- **NVIDIA's default RR mode uses the same SunFull/SunTaa sun visibility** [P]. Own-shadow is on unless bit 27 or 29 is set.
  - Setup `0x1400138b8` picks the label `Ray Reconstruction + THE SUN'S SHADOW TRACED AT THE CLEAN SIZE (a ray a pixel, held over time)`.
  - Creation of the second RR is skipped at `0x140013728` when the own-shadow pictures exist.
  - The RR-path MergeV (`0x14001a267`) takes SunTaa.
  - SIGMA (NRD id 0x10, `0x140013839`) exists only inside the NGX gate and only with bit 29.

#### 3.8.5 Dark blotches on sunlit ground (RELAX path): analysis

- Symptom: soft, elongated dark blobs on a flat sunny road 2–8 m away, sometimes ending in a crisp rectangle with a
  soft tail. Worse when standing still; much more visible in VR.
- [P] They are in `l.a`, not in RELAX's `l.rgb`: bit 27 (2026-11-30, two scenes) and a community `v = 1.0` test both
  remove them, along with all RT sun shadows. RELAX inputs and conventions match NRD 4.18.
- [P] Gain 3 (`saturate(l.a*3)`) on 2026-12-01 in daylight: shadows kept, blotches much fewer, a few remain.
- **Corrected arithmetic** [P]: ×3 maps `l.a ≥ 0.33` to full sun and turns 0.1–0.33 into 0.3–1.0 (still darker). So the
  blotches that went away most likely had `l.a` ≳ 0.25–0.33 and the remaining ones lie lower [L: inferred from the
  mapping, not measured].
- **Bias, not noise** [L]: a community capture (1.1.8, RX 7900 XT, raw `rt seq` L buffers, same spot, RELAX on vs off)
  found:
  - inside areas that are fully sunlit in the RELAX-off capture, the RELAX-on `L.a` has median 0.33, 55 % of pixels
    below 0.5 and a low frame-to-frame std of 0.064;
  - RELAX-on `L.a` edges lie on depth silhouettes (cross-correlation r 0.38–0.47; RELAX off r ≤ 0.07);
  - overall median `L.a` 0.01–0.04 with RELAX on vs 0.32–0.60 off;
  - sunDim ≈ 1 (p99 0.998).
  Gain 3 restores exactly that. This points to a **systematic over-occlusion in SunFull** (about 2/3 of the rays report
  a hit in open sun), not to rare events that lock in. A denoiser fed with SunFull's output would smooth the bias, not remove it.
- Candidates, all open [G]: AMD ray-query or BVH behaviour (would explain why the NVIDIA default path, which uses the
  same SunFull, may look fine); sun-ray origin errors at depth edges; RT-only casters near the player (body mask 8,
  flag-0x80 objects); alternate-eye hold (`rt alt`) for the crisp rectangles. A Windows tester with an RX 7900 XT and
  RELAX reported "a dark irregular road patch" too, so the cause is not Linux-specific [L].
- Ruled out or unlikely: distance fade (`fLODFadeOutMult` 15), terrain LOD (−230 units), the texture-id gap (cap 0xF00 at
  `0x140009500`), RELAX input format, fp16 history (SunTaa history is R32G32F), and ACCEPT_FIRST_HIT in SunFull.
- Side effect of gain 3 [L]: it also scales sunDim. Sun dimming down to about 0.3 is almost cancelled (0.3×3 = 0.9), so
  dusk, overcast or night may look too bright. Untested at night.
- Cost note: the log bucket "the cache" (1.1–1.6 ms) spans about nine passes (FarColour, SunFull, FarDepth, SunTaa,
  SunPix, OwnTaa, LightAir, …). It is an upper bound for SunFull+SunTaa, not their cost. Bit 27 lowered RT GPU time per
  eye from about 4.2–5.2 to 1.6–2.8 ms, measured in a different scene.

#### 3.8.6 The three sun-shadow levels we ship

| Level | TTWVR.dll | rt_host | Result |
|---|---|---|---|
| off (default, recommended) | `312423a1` (**original text**) | `f23403e7` (bits 30+27) | no RT sun shadows, no blotches, faster; file patch tested in game 2026-12-01 |
| balanced | `7e93fec7` (gain 3) | `785e9203` (bit 30) | shadows kept, most blotches gone; daylight-tested |
| full | `312423a1` | `785e9203` | all RT sun shadows, blotches |

Recommendation of the repo owner (README step 7): Frame Gen always (worth it, runs well); with Ray Tracing, if the PC
has the performance, Off or Balanced for playing; Full only for development or testing. Screenshots (the owner's own,
1280x720): `images/shadows-{off,balanced,full}.jpg` and `images/shadows-{balanced,full}-blotches.jpg` in the README;
the installer shows `shadows-off.jpg` and `images/shadows-{balanced,full}-installer.jpg` (1280x1448, two pictures
stacked; `LEVELS` in `build_mod.py`).

Off is the default because it is blotch-free; its file patch ran in game on 2026-12-01 with the full package (§0.5).
"Off" must not use the gain-3 text: with bit 27, `v = saturate(3·sunDim)` would brighten the sun term wherever sunDim
< 1 [P logic; the formula is cited from DXIL read in an earlier pass]. With the file patch, an in-game `rt debug` cannot
turn sun shadows back on. The off file patch sets bit 27 before the first setup, so no eye rebuild should happen [L: not
checked in the 2026-12-01 log]; the earlier runtime path did rebuild.

### 3.9 VRAM (16 GB card)

- RT ON at helper start: **+2488 MiB net** (measured identically on 2026-11-30 and 2026-12-01) [P]. That includes:
  - the helper's fixed scene buffers, 1155 MiB: BLAS room 448, vertex 160, index 80, skinned BLAS 192, …;
  - the game-side shared RT pictures, 1097 MiB at a 2944x2208 eye (`0x105d3240`), including "rt light at the eye's
    size" at 198 MiB per eye.
- In world with FG and RT: 13.9–14.4 GB VRAM plus about 1 GB GTT. Peak seen: 15533 MB.
- **RT OFF frees nothing** [P]. The toggle `0x106BAC30` only re-shows light cards. The stop routine `0x105D5C70` runs only
  on failures and does not terminate the helper. Measured: 14063 → 13999 MiB.
- **An in-session resolution or output change ratchets** [P]. 140→150 % added +3.39 GiB that never came back. On
  2026-12-01 the output was rebuilt 4 times in 1.6 s (4480→4992 wide), and the result was:
  - VRAM 16169 MiB plus 5492 MiB GTT;
  - helper 286–426 ms per frame;
  - FG FILL at 1.6 game + 0 generated frames per second;
  - `[hang]` for 15.9 s;
  - then `a mesh was left out: the scene's ray structure room is full` and
    `DXVK's worker reached an eye's end 41–259 ms after the game asked`.
  The cause of the ratchet (a leak, or DXVK/vkd3d keeping freed memory) is not proven. Repeated FG toggles grow VRAM too.
- The 4x "room is full" right after load also appears on a 20 GB card. Optional BLAS-room patch (not applied; medium
  risk): file `0xF9E9` + `0x105C1` (448→224 MiB, both together).
- TTWVR.log reports `DXGI adapter 0: AMD Radeon RX 7800 XT (RADV NAVI32) (3072 MB VRAM)` for a 16 GB card. DXVK probably
  caps what it reports to 32-bit processes [G]; this matters if TTWVR budgets from it.

### 3.10 Settings and INI behaviour

- TTWVR's VR menu rewrites `TTWVR.ini` on every toggle. Amethyst deploys the ini as a symlink (or hardlink), so the
  game writes through into the winning mod's copy (here the original "TTWVR 1.2" or "TTWVR 1.1.9" mod). Never ship a `TTWVR.ini` in
  an overlay mod: it would mask the user's menu choices and reset them on every Replace. Edit the ini only with the game closed.
- Only the `[VR]` menu keys are read (§3.4): 18 in 1.1.9, 20 in 1.2. `[Stereo]` lines are ignored and survive rewrites.
- 1.1.9 ini defaults: `Frame Gen=On`, `Fov Render=65%`. The VR menu's "Default Settings" zeroes most keys (Turn Speed 0, UI 0 %) [L, community report].
- 1.2's shipped ini [P]: `Upscaler=DLSS` and `Upscaler Level=Performance` (AMD: choose FSR), plus the new keys
  `Camera Tracking=Off` and `Drop Weapons=On` (§0.4). [L] Installed as a new mod, 1.2 starts with this shipped ini, so
  earlier menu choices must be set again (or copied over with the game closed).

### 3.11 Multiplayer build id

- [P] `0x107aadd0` reads the TTWVR.dll **file on disk** (GetModuleFileNameA → ReadFile in 64 KiB chunks) and hashes it
  with BCrypt SHA-1. The build id is the first 4 bytes. Log: `[mp] … build XXXXXXXX … only players on this same build can join`.
- Ids: original 1.1.9 = `E97EE8B9` (Windows). This package: Off (default) and Full use TTWVR.dll `312423a1` =
  `031E4E57`; Balanced `7e93fec7` = `85689AD1`; every `--diagnose` build differs again (the in-game test DLL
  `57b78788` = `C4575C8F`). 1.2: original `31625212` = `3E57903B` (computed); package Off/Full `a965327c` = `6DAA2967`
  (seen in the log: `[mp] multiplayer ready (… build 6DAA2967)`); Balanced `98f804e3` = `6C43405F` (computed).
- Consequence: Linux users cannot join Windows users today. Cross-play needs a byte-identical `TTWVR.dll`: R1 alone is
  enough for Off and Full (`ttwvr_rt_host.exe` is not part of the id); Balanced also needs R6 so the shader edit can go;
  `--diagnose` builds never match.
- [G, untested] Our-side alternative: the xNVSE plugin could apply ethanfel's three edits in memory instead of on disk,
  keeping `E97EE8B9`. Open: whether TTWVR evaluates `0x105c49bc`/`0x10769570` before our plugin's code can run.

### 3.12 Amethyst 2.6.4 packaging facts (for contributors)

- FNV routing sends loose files to `Data/`. Built-in game-folder rules cover only `nvse*.dll`, `nvse_loader.exe`,
  `nvse*.pdb`, `FNVpatch.exe`, a top-level `Data/` and `.fos` saves (`Games/Bethesda/fallout_nv.py:159-184`) [P].
- Per-file **Root** ticks (Mod Files tab) are profile state: `profile_state.json` → `root_mod_files` by mod name. They
  survive Replace and Rename and are lost on Remove. The whole-mod **"Enable Root Folder install"** writes
  `rootfolder=true` and deploys the *whole* mod into the game folder; `NVSE/` then lands in `<game>/NVSE`, where xNVSE
  never loads it [P]. An archive cannot set either flag. The current package needs neither.
- FOMOD: requiredInstallFiles, steps, all group types and conditionals are supported. The wizard opens as a tab
  `Install: <mod>`. Choices are saved per mod name and preselected next time. "Reinstall Mod" finds archives only in the
  download locations, so re-run "Install Mod" → Replace instead [P].
- An undocumented `vortex_override_instructions.json` (`setmodtype dinput`) can route files to the game folder. It is
  not used now [P simulated].
- Deploy adds Wine DLL overrides (`d3d9`, `dxgi`, `d3d11`) to `user.reg` for such DLLs found next to `FalloutNV.exe`, so no
  wineserver may run during a deploy. Amethyst also applies the 4GB patch on every deploy [P].
- Headless control: `amethyst-mod-manager-cli deploy FalloutNV default` / `restore FalloutNV`. JSON-RPC: `amethyst-mod-manager-cli
  headless --stdio` (`system.handshake`, `downloads.install.start` with `archive_path`, `if_exists:"replace"` and
  `fomod_selections`, `mods.move.start`, `mods.set_enabled.start`, `deploy.start`). Run it with the GUI closed, one
  changing job at a time.
- Amethyst launches `nvse_loader.exe` through the Steam-mapped Proton inside SteamLinuxRuntime_4 and passes Steam's
  launch options on as environment variables [P, Amethyst log].

## 4. Recommendations for the TTWVR developer (prioritized)

Ranked by benefit for Linux × low effort × zero Windows risk. Under Wine, `GetProcAddress(GetModuleHandleW(L"ntdll.dll"),
"wine_get_version") != NULL`. Use that check only where no capability check exists.

| # | Change | Removes on Linux | Effort | Windows |
|---|---|---|---|---|
| R1 | capability checks instead of ethanfel's 3 sites | the TTWVR.dll patch (per-release porting) | ~10 lines | unchanged |
| R2 | shareable-copy fallback for headset images | the layer, the registry write, most of our plugin | ~100–150 lines | unchanged (runs only on NULL handles) |
| R3 | RELAX automatically when there is no RR; keep test bits | the rt_host patch (levels Balanced/Full; Off also needs R6) | small (code exists in the 2026-11-28 host) | NVIDIA unchanged; Windows AMD/Intel likely fixed too |
| R4 | FSR first-frame grace + version choice | the dlss_host patch | small | unchanged (FSR 4 on Windows only on RDNA4, per general knowledge) |
| R5 | log lines for silent failures | days of memory reading | trivial | helps everyone |
| R6 | RT sun shadows: setting + non-RR fix | the 24-byte shader edit and the Off level's bit-27 patch; enables cross-play for Balanced | trivial (setting) to medium (SIGMA) | defaults unchanged |
| R7 | `d3dcompiler_47` from a 32-bit-only subfolder / precompiled | the compiler DLL + override | small | unchanged (Wine-gated or only on failure) |
| R8 | fences under Wine | the patched d3d11/dxgi | medium | Wine-gated |
| R9 | VRAM housekeeping | crashes after in-session changes | medium | same code paths, so it helps too |
| R10 | settings polish | confusion | small | helps everyone |
| R11 | (optional) tiny transparent quad first under Wine | the need for a fixed Proton | small | Wine-gated; SteamVR quad-first risk, test first |

**R1. Replace the three patch sites with capability checks** [sites P].
- (a) Renderer early-out (`0x105c499f..0x105c49bc`). Keep today's rule on Windows and disable it only under Wine:
  ```c
  HMODULE h = GetModuleHandleW(L"d3d9");
  bool dxvk = h && GetProcAddress(h, MAKEINTRESOURCEA(28257)); // 0x6e61
  bool wine = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != NULL;
  if (dxvk && !wine) skipBundledRenderer(); // Windows: identical to today
  else useBundledRenderer();                // Proton's d3d9 is always DXVK
  ```
  Proton's DXVK d3d9 (and any game-folder DXVK d3d9 left by older guide versions) exports ordinals 28257/28258, so
  without the Wine gate the check fires on every Proton. Optionally also skip when the loaded d3d9 already is TTWVR's
  own build (`GetProcAddress(h, "NVVR_DxvkNextTextureStorage")`). Test on Windows with a user-installed DXVK d3d9: it
  must still skip.
- (b) Vulkan lookup (`0x10769570`): `h = GetModuleHandleW(L"vulkan-1.dll"); if (!h) h = GetModuleHandleW(L"winevulkan.dll");`.
  DXVK's loader lists `winevulkan.dll` before `vulkan-1.dll` (`vulkan_loader.cpp:15-16`). No extra LoadLibrary is needed.
- (c) Direct-output capability (vfunc +0x60, today `mov al,1; ret`): report true only after both eyes' headset images
  were really exported (`0x108316f0` succeeded) and the helper opened them. Otherwise keep the full-size shared-output
  path (`0x105ff3a1`). Timing [G]: the capability is read when the shared outputs are created (`0x105ff2b6..0x105ff2d9`,
  size at `0x105ff3a1`), possibly before the first per-frame export has succeeded. So start with the full-size outputs,
  switch to direct output only after the helper has confirmed the import (shm write-back at `+0x61ff4`, helper log
  `the headset's pictures opened`), re-creating the outputs once, and switch back if the export later fails.
- Acceptance: the original DLL on Proton shows no `vulkan-1.dll is not loaded`, `[dlss host] ready: AMD FSR …`, and
  both eyes update. Windows: identical behaviour.

**R2. Built-in shareable-copy fallback for swapchain images** [method P: our layer and ethanfel's independent layer both
run FG in game; ethanfel's still reports split edges and high latency on WiVRn].
1. In the export (`0x108316f0`), when `GetSharedHandle` fails or returns NULL: for each runtime image `GetDesc()`, create
   a twin on the headset device (`backend+0x2c80`) with the same desc and `MiscFlags = D3D11_RESOURCE_MISC_SHARED` (0x2;
   not NTHANDLE, not KEYEDMUTEX). Keep 3 images (≥3, ≤4 needed).
   - Under DXVK, format 91 twins work with the helper's format-87 views.
   - On real D3D11 use `B8G8R8A8_TYPELESS` (90) [L]. The helper's views (`0x14000f4d4`/`0x14000f533`) would then also
     need a typed format, which is already 87.
   - Free and re-create the twins whenever the eye swapchain is re-created (`EnsureEyeSwapchain 0x108303f0`, new export
     generation).
2. Use the twins wherever TTWVR renders into or exports headset images (normal path, fill path vfunc +0x6c).
3. Right before each `xrReleaseSwapchainImage` (`0x1083f4a1` normal, `0x108404f6` fill), call
   `immediateCtx(backend+0x2c84)->CopyResource(runtime[k], twin[k])`. This comes after the existing `ctx4->Wait`. It
   must be on the binding device's immediate context, because wineopenxr flushes exactly that context on release.
4. Log once: `headset images not shareable (GetSharedHandle NULL): using N shareable copies (+X MB)`.
- Cost on the fallback path only: about 344 MiB at 4480x3360 and one full-image copy per eye per frame.
- Reference code: `xrlayer/ttwvr_xr_layer.cpp` (GPL-3.0; ask the repo owner if you need other terms).
- [G] A possibly smaller alternative: the fill gate (`0x10758ea0`) needs counts ≥3 and indices only because the helper
  writes into the exported images on normal frames. With direct output off, the helper writes a full-size shared output
  that TTWVR copies anyway, so the gate could take counts and indices from TTWVR's own swapchain vector when export
  fails. Needs your confirmation. Caveat: fill draws through a format-87 RTV (`0x1083fbe3`) into the acquired image; on
  the raw runtime images (SteamVR VkImages, format 91, MiscFlags 0) that needs a mutable-format VkImage, unverified.

**R3. RT: RELAX automatically without RR; keep test bits across helper restarts** [P need].
- Merge the 2026-11-28 AMD-RT host. The minimal change in the 1.1.9 host (the 1.2 host has the same code here): in the setup, `relax = bit30 || (ngxReady == 0 &&
  !rayRegen)` with `ngxReady = [host+0x10D0]` (today `relax = arg8 && !arg5` at `0x1400120D4..EA`). The shader
  constants need no change: no TTWVR shader reads bit 30 (all 187 DXIL blobs checked), so the cbuffer copy at
  `0x1400155DC` can stay; a setup-only change (forcing only arg8 at file `0x114D4` = VA `0x1400120D4`) was shown equivalent.
- In TTWVR.dll, re-send `0x11FAE3DC` right after the block memset (`0x10705AC3`), or read an ini key
  (`[RT] Denoiser=Auto|RR|RELAX`, or `TestBits=`). Today every helper (re)start loses them.
- Optional: in the upsampler, use `lsize = lit` when the helper reports no 2x light (today unconditional at
  `0x105C7E55`). Riskier: the block size also drives the depth lookups and the second-slot offset; prefer RELAX by default.

**R4. FSR helper start-up and version.**
- (a) Until the first finished frame after (re)creating an upscaler, use a longer limit (e.g. 15 s) instead of 3000 ms (`0x1083e53c`).
- (b) Add an ini/menu key `FSR Version=Auto|4|3`, passed through the command line (`0xd5d4c0` already carries a flag) or
  shm. In Auto, time the first ~30 FSR 4 dispatches and fall back to 3.1.5 through the existing version loop if they
  are clearly over budget. Log it.
- (c) When a version is refused, log FFX's own message instead of a bare code, e.g. the 5888x4416 refusal at 200 %.

**R5. Diagnostics** (one line each, printed once):
- export failure in `0x108316f0` (`GetSharedHandle hr=… handle=%p - Frame Gen needs shareable images`);
- the first failing FG start condition at `0x10758ea0`;
- `running under Wine %s` (`wine_get_version`);
- RT: `no Ray Reconstruction → RELAX` or `light delivered at 1x`;
- a hint on `xrCreateInstance` failure under Wine: `on Proton use PROTON_USE_WOW64=1`. Without WoW64 there is no 32-bit
  OpenXR, TTWVR falls back to OpenVR and the arms are twisted;
- ignored ini keys;
- the RT helper's own VRAM figure (`+0xAE4/0xAE8`): TTWVR's `ray tracing: … eyes lit … the helper holds %u MB` stats
  line (format string VA `0x10d604c0`, pushed at `0x105e30e2`) never appeared in our logs;
- NRD/FFX failure reasons (the SIGMA-prefixed texts are misleading for RELAX);
- the start and abort of `rt seq`;
- a periodic Frame Gen statistics line again (game vs generated frames per second): 1.2 removed `[fg] Frame Gen FILL`
  (§0.4), and with `bLogPerf` now 0 by default the `[perf]` lines seem to be gone as well.

**R6. RT sun shadows.**
- (a) Setting "RT sun shadows: Off / Soft / Full" [feasible, P].
  - Quick version: change the composite to `float v = lerp(1.0, saturate(l.a * Shd.x), Shd.y);` with
    `float4 Shd : register(c6);` (c6 is free). Full = (1,1), Soft = (3,1) (also brightens dimmed sun, §3.8.5).
  - Correct version: apply the gain to `vis` **inside MergeV, before sunDim**, so dusk and overcast stay correct.
  - Off: switch own-shadow off (today's bit 27) and keep Shd = (1,1), so v = saturate(sunDim) as today and the
    SunFull/SunTaa GPU time is saved. Do not implement Off as Shd.y = 0: that forces v = 1 and drops the sun dimming.
    Apply Off at RT start, or free the old per-eye pictures on rebuild.
  - This also removes our 24-byte edit and the Off level's rt_host patch, and restores cross-play for Balanced (§3.11).
- (b) Real fix for the non-RR path [L]. Build SIGMA_SHADOW outside the NGX gate and feed it from the **Light pass's own
  sun ray at lit size**. That is your existing bit-29 design: the Light pass already writes SIGMA-IN with 65504 = miss.
  - Switch that ray from ACCEPT_FIRST_HIT (alloc 516 / flags 4) to closest-hit (NRD requires it).
  - Give SIGMA its own OUT slot (RELAX uses E+0x20) and set MergeV flag 4 in the RELAX branch (`0x140018f65..f84`).
  - This bypasses SunFull entirely and can reuse RELAX's lit-size guides.
  - Estimated SIGMA cost at lit size: about 0.01–0.05 ms and 1–2 MB per eye (scaled from NRD's 0.40 ms / 56 MB at 1440p).
  - Feeding SIGMA with SunFull's output instead would only smooth the bias (§3.8.5).
- (c) Diagnose SunFull's false hits: look at `l.a` in open sun on your NVIDIA card (the default RR mode uses the same
  SunFull/SunTaa). If it is ≈ 1 there, the bias is AMD/RADV-specific and needs AMD testers. Also check: origin offset
  versus pixel footprint, the fake-normal fallback at depth edges, the 4-position jitter (`(2j+1)%4`), and SunTaa's
  min/max clamp versus a variance clip.
- (d) Smaller items: check that the RT third-person body pose matches the drawn VR body (mask 8 casts sun shadows on
  the ground); review which objects get flag 0x80; apply the near-plane rejection before "texture id 0 → solid"; recycle
  texture ids or raise the cap above 0xF00.

**R7. Shader compiler.** Keep today's bare-name `LoadLibraryA("d3dcompiler_47.dll")` on Windows. At the 10 load sites,
under Wine (`wine_get_version`) or when the bare-name load fails, first try
`LoadLibraryExW(<TTWVR.dll folder>\TTWVR\x86\d3dcompiler_47.dll, NULL, LOAD_WITH_ALTERED_SEARCH_PATH)`, then the bare
name. Ship Microsoft's 32-bit redistributable there (check the redistribution terms). Never put the 32-bit DLL directly
in `TTWVR\`: the 64-bit helpers there load `d3dcompiler_47.dll`/`dxgi.dll` by name and search their own folder first
(§3.7; this package uses `TTWVR\linux\` for that reason). A full-path native load works under Wine (prefer-native
builtin, §3.7). Longer term: precompile the static HLSL sources with fxc (29 raw `main(` hits in `.rdata`,
including variants; profiles cs_5_0, ps_2_0/2_b/3_0/5_0, vs_3_0/5_0).

**R8. Cross-process fences under Wine.**
- Preferred: an upstream **Wine** bug report on the WoW64 32→64-bit shared D3D11/D3D12 fence import (ethanfel's
  `tests/shared_fence_probe.cpp` reproduces it without TTWVR).
- Author-side, Wine-only: from the existing `dxvk32` tree (`ttwvr_dxvk_d3d9.dll` already exports `NVVR_*`), build
  d3d11/dxgi with the OPAQUE_WIN32 fence change and the mapped-pool change. Give them unique names
  (`ttwvr_dxvk_d3d11.dll` importing `ttwvr_dxvk_dxgi.dll`) and take `D3D11CreateDevice` for the headset device from
  them by full path, only under Wine. That removes our d3d11/dxgi and their WINEDLLOVERRIDES. Two DXVK builds in one
  process must not clash by module name, so this needs a test.
- Creating the fences in the 64-bit helper probably hits the same cross-bitness import [G].

**R9. VRAM housekeeping.**
- Apply resolution-slider changes only after about 1 s of stillness (today: one helper rebuild per step).
- On RT OFF, stop the helper and free the 1.07 GiB of shared pictures, with a supported restart through `0x10705780`
  (today only the failure stop `0x105d5c70` exists). At least tell the user "RT stays loaded until restart".
- Keep the FG pictures allocated across FG toggles.
- Optional: size the RT pictures by the real lit size rather than 736x552; size the BLAS room by use or make it growable.

**R10. Settings polish.**
- Fix "Default Settings" zeroing most keys.
- Note in the log or docs that OneFrame is built in and `[Stereo]` is ignored.
- ~~Fix the version banner (1.1.9 prints 1.1.8).~~ Done in 1.2 (`TTWVR 1.2 loading`).
- Consider keeping user settings under `My Games` rather than in the mod folder, which is friendlier to mod managers [G].
- Check that the layer count stays ≤ `maxLayerCount` (§3.3).
- Optionally start the RT helper only after world load, even with `Ray Tracing=On`.

**R11 (low priority). The stock-Proton layer-array bug from TTWVR's side.** Upstream fixed it (§3.3), and stable Proton
needs a backport. If you want TTWVR to run on buggy builds anyway, submitting a tiny fully transparent quad first
under Wine avoids it. But a Khronos forum post says "a quad layer as the first one is broken" on SteamVR, and SteamVR
reportedly draws quads above projections regardless of order [L]. Test before relying on it.

## 5. How to reproduce, debug and test

### 5.1 Logs and the lines that matter

| Log | Where | Lines |
|---|---|---|
| `TTWVR.log` (previous run: `TTWVR-prev.log`) | `<logs>` | `TTWVR 1.2 loading (xNVSE …), build XXXXXXXX` (1.1.9 printed `TTWVR 1.1.8 loading`); `VR backend: OpenXR`; `OpenXR: runtime 'SteamVR/OpenXR' 2.19.6`; `Settings: built in + the VR menu's choices …`; `[dlss host] ready: AMD FSR 3.1.5 2944x2208 -> 4480x3360 …` (not in the 1.2 test log, which shows `[dlss host] FSR: version '3.1.5' for eye N: made (0)` and `[eyeres] resolution 150%: … by FSR (Quality mode)`); `[dlss host] the headset's pictures opened (generation N: 3 + 3)`; FG start: `[fg] the headset's Direct3D 11 device is used from two threads now (Frame Gen fill) …`; **1.1.9 only** (removed in 1.2, §0.4): `[fg] Frame Gen FILL, the last 53.1 s: 1077 game frames + 3537 generated = 20.3 + 66.6 a second …`; `[dlss host] [perf] frame gen: … GPU 1.43 ms avg` (1.2: probably off with `bLogPerf` 0); `[rt] the ray tracing helper is ready`; `[rt] the helper's test bits: …`; `RELAX (NRD 4.18.0) made for eye 0/1`; `[eyeres] resolution 150% …`; `[hang] the game's main loop has not turned for 8.3 s` (writes `TTWVR-hang-*.dmp`); `The game is exiting: asked to by the player` |
| failure signatures | `TTWVR.log` | `vulkan-1.dll is not loaded` (unpatched DLL or mod not above TTWVR); `the helper has finished nothing for 3 s` (FSR 4 first dispatch); `the helper exited while starting` (fence / d3d11 problem [L]); `OpenXR: xrEndFrame failed: …` (layer-array bug); `[fg] a generated picture's views could not be made` (wrong twin format); `the composite shader did not compile`; `the scene's ray structure room is full` |
| `TTWVR-xrlayer.log` | `<logs>` | `xrNegotiateLoaderApiLayerInterface(layer …)`; `xrCreateSwapchain -> 0, swapchain … 4480x3360 fmt 91 usage 0x21 … wrap=1`; `N shareable images in place of the runtime's`; `stats: swapchain … 4480x3360 … releases=X copies=X` (every 10 s, cumulative per swapchain; the difference of two lines on an eye swapchain ÷ the interval = game + generated frames per second for that eye; the FG measure on 1.2); `NOT substituted (runtime images stay)`; `listed twice` |
| `TTWVR-linux.log` | `<logs>` | `preload: loaded …\TTWVR\linux\dxgi.dll`; `query: loaded …\d3d11.dll` and `…\d3dcompiler_47.dll`; `… was already loaded from … - NOT the mod's copy`; `layer manifest: …`; `layer: registered (value 0)` / `layer: already registered` / `layer: other entry …: removed` |
| xNVSE | `<game>/nvse.log`, `nvse_steam_loader.log` | `checking plugin …`, `… loaded correctly`; `Preloading …` |
| SteamVR | `~/.local/share/Steam/logs/` | `xrclient_FalloutNV.txt` (`CreateSwapchain format: 50`); `vrserver.txt`; `vrcompositor*.txt` (`openxr_quadlayer_N`); `vrlink_aftm_YYYY-MM-DD-HH-MM-SS.csv` = one row per presented frame (Present ID, App Submit, compositor/encode/send times, Problem Flags) – count rows per second for the headset frame rate (on 1.2 the main frame-rate source, since the FILL line is gone) |

Quick checks while the game runs:
- `grep -iE 'dxgi|d3d11|d3dcompiler_47' /proc/$(pgrep -f FalloutNV.exe | head -1)/maps` shows which DLL copies are loaded.
- VRAM: `/sys/class/drm/card*/device/mem_info_{vram,gtt}_used`.

### 5.2 Runtime commands

Write `rt …` lines atomically into `<logs>/NVVR-cmd.txt` (§3.8.3), after `[rt] the ray tracing helper is ready`.
Re-send after every helper start. Examples: `rt debug 1073741824` (RELAX), `rt debug 1207959552` (RELAX, no sun shadow),
`rt alt 0`, `rt seq <tag> …`. Avoid changing bits 27/29/30 mid-session (eye rebuild, VRAM).

### 5.3 Tools (private working tree, not in this repo; described so they can be rebuilt)

- **fgwatch.exe**: reads the FG globals of §3.4 from the running `FalloutNV.exe` with ReadProcessMemory (no injection).
  It finds the TTWVR.dll base, checks the TimeDateStamp `6b0b6d02`, polls every 250 ms and logs changes. Start it with
  `proton runinprefix`, which joins the running game's wineserver (no prefix setup), using the same Proton. Its
  addresses are hard-coded for 1.1.9; it is not ported to 1.2 yet (1.2 addresses in §0.4, partly [L]).
- **vram_watch.sh**: logs VRAM/GTT once per second. **rt_relax_sender.py**: tails TTWVR.log and writes `rt debug <bits>`
  after each "helper is ready". The package no longer needs it.
- **Layer e2e test**: a harness that imitates TTWVR's loader, the real Khronos 1.1.49 loader linked statically, and a mock
  runtime with non-shareable textures like wineopenxr. Scenarios: implicit HKLM 32-bit (loads); HKLM 64-bit view and
  HKCU (not loaded); `XR_API_LAYER_PATH` (ignored, "elevated context"); bare `library_path` (−32); missing manifest;
  layer listed twice (guard).
- **Plugin tests**: `plugtest.exe` loaded the predecessor plugin like xNVSE (Query, editor Query, Load). The 2026-12-01
  run of `00_TTWVR_Linux.dll` emulated the steam-loader preload, a CrashLogger-like early dxgi importer, TTWVR-like
  ALTERED imports and by-name loads (§3.7), all in a scratch prefix.
- **Probes**: `fsrprobe` (FSR versions at 2944x2208→4480x3360 per eye), `fenceprobe` (D3D12 SHARED fence → D3D11
  OpenSharedFence), a cross-process fence run (32-bit parent with our d3d11, 64-bit child), and `kmtprobe` (format
  91/87 twins across processes: `RESULT: OK`).
- **wineopenxr converter detector**: a small Linux program that loads the real `x86_64-unix/wineopenxr.so` (stub
  ntdll/loader), calls `convert_XrCompositionLayerBaseHeader_pointer_array_win32_to_host` with TTWVR-like arrays and
  checks every layer. Results: stock FAIL, CachyOS PASS, dummy-quad-first PASS everywhere. A cheaper alternative is to
  scan for the byte signature `c7 45 cc 30 00 00 00 83 f8 23` (present in buggy builds; compiler-dependent).
- **RE helpers** (Python PE parsing): string→VA→references, callers of a VA (follows one thunk level), imm32 search,
  RTTI vtables, objdump listings. For helper DXIL use `dxc -dumpbin`/`llvm-dis`, not d3dcompiler (187 DXIL containers in rt_host).

### 5.4 Testing in a scratch prefix with Proton's wine

- Never point `WINEPREFIX` or `STEAM_COMPAT_DATA_PATH` at `compatdata/22380` for anything that starts its own
  wineserver. The only exception is `proton runinprefix` for a read-only tool while the game runs, with the same Proton
  (§5.3, §5.6). For tests use
  `STEAM_COMPAT_DATA_PATH=<scratch> STEAM_COMPAT_CLIENT_INSTALL_PATH=~/.local/share/Steam PROTON_USE_WOW64=1 <proton>/proton run …`,
  or the files under `<proton>/files/bin` with `WINEPREFIX=<scratch>`.
- A scratch prefix lacks Proton's `libvkd3d-*.dll`, so Wine's builtin `d3dcompiler_47` cannot load there. Results that
  involve the builtin compiler do not carry over to the game prefix.
- The mock-runtime tests never load wineopenxr. A full-stack test without the headset would need a 32-bit D3D11 OpenXR
  client against SteamVR's null driver or Monado [G].

### 5.5 Simulating Amethyst

Amethyst is Python (`/usr/lib/python3.*/site-packages/amethyst-mod-manager/`). Import its FOMOD parser/installer
(`Utils/fomod/parser.py`, `installer.py`) and the routing code with `HOME`/`XDG_*` redirected to a scratch folder. That
shows exactly which files a FOMOD option stages and where they route, without touching the real profile. The Rust core
(`amethyst_filegraph.abi3.so`) and a real deploy are not exercised.

### 5.6 Gotchas (do not repeat)

- **Restart SteamVR before blaming a build.** After ~2.5 h of uptime (SteamVR 2.19.6, Steam Frame) every run was slow: the
  FSR helper's GPU time rose from 6–14 ms to 25–36 ms, Frame Gen made ~21 instead of ~66 frames/s, SteamVR's
  "Compositor Time" GPU doubled (3.4–5.9 ms vs ~1–2 ms) and `vrcompositor.txt` filled with "WaitForAcquire timed out".
  Bisecting our files (verbose flag, preload plugin) changed nothing; a full SteamVR restart fixed it with the unchanged
  package. Compare `Compositor Time` in `vrcompositor.txt` between sessions before suspecting TTWVR or the mod.
- **Never run Wine/Proton outside Steam's container against the game prefix.** `wine reg add` from outside rewrote font
  paths (16 → 4888 `share\fonts` entries) and USB device keys in `system.reg`. Edit `system.reg`/`user.reg` only with
  the game closed, no wineserver running, and a backup.
- `proton runinprefix` joins the running wineserver. Use it only for read-only tools while the game runs, with the same Proton.
- TTWVR's VR menu rewrites `TTWVR.ini`. Edit it only with the game closed.
- Change the resolution only before launch (§3.9). Do not toggle FG repeatedly or change RT bits 27/29/30 mid-session.
- Proton drops `XR_*` env vars (use `WINEXR_`). The loader ignores `XR_API_LAYER_PATH`. A layer listed twice hangs older
  layer builds.
- Keyed mutexes on the twins: DXVK throws on SHARED|KEYEDMUTEX, and the helper never calls AcquireSync.
- CPU pinning of the game process corrupted savegames on this machine. Do not suggest it.
- TTWVR.dll is relocated at runtime: rebase every address before ReadProcessMemory.

### 5.7 Testing the fixes on Windows [G, suggestions]

The developer can exercise most R fixes on Windows before Linux testers try them:
- **R1**: Windows behaviour and the build id must stay unchanged (a user-installed DXVK d3d9 must still skip the bundled
  renderer). Linux acceptance: the lines listed under R1.
- **R2**: a debug switch (e.g. `[Debug] ForceSharedCopies=1`) that treats `GetSharedHandle` as NULL, so the twin
  (TYPELESS 90) + CopyResource-before-release path runs on Windows. Expect the new log line and Frame Gen running (1.1.9:
  `[fg] Frame Gen FILL`; 1.2: the fill-start line `… used from two threads now (Frame Gen fill)`).
- **R3/R6**: a switch that skips NGX init (`[host+0x10D0]` = 0) on an NVIDIA card, to run the no-RR/RELAX path; then
  `rt seq` and look at `L.a` in open sun.
- **R4**: a switch that delays the first FSR dispatch by 5 s; the new grace period must keep FSR and FG on.
- Then one Linux run with the original TTWVR files plus only d3d11/dxgi/compiler; collect `TTWVR.log`,
  `TTWVR-xrlayer.log` and `TTWVR-linux.log`.

## 6. Proton choice

### 6.1 Why the custom build was needed

- The only wineopenxr difference that matters is the layer-array fix (§3.3) [L: PE `.text` identical (P); the other
  unix-side differences look like codegen, not audited]. The MiscFlags-0 images (§3.1) are the same on every build, so
  our layer (or R2) is needed everywhere.
- 32-bit OpenXR (an i386 PE `wineopenxr.dll` plus WoW64 thunks) exists in Experimental from 20260924 (commit `6e6dc01f7434`)
  and in stable 11.0-3 (backport), and only in WoW64 mode (`PROTON_USE_WOW64=1`; auto-WoW64 only for a short app-id list).
  SteamVR itself does ship a 32-bit runtime (`steamxr_linux32.json` → `bin/vrclient.so`).
- CachyOS-only extras: protonfixes (its `gamefixes-steam/22380.py` swaps `FalloutNVLauncher.exe` for `nvse_loader.exe`
  on Steam's Play button) and the `PROTON_*_UPGRADE` / `PROTON_USE_OPTISCALER` variables. FSR 4 provisioning
  (`amdxcffx64.dll`) is **not** CachyOS-only.

### 6.2 Switching to Proton Experimental (≥ 20261123b) or GE-Proton (11-13+)

**In-game result 2026-12-01 [P]:** Proton Experimental `experimental-11.0-20261123b` with this package ran in three short
sessions on the existing prefix (first migrated from the custom build; Proton logged no error): VR backend OpenXR, FSR 3.1.5,
RELAX on both eyes, the layer's shareable images for every swapchain, Frame Gen 53–66 generated + 23–35 game frames/s, frame end
2.6–3.0 ms, VRAM peak ~15 GB. The README now recommends it (custom build as fallback). Not compared side by side for image
quality (the user once felt it slightly grainier; no evidence in the logs). Those sessions ran TTWVR 1.1.9; the first 1.2
run (§0.4) also used Proton Experimental.

Fixes the OpenXR bug [P for Experimental's binary and in game, see below; L for GE]. What was re-checked (and should be for GE):
- **Frame Gen through the twins.** The i386 PE `wineopenxr.dll` differs per build (CachyOS `feb6e552…`, Experimental
  20261123b `3b6fda68…`, 11.0-3 `a5d85e3f…`, Proton-TF2VR `15fc40aa…`), so re-check `3 shareable images`, the export counts ≥3 and Frame Gen (1.1.9: `[fg] Frame Gen FILL`; 1.2: the fill-start line and the layer's release rate, §5.1).
- **Cross-process D3DKMT textures and fences.** Valve's and CachyOS's win32u differ.
- **The 64-bit helpers on another DXVK/vkd3d-proton.** CachyOS has v3.1.1-97 / 5656; Experimental 20261123b has
  v3.1.1-240 / 5776. Re-check FSR 3.1.5 within the 3 s guard and RT RELAX.
- **Launching.** Without protonfixes, start through Amethyst → `nvse_loader.exe`, not Steam's Play button. Check that
  Amethyst finds Experimental in a secondary Steam library.
- **The prefix.** Its version file says `CachyOS-11.0-100`. Experimental's `upgrade_pfx` raises and catches `Prefix has
  an invalid version?!`, which is probably harmless. Back up `compatdata/22380` first.
- Keep the dlss_host FSR-4 skip. Experimental auto-updates; GE builds can be pinned and hash-checked.
- Stable "Proton 11.0" (11.0-3) is still buggy. Users must pick Experimental or GE explicitly.

### 6.3 Launch options (README step 4, 12 variables)

| Variable | Status |
|---|---|
| `PROTON_USE_WOW64=1` | **required**: there is no 32-bit OpenXR otherwise; TTWVR falls back to OpenVR (twisted arms) |
| `WINEDLLOVERRIDES="d3d9,d3d11,dxgi,d3dcompiler_47=n,b"` | probably unnecessary with the preload plugin (Proton's defaults sufficed in the scratch test); kept: the 2026-12-01 in-game test still used it; a run without it is untested |
| `DXVK_CONFIG="d3d11.disableDirectImageMapping = True"` | from ethanfel's setup, with no measured benefit; TTWVR edits `DXVK_CONFIG` itself (`%s%sdxvk.enableMemoryDefrag = False`). Probably removable, untested |
| `PROTON_ENABLE_NVAPI=1`, `PROTON_HIDE_NVIDIA_GPU=0` | NVIDIA only (DLSS/RR); harmless on AMD |
| `DISABLE_TTWVR_NEURAL_RENDERING=1` | read by no TTWVR binary; only the kill switch of an archived ethanfel layer; removable |
| `PROTON_FSR4_UPGRADE=0`, `PROTON_DLSS_UPGRADE=0`, `PROTON_FFX3_UPGRADE=0`, `PROTON_FFX4_UPGRADE=0`, `PROTON_XESS_UPGRADE=0`, `PROTON_USE_OPTISCALER=0` | CachyOS script only (keeps Proton from swapping the helpers' upscaler DLLs); ignored by Valve Proton |

### 6.4 Our-side workaround for buggy stock Proton (designed, **not implemented**)

- Design: in `ttwvr_xr_layer`, hook `xrEndFrame`. If `layers[0]` is a projection and a later layer is not, prepend one
  invisible quad: its own 64x64 swapchain released once, alpha 0, BLEND_TEXTURE_SOURCE_ALPHA, VIEW space, z = +10 m,
  0.01 m. Stock wineopenxr then sizes every slot as a quad (0x70), which fits both layer types TTWVR uses.
- Evidence: the real stock converter passes with it, and a mock test under Wine passes 18/18. It was built as a sketch only.
- Risks:
  - SteamVR draws quads above projections, and a Khronos forum post says a quad as the first layer is broken there.
  - TTWVR can submit up to 17 layers against a likely `maxLayerCount` of 16. For those frames, moving the first quad to
    index 0 is a better fallback than passing through.
  - The manifest kill switch would also disable this fix.
  - Auto mode should not change the working CachyOS setup by default.
- Test in the headset on the current build first (A/B with an env switch).

## 7. Open questions / not yet verified

- Done on 2026-12-01 (§0.5): FOMOD install in Amethyst and level switches via Replace, `00_TTWVR_Linux.dll`
  preload/query and layer registration, the package's layer DLL, `f23403e7` (Off, VRAM peak ~14.5 GB) and DXVK
  `6d1fa393`, all in one in-game run. Balanced/Full (`785e9203`) ran only for the screenshots.
- Still open: a measured run of Balanced/Full as file patches; "Balanced" at night, dusk or overcast (sunDim < 1); a
  `/proc/<pid>/maps` check of the loaded DLL copies; a build from a fresh `git clone`.
- **TTWVR 1.2** (§0.4). Done: one run with level Off, RT off (plugin, OpenXR, FSR 3.1.5, Frame Gen fill, layer), and a
  second short run with RT on for about 100 s (RELAX made for both eyes, no visual report). Open:
  - Ray Tracing on 1.2: light size and position, VRAM (RELAX itself started on both eyes in the second run). The levels
    Balanced and Full (and the 1.2 builds `98f804e3`, `9041c70c`) have never run.
  - The new `AirBtw` god-ray de-ghosting with the level **Off** (bit 27 changes the `second` slot it reads): look into
    the sun past objects and compare Off, Balanced and Full. Which game condition picks the 4 enabled shader variants is
    unknown.
  - The 1.2 "black borders on certain hardware" RT fix: where it is and whether it touches the light size or crop.
  - Which log lines `bLogPerf` = 0 hides; a Frame Gen rate from `vrlink_aftm_*.csv` on 1.2 to compare with 1.1.9's
    61–68 generated frames/s.
  - The extra 12th quad against SteamVR's `maxLayerCount`; fgwatch ported to the 1.2 addresses (the [L] ones need a
    live check). Multiplayer on 1.2 is untested; cross-play with Windows 1.2 is impossible while the DLL differs
    (`6DAA2967` vs `3E57903B`, §3.11).
- Proton Experimental / GE-Proton with TTWVR (§6.2). The installed Experimental 20261123b is fixed in the binary
  (§3.3); re-check each later Experimental or GE build with the byte signature or the converter detector (§5.3).
- Do NVIDIA/RR users see the blotches (same SunFull/SunTaa)? What causes SunFull's open-sun bias? A `rt seq` L.a
  histogram in the user's own 1.1.9 scenes has not been taken. Tests not yet done in game: Full Body off, `rt alt 0`,
  bit 12, sun cone 1e-4 (file `0x7225AF` `07 5F 98 3B` → `17 B7 D1 38`), and whether a blotch is world-fixed and
  identical in both eyes (check first that `rt stereo` is in a "traced for itself" mode; other modes reuse the left
  eye's light).
- Does Proton's current DXVK still crash the helper's fence import? Does Wine 11's builtin `d3dcompiler_47` still crash
  on save load? Can `WINEDLLOVERRIDES`, `DXVK_CONFIG` and `DISABLE_TTWVR_NEURAL_RENDERING` go?
- The cause of the +3.39 GiB resolution ratchet. RADV BLAS sizes. Do the 4x "room is full" drops matter visually?
- FSR 4 at lower resolution on this card; FG quality (sharpness: generated frames are render-size; fast head turns;
  per-eye artefacts with OneFrame; input lag). Long sessions (> 30 min). Menu fonts reported odd (cause unknown).
- SteamVR's real `maxLayerCount`; which TTWVR quads (512x384, 420x347, 64x64) map to hud, scope and menu.
- Bits 18 and 28 meanings, and the visible effect of bits 21 and 23; `rt stereo` with RELAX; what a measuring view shows
  in the headset.
- Not Linux-specific, noted in passing: with Experimental Gore on, a stale shape pointer gets a virtual call (slot +0x0C)
  in the blood-spray code (TTWVR.dll VA `0x10438BA0` → `0x1043F690` (`__try`) → `0x100727E0`), and the `__try` cannot
  catch it. Workaround: Gore Off.

## 8. Map of this public repo

GitHub: Mutex01/TTWVR-Steam-VR-and-Frame-Linux.

| Path | What |
|---|---|
| `build_mod.py` | The single builder, for TTWVR **1.2** (1.1.9: commit `512eb89`). Finds the user's original files (default: Amethyst mods `TTWVR 1.2`, `TTWVR`) and checks all three originals against `VERSIONS`. Applies the patches of §2 itself: ethanfel's three TTWVR.dll edits are re-implemented in `patch_ttwvr_dll` with per-version offsets (the 1.1.9 result was byte-identical to his `312423a1`), plus `patch_rt_shadow`, `patch_dlss_host`, `patch_rt_host`; every result is sha-checked. Fetches ethanfel/ttwvr-linux @ `07e9ec2` into `reference/` (unmodified) only for `setup_linux.prepare` (builds DXVK, fetches `d3dcompiler_47`). Compiles the layer and the plugin with `i686-w64-mingw32-g++` (needs OpenXR headers), writes the FOMOD and zips everything. Options: `[mod folder] [--rt-relax auto\|on\|off] [--diagnose]` |
| `xrlayer/ttwvr_xr_layer.cpp` | the OpenXR API layer (§3.1) |
| `xrlayer/XR_APILAYER_TTWVR_shared_swapchain.json` | its manifest (`library_path ".\\ttwvr_xr_layer.dll"`, `disable_environment DISABLE_TTWVR_SHARED_SWAPCHAIN`) |
| `xrlayer/ttwvr_linux_plugin.cpp` | the xNVSE plugin `00_TTWVR_Linux.dll` (§3.7, §3.2) |
| `xrlayer/register_layer.py` | fallback/remover: edits `system.reg` directly (backup; refuses while a wineserver runs); `remove` deletes every path spelling |
| `README.md` | the user guide (draft: FOMOD install, nothing in the game folder; written for 1.2, notes for 1.1.9) |
| `images/` | in-game screenshots of the three sun-shadow levels: `shadows-off.jpg` and `shadows-{balanced,full}-installer.jpg` are copied into the FOMOD; `shadows-{off,balanced,full}.jpg` and the two `*-blotches.jpg` are shown in the README, with `amethyst-installer.png` and `amethyst-mod-order.png` (Amethyst screenshots) |
| `tools/performance.sh` | CPU boost/governor switch (not pinning) |
| `out/` (not committed) | `out/TTWVR <version> Linux.zip` (e.g. `TTWVR 1.2 Linux.zip`) and the same content as a folder, plus `out/dependencies/` (DXVK build, compiler). Patched binaries are never committed (`.gitignore`: `*.dll`, `*.exe`, `out/`, `reference/`) |
| `LLM_readme.md` | this file |

Rules for contributors' assistants: keep every patch length-preserving and sha-pinned; never ship `TTWVR.ini`, game
binaries or Microsoft DLLs in git; label guesses; and test in a scratch prefix before touching the game prefix.
