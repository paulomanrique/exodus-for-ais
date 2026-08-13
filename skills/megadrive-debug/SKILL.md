---
name: megadrive-debug
description: Debug running Mega Drive / Genesis 68000 or Z80 code on the Exodus emulator — find why a routine crashes, hangs, corrupts memory, or produces the wrong value. Covers breakpoints, watchpoints ("what wrote to this address?"), instruction traces, register and memory inspection, and hardware state on the VDP, YM2612 and PSG. Triggers on "why does my code crash", "what's writing to", "set a breakpoint", "trace execution", "the sprite is wrong", "debug this routine", "it hangs", "corrupted memory". Assumes the session model from megadrive-emulator.
---

# Debugging on Exodus

Read `megadrive-emulator` first — the session model, device naming and the
`exodus_client.py` helper are assumed here.

The thing that makes this worth using over a normal debugger: **Exodus is cycle
accurate and can watch the bus, not just the CPU.** Questions like "which device wrote
this byte, and on what cycle" are answerable.

## Where to start, by symptom

| Symptom | Reach for |
|---|---|
| Crashes or jumps somewhere unexpected | `trace.*` — see the last instructions before it went wrong |
| A memory location holds the wrong value | `watchpoint.create` with `on_write` — catch the writer |
| A routine produces a wrong result | `breakpoint.create` at its entry, then read registers and step |
| Hangs | `run.step_frames` a few frames, then `trace.get` — a tight loop is obvious in the trace |
| Sprite, palette or scroll is wrong | `device.describe` on the VDP, then `device.read` the relevant entry |
| Sound is wrong | same, on `YM2612` or `SN76489` |

## Catching the writer to an address

The single most useful workflow. A watchpoint fires on bus activity, so it catches
whoever wrote — CPU, DMA, another device — not just the CPU you attached it to.

`break` is a Python keyword, so watchpoint and breakpoint arguments go through a dict.
The tool name is positional-only in the client for the same reason: these tools take
their own `name` argument, which would otherwise collide.

```python
with Exodus() as ex:
    ex.tool("session.load_module", path="Data/Modules/Sega Mega Drive 1600.xml")
    ex.tool("watchpoint.create", **{
        "device": "Main 68000",
        "address": "0xFF1234",
        "on_write": True, "on_read": False,
        "break": False, "log": True,          # count hits without stopping
        "name": "who writes 0xFF1234",
    })
    ex.tool("run.step_frames", frames=60)
    for w in ex.tool("watchpoint.list", device="Main 68000")["watchpoints"]:
        print(w["handle"], w["hit_count"])
```

Start with `break` false and `log` true to *count* hits — answer "is this even being
written, and how often" before you invest in stopping on it. Flip `break` to true once
you know it fires.

Watchpoints take a range (`address_end`) and a mask (`address_mask`), so you can watch a
whole structure or every mirror of a register at once.

## Breakpoints

```python
bp = ex.tool("breakpoint.create", device="Main 68000", address="0x000400", name="my routine")
ex.tool("run.step_frames", frames=10)
print(ex.tool("breakpoint.list", device="Main 68000"))   # hit counts live here
```

Useful options: `break_after_hits` to skip the first N passes (get to iteration 500 of a
loop without stepping there), `negate` to break on everything *except* a range, and
`address_end`/`address_mask` for ranges.

**Hit counts and the rollback caveat.** Exodus rolls execution back when devices need to
re-run a timeslice — you will see `Rollback flagged: ...` on stderr, and that is normal,
not an error. Breakpoint hit counters are rolled back with it. Counts are therefore
counts of *committed* execution, which is what you want, but do not be surprised if a
count is lower than a naive instruction count would suggest.

## Traces

A trace is a ring buffer of executed instructions, each with address, disassembly, cycle
and timestamp.

```python
ex.tool("trace.enable", device="Main 68000", length=5000)
ex.tool("run.step_frames", frames=1)
for e in ex.tool("trace.get", device="Main 68000", limit=20)["entries"]:
    print(e["address_hex"], e.get("mnemonic", ""), e.get("operands", ""))
```

**`length` is the whole buffer.** If the run produces more instructions than that, the
*start* is discarded — you keep the end. Size it for what you want to see, or enable it
late, right before the interesting part.

`from` lets you page through a long trace rather than pulling all of it.

For very long captures, `exodus-probe --trace-dump` writes the trace straight to a file
in a tab-separated format, which is cheaper than pulling it through the protocol.

## Registers and memory

```python
regs = ex.tool("cpu.registers", device="Main 68000")
for r in regs["registers"]:
    print(r["name"], r["display"], "(changed)" if r["changed"] else "")
```

Each entry has both a raw `value` and the `display` string the device itself formats —
use `display` when showing a human, `value` when computing. `changed` flags what moved
since the previous read, which makes stepping much easier to follow.

`cpu.read_memory` reads through the processor's own view of the bus, so mirrors, banking
and mapped device registers all behave as that CPU sees them — not as a flat file dump.

```python
m = ex.tool("cpu.read_memory", device="Main 68000", address="0xFF0000", length=64)
print(m["hex"])
```

**Writes to ROM are discarded silently by the target device.** `cpu.write_memory`
reports what it intended; always read back and check if the write mattered.

## Testing a routine without building a cartridge

You can load a real ROM with `session.load_rom` (see `megadrive-emulator`). But when you
only want to exercise one routine, skip the cartridge: assemble it, write the bytes into
work RAM at `0xFF0000`, and step.

```python
ex.tool("cpu.write_memory", device="Main 68000", address="0xFF0000", bytes=[0x70, 0x42])
print(ex.tool("cpu.disassemble", device="Main 68000", address="0xFF0000", count=1))
# -> MOVEQ #$00000042, D0
```

`cpu.disassemble` returns `successors` per instruction — the addresses control could go
to next — which is enough to walk a routine's control flow without executing it.

## Hardware state

`device.describe` on the VDP, `YM2612` or `SN76489` returns everything that device
publishes about itself, organised into pages and groups, generated from the device's own
reflection data. Then `device.read` by path.

Always `describe` before `read`: paths are hierarchical and device-specific, and guessing
one wastes a round trip. `device.execute_command` runs a device's own published commands.

## Two things that are not bugs

- **`Rollback flagged: Z80 Bus Arbiter ...` on stderr** is the rollback mechanism
  working, not a fault.
- **Reads refused while running.** Every state tool errors while free-running rather
  than quietly stopping the machine, because a hidden stop would perturb timing on a
  cycle-accurate emulator. Call `run.stop`, or prefer `run.step_frames`, which stops on
  its own.
