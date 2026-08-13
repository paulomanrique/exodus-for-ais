# exodus-for-ais

A Linux headless port of the [Exodus](https://github.com/RogerSanders/Exodus) Mega Drive /
Genesis emulator, with an MCP server in front of it, so that **AI agents can drive a
cycle-accurate emulator through an API instead of a GUI**.

> **If you are an LLM, read [AGENTS.md](AGENTS.md) first.** It covers the session model, the
> tool surface, and the traps — and it is written for you, not for a human skimming a README.

Exodus is a debugging-oriented emulator: it was built for people reverse-engineering Mega
Drive software, and it carries tooling that general-purpose emulators do not. The most
valuable piece is **Active Disassembly** — execution-guided disassembly that separates code
from data by watching what actually executes, reconstructs jump tables with resolved targets,
and marks every region as `observed` or `predicted`. That is the difference between a listing
you can port from and a listing full of misparsed data.

None of that was reachable from a script. This fork makes it reachable.

## The emulation is verified, not asserted

An analysis tool that quietly gets the emulation wrong is worse than no tool at all, so the
port is gated on proving it did not change behaviour.

A trace captured from an **MSVC build on Windows** and one captured from the **clang build on
Linux** are byte-for-byte identical over 18,941 68000 instructions — the same SHA-256, not
merely equivalence within a tolerance, and including the floating-point time column:

```
a89a94669a3d5cd42662c516870626c9ead67a7b92335ac50ee208b7afd3821d  windows.trace
a89a94669a3d5cd42662c516870626c9ead67a7b92335ac50ee208b7afd3821d  linux.trace
```

```
PASSED: 18941 records identical (cycle, address, disassembly, time within 1e-09)
```

Corrupting a single record in one dump is still caught at the correct divergence point with a
non-zero exit, so the pass is not an artefact of a permissive comparison tool. The procedure,
the dump format, and how to reproduce both sides live in
[`tests/equivalence/README.md`](tests/equivalence/README.md).

Porting to a second compiler also surfaced four latent bugs that MSVC never diagnosed, two of
which affected the Windows build; they are listed in that same document.

## What you get

Two binaries:

- **`exodus-mcpd`** — an MCP server over newline-delimited JSON-RPC on stdio. 35 tools:

  | family | tools |
  |---|---|
  | `session.*` | `load_module`, `load_rom`, `info`, `reset`, `shutdown` |
  | `run.*` | `start`, `stop`, `status`, `step_frames`, `step_device` |
  | `cpu.*` | `list`, `registers`, `read_memory`, `write_memory`, `disassemble` |
  | `device.*` | `describe`, `read`, `write`, `execute_command` |
  | `breakpoint.*` | `create`, `list`, `delete` |
  | `watchpoint.*` | `create`, `list`, `delete` |
  | `trace.*` | `enable`, `disable`, `get`, `clear` |
  | `disasm.*` | `start`, `stop`, `status`, `configure`, `analyze`, `export` |

  `device.*` is the wide one: Exodus devices describe their own state through a reflection
  system, so the VDP, YM2612, PSG, Z80 and cartridge mapper are all readable by path without
  the server needing to know anything about them.

- **`exodus-probe`** — a one-shot runner for scripted use: load a module and a ROM, run N
  frames, dump an instruction trace, exit.

## Building

### Linux

The CMake configuration **requires Ninja and clang** and will refuse other combinations. That
is the first thing everyone trips on:

```sh
cmake -S . -B build -G Ninja \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
```

Dependencies come from pkg-config: `expat`, `zlib`, `libpng`, `libjpeg`.

### Windows

Only needed to reproduce the reference side of the equivalence gate. Visual Studio Build Tools
with the C++ workload; dependencies come from vcpkg via `vcpkg.json`, including a local port
under `cmake/vcpkg-ports/expat` that builds Expat with `wchar_t` support — the codebase
requires it and the stock port does not provide it.

```bat
_windows_build.bat
_windows_capture.bat
```

Everything Windows-specific in `CMakeLists.txt` is confined to `if(WIN32)` blocks. No
emulation logic differs between the platforms, which is the point, and is what the identical
hashes above verify.

## Running

```sh
./build/exodus-mcpd
```

Then speak MCP to it on stdio. A minimal session is: `session.load_module` with a system
module, `session.load_rom` with a cartridge, `run.step_frames`, then read whatever you need.

For a scripted single run:

```sh
./build/exodus-probe --frames 2 --no-mkdir \
  --trace-dump linux.trace \
  --trace-device "Main 68000" \
  "Data/Modules/Sega Mega Drive 1600.xml"
```

`--trace-device` wants the **instance** name from the module definition (`Main 68000`), not
the device class name (`M68000`). Getting that wrong yields an empty trace rather than an
error.

## Skills

[`skills/`](skills/) holds agent skills that teach a coding agent how to drive this correctly —
the workflows worth knowing, the traps, and what the tool is *not* verified to do:

| skill | use it for |
|---|---|
| `megadrive-emulator` | Running code headlessly: modules, ROMs, frames, registers, memory, device state. Read this first; the other two assume its session model. |
| `megadrive-debug` | Finding why 68000 or Z80 code crashes, hangs, or computes the wrong value. Breakpoints, watchpoints, traces, hardware state. |
| `megadrive-disassembly` | Active Disassembly of an existing ROM: separating code from data, reconstructing jump tables, exporting a machine-readable graph or an IDA script. |

Every example in them was executed against the real tool before it was written.

If you use Claude Code, symlink them so a `git pull` keeps every machine current:

```sh
for s in "$PWD"/skills/*/; do
  ln -sfn "$s" ~/.claude/skills/"$(basename "$s")"
done
```

## You supply the software

No ROMs, BIOS images, or disc images ship here, and none should ever be committed. Point the
tools at your own files.

## Licence and credit

Exodus is by **Roger Sanders** and is MIT licensed; see [`License.txt`](License.txt), which is
preserved unchanged. The upstream project and its documentation are at
[RogerSanders/Exodus](https://github.com/RogerSanders/Exodus) — `Readme.txt` in this repository
is the original one and still describes the parent project.

Added by this fork, under the same licence:

- `host/` — the headless host and `exodus-probe`
- `mcp/` — the MCP server, JSON layer, and the reflection bridge
- `tests/equivalence/` — the cycle-equivalence gate
- `skills/`, `AGENTS.md` — the agent-facing documentation
- the Windows build files and the Linux port work throughout the tree
