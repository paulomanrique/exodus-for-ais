#!/usr/bin/env python3
"""End to end test for cartridge loading, over both binaries.

Three stages, each of which is a separate claim:

  1. exodus-probe loads a ROM-capable module without the CreateGlobalExtension
     error that used to reject every such module outright.

  2. exodus-probe loads the generated test cartridge and the 68000 executes it.
     The proof is a pair of traces: without a cartridge the CPU walks the
     zero-filled address space executing "ORI.b #0, D0" forever, and with one it
     executes the exact instruction sequence make_test_rom.py laid down. That
     contrast is the whole test, so both traces are taken.

  3. The same cartridge goes in over MCP through session.load_rom, the machine
     runs, and the values the program wrote to work RAM are read back.

Stage 3 reuses the MCP client from mcp/tests/session_test.py rather than
reimplementing the protocol.

Run it through tests/rom/build_and_run.sh.
"""

import argparse
import os
import subprocess
import sys

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.abspath(os.path.join(SCRIPT_DIR, "..", ".."))
sys.path.insert(0, os.path.join(REPO_ROOT, "mcp", "tests"))

from session_test import Checker, Client, Failure  # noqa: E402

import make_test_rom  # noqa: E402

# The first instructions of the test cartridge, as the 68000's own disassembler
# renders them. Taken from make_test_rom.py's program, not from a recorded run:
# the point is to check the CPU against the prediction.
EXPECTED_OPENING_TRACE = [
    ("200", "MOVE", "#$2700, SR"),
    ("204", "LEA", "$00000280, A0"),
    ("20A", "LEA", "$00000300, A6"),
    ("210", "MOVEQ", "#0, D0"),
    ("212", "MOVEQ", "#0, D1"),
    ("214", "MOVEQ", "#0, D3"),
    ("216", "MOVEQ", "#0, D5"),
    ("218", "MOVE.b", "(A6,D0.w), D1"),
    ("21C", "MOVE.w", "D0, D2"),
    ("21E", "ADD.w", "D2, D2"),
    ("220", "MOVE.w", "(A0,D2.w), D2"),
    ("224", "JMP", "(A0,D2.w)"),
    ("400", "ADD.w", "D1, D3"),
]

# Every address the program can reach. If the trace visits something outside
# this set the CPU has gone somewhere it should not have, most likely the trap
# handler at 0x4B0 after an unexpected exception.
EXPECTED_ADDRESSES = {
    0x200, 0x204, 0x20A, 0x210, 0x212, 0x214, 0x216,
    0x218, 0x21C, 0x21E, 0x220, 0x224,
    0x400, 0x402, 0x420, 0x422, 0x426, 0x428,
    0x440, 0x442, 0x460, 0x462,
    0x480, 0x482, 0x486, 0x48A, 0x490, 0x496, 0x498, 0x49A,
    0x4A0, 0x4A2,
}

MODULE_SYSTEM = "Data/Modules/Sega Mega Drive 1600.xml"
MODULE_ROM_LOADER = "Data/Modules/Sega Mega Drive ROM Loader.xml"

ADDR_RESULT = 0x00FF0000
ADDR_PASS_COUNT = 0x00FF0004


def read_trace(path):
    """Returns the trace dump as a list of (address, opcode, args) tuples."""
    entries = []
    with open(path, "r") as stream:
        for line in stream:
            if line.startswith("#") or not line.strip():
                continue
            fields = line.rstrip("\n").split("\t")
            if len(fields) < 4:
                continue
            entries.append((fields[1], fields[2], fields[3]))
    return entries


def run_probe(probe, checker, description, arguments):
    result = subprocess.run(
        [probe] + arguments, cwd=REPO_ROOT, capture_output=True, text=True
    )
    if result.returncode != 0:
        checker.check(
            False, description,
            f"exit {result.returncode}\n          {result.stdout.strip()[-600:]}"
            f"\n          {result.stderr.strip()[-600:]}",
        )
        return None
    checker.check(True, description)
    return result.stdout


# ------------------------------------------------------------------ stage 1
def check_module_loads(probe, checker):
    print("-- a ROM-capable module loads")
    output = run_probe(
        probe, checker, "exodus-probe loads the ROM Loader module",
        ["--frames", "1", "--no-mkdir", MODULE_ROM_LOADER],
    )
    if output is None:
        return
    checker.check(
        "CreateGlobalExtension failed" not in output,
        "the module loads without a CreateGlobalExtension failure",
    )
    checker.check(
        "Successfully registered extension MegaDriveROMLoader" in output,
        "MegaDriveROMLoader is registered",
    )


# ------------------------------------------------------------------ stage 2
def check_execution(probe, checker, rom_path, work_dir):
    print("-- the 68000 executes code from the cartridge")

    # Without a cartridge the CPU reads its reset vector out of zero-filled
    # address space and walks it forever. This is the baseline the contrast is
    # measured against, and it is captured rather than assumed.
    bare_trace_path = os.path.join(work_dir, "trace-no-rom.txt")
    output = run_probe(
        probe, checker, "exodus-probe runs the system module with no cartridge",
        ["--frames", "1", "--no-mkdir", "--trace-dump", bare_trace_path,
         "--trace-length", "64", "--trace-device", "Main 68000", MODULE_SYSTEM],
    )
    if output is not None:
        bare_trace = read_trace(bare_trace_path)
        checker.check(bool(bare_trace), "a trace was captured without a cartridge")
        checker.check(
            all(entry[1] == "ORI.b" and entry[2] == "#0, D0" for entry in bare_trace),
            "without a cartridge the CPU only ever executes ORI.b #0, D0 out of zeros",
            f"saw {sorted({entry[1] for entry in bare_trace})}",
        )

    trace_path = os.path.join(work_dir, "trace-rom.txt")
    output = run_probe(
        probe, checker, "exodus-probe loads the cartridge and runs it",
        ["--frames", "1", "--rom", rom_path, "--trace-dump", trace_path,
         "--trace-device", "Main 68000", MODULE_SYSTEM],
    )
    if output is None:
        return
    checker.check("rom:" in output, "the probe reports the cartridge it loaded")

    trace = read_trace(trace_path)
    checker.check(len(trace) > 100, "the cartridge run produced a substantial trace")

    opening = trace[:len(EXPECTED_OPENING_TRACE)]
    checker.equal(
        opening, EXPECTED_OPENING_TRACE,
        "execution starts at the cartridge reset vector and matches the assembled program",
    )

    executed = {int(entry[0], 16) for entry in trace}
    checker.equal(
        sorted(executed), sorted(EXPECTED_ADDRESSES),
        "every instruction in the program executes, and nothing outside it does",
    )

    # The subroutine is reached by BSR and left by RTS, so a working stack in
    # work RAM is part of what this proves.
    checker.check(
        any(entry[1] == "RTS" for entry in trace),
        "the BSR/RTS subroutine is entered and returns",
    )
    checker.check(
        any(entry[1] == "JMP" for entry in trace),
        "the jump table dispatch executes",
    )


# ------------------------------------------------------------------ stage 3
def check_mcp(daemon, checker, rom_path):
    print("-- the same cartridge through MCP")
    client = Client([daemon, "--base-path", REPO_ROOT], cwd=REPO_ROOT)
    try:
        client.send(
            "initialize",
            {"protocolVersion": "2025-06-18", "capabilities": {},
             "clientInfo": {"name": "exodus-rom-test", "version": "1.0"}},
        )
        client.send("notifications/initialized", notification=True)

        response = client.send("tools/list")
        tool_names = {tool["name"] for tool in response["result"]["tools"]}
        checker.check("session.load_rom" in tool_names, "tools/list includes session.load_rom")

        # Loading a ROM with no system to put it in has to fail, and has to say
        # what is missing rather than leaving the caller guessing.
        structured, is_error = client.call_tool("session.load_rom", {"path": rom_path})
        checker.check(is_error, "session.load_rom fails when no module is loaded")
        checker.check(
            "session.load_module" in structured.get("error", ""),
            "the failure names the tool to call first",
            structured.get("error", ""),
        )

        client.call_ok(checker, "session.load_module", {"path": MODULE_SYSTEM})
        before = client.call_ok(checker, "session.info")
        handles_before = {device["handle"] for device in before.get("devices", [])}

        structured, is_error = client.call_tool("session.load_rom", {"path": "/nonexistent/nope.bin"})
        checker.check(is_error, "session.load_rom fails on a file that does not exist")
        # A failing tool's payload is kept under "details", which is where the
        # event log carrying the loader's own diagnosis ends up.
        event_log = structured.get("details", {}).get("event_log", [])
        checker.check(bool(event_log), "the failure carries the emulation core's event log")
        checker.check(
            any("Could not read ROM header data" in entry.get("text", "") for entry in event_log),
            "the event log says the header could not be read",
            str(event_log),
        )

        loaded = client.call_ok(checker, "session.load_rom", {"path": rom_path})
        checker.equal(loaded.get("path"), rom_path, "session.load_rom echoes the cartridge path")
        checker.check(
            len(loaded.get("added_devices", [])) >= 1,
            "session.load_rom reports the devices the cartridge brought",
        )
        checker.check(
            any(device["class_name"] == "ROM16" for device in loaded.get("added_devices", [])),
            "the cartridge contributed a ROM16 device",
        )
        checker.equal(loaded.get("handles_invalidated"), False, "existing handles stay valid")
        checker.equal(
            loaded.get("run", {}).get("state"), "stopped",
            "the session is left stopped and readable",
        )

        after = client.call_ok(checker, "session.info")
        handles_after = {device["handle"] for device in after.get("devices", [])}
        checker.check(
            handles_before <= handles_after,
            "every device handle issued before the cartridge went in still resolves",
        )

        # Run long enough for the program to complete several passes and publish
        # its results. One frame is far more than enough.
        client.call_ok(checker, "run.step_frames", {"frames": 1})

        status = client.call_ok(checker, "run.status")
        pcs = {processor["instance_name"]: processor["pc"] for processor in status.get("processors", [])}
        checker.check(
            0x200 <= pcs.get("Main 68000", 0) <= 0x4A2,
            "the 68000 is executing inside the cartridge program",
            f"pc = {pcs.get('Main 68000')!r}",
        )

        result = client.call_ok(
            checker, "cpu.read_memory",
            {"device": "Main 68000", "address": ADDR_RESULT, "length": 8},
        )
        data = result.get("bytes", [])
        checker.equal(len(data), 8, "eight bytes were read back from work RAM")
        if len(data) == 8:
            accumulator = int.from_bytes(bytes(data[0:4]), "big")
            pass_count = int.from_bytes(bytes(data[4:8]), "big")
            # The end-of-pass accumulator alternates 2, 0, 2, 0 ... and the pass
            # counter is whatever pass last finished. Both are predictions from
            # the program, not recordings of it.
            checker.check(
                accumulator in (0, 2),
                "the accumulator the program published is one of its two predicted values",
                f"got {accumulator}",
            )
            checker.check(
                pass_count > 0,
                "the program completed at least one pass",
                f"got {pass_count}",
            )
            checker.equal(
                accumulator, 2 if (pass_count % 2) == 0 else 0,
                "the published accumulator matches the pass it belongs to",
            )

        # Disassembling the entry point should agree with what was assembled.
        disassembly = client.call_ok(
            checker, "cpu.disassemble",
            {"device": "Main 68000", "address": 0x200, "count": 3},
        )
        mnemonics = [line.get("mnemonic") for line in disassembly.get("instructions", [])]
        checker.equal(mnemonics, ["MOVE", "LEA", "LEA"], "the cartridge disassembles as it was assembled")

        check_active_disassembly(client, checker)

        client.call_ok(checker, "session.shutdown")
    except Failure as error:
        checker.check(False, "the MCP session ran to completion", str(error))
    finally:
        client.close()


# ------------------------------------------------------------------ stage 4
def check_active_disassembly(client, checker):
    """Active Disassembly against the structures the cartridge was built to have.

    This is the first time that analysis has run against anything but a
    zero-filled address space, because with no cartridge the CPU never reads a
    data table and never takes a computed jump. The jump table and the data
    table exist in this ROM specifically to give it something to find.
    """
    print("-- Active Disassembly over the cartridge")
    # Back to power-on first, so that recording covers the initialization block
    # as well as the loop. Those instructions run once, at reset, and would
    # otherwise be missing from an analysis started after the machine had run.
    client.call_ok(checker, "session.reset")
    client.call_ok(checker, "disasm.configure", {
        "device": "Main 68000",
        "detect_offsets": True,
        "detect_jump_tables": True,
        "detect_data": True,
        "detect_data_arrays": True,
        "label_substitution": True,
        "minimum_array_entry_count": 3,
    })
    client.call_ok(checker, "disasm.start", {"device": "Main 68000", "clear": True})
    client.call_ok(checker, "run.step_frames", {"frames": 1})
    client.call_ok(checker, "disasm.stop", {"device": "Main 68000"})
    client.call_ok(checker, "disasm.analyze", {"device": "Main 68000"})

    export = client.call_ok(checker, "disasm.export", {
        "device": "Main 68000", "format": "json", "max_regions": 512,
    })

    regions = export.get("regions", [])
    code_starts = {region["start"] for region in regions if region["kind"] == "code"}
    checker.equal(
        sorted(code_starts), sorted(EXPECTED_ADDRESSES),
        "every executed instruction is recovered as code, and nothing else is",
    )

    # The data table, indexed through MOVE.B (A6,D0.W),D1. Only the four entries
    # the program actually touches are observed, which is exactly right for
    # execution-guided analysis: the rest was never read.
    arrays = [region for region in regions if region["kind"] == "array"]
    checker.equal(len(arrays), 1, "one data array is recovered")
    if arrays:
        array = arrays[0]
        checker.equal(array["start"], 0x300, "the data array is the table at 0x300")
        checker.equal(array["entry_size"], 1, "the data array is recovered as bytes")
        checker.equal(array["entry_count"], 4, "the four entries the program indexed are recovered")

    tables = {table["start"]: table for table in export.get("jump_tables", [])}
    checker.check(0x280 in tables, "the jump table at 0x280 is recovered", str(sorted(tables)))
    if 0x280 in tables:
        table = tables[0x280]
        checker.equal(table["entry_count"], 4, "the jump table has four entries")
        checker.equal(table["entry_size"], 2, "the jump table entries are words")
        checker.equal(table["relative"], True, "the jump table is recognised as holding relative offsets")
        checker.equal(table["base_address"], 0x280, "the offsets are resolved against the table's own base")
        checker.equal(
            [target["target"] for target in table["targets"]],
            [0x400, 0x420, 0x440, 0x460],
            "every jump table entry resolves to the handler it dispatches to",
        )
        checker.equal(table["targets_in_code"], 4, "all four targets are classified as code")

    # The 68000's reset vectors are read as a pair of longwords at address zero,
    # so the analysis sees them as a two-entry absolute table. The second entry
    # is the entry point, which is a genuine code target.
    if 0x000 in tables:
        vectors = tables[0x000]
        targets = [target["target"] for target in vectors["targets"]]
        checker.equal(targets, [0x00FFFE00, 0x200], "the reset vectors resolve to the initial SSP and PC")


def check_sram(daemon, checker, rom_path):
    """A cartridge declaring 32 KB of SRAM gets 32 KB: two bytes 512 apart
    (the loader once mapped every SRAM through A1-A9, 512 bytes repeated) and
    one near the top of the region keep what was written to each."""
    print("-- backup RAM the size the header declares")
    client = Client([daemon, "--base-path", REPO_ROOT], cwd=REPO_ROOT)
    try:
        client.send(
            "initialize",
            {"protocolVersion": "2025-06-18", "capabilities": {},
             "clientInfo": {"name": "exodus-rom-test", "version": "1.0"}},
        )
        client.send("notifications/initialized", notification=True)
        client.call_ok(checker, "session.load_module", {"path": MODULE_SYSTEM})
        client.call_ok(checker, "session.load_rom", {"path": rom_path})
        cells = [("0x200001", 0x11), ("0x200401", 0x22), ("0x20FFFF", 0x33)]
        for address, value in cells:
            client.call_ok(checker, "cpu.write_memory", {"device": "Main 68000", "address": address, "bytes": [value]})
        for address, value in cells:
            read_back = client.call_ok(checker, "cpu.read_memory", {"device": "Main 68000", "address": address, "length": 1})
            checker.equal(read_back.get("bytes"), [value], f"SRAM at {address} keeps its own byte")
    finally:
        client.close()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--probe", required=True)
    parser.add_argument("--daemon", required=True)
    parser.add_argument("--work-dir", required=True)
    options = parser.parse_args()

    os.makedirs(options.work_dir, exist_ok=True)
    rom_path = os.path.join(options.work_dir, "exodus-test-cartridge.bin")
    with open(rom_path, "wb") as stream:
        stream.write(make_test_rom.build_rom())

    checker = Checker()
    checker.check(os.path.getsize(rom_path) == make_test_rom.ROM_SIZE, "the test cartridge was generated")

    check_module_loads(options.probe, checker)
    check_execution(options.probe, checker, rom_path, options.work_dir)
    check_mcp(options.daemon, checker, rom_path)

    sram_rom_path = os.path.join(options.work_dir, "exodus-test-cartridge-sram.bin")
    with open(sram_rom_path, "wb") as stream:
        stream.write(make_test_rom.build_rom(sram=True))
    check_sram(options.daemon, checker, sram_rom_path)

    print()
    print(f"  {checker.passed}/{checker.passed + checker.failed} checks passed")
    if checker.failed:
        print(f"  {checker.failed} check(s) FAILED:")
        for failure in checker.failures:
            print(f"    - {failure}")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
