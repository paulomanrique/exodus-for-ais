# Cycle-equivalence gate

The Linux port is only worth anything if it emulates identically to the Windows
build. Everything downstream — Active Disassembly output, trace logs, the state an
AI agent reads over MCP — inherits its credibility from this one check. **An
analysis tool that quietly gets the emulation wrong is worse than no tool at all.**

This directory holds the comparison half of that gate. It is deliberately
independent of the emulator: it consumes trace dumps as files, so the Windows side
can be captured on a Windows machine and copied here.

## Why this is not paranoia

Porting this codebase to clang has already surfaced four latent bugs that MSVC
never diagnosed, two of which affect the Windows build today:

- `Stream::ConvertUnicodeCodePointToUTF32` never re-added the `0x10000` surrogate
  bias, so every astral code point was written wrong on the UTF-8 path.
- `HierarchicalStorageTree::SaveNode` emitted two attributes twice on a
  load-then-save cycle, producing XML the parser then refused to reload.
- `IMarshalSource`'s `std::array` specialization passed a template argument to a
  non-template function — accepted only because the specialization is never
  instantiated on Windows.
- `RandomTimeAccessBuffer`'s pointer overloads used `.` where they meant `->`,
  same reason.

Those were found because a different compiler instantiated code MSVC skipped. The
same reasoning applies to behaviour: differences that never surfaced under one
toolchain surface under another. This gate is how we find them before they end up
in a disassembly listing someone trusts.

## The dump format

One record per line, tab separated, no header. Lines beginning with `#` are
comments and are ignored.

```
<currentCycle>\t<address>\t<opcode>\t<args>\t<currentTime>
```

- `currentCycle` — decimal, from `IProcessor::TraceLogEntry::currentCycle`
- `address` — hexadecimal, no `0x` prefix, from `TraceLogEntry::address`
- `opcode`, `args` — from `disassemblyOpcode` and `disassemblyArgs`. May be empty;
  the tab separators must still be present.
- `currentTime` — decimal double, from `TraceLogEntry::currentTime`

`disassemblyComment` is deliberately **not** in the dump. It is descriptive text
rather than emulation state, and including it would make the comparison fail on
harmless wording changes.

## What must match, and what need not

| Field | Rule | Why |
|---|---|---|
| `currentCycle`, `address` | exact | This is the emulation ground truth. Any difference means the cores diverged, and everything after it is meaningless. |
| `opcode`, `args` | exact by default | Generated from the same tables on both platforms, so a difference is a real disassembly bug. `--ignore-disassembly` exists so a deliberate formatting change cannot mask a cycle divergence. |
| `currentTime` | tolerance, default `1e-9` | A double rendered as text. It derives from `currentCycle` and should agree, but compilers' float formatting can differ in the last digits. |

## Capturing a dump

Both sides must run **the same ROM, from the same reset state, for the same number
of cycles**, with trace logging and trace disassembly enabled
(`IProcessor::SetTraceEnabled(true)`, `SetTraceDisassemble(true)`), then serialize
`GetTraceLog()` in the format above.

Note that `SetTraceLength` bounds the in-memory log — set it at least as high as
the number of records you intend to capture, or the start of the run will be
silently discarded and the two dumps will not line up.

## Running the comparison

```sh
./compare_traces.py windows-reference.trace linux-candidate.trace
```

Exit status is 0 when the dumps agree, 1 otherwise. On an execution divergence the
tool prints the first differing record with the matching records that preceded it,
and stops — once the two runs are at different points in the program, later
differences are consequences rather than causes.

## Capturing on Linux

`exodus-probe` produces dumps in this format directly:

```sh
exodus-probe --frames 2 --no-mkdir \
  --trace-dump linux.trace \
  --trace-device "Main 68000" \
  "Data/Modules/Sega Mega Drive 1600.xml"
```

Omit `--trace-device` to trace the first processor found. Note that the name
wanted is the **instance** name from the module definition (`Main 68000`), not
the device class name (`M68000`).

## Status

**The Linux side is complete and self-verifying.** Two independent runs of the
same module produce byte-identical 18,941-record traces, and deliberately
corrupting one record is caught with the correct divergence point and a non-zero
exit.

**The gate itself is NOT satisfied.** What exists so far proves the Linux build is
deterministic against *itself*, which is necessary but says nothing about whether
it matches Windows. That needs a reference dump captured from a Windows build on
the same module for the same number of frames. Until then, no claim about
emulation correctness on Linux should be made.
