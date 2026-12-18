alpha-fix
=========

An [open.mp](https://open.mp) server component that makes semi-transparent textdraws look the same on newer SA-MP clients as on 0.3.7-R1 / R2.

No Pawn code or plugins are needed: install it and every textdraw the server sends is adjusted for the players who need it.

## Installation

1. Download `alpha-fix.dll` (Windows) or `alpha-fix.so` (Linux) from the [latest release](https://github.com/edgyaf/alpha-fix/releases/latest), or build it yourself (see below).
2. Put it in the server's `components` folder.
3. Restart the server. The console prints `Alpha Fix loaded.`

## Why

The 0.3.7-R1 and R2 clients draw every textdraw **twice** a frame. They hook the end of GTA's `CHud::DrawScriptText`, which GTA calls once from `CHud::Draw` and once from `CHud::DrawAfterFade`, and the font buffer is flushed in between. So each frame draws:

```
box, shadow/outline, text,   box, shadow/outline, text
```

Newer clients draw each textdraw once (checked in a reconstruction of the 0.3.7-R5 client). A colour with alpha `a` drawn twice has an effective alpha of `1 - (1 - a)^2 = a (2 - a)`, so on those clients every semi-transparent textdraw looks lighter than on R1/R2. Servers whose textdraws were designed on R1/R2 end up looking washed out.

## What it does

The component hooks two outgoing RPCs:

* **ShowTextDraw (134)**: letter, box and background (shadow/outline) colours,
* **SelectTextDraw (83)**: the hover colour.

For every player whose client version is not `0.3.7` (R1) or `0.3.7-R2`, it changes the alpha of those colours so that one draw gives the same result as R1/R2's two. R1/R2 players get the colours unchanged.

`a` is an alpha in 0..1, and a layer that is not drawn (no box, no shadow and no outline) counts as 0:

| Colour | Sent alpha |
|---|---|
| box | `a_b (2 - a_b)` |
| shadow / outline | `a_s (1 + (1 - a_s)(1 - a_b))` |
| letters | `a_t (1 + (1 - a_t)(1 - a_s)(1 - a_b))` |
| sprite tint (style 4, 5) | `a (2 - a)` |
| model preview background (style 5) | so that `a_bg · a_l` becomes `x (2 - x)` |
| `SelectTextDraw` hover | `a (2 - a)` |

Letters and shadows are not simply `a (2 - a)`: in R1/R2 the second pass' box and shadow partly cover the first pass' text. Text over an opaque box or an opaque outline therefore keeps its own alpha, and the component sends it unchanged. The RGB channels are never changed, and alphas of 0 and 255 stay as they are.

### Accuracy

* Box-only, plain-text and sprite pixels match R1/R2 exactly (up to 8-bit rounding).
* Text over a semi-transparent box or shadow is within about 9/255 of R1/R2. Plain `a (2 - a)` on every colour is off by up to 50/255.

One draw cannot reproduce:

* different textdraws overlapping each other, because R1/R2 draws all of them twice in turn,
* soft edges of letters and sprites, where the texture's own alpha is part of the blend,
* frames where GTA skips one of its two passes (screen fades, photo mode),
* the hover colour exactly, because the server does not know which textdraw is under the cursor; it is treated as text without a box or shadow.

## Building

### Sources

```bash
git clone --recursive https://github.com/edgyaf/alpha-fix
```

The `--recursive` flag matters: the [open.mp SDK](https://github.com/openmultiplayer/open.mp-sdk) and [network](https://github.com/openmultiplayer/open.mp-network) libraries are submodules. In an existing clone, run `git submodule update --init --recursive`.

### Requirements

* [CMake 3.19+](https://cmake.org/)
* a C++17 compiler that can build **32-bit (x86)** code, as open.mp servers are 32-bit:
  * Windows: [Visual Studio 2019+](https://visualstudio.microsoft.com/) with the `Desktop development with C++` workload and the `C++ Clang tools for Windows` component,
  * Linux: Clang with 32-bit (multilib) libraries, or Docker.

With CMake 4, add `-DCMAKE_POLICY_VERSION_MINIMUM=3.5` when configuring: the SDK bundles an old `glm` whose `CMakeLists.txt` CMake 4 otherwise rejects.

### Windows

```bash
cmake -S . -B build -A Win32 -T ClangCL -DCMAKE_POLICY_VERSION_MINIMUM=3.5
cmake --build build --config Release
```

Output: `build/Release/alpha-fix.dll`.

### Linux

```bash
export CC=clang CXX=clang++
cmake -S . -B build -G Ninja -DCMAKE_C_FLAGS=-m32 -DCMAKE_CXX_FLAGS=-m32 -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Output: `build/alpha-fix.so`.

### Docker (Linux)

Builds in an Ubuntu image, the same way as CI. Ubuntu 18.04 gives the oldest glibc, so the `.so` runs on the most servers:

```bash
cd docker
mkdir -p build conan
sudo chown 1000:1000 build conan
UBUNTU_VERSION=18.04 CONFIG=Release ./build.sh
```

Output: `docker/build/alpha-fix.so`. `UBUNTU_VERSION` can be `18.04`, `20.04` (default) or `22.04`; `CONFIG` can be `Debug`, `RelWithDebInfo` (default) or `Release`.

## CI and releases

[GitHub Actions](.github/workflows/build.yml) builds the Windows (ClangCL) and Linux (Docker, Ubuntu 18.04) binaries on every push and pull request to `master`. The results can be downloaded from the run's artifacts.

Pushing a `v*` tag also publishes a GitHub release with both binaries zipped:

```bash
git tag v1.0.0
git push origin v1.0.0
```

## License

[Mozilla Public License 2.0](LICENSE.md).
