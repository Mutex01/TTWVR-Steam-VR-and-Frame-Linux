# TTWVR on Linux with SteamVR and the Steam Frame

Play **Tale of Two Wastelands VR** (TTWVR) **1.2** on Linux with a **Steam Frame** through **SteamVR**,
with **FSR**, **Frame Gen** and **Ray Tracing**, using the **Amethyst** mod manager. A script builds
the Linux mod from your own TTWVR files (based on [ethanfel/ttwvr-linux](https://github.com/ethanfel/ttwvr-linux)).

## TL;DR

Install TTW and TTWVR 1.2 in Amethyst (mod name **TTWVR 1.2**), set Fallout: New Vegas to
**Proton Experimental** and paste the launch options. Run `python3 build_mod.py` from this repo, install
`out/TTWVR 1.2 Linux.zip` with Amethyst's **Install Mod** (pick sun shadows **Off**), keep it above
TTWVR 1.2 and **Deploy**. In the VR menu: FSR (1.2 ships with DLSS), Quality, Frame Gen on. Do not change
resolution or graphics settings while playing, and restart SteamVR when it gets slow.

Tested on one system: Threadripper 2950X (old workstation CPU), RX 7800 XT (upper mid-range GPU,
Mesa/RADV), Steam Frame, Amethyst 2.6.4, xNVSE 6.4.9. There, **150 % resolution, FSR Quality and
Frame Gen** run perfectly.

## 1. TTW without VR

1. Install **Fallout 3** and **Fallout: New Vegas** with **all DLCs** in Steam; start each once.
2. In Amethyst (**Wizard → Setup and Installers**) install, in this order: **xNVSE**,
   **4GB patcher**, **Tale of Two Wastelands 3.4** with its requirements. Never turn on
   **"Enable Root Folder install"** (right-click on a mod): it deploys the whole mod into the game
   folder instead of `Data`, and the game no longer finds it.
3. Tab **Plugins**: **Sort Plugins** → **Sync** → **Deploy**. The list must show `FalloutNV.esm`,
   `Fallout3.esm`, the DLCs and the TTW plugins. If it stays empty, create the missing file (use
   your profile name instead of `default`), then **Refresh Plugins** → **Sort Plugins** → **Sync** → **Deploy**:
   ```bash
   touch ~/Games/Amethyst/Fallout\ New\ Vegas/profiles/default/plugins.txt
   ```
4. Test: Amethyst → **`nvse_loader.exe`** → **Run**. The TTW main menu must appear.

## 2. Proton

1. Steam → Library → **Tools** → install **Proton Experimental** – the update from 23 Nov 2026 or
   newer (`experimental-11.0-20261123b`). Older ones and the stable **Proton 11.0** break the
   headset picture in game (the main menu still works).
2. Fallout: New Vegas → Properties → Compatibility → **Proton Experimental**.

If Proton Experimental gives you trouble, the custom build `proton-cachyos-wineopenxr-fix` also works
(Discord link in the reference project's
[requirements](https://github.com/ethanfel/ttwvr-linux/blob/07e9ec271b6d10aa4be0880db0e83bb8cd57f973/docs/requirements.md#proton);
extract it completely into `~/.local/share/Steam/compatibilitytools.d/`, restart Steam, select it as above).

## 3. SteamVR

1. **SteamVR 2.19.5** or newer (tested: branch **beta**, Steam → SteamVR → Properties → Betas).
2. SteamVR settings → **Video**: render resolution **Custom 100 %** for Fallout: New Vegas (or for
   all apps if it is not listed) and **90 Hz**.

## 4. Launch options

Fallout: New Vegas → Properties → General → **Launch options** (Amethyst passes them on):

```
PROTON_USE_WOW64=1 PROTON_ENABLE_NVAPI=1 PROTON_HIDE_NVIDIA_GPU=0 DXVK_CONFIG="d3d11.disableDirectImageMapping = True" WINEDLLOVERRIDES="d3d9,d3d11,dxgi,d3dcompiler_47=n,b" DISABLE_TTWVR_NEURAL_RENDERING=1 PROTON_FSR4_UPGRADE=0 PROTON_DLSS_UPGRADE=0 PROTON_FFX3_UPGRADE=0 PROTON_FFX4_UPGRADE=0 PROTON_XESS_UPGRADE=0 PROTON_USE_OPTISCALER=0
```

**Optional – start with Steam's Play button:** add this to the end of the launch options. Steam then
starts `nvse_loader.exe` instead of the launcher; Amethyst is only needed for **Deploy** (deployed
mods stay in place). Starting from Amethyst keeps working.

```
bash -c 'exec "${@/FalloutNVLauncher.exe/nvse_loader.exe}"' -- %command%
```

## 5. TTWVR

1. Get the complete **TTWVR 1.2** archive from the author's Discord
   ([invite](https://discord.com/invite/ttwvr)) and install it in Amethyst with all its requirements.
   Name the mod **TTWVR 1.2** and do not replace any of its files. Amethyst keeps it in
   `~/Games/Amethyst/Fallout New Vegas/mods/TTWVR 1.2/` – step 6 reads the original files from there.
   Still on TTWVR 1.1.9? Use the [1.1.9 version of this guide](https://github.com/Mutex01/TTWVR-Steam-VR-and-Frame-Linux/tree/512eb89)
   (`git checkout 512eb89`).
2. **Sort Plugins** → **Sync** → **Deploy**.
3. Start SteamVR, connect the headset, then Amethyst → **`nvse_loader.exe`** → **Run** (or Steam's
   **Play** with the optional launch option from step 4). `TTWVR.log` (see [Logs](#logs)) must contain
   `VR backend: OpenXR`.

## 6. Linux patch: FSR, Frame Gen, Ray Tracing

### 6.1 Build

Install the build tools once (Arch), clone this repo anywhere (for example into your home folder)
and run the script inside it:

```bash
sudo pacman -S --needed git python meson ninja glslang mingw-w64-gcc openxr
git clone https://github.com/Mutex01/TTWVR-Steam-VR-and-Frame-Linux.git
cd TTWVR-Steam-VR-and-Frame-Linux
python3 build_mod.py
```

The script only reads your original TTWVR files from Amethyst's mod folder
`~/Games/Amethyst/Fallout New Vegas/mods/TTWVR 1.2/` (step 5) and changes nothing there. If your TTWVR mod is somewhere else, pass the folder that contains `NVSE/Plugins/TTWVR.dll`:
`python3 build_mod.py "/path/to/TTWVR 1.2"`. It stops unless it finds the original 1.2 files.
Result: **`out/TTWVR 1.2 Linux.zip`** inside this repo folder.

### 6.2 Install (game closed)

1. Amethyst → **Install Mod** → `out/TTWVR 1.2 Linux.zip`. A tab **Install: TTWVR 1.2 Linux**
   opens: choose the **sun shadows** (table below; *Off* is recommended) and finish.
   If Amethyst says the mod already exists: **Replace**.
2. The mod lands at the top: keep it **above** "TTWVR 1.2". Disable older Linux/FSR patch mods
   (coming from 1.1.9: disable "TTWVR 1.1.9 Linux" and "TTWVR 1.1.9").
3. **Deploy.**

![Amethyst's installer tab: pick the sun shadows, the picture and text explain each level](images/amethyst-installer.png)

The mod list afterwards (other mods such as an LOD pack may sit in between):

![Mod order: the Linux mod above TTWVR (picture taken with 1.1.9)](images/amethyst-mod-order.png)

The mod puts nothing into the game folder and sets up Frame Gen by itself at game start.
`d3d9.dll`, `dxgi.dll` and `d3dcompiler_47.dll` from older versions of this guide next to
`FalloutNV.exe` are no longer needed and do no harm.

**Sun shadows** (only matter when Ray Tracing is on in the VR menu):

| Level | What you get |
|---|---|
| **Off** (recommended) | No dark artifacts on the ground – but also no ray-traced sun shadows: columns, walls and roofs cast no sun shadow. The other ray-traced light stays; a little faster. |
| **Balanced** | Ray-traced sun shadows: columns and roofs cast their shadows onto the floor and the steps. Most dark blotches are gone, a few remain – in VR they stand out more than in a screenshot. Tested in daylight only. |
| **Full** (for testing) | All ray-traced sun shadows, but clearly visible dark blotches on the ground and on rocks. Distracting in VR – only for development or testing. |

| Off | Balanced | Full |
|---|---|---|
| ![Off: no sun shadows, no artifacts](images/shadows-off.jpg) | ![Balanced: column shadows on the floor and steps](images/shadows-balanced.jpg) | ![Full: strong column shadows, dark spots on the stone block at the lower left](images/shadows-full.jpg) |
| No sun shadows, clean ground | Column shadows on the floor and steps (lower middle) | Strong column shadows; dark spots on the stone block (lower left) |

| Balanced: a remaining blotch (dark smudge on the big flat stone, lower right) | Full: dark blotches on the road (middle) |
|---|---|
| ![Balanced: a few dark blotches remain](images/shadows-balanced-blotches.jpg) | ![Full: dark blotches](images/shadows-full-blotches.jpg) |

To change it later: point 1 again with the same zip (**Replace**, pick another level), then **Deploy**.
With an NVIDIA card there is no installer tab: Ray Tracing stays as TTWVR made it (not tested here).

### 6.3 Check

Load a save and set the VR menu as in step 7. `TTWVR.log` must show `FSR: version '3.1.5' … made`;
with Frame Gen on, `[fg] the headset's Direct3D 11 device is used from two threads now (Frame Gen fill)`;
with Ray Tracing on (not on NVIDIA),
`RELAX (NRD 4.18.0) made for eye 0`. `TTWVR-xrlayer.log` must show `3 shareable images in place of the
runtime's`, and `TTWVR-linux.log` must show `preload: loaded …\TTWVR\linux\dxgi.dll` and
`layer: registered` or `layer: already registered`.

## 7. Settings

TTWVR 1.2 ships its `TTWVR.ini` with **Upscaler DLSS** and **Performance** – DLSS does not work on AMD.
In TTWVR's VR menu: **Upscaler** FSR, **Upscaler Level** Quality, **Sharpness** to taste (40–60 %),
**Frame Gen** On – always worth it, it runs well. **Ray Tracing** only if your PC has the
performance: it costs a good part of the real frames (here roughly 30–35 → 15–25 a second) and about 3 GB
more video memory; with Frame Gen it still fits in 16 GB. For playing, choose sun shadows **Off** or
**Balanced** (6.2); **Full** only for testing.

> [!WARNING]
> **Do not change Resolution or other graphics settings in the VR menu while playing.** Each change
> keeps several GB of video memory until you quit, and the game gets much slower. Change them, then
> restart the game – the resolution best in `TTWVR.ini` with the game closed (`Resolution=150%`).
>
> **After a while of trying things or many game restarts, restart SteamVR completely.** A SteamVR
> that has been running for hours can slow everything down (Frame Gen then barely helps).

Controllers: nothing to set up; keep SteamVR's default binding.

## Troubleshooting

| Problem | Fix |
|---|---|
| Arms twisted, log shows OpenVR | `PROTON_USE_WOW64=1` missing (step 4) |
| Headset picture breaks or goes black in game (menu works), `TTWVR.log` shows `xrEndFrame failed` | Wrong Proton: Proton Experimental from 23 Nov 2026 or newer, not Proton 11.0 (step 2) |
| TTW menu missing, plugins missing | Redo step 1, point 3. A mod with "Enable Root Folder install": right-click → **Disable Root Folder install** → Deploy |
| `vulkan-1.dll is not loaded`, `the helper stalled`, `the helper exited while starting`, Ray Tracing shrunk to the upper left | "TTWVR 1.2 Linux" not active or built for the wrong version: move it above "TTWVR 1.2", Deploy (6.2) |
| No upscaling right after installing 1.2 | 1.2's default settings use DLSS: set Upscaler to FSR (step 7), restart the game |
| Dark blotches on the ground with Ray Tracing on | Install the zip again with sun shadows **Off** or **Balanced** (6.2) |
| Frame Gen on, no effect | `TTWVR-linux.log` missing or older than `TTWVR.log` → mod not deployed (6.2). Otherwise check Frame Gen = On in the VR menu |
| Very slow, then crash | Video memory full after a resolution or graphics change in-game: restart the game |
| Performance suddenly bad, Frame Gen barely helps | Quit SteamVR completely and start it again; check that SteamVR kept resolution / refresh rate (step 3) |

### Logs

`~/.local/share/Steam/steamapps/compatdata/22380/pfx/drive_c/users/steamuser/Documents/My Games/FalloutNV/`:
`TTWVR.log` (previous run: `TTWVR-prev.log`), `TTWVR-xrlayer.log` and `TTWVR-linux.log`.

## Undo

1. Disable "TTWVR 1.2 Linux" and **Deploy**.
2. Set the launch options to
   `PROTON_USE_WOW64=1 PROTON_ENABLE_NVAPI=1 PROTON_HIDE_NVIDIA_GPU=0 DXVK_CONFIG="d3d11.disableDirectImageMapping = True"`
3. Optional, game closed: `python3 xrlayer/register_layer.py remove` (the leftover registry entry is
   harmless without the mod).

## Contributing

Issues, pull requests and any help are very welcome – for example tests on other GPUs, headsets or
distributions. Technical background for developers and their AI assistants: [LLM_readme.md](LLM_readme.md).

## License and sources

GPL-3.0 ([LICENSE](LICENSE)). Downloaded at build time:
[ethanfel/ttwvr-linux](https://github.com/ethanfel/ttwvr-linux) @ `07e9ec2` (GPL-3.0, unmodified;
DXVK build and compiler download; `build_mod.py` applies its TTWVR.dll changes itself for 1.2), [DXVK](https://github.com/doitsujin/dxvk) @ `cf0a0d9` (built with the
reference project's two patches) and Microsoft's `d3dcompiler_47.dll` (via mozilla/fxc2, fixed
checksum). OpenXR headers: your system package (Khronos, Apache-2.0).
