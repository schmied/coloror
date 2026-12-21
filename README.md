# coloror

header-only C++23 library for generating perceptually uniformly distributed, maximally distinguishable team and player color palettes

live demo: [schmied.github.io/coloror](https://schmied.github.io/coloror/)

## headers

- `coloror.h` - umbrella header including the full library
- `color.h` - OkLCh, Oklab, linear sRGB, sRGB, sRGB8
- `grid.h` - uniform 3D cartesian Oklab grid
- `selection.h` - shared selection and ordering helpers
- `sectors.h` - circular hue-wheel sector partitioning
- `mode_ffa.h` - free-for-all color selection and ordering
- `mode_team.h` - team player color selection and ordering

## color pipeline

```text
sRGB8 <---quantize---> sRGB <---EOTF/OETF---> linear sRGB <---matrix---> Oklab <---> OkLCh
```

## terminology

### colorimetry

- **achromatic** - neutral gray with zero chroma along the lightness axis (`a = b = 0`)
- **chroma** - colorfulness as radial distance from the achromatic axis
- **delta E** - perceptual color difference measured as euclidean distance in Oklab
- **delta H** - shortest angular distance between two hues in turns `[0, 0.5]`
- **EOTF** - electro-optical transfer function converting sRGB to linear sRGB
- **gamut** - subset of colors representable within linear sRGB `[0, 1]^3`
- **hue** - circular angle around the achromatic axis in turns `[0, 1)` or degrees `[0, 360)`
- **lightness** - perceived brightness relative to white, `l` in `[0, 1]` (`0` = black, `1` = white)
- **linear sRGB** - uncompanded sRGB proportional to physical light intensity
- **OETF** - opto-electronic transfer function converting linear sRGB to sRGB
- **Oklab** - perceptually uniform euclidean color space (`l`: lightness, `a`: green-red, `b`: blue-yellow)
- **OkLCh** - cylindrical form of Oklab (`l`: lightness, `c`: chroma, `h`: hue)
- **quantization error** - Oklab delta E between a target color and its nearest sRGB8 color
- **sRGB** - standard RGB color space with nonlinear transfer encoding (IEC 61966-2-1)
- **sRGB8** - 8-bit integer quantized sRGB triplet in `[0, 255]^3`

### computational geometry

- **cartesian grid** - uniform 3D Oklab lattice with equal spacing between axis-aligned neighbors
- **centroid** - arithmetic mean position of a set of colors in Oklab
- **farthest-point ordering** - greedy sequence repeatedly selecting the color farthest from those already chosen
- **hue gap** - unused angular separation between adjacent sectors on the hue wheel
- **hue wheel** - circular `[0, 1)` turn domain of all chromatic hues
- **maximin** - selection criterion maximizing the minimum pairwise delta E among chosen colors
- **sample** - discrete candidate color point on the cartesian grid
- **sector** - contiguous hue arc on the hue wheel holding a group of candidate colors

### palettes

- **fixed color** - pre-existing player color held constant while newly generated colors separate from it
- **free-for-all (FFA)** - palette where all players are mutually distinct without team grouping
- **hue-neighbor separation** - minimum delta E between adjacent sectors or teams around the hue wheel
- **inter-team separation** - minimum delta E between players of different teams
- **intra-team separation** - minimum delta E between players of the same team
- **pinned hue** - fixed center hue anchoring a sector on the hue wheel
- **player** - individual color assigned to a participant
- **team** - group of players sharing a sector (or the achromatic axis) for visual cohesion

## minimal example

```cpp
#include "coloror/coloror.h"

int main() {
  const coloror::grid palette_grid;
  const coloror::sectors hue_sectors(palette_grid, {4, 4, 4, 4});
  const coloror::mode_team palette(hue_sectors);

  for (const auto &t : palette) {
    // t.players holds up to t.count maximally distinguishable srgb8/oklab/oklch samples
  }
}
```

## build and test

requires a C++23 compiler, CMake >= 3.27, and SDL2 for the demo (or Emscripten for the web demo)

```sh
./build.sh        # incremental build (pass "clean" for a full rebuild)
ctest --test-dir build --output-on-failure
```

web build (emits `build-web/index.html`, `index.js`, `index.wasm`):

```sh
./build-web.sh    # incremental build (pass "clean" for a full rebuild)
```
