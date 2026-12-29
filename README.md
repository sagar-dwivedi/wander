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
- **Water.** Flowing rivers and lakes that reflect the world, with spray and rings where you splash. Deep water floats you, rivers carry you along, and you can dive to the bottom.
- **Wildlife.** Herds of deer that see, hear and smell you, and birds that sing from real trees.
- **Walking with weight.** Hills, sand and snow slow you down, landings bend your knees, and sprinting leaves you out of breath.
- **Generated sound.** Wind, water, birdsong, and footsteps that change with the ground.

## Getting started

Wander runs on macOS, Windows and Linux. There are no downloads: you build it yourself, which takes a few seconds. It needs a graphics card with OpenGL 3.3.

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

## Controls

On the title screen, type a number to choose a world or press `R` for a random one, then press `Enter`.

| Key | Action |
| --- | --- |
| `W` `A` `S` `D` | Move |
| Mouse | Look around |
| `Shift` | Run, or fly faster |
| `Space` | Jump, swim up, or fly up |
| `Ctrl` | Dive, or fly down |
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
| [`src/world/`](src/world) | The land and everything on it: its shape from the seed, ground, water, grass, trees and rocks |
| [`src/sky/`](src/sky) | Light, shadows, sun, moon, clouds, weather and rain |
| [`src/actors/`](src/actors) | How the player and the deer move |
| [`src/interface/`](src/interface) | Map, compass, marks and text |
| [`src/system/`](src/system) | Sound, performance recording, and what differs between macOS, Windows and Linux |
| [`tests/`](tests), [`tools/`](tools) | Tests, the profiler and the sound demo |
