alpha-fix
=========

An open.mp component that makes semi-transparent textdraws look the same on newer clients as on 0.3.7 / 0.3.7-R2.

The 0.3.7-R1 and R2 clients draw every textdraw twice a frame: they hook the end of GTA's `CHud::DrawScriptText`, which runs once from `CHud::Draw` and once from `CHud::DrawAfterFade`, with the font buffer flushed in between.  So each frame draws box, shadow/outline, text, then box, shadow/outline, text again.  Newer clients draw it once, and semi-transparent textdraws look lighter.

For every player whose client is not `0.3.7` or `0.3.7-R2`, the component changes the alpha of the colours it sends so one draw matches R1/R2's two (`a` is alpha in 0..1, a layer that is not drawn counts as 0):

| Colour | Sent alpha |
|---|---|
| box (RPC 134) | `a_b (2 - a_b)` |
| shadow/outline (RPC 134) | `a_s (1 + (1 - a_s)(1 - a_b))` |
| letters (RPC 134) | `a_t (1 + (1 - a_t)(1 - a_s)(1 - a_b))` |
| sprite tint, style 4/5 (RPC 134) | `a (2 - a)`; preview background so that `a_bg a_l` becomes `x (2 - x)` |
| `SelectTextDraw` hover (RPC 83) | `a (2 - a)` |

The second pass' box and shadow cover the first pass' text, so text over an opaque box or outline keeps its alpha.  Box-only, plain-text and sprite pixels match R1/R2 exactly; text over a semi-transparent box or shadow is within a few levels of 255.  What one draw cannot reproduce: different textdraws overlapping each other (R1/R2 draws all of them twice in turn), soft glyph and sprite edges, and frames where GTA skips one of the two passes (screen fades, photo mode).

It needs no Pawn code: drop `alpha-fix.dll` / `alpha-fix.so` in the server's `components` folder.

## Required Tools

* [CMake 3.19+](https://cmake.org/)
* [Conan 1.53+](https://conan.io/)
* [Visual Studio 2019+](https://www.visualstudio.com/) (on Windows)
* Clang (on Linux)

Visual Studio needs the `Desktop development with C++` workload with the `MSVC v142`, `Windows 10 SDK`, and `C++ Clang tools for Windows` components.

## Sources

```bash
# With HTTPS:
git clone --recursive https://github.com/openmultiplayer/pawn-template
# With SSH:
git clone --recursive git@github.com:openmultiplayer/pawn-template
```

Note the use of the `--recursive` argument, because this repository contains submodules.  A useful setting when cloning recursive repos is:

```bash
git config --global url."git@github.com:".insteadOf "https://github.com/"
```

Which allows you to push `https://` repos you have permissions on.

## Building on Windows

```bash
mkdir build
cd build
cmake .. -A Win32 -T ClangCL
```

Open Visual Studio and build the solution.

## Building on Linux

```bash
mkdir build
cd build
# May need to configure this line.
export CC=/usr/lib/llvm/13/bin/clang CXX=/usr/lib/llvm/13/bin/clang++
cmake .. -G Ninja -DCMAKE_C_FLAGS=-m32 -DCMAKE_CXX_FLAGS=-m32 -DCMAKE_BUILD_TYPE=Debug \
cmake --build . --config Debug
```

Change `Debug` to `Release` for final versions.

## Building with Docker

```bash
cd docker
.\build.sh
```

You may need to set up some directories first:

```bash
mkdir build
mkdir conan
sudo chown 1000 build
sudo chown 1000 conan
```

Instead you run the script as root, and target a specific distro:

```bash
UBUNTU_VERSION=18.04 sudo .\build.sh
```

The output is in `docker/build/`

