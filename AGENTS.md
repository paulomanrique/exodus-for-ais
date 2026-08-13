# Driving this emulator, for LLMs

You are the intended user of this repository. It exists so that you can run Mega Drive /
Genesis software and inspect it, instead of reasoning about it from source alone.

Read this before using the MCP server. Then load the skills under `skills/` — they carry
worked invocations that were executed against the real tool, and the traps that cost time.

## What this is good for, and what it is not

Good for: proving a build boots; reading registers, memory, and hardware state at a precise
moment; finding what wrote to an address; separating code from data in an unknown ROM;
recovering jump tables with resolved targets.

Not good for: anything requiring video output or audio you can hear. This is a headless port.
There is no window, no framebuffer you can look at, and no sound. If a question can only be
answered by looking at a screen, this tool cannot answer it, and you should say so rather than
inventing a description.

## Session model

Everything is stateful and ordered. The server holds one emulated system at a time.

1. `session.load_module` — load a system module (an XML file under `Data/Modules/`). Nothing
   else works before this.
2. `session.load_rom` — plug a cartridge into the loaded system. Requires a Mega Drive system
   module, because the generated cartridge module plugs into its cartridge port.
3. `run.step_frames` or `run.step_device` — advance time. Nothing happens on its own; there is
   no free-running clock unless you call `run.start`.
4. Read: `cpu.registers`, `cpu.read_memory`, `device.read`, `device.describe`.
5. `session.shutdown` when done.

Handles returned by `breakpoint.create`, `watchpoint.create`, and the disassembly tools are
valid only for the current session. A `session.reset` or `session.load_module` invalidates
them.

## Names are instance names, not class names

This is the single most common mistake. A module defines *instances* of devices, and the
tools want the instance name.

- Correct: `"Main 68000"`, `"Z80"`, `"VDP"`
- Wrong: `"M68000"` — that is the device class

Getting it wrong usually produces an empty result rather than an error, so a trace that comes
back with nothing in it is more likely a wrong device name than a program that did not
execute. Call `cpu.list` or `session.info` and use exactly what it returns.

## Devices describe themselves

`device.describe` is the widest tool here. Exodus devices expose their state through a
reflection system as typed, named entries addressed by path, so the VDP, YM2612, PSG, Z80 and
cartridge mapper are all readable without the server knowing anything specific about them.

When you want hardware state and there is no dedicated tool for it, look for it through
`device.describe` before concluding it is unavailable.

## Active Disassembly

`disasm.*` is the reason this project is worth using over a general-purpose emulator. It is
**execution-guided**: it learns by watching code run, so coverage depends on what you exercise.

The workflow is `disasm.start`, run the program through the paths you care about, then
`disasm.analyze` and `disasm.export`.

Two things to hold on to:

- Every region is marked `observed` or `predicted`. `observed` means the emulator watched it
  execute. `predicted` is inference. When you report findings, keep that distinction — it is
  the difference between evidence and a guess, and dropping it makes your output untrustworthy.
- Coverage is only as good as the run. A ROM stepped for two frames has seen the boot path and
  nothing else. If you need a routine mapped, drive the program until it executes.

## Traces

`trace.enable` starts an instruction log; `trace.get` reads it. The log is a **ring buffer**:
a run that overflows it loses the *start*, not the end. Set the length above the number of
records you intend to capture, or the beginning of the run is silently discarded and any
comparison you make will not line up.

Tracing is not free. Leave it disabled unless you are using it.

## Determinism, and why it matters

The same module, the same ROM, and the same frame count produce the same trace, byte for byte.
That is verified across two compilers and two operating systems — see the equivalence gate in
`tests/equivalence/`.

Use it. When you change something and behaviour changes, a diff of two traces tells you the
exact instruction where the runs diverged, which is a far stronger signal than observing that
"it seems different now".

## Reporting honestly

- Distinguish what you measured from what you inferred. `observed` and `predicted` exist for
  exactly this reason.
- If a tool returns nothing, say it returned nothing. An empty trace is a result, and the usual
  cause is a wrong device name — check that before concluding the program is broken.
- Quote real output rather than paraphrasing it. Addresses, register values and cycle counts
  are the point.
- If you could not verify something, say which thing and why.

## You supply the software

No ROMs, BIOS images, or disc images ship with this repository, and none should ever be
committed to it. Point the tools at your own files, and keep derived data — extracted assets,
converted art, dumps — out of the repository too: material derived from a commercial game is
still that game's material.
