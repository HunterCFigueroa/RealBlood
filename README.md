# Real Blood VR

This branch is a modified version of [Real Blood](https://github.com/SkarKasm/RealBlood) 0.9.38 by MrSkarKasm that runs
in Skyrim VR 1.4.15. It was changed in December 2026.

- Wounds are drawn for both eyes, and every hook uses Skyrim VR's own addresses and class layouts.
- Cuts follow the path of the blade through the body, for either hand (`src/Swing.h`).
- A stab's hole follows the blade while it stays in the body.
- `bBodyRuns` in `RealBlood.ini` turns the blood that runs down the body on or off.

It builds a DLL only. Playing needs the [original mod](https://www.nexusmods.com/skyrimspecialedition/mods/205016) for its
plugin, meshes and textures, plus SKSEVR, VR Address Library for SKSEVR and Skyrim VR ESL Support.

## Building for Skyrim VR

You need MSVC 2022, CMake, Ninja, vcpkg and [CommonLibSSE-NG](https://github.com/alandtse/CommonLibSSE-NG) 8.1.0
(commit `3c0f5a8`), cloned with its submodules. In a Visual Studio x64 command prompt:

```
vcpkg install directxmath directxtk rapidcsv simpleini spdlog --triplet x64-windows-static-md
cmake -S . -B build-vr -G Ninja -DCMAKE_BUILD_TYPE=Release -DRB_VR=ON ^
  -DRB_COMMONLIB_DIR=<CommonLibSSE-NG folder, with forward slashes> ^
  -DCMAKE_TOOLCHAIN_FILE=<vcpkg folder>/scripts/buildsystems/vcpkg.cmake ^
  -DVCPKG_TARGET_TRIPLET=x64-windows-static-md -DVCPKG_MANIFEST_MODE=OFF
cmake --build build-vr --target RealBlood
```

The original readme follows.

# Real Blood

Real Blood is an SKSE plugin for Skyrim 1.6 (Anniversary Edition); on 1.5.97 it turns itself off. Blood is simulated instead of
stamped: wounds bleed runs that flow over the skin and clothes, drops fly and stain whoever and whatever they
land on, cuts and punctures get depth, and stumps from dismemberment mods bleed down the body.

## Building

Real Blood builds with CMake, Ninja, MSVC and vcpkg (CommonLibSSE-NG is vendored under `extern/`). On Windows,
`build.cmd` builds the plugin and copies it to your mod folder. It reads two paths from a `build.local.cmd` file
next to it, which is not part of the repository:

```
@echo off
set "RB_VS=<your Visual Studio folder>"
set "RB_DEST=<your mod folder>\SKSE\Plugins"
```

## Credits

- **KUPOkinz:** the Dynamic Blood System of TTWVR, his VR mod for Fallout: New Vegas. Real Blood's design (the
  hidden red layer revealed by a mask, runs, drops, wall runs and pools), its numbers and its bruise art come from
  TTWVR, used with his permission.
- **evilSheep:** the layered gore idea from Max Payne 2 VR, which the voxel gore plan follows.

## Licence

Real Blood is released under the GNU General Public License v3. See `LICENSE`.
