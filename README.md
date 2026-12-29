# Wander

A quiet first-person walk through a generated land of lakes, forests, meadows and mountains. There are no enemies, scores or quests: just weather, wildlife, and somewhere new over the next hill.

Written in C with [raylib](https://www.raylib.com). The land, sky, plants, animals and sounds are all made by code. The game loads no models, textures or sound files.

![The low sun over a lake, its light glittering on the water](assets/screenshots/lake.jpg)

| Meadow | Mountains | Moonlight |
| --- | --- | --- |
| ![Wildflowers and pines in a meadow at dusk](assets/screenshots/meadow.jpg) | ![Mountains and forest beyond a lake](assets/screenshots/mountains.jpg) | ![The moon behind cloud over a dark lake](assets/screenshots/moonlight.jpg) |

## Features

- **Worlds from a number.** Type a seed on the title screen, or pick one at random. The same number always gives the same world.
- **Day and night.** A full day lasts 24 minutes, with sunrise, sunset, stars, and a moon that goes through its phases.
- **Changing weather.** Clear skies, cloud, rain, snow on high ground, and fog, with wind that moves the grass, trees and clouds.
- **Water.** Flowing rivers and lakes that reflect the world, with rings where you wade.
- **Wildlife.** Herds of deer that see, hear and smell you, and birds that sing from real trees.
- **Walking with weight.** Hills, sand and snow slow you down, landings bend your knees, and sprinting leaves you out of breath.
- **Generated sound.** Wind, water, birdsong, and footsteps that change with the ground.

## Getting started

Wander runs on macOS, Windows and Linux. Get the latest version from the [Releases page](https://github.com/sagar-dwivedi/wander/releases), unpack it and open it.

- **macOS** 11 or later, Apple silicon or Intel. The app isn't notarized by Apple, so the first time, open it, then choose **Open Anyway** in System Settings → Privacy & Security.
- **Windows** 10 or later, 64-bit. If SmartScreen appears, choose **More info**, then **Run anyway**.
- **Linux** on 64-bit Intel or AMD, Ubuntu 24.04 or as recent. Run `./wander`.

It needs a graphics card with OpenGL 3.3.

To prove that a download was built here from this code, use the [GitHub CLI](https://cli.github.com): `gh attestation verify Wander-macos.zip --repo sagar-dwivedi/wander`.

### Build it on a Mac

You need the Xcode Command Line Tools and [Homebrew](https://brew.sh).

```sh
xcode-select --install   # if you don't have the tools yet
brew install raylib

git clone https://github.com/sagar-dwivedi/wander.git
cd wander
make run
```

To install it as an app in `~/Applications`:

```sh
make install
```

### Build it on Linux or Windows

Download raylib 6.2 from [its releases](https://github.com/raysan5/raylib/releases/tag/6.2) (`linux_amd64` or `win64_mingw-w64`) and unpack it here. Then:

```sh
make build/wander-app RAYLIB=raylib-6.2_linux_amd64   # Linux: needs gcc, libgl-dev and libx11-dev
mingw32-make build/wander-app.exe SYSTEM=Windows RAYLIB=raylib-6.2_win64_mingw-w64   # Windows: in Git Bash, with MinGW-w64
```

### Release a version

Pushing a tag tests the game and builds all three versions, then waits for the owner to approve it on the Actions page before publishing a pre-release. Neither tags nor releases can be changed afterwards.

```sh
git tag v0.1.0
git push origin v0.1.0
```

## Controls

On the title screen, type a number to choose a world or press `R` for a random one, then press `Enter`.

| Key | Action |
| --- | --- |
| `W` `A` `S` `D` | Move |
| Mouse | Look around |
| `Shift` | Run, or fly faster |
| `Space` | Jump, or fly up |
| `Ctrl` | Fly down |
| `F` | Switch between walking and flying |
| `Tab` | Open or close the map |
| `P` | Mark this place, or remove a mark nearby |
| `T` (hold) | Speed up time |
| `V` | Change the weather |
| `B` | Turn head movement on or off |
| `M` | Mute |
| `H` | Show the controls |
| `F3` | Show the frame rate, time, position and world number |
| `Esc` | Quit |

Marks are saved separately for each world.

## Development

| Command | What it does |
| --- | --- |
| `make` | Build the game |
| `make run` | Build and play, recording performance in `build/play`. Press `R` in the game to save a report |
| `make test` | Run every test. `make check-deer` runs just one |
| `make debug` | Build a slower version that reports memory bugs |
| `make sounds` | Write each sound to `build/sounds.wav` |
| `make profile` | Measure where frame time goes |
| `make help` | List every command |

To run the tests and build the app before every push, turn on the hook once: `git config core.hooksPath .githooks`

Some tests and tools open a window for a moment, so run them from a desktop session.

### Where things are

| Path | Contents |
| --- | --- |
| [`src/main.c`](src/main.c) | Title screen, input and the main loop |
| [`src/land.c`](src/land.c), [`src/noise.c`](src/noise.c) | The shape of the land, worked out from the seed |
| [`src/terrain.c`](src/terrain.c), [`src/grass.c`](src/grass.c), [`src/props.c`](src/props.c) | Ground, water, grass, trees and rocks |
| [`src/shading.c`](src/shading.c), [`src/weather.c`](src/weather.c), [`src/rain.c`](src/rain.c) | Light, shadows, sky and weather |
| [`src/player.c`](src/player.c), [`src/deer.c`](src/deer.c) | How the player and the deer move |
| [`src/sound.c`](src/sound.c) | All sound, generated as you play |
| [`src/minimap.c`](src/minimap.c) | Map, compass and marks |
| [`tests/`](tests), [`tools/`](tools) | Tests, the profiler and the sound demo |
