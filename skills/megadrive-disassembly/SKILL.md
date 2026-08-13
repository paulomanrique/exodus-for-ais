---
name: megadrive-disassembly
description: Reverse-engineer Mega Drive / Genesis code with Exodus Active Disassembly — execution-guided disassembly that separates code from data, reconstructs jump tables, detects offset and data arrays, and generates labels. Use when you need to understand an existing ROM, map a routine, find what a jump table dispatches to, or produce a disassembly to port from. Triggers on "disassemble this ROM", "what does this code do", "find the jump table", "separate code from data", "reverse engineer", "active disassembly", "map the ROM", "export to IDA". Assumes the session model from megadrive-emulator.
---

# Active Disassembly

Read `megadrive-emulator` first — the session model and the `exodus_client.py` helper
are assumed here.

## Why this beats a static disassembler

A static disassembler has to guess where code ends and data begins, and on a Mega Drive
ROM it guesses wrong constantly: jump tables look like code, graphics look like
instructions, and a single misalignment desynchronises everything after it.

Exodus disassembles by **watching the CPU actually execute**. What gets called code is
what ran. Every classification carries a `confidence`:

- **`observed`** — the CPU really executed or read this. Ground truth.
- **`predicted`** — inferred by following branches out of observed code, or by heuristic.

There is no third level and no percentage. Two epistemic states, honestly labelled.

## The pipeline

Recording and analysis are separate steps, and the order matters.

```python
with Exodus() as ex:
    ex.tool("session.load_module", path="...")

    # 1. Configure BEFORE starting. Enabling sizes an array from the range.
    ex.tool("disasm.configure", device="Main 68000",
            start="0x000000", end="0x400000",     # a 4MB cartridge
            explore_code_paths=True,
            label_substitution=True,
            detect_jump_tables=True,
            detect_offsets=True,
            detect_data=True)

    # 2. Record while the machine runs. Exercise the code you care about here.
    ex.tool("disasm.start", device="Main 68000", clear=True)
    ex.tool("run.step_frames", frames=600)
    ex.tool("disasm.stop", device="Main 68000")

    # 3. Analyze, then export.
    ex.tool("disasm.analyze", device="Main 68000")
    graph = ex.tool("disasm.export", device="Main 68000", format="json", max_regions=500)
```

**The recording range must cover where the CPU actually is.** This is the most common
way to get an empty result: an empty or inverted range records nothing, and a range that
does not include the executing addresses records nothing either. Check
`disasm.status` — if `recorded_items` is 0 after running, the range is wrong, not the
tool. `cpu.list` gives you the current PC.

**Coverage is everything.** The analysis only knows about code that ran. If a routine is
only reached from a menu you never opened, it is not in the output. Drive the emulator
through the paths you care about — that is the work, and it is what makes this method
strong rather than a limitation of it.

`explore_code_paths` is the multiplier: it follows branches out of observed code into
code that never executed, turning a thin trace into a map. Those regions come back as
`predicted`.

## Output formats

| Format | Use |
|---|---|
| `json` | **From a program.** Flat address-sorted regions, reconstructed jump tables, labels with cross-references. |
| `asm` | An assembly listing to read or to start a port from. Needs `path`. |
| `text` | Human-readable annotated listing. Needs `path`. |
| `idc` | IDA Pro script — apply Exodus's findings to an IDA database. Needs `path`. |

For `json`, pass `path` to write the whole graph to a file and `max_regions` to cap what
comes back inline. A real ROM produces megabytes; do not pull it all through the
protocol by accident.

## The JSON schema

`exodus.disassembly/1`:

```json
{
  "schema": "exodus.disassembly/1",
  "processor": { "byte_bit_count": 8, "pc_width": 32, "address_bus_mask": 16777215 },
  "analysis": {
    "start": 0, "start_hex": "0x000000",
    "end": 262144, "end_hex": "0x040000",
    "recorded_items": 50909,
    "counts": { "code": 50907, "predicted_code": 14628, "offset": 0, "data": 0, "label": 0 }
  },
  "regions": [
    { "kind": "code", "start": 0, "start_hex": "0x000000", "confidence": "observed" }
  ]
}
```

The response also carries, at top level: `jump_tables`, `labels`, `totals`
(`regions`, `regions_returned`, `jump_tables`, `labels`), `truncated` plus
`truncated_note` when `max_regions` cut the inline list, and `parse` — see below.

`regions` is **flat and address-sorted**, not a tree — a ROM is read linearly, and a flat
list is windowable and diffable between runs. Diffing two exports is a good way to see
what a new code path touched.

Note `totals.regions` versus `totals.regions_returned`: the first is what the analysis
found, the second is what fitted inside `max_regions`. Reading only the second and
concluding the ROM is small is an easy mistake.

Jump tables come back with their targets already resolved out of live emulator memory,
with sign extension applied, and classified by where those targets land. Exodus itself
only emits individual offset entries; the tables are reconstructed on top.

Cross-check `counts` against what you got in `regions`: they are produced by different
paths, so agreement is real evidence the export is complete.

## Honest limits

**Jump tables and data arrays are verified, but against one small ROM.** A purpose-built
test cartridge (`tests/rom/make_test_rom.py` in the repo) proves the pipeline end to end:
a 4-entry relative jump table at `0x280` comes back with all four targets resolved to the
right handler addresses and classified as code, the reset vectors are recovered as an
absolute table, and a data array is found with the right entry size. That is real
evidence, not a claim — but it is one ROM, hand-built to be easy. Real ROMs to test against are in the user's
library at `$ROM_ROOT` (`No-Intro` for cartridges); never commit one. Spot-check a table's
targets with `cpu.read_memory` and `cpu.disassemble` before building on it, and report
anything wrong rather than working around it.

**Text-data detection and unobserved-code prediction have never produced output.** In the
test ROM nothing reads the header strings and every region came back `observed`, so
`detect_text_data` and the `predicted` path are untested against real data.

**SRAM-backed cartridges are the least tested loader path.** If your ROM has battery
save RAM, verify the mapping before trusting an analysis of it.

**The analysis is reconstructed by parsing Exodus's own text export.** The underlying
data lives in a private field with no accessor on the public interface. The export
reports this honestly under `parse`: **check `parse.lines_skipped` and
`parse.sections_unknown` are both 0.** If they are not, the graph is incomplete and the
numbers are lying to you. `parse.source` names what was parsed.

**Predicted is not observed.** `explore_code_paths` is genuinely useful and genuinely
speculative. When it matters, re-run with the code path actually exercised and see
whether `predicted` becomes `observed`.
