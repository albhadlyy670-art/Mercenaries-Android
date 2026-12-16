# Contributing

Thanks for helping with NuWorld! This page takes you from your first issue to a merged pull request.

> [!IMPORTANT]
> Read the [Code of Conduct](CODE_OF_CONDUCT.md) and the [AI rules](#ai-use) before you start.

**On this page:** [Workflow](#workflow) · [Setup](#setup) · [Where a change goes](#where-a-change-goes) ·
[Rules](#rules) · [AI use](#ai-use) · [Checks](#checks) · [Pull requests](#pull-requests) ·
[NW macros](#nw-macros) · [License](#license)

## Workflow

1. **Open an issue** for a feature or a larger change, and wait for a go-ahead. Bug fixes can skip this step.
2. **Set up** the build.
3. **Make the change** in the right place.
4. **Run the checks.**
5. **Open the pull request** with `Closes #NN`.

One issue, one pull request. Problems with the decompilation itself belong in
[crashwoc-decomp-ps2](https://github.com/denzi-gh/crashwoc-decomp-ps2/issues).

## Setup

**You need**

- Clang, CMake 3.25+, Ninja and Python 3.11+
- Windows: an [MSYS2](https://www.msys2.org) CLANG64 shell
- Linux: the X11, Wayland and audio packages that the `linux` job of [build.yml](.github/workflows/build.yml)
  installs

**Build**

```sh
git clone --recursive https://github.com/denzi-gh/crashwoc-nuworld.git
cd crashwoc-nuworld
pip install -r tools/requirements.txt
cmake --preset release
cmake --build --preset release
```

The `debug` and `asan` presets work the same way.


## Where changes are made

| Change | Where |
|---|---|
| PC fix or seam inside decomp code | `port/patches/`, see [NW macros](#nw-macros) |
| Gameplay changes and QoL | `src/gameplay/` |
| PC platform: rendering, audio, input, saves, menus | `src/` |
| Build and generator tools | `tools/` |

> [!WARNING]
> Never edit `decomp/` itself. Every change to decomp code is a patch

## Rules

> [!CAUTION]
> No game data, and no leaked or proprietary code. CI checks every pull request for game files

- Gameplay changes go behind a setting. The original behaviour stays selectable
- Keep the diff focused: don't reformat lines you didn't change.
- Comment only what the code can't say: a retail quirk, a unit, a thread rule.
- New behaviour comes with a test: C tests in `tests/c/`, Python tests in `tests/`.

## AI use

You can use AI as a tool to build features: you make the decisions, AI helps you carry them out. You cannot use it
to generate content.

| Allowed: AI as a tool | Not allowed: generated content |
|---|---|
| Writing and changing code for a feature | Art and textures |
| Asking how something works | Audio, music, voices, video |
| Fixing the grammar or translation of your own text | Issues, PR descriptions and review replies written by AI |
| | Anything posted by autonomous agents |

### You must know your feature

AI may write code for you, but the decisions and the pull request are yours. We excpect from you that you know:

- how your feature works, and why it is built this way
- which code it touches, and what could break
- how you tested it

You don't need to recite every line. But if we feel you don't even know what you did to get the code to what it is, we will close the Pull Request.

## Checks

Run these before you open a pull request:

```sh
cmake --build --preset release
ctest --test-dir build/release --output-on-failure
python -m unittest discover -s tests
python tools/deny_gamedata.py
```

CI runs the same checks, plus the Windows and Linux builds, sanitizers, fuzzers and the
[PS2 check](#nw-macros) of the port patches.

## Pull requests

| | |
|---|---|
| **Branch** | `feat/<name>` or `fix/<name>`, off `main` |
| **Commits** | One short line |
| **Description** | `Closes #NN` and how you tested the change |

## NW macros

> [!NOTE]
> Only needed when you change decomp code through `port/patches/`.

The patches change decomp code only through `NW_` macros. Each macro in
[`nu_port.h`](port/patches/files/include/nu_port.h) has two sides:

| Build | Gets |
|---|---|
| PS2 | Retail's code, unchanged |
| PC (`NW_HOST`) | NuWorld's code |

```c
#ifdef NW_HOST
#define NW_EE_DIV(a, b) nw_ee_fdiv(a, b)   /* PC: the EE's division, by zero gives ±FLT_MAX, not inf */
#else
#define NW_EE_DIV(a, b) ((a) / (b))        /* PS2: retail's code */
#endif
```

`tools/ee_gate.py` builds the patched decomp for the PS2 and proves it is unchanged. CI runs it on every pull
request.

### Writing a patch

```sh
python tools/patches.py setup                                      # 1.work repository in build/patch-work
                                                                   # 2.edit the files there
python tools/patches.py fixup 70-widescreen                        # 3.fold the edits into a concern
python tools/patches.py fixup 99-my-feature --new "what it does"   #or start a new one
```

- Use an existing macro when one fits. A new one goes into `nu_port.h`, with retail's code on the PS2 side.

### Concerns

Every patch belongs to one concern of [`series.toml`](port/patches/series.toml). They apply in this order.

<details>
<summary>All concerns and their macros</summary>

| Concern | Macros | For |
|---|---|---|
| `10-host-base` | `NW_HOST`, `NW_HOST_BITS` | Building the decomp for the PC |
| `20-lvalue` | `NW_PUT`, `NW_GET` | Cast-as-lvalue stores and loads, which clang rejects |
| `40-ee-faithful` | `NW_EE_*`, `NW_RETAIL`, `NW_PAST` | The EE's results where the PC's differ |
| `50-host-memory` | `NW_HEAP_*` | 64-bit layouts and heaps |
| `60-host-loop` | `NW_HOST_IDLE` | Busy-waits that yield to the PC |
| `70-widescreen` | `NW_WIDE*` | Hor+ widescreen |
| `80-interp` | `NW_INTERP_*` | Frame interpolation |
| `85-revision` | `NW_REV` | PAL v2.01 and USA v1.01 beside PAL v1.03 |
| `95-load-bounds` | `NW_LOAD_*` | Loads bounded by their buffers |
| `97-*` to `99-*` | their own | Single features: saves, desktop menu, long names, ... |

</details>

### Game layer

Code in `src/gameplay/` has two macros of its own:

| Macro | Does |
|---|---|
| `NW_DEVIATION(setting)` | Marks code that differs from retail. If it runs with its setting off, the game stops with an error. |
| `NW_TWEAK(t, field, retail, value)` | Writes a retail float that a setting changes, unless the game changed it since. |

## License

NuWorld is GPL-3.0, and so are your contributions: you must have the right to license what you submit under it.
Code from other projects needs a compatible license and a line in the README [credits](README.md#credits).
