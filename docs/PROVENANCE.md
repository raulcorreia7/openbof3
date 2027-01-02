# OpenBOF source provenance

OpenBOF is published under the `MITNC-1.0` license ([LICENSE](../LICENSE)). The Breath of Fire III
module is a native C++23 implementation derived from the CC0 `bof3-decomp` and `bof3-enhanced`
projects, removing PlayStation hardware limits in native code while offering the opt-in
`games/bof3/packs/vanilla_caps/` pack for original PlayStation limits. Assets are loaded at runtime
from the user's legally obtained retail disc image or extracted disc folder; no copyrighted assets
or retail binaries ship in this repository.

## Vendored dependencies

The [dependency manifest](../third_party/vendor.toml) lists the pinned third-party versions and
how to reproduce the hashes of checked-in files.

Run `make vendors` in a Git checkout. It checks the tracked file bytes and paths in each
multi-file package, individual headers, and the presence of the corresponding notices. The build
never downloads these sources. To check upstream tarballs as well, save the bytes from each
`archive_url` as `<entry>.tar.gz` in one directory and run
`make vendors VENDOR_ARCHIVES=/path/to/archives`. Missing or mismatched archives fail this explicit
check. Changing a tag URL to a commit URL can change its archive bytes.

WebAssembly uses the [Zstandard v1.6.0](https://github.com/meta/zstd/tree/v1.6.0/build/single_file_libs)
amalgamation under the [BSD license](notices/zstd.txt). Native builds use the system library.
To reproduce the two files in `third_party/zstd/`, run these commands from the archive's
`build/single_file_libs/` directory and copy the outputs with their paths intact.

```sh
mkdir -p src
python3 combine.py -r ../../lib -x legacy/zstd_legacy.h -k zstd.h zstd-in.c | sed 's/[[:blank:]]*$//' > src/zstd.c
python3 combine.py -r ../../lib ../../lib/zstd.h | sed 's/[[:blank:]]*$//' > zstd.h
```

| Destination                                                        | Source                              | Version / Tag                                         | Hash / License                                                                                                                                                                                                         |
| ------------------------------------------------------------------ | ----------------------------------- | ----------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `engine/core/` (`io/`, `archive/`, `platform/`, `paths/`)          | `libs/`                             | `9d17397fc4` (`main`)                                 | Portable I/O and host mounts (ZIP indexes over byte sources with system zlib)                                                                                                                                          |
| `sdk/content/`                                                     | `content/`                          | `e93cecb` (`main`)                                    | Internal OpenBOF seed                                                                                                                                                                                                  |
| `third_party/tomlplusplus/`, `docs/notices/tomlplusplus.txt`       | `marzer/tomlplusplus`               | `v3.5.2`                                              | Archive SHA-256 `d1fda591467cdf06f61ccf977cafca726c23a383445cbf3c41c1ba2457d6af17`, Tree SHA-256 `1ae9888a3873c815d2da15b27e4f460b5bab426f4c45a76154afe613fbf2ca78`, MIT (`docs/notices/tomlplusplus.txt`)             |
| `third_party/luau/`, `docs/notices/luau.txt`                       | `luau-lang/luau`                    | `0.751`                                               | Archive SHA-256 `d3646b335c301c2a178ebf4569d4e850941a98ae0a48c53e23d60ce002302112`, Tree SHA-256 `8442965381f2f3fce2e5aeaffc1f10316d39d8738747e0277e7254e7aa8e7c9a`, MIT (`docs/notices/luau.txt`)                     |
| `third_party/unordered_dense/`, `docs/notices/unordered_dense.txt` | `martinus/unordered_dense`          | `v5.5.0`                                              | Archive SHA-256 `12ce4229a1efd4cac2c542ad85c3d67b611bfdbdee7a66be289ca688d94d734f`, Tree SHA-256 `888934c2e69728dac8c9ce19886abe367f88ad2a4edeafb600461164cd279df7`, MIT (`docs/notices/unordered_dense.txt`)          |
| `third_party/nanobench/`, `docs/notices/nanobench.txt`             | `martinus/nanobench`                | `v4.7.0`                                              | Archive SHA-256 `a49a0ba356906ac65f54d410284696b4f5bb5c4361d8bb3792c6cafbd74f5767`, SHA-256 `c43312e53217f6ab9ab272b65e22096a44774a9162145b5ad0e1981428982d74`, MIT (`docs/notices/nanobench.txt`)                     |
| `third_party/cgltf/`, `docs/notices/cgltf.txt`                     | `jkuhlmann/cgltf`                   | `v1.15` (`360db1a95480`)                              | SHA-256 `e378a21c084bf1f288bb799de827bb26906efb024255f1ecf1705ea13f11c6ec`, MIT (`docs/notices/cgltf.txt`)                                                                                                             |
| `third_party/md4c/`, `docs/notices/md4c.txt`                       | `mity/md4c`                         | `v0.6.0`                                              | Archive SHA-256 `4d151298125a81da3b2efa2e0eed8bdb7a9318569804e4fa4d7a2375ab83ef70`, Tree SHA-256 `16846798cbdb90a42e6b669ab91f15ba4ec0394badccc28b99d58cd584ead1fc`, MIT (`docs/notices/md4c.txt`)                     |
| `third_party/mimalloc/`, `docs/notices/mimalloc.txt`               | `microsoft/mimalloc`                | `v3.7.3`                                              | Archive SHA-256 `c588f4c202a6e009258125f163b4964a435aa2c9abc0f158de2a7c8d2682e684`, Tree SHA-256 `1307b6cc8e026308c0c9cec67c027c0673d2b0fb5e663df9d299319699e9c96c`, MIT (`docs/notices/mimalloc.txt`)                 |
| `third_party/box3d/`, `docs/notices/box3d.txt`                     | `erincatto/box3d`                   | `acf14675405ef8071bdbfbf054b4d7ebb5a5bd1a`            | Tree SHA-256 `296756157ee30963d9b53aa1eab85f2db755ad8f4f262c79447bcd60fdae008a`, MIT (`docs/notices/box3d.txt`)                                                                                                        |
| `third_party/wuffs/`, `docs/notices/wuffs.txt`                     | `google/wuffs`                      | `0.4`                                                 | SHA-256 `5b2475dcc2488cace29dc9e62d94b509c2176b8a5e0529387c8c4d369784ad6b`, Apache-2.0 OR MIT (`docs/notices/wuffs.txt`)                                                                                               |
| `third_party/stb/stb_image.h`, `docs/notices/stb.txt`              | `nothings/stb` (`stb_image.h` only) | `v2.30`                                               | SHA-256 `594c2fe35d49488b4382dbfaec8f98366defca819d916ac95becf3e75f4200b3`, MIT OR Unlicense (`docs/notices/stb.txt`)                                                                                                  |
| `third_party/doctest/`, `docs/notices/doctest.txt`                 | `doctest/doctest`                   | `v2.5.3` (`2d0a9359a60c51affe2a9bebb1be1dca47868151`) | Header SHA-256 `cfd518a3ef90f67e1f3ba514df23fb3627437de1a2feeba78cf5062a40021421`, MIT (`docs/notices/doctest.txt`)                                                                                                    |
| `third_party/yyjson/`, `docs/notices/yyjson.txt`                   | `ibireme/yyjson`                    | `0.13.0`                                              | Archive SHA-256 `34e0f62a2bc11ab20d601e8ca1cc2b2079503aa45119a19133d89d19b94a0fae`, Tree SHA-256 `12ca6cf67e5c9a3fa955f8731d57c88a23b84977deb1b963612dbce444efb912`, MIT (`docs/notices/yyjson.txt`)                   |
| `third_party/glm/`, `docs/notices/glm.txt`                         | `g-truc/glm`                        | `1.0.3`                                               | Archive SHA-256 `6775e47231a446fd086d660ecc18bcd076531cfedd912fbd66e576b118607001`, Tree SHA-256 `07ead8122658e2eda4f30a0a7609565d1737997a98e6d3c1eaacfa185d31ceec`, MIT (`docs/notices/glm.txt`)                      |
| `third_party/miniaudio/`, `docs/notices/miniaudio.txt`             | `mackron/miniaudio`                 | `0.11.26`                                             | Archive SHA-256 `838ba55a21c9142adf7b76bdc4351e5cd8b7ae128f46b25ec25f94ae9969c600`, Tree SHA-256 `468a402eaf99a05d7dd17839315a9214a7d78b2f56674b78b22d253b0c1961ed`, MIT-0 OR Unlicense (`docs/notices/miniaudio.txt`) |
| `third_party/minizip-ng/`, `docs/notices/minizip-ng.txt`           | `zlib-ng/minizip-ng`                | `4.2.2`                                               | Archive SHA-256 `71af7b9799856d8b03619df3949e9c1be9703f8de0795af71399ba283cb27aac`, Tree SHA-256 `832649ed4c1f0a136217b21031c26797aaec19647633c57ff2f93eb05c0e3012`, Zlib (`docs/notices/minizip-ng.txt`)              |
| `third_party/rmlui/`, `docs/notices/rmlui.txt`                     | `mikke89/RmlUi`                     | `6.3`                                                 | Archive SHA-256 `d977298bb6147610e5984d5db85ddf28402074f1dbdede`, Tree SHA-256 `aee1b155f508991817f1cea8aa49bb7c7cdc4020c3375e831ecfb1572c002976`, MIT (`docs/notices/rmlui.txt`)                                      |
