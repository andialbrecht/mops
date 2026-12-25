# mops

[![CI](https://github.com/andialbrecht/mops/actions/workflows/ci.yml/badge.svg)](https://github.com/andialbrecht/mops/actions/workflows/ci.yml)

A node-based MIDI processor plugin (VST3, AU on macOS with Xcode, and standalone) with
embedded Lua 5.4 scripting.

Patch nodes together to transform, route, or generate MIDI before it reaches your
instruments. Every node — including all built-ins like Transpose, Delay, Split, and
Humanize — is a Lua script you can inspect, modify, or use as a starting point for your
own. Includes 16 DAW-automatable macros, a live MIDI monitor, and an optional
OpenAI-compatible assistant for drafting scripts.

*mops* stands for MIDI Operation Pipeline System (and is also a cat's nickname).

![The mops window: the node library on the left, a patch with a walking bass in the middle, the Lua script of the selected Walk node below it, and the controls that script declares on the right](docs/screenshot.png)

*Pick nodes from the library, wire them into a patch, select one: its Lua script is below,
the controls that script declares are on the right.*

**Documentation:** <https://andialbrecht.github.io/mops/>

## Building

Requires a C++20 compiler, CMake ≥ 3.22, and Node.js (plus JUCE/WebKit dev packages on Linux).

```bash
git submodule update --init --recursive
cmake -B build
cmake --build build
```

Installs the VST3 (and AU on macOS with Xcode) to the system plugin folder (pass
`-DMOPS_COPY_PLUGIN_AFTER_BUILD=OFF` to skip) and outputs the standalone app to
`build/mops_artefacts/*/Standalone/`.

Built and tested on Linux and macOS. Windows is untested; building there also needs the
`Microsoft.Web.WebView2` NuGet package, which JUCE uses for the editor.

More in [Building and hacking on it](https://andialbrecht.github.io/mops/development.html).

## Status

**Works on my machine** ;)

## A vibe coding experiment

mops is also an experiment in vibe coding: most of the code was written by AI agents, with
the design decisions, the reviews and the taste staying with me.

## Bug reports and feature requests

Both very welcome — [open an issue](https://github.com/andialbrecht/mops/issues).

**Please hold off on pull requests for now.** I still want the freedom to rebuild
fundamental things, and I would rather not have someone's work thrown away by a rewrite I
decided on the same week. That will change once the ground stops moving.

## License

Copyright (C) 2026 Andi Albrecht

mops is licensed under the [GNU AGPLv3](LICENSE). It uses JUCE (AGPLv3 or commercial),
Lua (MIT), and the Geist / Geist Mono fonts ([SIL OFL 1.1](ui/src/fonts/OFL.txt)).
