# Licenses in this folder

- **MS-PL** (see [`LICENSE-MSPL.txt`](LICENSE-MSPL.txt)): `src/bdd.cxx`, `src/bdd.hxx`, `src/bdd_ddi.cxx`, `src/bdd_dmm.cxx`, `src/bdd_util.cxx`, `src/bltfuncs.cxx` and `src/memory.cxx`. They are Microsoft's [KMDOD sample](https://github.com/microsoft/Windows-driver-samples/tree/main/video/KMDOD) with changes.
- **MIT:** `src/akatsuki/`. This is the full display driver from [Akatsuki](https://github.com/frost-1256/akatsuki) (Epinephrine, commit `f806404`) with small changes for this phone, see its [`LICENSE`](src/akatsuki/LICENSE). Parts of it come from Microsoft's [render-only sample](https://github.com/microsoft/graphics-driver-samples), see [`LICENSE-ROS-MIT.txt`](src/akatsuki/LICENSE-ROS-MIT.txt).
- **MPL-2.0** (see [`../LICENSE`](../LICENSE)): everything else.

`src/akatsuki/umd_vk/` is Akatsuki's Direct3D 11 driver on Vulkan, also MIT. `build_d3d11.sh` downloads [dxbc-spirv](https://github.com/doitsujin/dxbc-spirv) (MIT, commit `e5fc1fc`) and links it into `epiumd_vk.dll`. It is not in here.

Some of what to expect from Windows was also learned from [topaz-woa](https://github.com/MakrSas/topaz-woa). No code from it is in here.
