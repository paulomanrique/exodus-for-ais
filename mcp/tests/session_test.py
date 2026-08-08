#!/usr/bin/env python3
"""Scripted MCP session against a real exodus-mcpd.

Starts the daemon as a subprocess, speaks JSON-RPC 2.0 over its stdio exactly as an MCP
client would, and asserts the responses. Nothing is mocked: the module is loaded, the
Mega Drive really executes, and every value checked here came out of the emulation core.

The session follows the order an agent would actually work in:

    initialize -> tools/list -> load module -> inspect devices -> step -> read state
    -> breakpoints -> trace -> device reflection -> active disassembly -> shut down

Run it through mcp/tests/build_and_run.sh, which builds the unit tests first.
"""

import argparse
import json
import os
import subprocess
import sys
import time

# The daemon runs one request at a time and a step of several frames is genuinely slow, so
# the read timeout is generous. It exists to turn a hang into a failure, not to measure
# performance.
RESPONSE_TIMEOUT_SECONDS = 300


class Failure(Exception):
    pass


class Checker:
    """Collects check results so that one failure does not hide the rest."""

    def __init__(self):
        self.passed = 0
        self.failed = 0
        self.failures = []

    def check(self, condition, description, detail=""):
        if condition:
            self.passed += 1
        else:
            self.failed += 1
            message = f"  FAIL  {description}"
            if detail:
                message += f"\n          {detail}"
            print(message, flush=True)
            self.failures.append(description)
        return bool(condition)

    def equal(self, actual, expected, description):
        return self.check(
            actual == expected, description, f"expected {expected!r}, got {actual!r}"
        )


class Client:
    """A minimal MCP client over the daemon's stdio."""

    def __init__(self, command, cwd):
        self.process = subprocess.Popen(
            command,
            cwd=cwd,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            # The emulation core writes diagnostics to wcout from device threads, and the
            # daemon redirects those to stderr. Capturing stderr separately is what proves
            # the protocol stream stayed clean.
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
        )
        self.next_id = 0

    def send(self, method, params=None, notification=False):
        message = {"jsonrpc": "2.0", "method": method}
        if params is not None:
            message["params"] = params
        if not notification:
            self.next_id += 1
            message["id"] = self.next_id
        self.process.stdin.write(json.dumps(message) + "\n")
        self.process.stdin.flush()
        if notification:
            return None
        return self._read_response(message["id"])

    def send_raw(self, text):
        self.process.stdin.write(text + "\n")
        self.process.stdin.flush()
        return self._read_line()

    def _read_line(self):
        deadline = time.time() + RESPONSE_TIMEOUT_SECONDS
        while time.time() < deadline:
            line = self.process.stdout.readline()
            if line == "":
                raise Failure("the daemon closed its output stream unexpectedly")
            line = line.strip()
            if line:
                return line
        raise Failure(f"no response within {RESPONSE_TIMEOUT_SECONDS}s")

    def _read_response(self, expected_id):
        line = self._read_line()
        try:
            response = json.loads(line)
        except json.JSONDecodeError as error:
            raise Failure(
                f"response was not valid JSON ({error}); this usually means something "
                f"wrote to stdout alongside the protocol. Line was: {line[:400]!r}"
            )
        if response.get("id") != expected_id:
            raise Failure(f"expected a response to id {expected_id}, got {response.get('id')!r}")
        return response

    def call_tool(self, name, arguments=None):
        """Calls a tool and returns (structured_result, is_error)."""
        response = self.send(
            "tools/call", {"name": name, "arguments": arguments or {}}
        )
        if "error" in response:
            raise Failure(f"{name} failed at the protocol level: {response['error']}")
        result = response["result"]
        return result.get("structuredContent", {}), result.get("isError", False)

    def call_ok(self, checker, name, arguments=None):
        """Calls a tool and asserts it did not report an error."""
        structured, is_error = self.call_tool(name, arguments)
        if is_error:
            checker.check(False, f"{name} succeeded", f"tool reported: {structured.get('error')}")
        return structured

    def close(self):
        try:
            self.send("shutdown")
        except Exception:
            pass
        try:
            self.process.stdin.close()
        except Exception:
            pass
        try:
            self.process.wait(timeout=30)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait(timeout=10)
        return self.process.stderr.read()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--daemon", required=True)
    parser.add_argument("--module", required=True)
    parser.add_argument("--repo-root", required=True)
    options = parser.parse_args()

    checker = Checker()
    client = Client([options.daemon, "--base-path", options.repo_root], cwd=options.repo_root)

    try:
        run_session(client, checker, options)
    except Failure as error:
        checker.check(False, "the session ran to completion", str(error))
    finally:
        stderr_text = client.close()

    print()
    print(f"  {checker.passed}/{checker.passed + checker.failed} checks passed")
    if checker.failed:
        print(f"  {checker.failed} check(s) FAILED:")
        for failure in checker.failures:
            print(f"    - {failure}")
        if stderr_text:
            tail = stderr_text.strip().splitlines()[-25:]
            print("  daemon stderr (last 25 lines):")
            for line in tail:
                print(f"    {line}")
        return 1
    return 0


def run_session(client, checker, options):
    # ---------------------------------------------------------------- protocol handshake
    print("-- handshake")
    response = client.send(
        "initialize",
        {
            "protocolVersion": "2025-06-18",
            "capabilities": {},
            "clientInfo": {"name": "exodus-mcp-session-test", "version": "1.0"},
        },
    )
    checker.check("result" in response, "initialize returned a result")
    result = response.get("result", {})
    checker.equal(result.get("protocolVersion"), "2025-06-18", "initialize echoes the requested protocol version")
    checker.equal(result.get("serverInfo", {}).get("name"), "exodus-mcpd", "initialize identifies the server")
    checker.check("tools" in result.get("capabilities", {}), "initialize advertises the tools capability")
    checker.check(bool(result.get("instructions")), "initialize returns usage instructions")

    client.send("notifications/initialized", notification=True)

    response = client.send("ping")
    checker.check("result" in response, "ping is answered")

    # ---------------------------------------------------------------------- tools/list
    print("-- tools/list")
    response = client.send("tools/list")
    tools = response["result"]["tools"]
    tool_names = {tool["name"] for tool in tools}
    checker.check(len(tools) > 0, "tools/list returns tools")

    # Every group named in the brief has to be present and reachable.
    expected = [
        "session.load_module", "session.info", "session.reset", "session.shutdown",
        "run.step_frames", "run.step_device", "run.stop", "run.status",
        "cpu.list", "cpu.registers", "cpu.read_memory", "cpu.write_memory", "cpu.disassemble",
        "breakpoint.create", "breakpoint.list", "breakpoint.delete",
        "watchpoint.create", "watchpoint.list", "watchpoint.delete",
        "trace.enable", "trace.disable", "trace.get", "trace.clear",
        "disasm.configure", "disasm.start", "disasm.stop", "disasm.analyze", "disasm.export",
        "device.describe", "device.read", "device.write", "device.execute_command",
    ]
    for name in expected:
        checker.check(name in tool_names, f"tools/list includes {name}")

    for tool in tools:
        schema = tool.get("inputSchema", {})
        checker.check(
            bool(tool.get("description")) and schema.get("type") == "object",
            f"{tool['name']} has a description and an object input schema",
        )

    # ------------------------------------------------------------- errors before loading
    print("-- guards before a module is loaded")
    structured, is_error = client.call_tool("cpu.list")
    checker.check(is_error, "cpu.list fails before a module is loaded")
    checker.check(
        "session.load_module" in structured.get("error", ""),
        "the no-module error names session.load_module",
        structured.get("error", ""),
    )

    structured, is_error = client.call_tool("session.load_module", {"path": "/nonexistent/module.xml"})
    checker.check(is_error, "loading a missing module fails")

    response = client.send("tools/call", {"name": "no.such.tool", "arguments": {}})
    checker.check("error" in response, "calling an unknown tool is a protocol error")

    bad = json.loads(client.send_raw("{ this is not json"))
    checker.equal(bad.get("error", {}).get("code"), -32700, "malformed JSON returns a parse error")

    # -------------------------------------------------------------------- load the module
    print("-- session.load_module")
    loaded = client.call_ok(checker, "session.load_module", {"path": options.module})
    checker.check(loaded.get("device_count", 0) > 0, "the module brought up devices")
    checker.check(loaded.get("processor_count", 0) >= 2, "the module has at least two processors (68000 and Z80)")
    checker.equal(loaded.get("run", {}).get("state"), "stopped", "the emulator is stopped after loading")
    checker.check(
        loaded.get("run", {}).get("state_readable") is True,
        "device state is readable after loading",
    )

    info = client.call_ok(checker, "session.info")
    devices = info.get("devices", [])
    checker.check(len(devices) > 0, "session.info lists devices")

    # The instance name and the class name are different things and the response has to say
    # which is which. On this module the 68000 is instance "Main 68000", class "M68000".
    by_instance = {device["instance_name"]: device for device in devices}
    checker.check("Main 68000" in by_instance, "the 68000's instance name is \"Main 68000\"",
                  f"instance names: {sorted(by_instance)}")
    cpu68000 = by_instance.get("Main 68000", {})
    checker.equal(cpu68000.get("class_name"), "M68000", "the 68000's class name is \"M68000\"")
    checker.check(cpu68000.get("is_processor") is True, "the 68000 is flagged as a processor")
    handle_68000 = cpu68000.get("handle", "")
    checker.check(handle_68000.startswith("dev-"), "device handles are opaque, not pointers", handle_68000)

    # A handle must not be a serialized pointer. Anything that looks like a hex address is
    # a bug, because it leaks the process layout and cannot be validated.
    for device in devices:
        handle = device["handle"]
        checker.check(
            handle.startswith("dev-") and handle[4:].isdigit(),
            f"handle {handle!r} is an opaque id",
        )

    # ------------------------------------------------------------------ device resolution
    print("-- device resolution")
    listed = client.call_ok(checker, "cpu.list")
    processors = listed.get("processors", [])
    checker.check(len(processors) >= 2, "cpu.list reports the processors")

    # A processor must resolve by handle and by instance name alike.
    by_handle = client.call_ok(checker, "cpu.registers", {"device": handle_68000})
    by_name = client.call_ok(checker, "cpu.registers", {"device": "Main 68000"})
    checker.equal(
        by_handle.get("device", {}).get("handle"),
        by_name.get("device", {}).get("handle"),
        "a device resolves identically by handle and by instance name",
    )

    structured, is_error = client.call_tool("cpu.registers", {"device": "No Such Device"})
    checker.check(is_error, "an unknown device name is rejected")
    structured, is_error = client.call_tool("cpu.registers", {"device": "dev-99999"})
    checker.check(is_error, "an unknown device handle is rejected")

    # A non-processor device must be refused by the cpu.* tools rather than crashing.
    non_processor = next((d for d in devices if not d["is_processor"]), None)
    if non_processor:
        structured, is_error = client.call_tool("cpu.registers", {"device": non_processor["handle"]})
        checker.check(is_error, "a non-processor device is refused by cpu.registers")

    # ------------------------------------------------------------------------- registers
    print("-- cpu.registers")
    registers = by_name.get("registers", [])
    checker.check(len(registers) > 0, "the 68000 publishes registers")
    register_names = {entry["name"] for entry in registers}
    # These come from the device's own reflection data, not from anything in the daemon.
    for name in ("A0", "A7", "D0", "D7", "PC", "SR"):
        checker.check(name in register_names, f"reflection data includes register {name}")

    # A0 through A7 share one data ID and differ only by data context. If path addressing
    # were broken they would collapse into one entry.
    address_registers = [e for e in registers if e["name"].startswith("A") and e["name"][1:].isdigit()]
    checker.equal(len(address_registers), 8, "all eight address registers are distinct entries")
    checker.equal(
        len({e["path"] for e in address_registers}), 8,
        "each address register has a distinct path",
    )

    for entry in registers:
        if "value" in entry:
            checker.check(
                isinstance(entry["value"], (int, float, bool, str)),
                f"register {entry['name']} has a typed value",
            )
            break

    # --------------------------------------------------------------------------- stepping
    print("-- run.step_frames")
    status_before = client.call_ok(checker, "run.status")
    checker.equal(status_before.get("state"), "stopped", "run.status reports stopped before stepping")
    time_before = status_before.get("emulated_time_ns", 0)

    stepped = client.call_ok(checker, "run.step_frames", {"frames": 2})
    checker.equal(stepped.get("frames"), 2, "run.step_frames reports the frames it ran")
    checker.check(stepped.get("advanced_ns", 0) > 0, "stepping advanced emulated time")
    checker.equal(stepped.get("run", {}).get("state"), "stopped", "the emulator is stopped again after stepping")

    status_after = client.call_ok(checker, "run.status")
    checker.check(
        status_after.get("emulated_time_ns", 0) > time_before,
        "emulated time moved forward",
    )
    # After two frames of a real Mega Drive boot the 68000 must have left the reset value.
    pcs = {p["instance_name"]: p["pc"] for p in status_after.get("processors", [])}
    checker.check("Main 68000" in pcs, "run.status reports the 68000's PC when stopped")
    checker.check(
        pcs.get("Main 68000", 0xFFFFFFFF) != 0xFFFFFFFF,
        "the 68000 fetched its reset vector and is executing",
        f"pc={pcs.get('Main 68000'):#x}" if "Main 68000" in pcs else "",
    )

    # A single device step must move that device without running the whole system.
    stepped_device = client.call_ok(checker, "run.step_device", {"device": "Main 68000", "steps": 1})
    checker.check("pc_before" in stepped_device and "pc_after" in stepped_device,
                  "run.step_device reports the PC before and after")
    checker.equal(stepped_device.get("run", {}).get("state"), "stopped",
                  "the emulator is stopped after a device step")

    # ------------------------------------------------------------------- run/stop gating
    print("-- run/stop semantics")
    started = client.call_ok(checker, "run.start")
    checker.equal(started.get("run", {}).get("state"), "running", "run.start puts the emulator in the running state")

    # This is the core of the run/stop model: while free-running, every state-reading tool
    # must refuse rather than return torn data.
    structured, is_error = client.call_tool("cpu.registers", {"device": "Main 68000"})
    checker.check(is_error, "cpu.registers is refused while the emulator is running")
    checker.check(
        "run.stop" in structured.get("error", ""),
        "the running-state error tells the caller to call run.stop",
        structured.get("error", ""),
    )
    structured, is_error = client.call_tool("cpu.read_memory", {"device": "Main 68000", "address": 0, "length": 4})
    checker.check(is_error, "cpu.read_memory is refused while the emulator is running")

    stopped = client.call_ok(checker, "run.stop")
    checker.check(stopped.get("was_running") is True, "run.stop reports that it stopped a running emulator")
    checker.equal(stopped.get("run", {}).get("state"), "stopped", "run.stop returns the emulator to stopped")

    # run.stop is idempotent and safe from the stopped state.
    stopped_again = client.call_ok(checker, "run.stop")
    checker.check(stopped_again.get("was_running") is False, "run.stop is idempotent")

    client.call_ok(checker, "cpu.registers", {"device": "Main 68000"})
    checker.check(True, "state is readable again after run.stop")

    # --------------------------------------------------------------------------- memory
    print("-- cpu.read_memory / cpu.write_memory")
    # Note on what this module actually contains. "Sega Mega Drive 1600.xml" wires up the
    # hardware but supplies no ROM image: its only ROM device is an embedded Boot ROM
    # declared with System.DefineEmbeddedROM and no file behind it, and there is no
    # cartridge, because loading one needs Extensions/MegaDriveROMLoader which is not part
    # of this build. So cartridge space reads as zeros and the 68000 executes zero-filled
    # memory. That is fine for exercising every tool here, but it is why these checks work
    # against work RAM rather than against a cartridge header.
    header = client.call_ok(checker, "cpu.read_memory", {"device": "Main 68000", "address": "0x100", "length": 16})
    checker.equal(header.get("length"), 16, "cpu.read_memory returns the requested length")
    checker.equal(len(header.get("bytes", [])), 16, "the byte array is the requested length")
    checker.equal(len(header.get("hex", "")), 32, "the hex string is two characters per byte")
    checker.check(all(isinstance(b, int) and 0 <= b <= 255 for b in header.get("bytes", [])),
                  "every returned byte is in range")

    # An address may be given as a number or as a hex string, and both must agree.
    header_numeric = client.call_ok(checker, "cpu.read_memory", {"device": "Main 68000", "address": 256, "length": 4})
    checker.equal(header_numeric.get("bytes"), header.get("bytes")[:4],
                  "an address as a number and as \"0x100\" read the same bytes")

    structured, is_error = client.call_tool("cpu.read_memory", {"device": "Main 68000", "address": "not a number", "length": 4})
    checker.check(is_error, "a malformed address is rejected")

    # Work RAM is writable, so a round trip through it proves reads and writes reach the
    # real bus rather than a buffer of their own.
    ram_address = "0xFF0000"
    written = client.call_ok(checker, "cpu.write_memory",
                             {"device": "Main 68000", "address": ram_address, "hex": "DEADBEEF"})
    checker.equal(written.get("length"), 4, "cpu.write_memory reports the byte count")
    read_back = client.call_ok(checker, "cpu.read_memory",
                               {"device": "Main 68000", "address": ram_address, "length": 4})
    checker.equal(read_back.get("hex"), "DEADBEEF", "a write to work RAM reads back")

    written = client.call_ok(checker, "cpu.write_memory",
                             {"device": "Main 68000", "address": ram_address, "bytes": [1, 2, 3, 4]})
    read_back = client.call_ok(checker, "cpu.read_memory",
                               {"device": "Main 68000", "address": ram_address, "length": 4})
    checker.equal(read_back.get("bytes"), [1, 2, 3, 4], "a write given as a byte array reads back")

    # A write to ROM must be discarded by the target device rather than taking effect. The
    # daemon reports success either way, which is why it tells the caller to read back.
    client.call_ok(checker, "cpu.write_memory", {"device": "Main 68000", "address": "0x100", "hex": "FFFFFFFF"})
    rom_read_back = client.call_ok(checker, "cpu.read_memory", {"device": "Main 68000", "address": "0x100", "length": 4})
    checker.equal(rom_read_back.get("hex"), header.get("hex", "")[:8],
                  "a write to non-writable space leaves memory unchanged")

    # ------------------------------------------------------- memory, registers and the CPU
    # The strongest single assertion available: assemble a real instruction into work RAM,
    # point the PC at it, step one instruction, and check the architectural effect. This
    # proves cpu.write_memory reaches the bus, device.write reaches the register file,
    # cpu.disassemble agrees with the processor's own decoder, and run.step_device actually
    # executes, all at once.
    #
    # It is also a regression test for a real defect. System::Initialize does not clear the
    # pending initialize flag that a module load raises; the only place that clears it is
    # the top of System::ExecuteDeviceStep, which reacts to it by re-initializing every
    # device first. Before Session::LoadModule was changed to consume that flag, this
    # sequence silently reverted every write and came back with D0 at its power-on value.
    # An argument the tool does not declare must be rejected, not ignored.
    #
    # Regression test for a real defect found in use. Every argument reader is "use it if
    # present, otherwise default", so a misnamed argument used to be dropped silently and
    # the tool ran with its default: cpu.read_memory called with "size" instead of "length"
    # returned the default 16 bytes and reported success. The caller found out much later,
    # in an unrelated unpack. Silently answering a different question than the one asked is
    # the single worst thing an analysis tool can do.
    print("-- unknown arguments are rejected")
    for bad_argument, expected_hint in (("size", None), ("lenght", "length")):
        arguments = {"device": "Main 68000", "address": "0xFF0000", bad_argument: 64}
        structured, is_error = client.call_tool("cpu.read_memory", arguments)
        checker.check(is_error, f"cpu.read_memory rejects the undeclared argument {bad_argument!r}",
                      f"got {structured}")
        message = structured.get("error", "") if isinstance(structured, dict) else str(structured)
        checker.check(bad_argument in message,
                      f"the error names the offending argument {bad_argument!r}", message)
        checker.check("length" in message,
                      f"the error lists the accepted arguments for {bad_argument!r}", message)
        if expected_hint is not None:
            checker.check(f'did you mean "{expected_hint}"' in message,
                          f"a near-miss suggests {expected_hint!r}", message)
    # The valid call still works, so validation did not simply break the tool.
    checker.equal(client.call_ok(checker, "cpu.read_memory",
                                 {"device": "Main 68000", "address": "0xFF0000", "length": 64})["length"],
                  64, "the correctly named argument is still honoured")

    print("-- execute an instruction from RAM")
    program_address = "0xFF0100"
    # 7042 = MOVEQ #$42,D0 ; 4E71 = NOP
    client.call_ok(checker, "cpu.write_memory",
                   {"device": "Main 68000", "address": program_address, "hex": "70424E71"})

    program = client.call_ok(checker, "cpu.disassemble",
                             {"device": "Main 68000", "address": program_address, "count": 2})
    program_instructions = program.get("instructions", [])
    if checker.check(len(program_instructions) == 2, "the written program disassembles"):
        checker.check("MOVEQ" in program_instructions[0].get("mnemonic", "").upper(),
                      "the first written instruction decodes as MOVEQ",
                      f"got {program_instructions[0].get('mnemonic')!r}")
        checker.equal(program_instructions[0].get("size"), 2, "MOVEQ is two bytes")
        checker.check("NOP" in program_instructions[1].get("mnemonic", "").upper(),
                      "the second written instruction decodes as NOP",
                      f"got {program_instructions[1].get('mnemonic')!r}")

    pc_path = "Registers/User Registers/PC"
    client.call_ok(checker, "device.write",
                   {"device": "Main 68000", "path": pc_path, "value": program_address})
    pc_now = client.call_ok(checker, "device.read", {"device": "Main 68000", "path": pc_path})
    checker.equal(pc_now.get("value"), 0xFF0100, "the PC was redirected into work RAM")

    executed = client.call_ok(checker, "run.step_device", {"device": "Main 68000", "steps": 1})
    checker.equal(executed.get("pc_before"), 0xFF0100, "the step began at the redirected PC")
    checker.equal(executed.get("pc_after"), 0xFF0102, "the step advanced the PC past the MOVEQ")

    d0 = client.call_ok(checker, "device.read",
                        {"device": "Main 68000", "path": "Registers/User Registers/Data Registers/D0"})
    checker.equal(d0.get("value"), 0x42,
                  "MOVEQ #$42,D0 executed and left 0x42 in D0")

    # That block deliberately parked the PC in work RAM at 0xFF01xx, and the CPU will go on
    # executing there. Everything below depends on the processor running its normal path
    # through low memory: a breakpoint or a disassembly recording range chosen around where
    # the CPU "should" be would otherwise never see an instruction, and would look like a
    # dead feature rather than a misaimed test. So put the machine back to power-on and let
    # it get going again before continuing.
    client.call_ok(checker, "session.reset")
    client.call_ok(checker, "run.step_frames", {"frames": 2})

    # ---------------------------------------------------------------------- disassembly
    print("-- cpu.disassemble")
    disassembly = client.call_ok(checker, "cpu.disassemble",
                                 {"device": "Main 68000", "address": "0x200", "count": 8})
    instructions = disassembly.get("instructions", [])
    checker.equal(len(instructions), 8, "cpu.disassemble returns the requested instruction count")
    checker.check(
        all("address" in i and "size" in i and "bytes_hex" in i for i in instructions),
        "every instruction reports an address, a size and its raw bytes",
    )
    checker.check(
        any(i.get("valid") and i.get("mnemonic") for i in instructions),
        "at least one instruction decoded to a mnemonic",
    )
    # Addresses must advance by each instruction's own size.
    for previous, following in zip(instructions, instructions[1:]):
        if not checker.check(
            following["address"] == previous["address"] + previous["size"],
            "instruction addresses advance by the decoded size",
            f"{previous['address']:#x} + {previous['size']} != {following['address']:#x}",
        ):
            break

    # Omitting the address must default to the current PC.
    at_pc = client.call_ok(checker, "cpu.disassemble", {"device": "Main 68000", "count": 1})
    current_pc = client.call_ok(checker, "run.status").get("processors", [])
    pc_value = next((p["pc"] for p in current_pc if p["instance_name"] == "Main 68000"), None)
    checker.equal(at_pc.get("address"), pc_value, "cpu.disassemble defaults to the current PC")

    # --------------------------------------------------------------------- breakpoints
    print("-- breakpoint.*")
    created = client.call_ok(checker, "breakpoint.create",
                             {"device": "Main 68000", "address": "0x206", "name": "test-bp"})
    breakpoint_handle = created.get("handle", "")
    checker.check(breakpoint_handle.startswith("bp-"), "breakpoint.create returns an opaque handle", breakpoint_handle)
    checker.equal(created.get("address"), 0x206, "the breakpoint records its address")
    checker.equal(created.get("name"), "test-bp", "the breakpoint records its name")
    checker.check(created.get("enabled") is True, "the breakpoint is enabled by default")

    listed = client.call_ok(checker, "breakpoint.list")
    handles = {b["handle"] for b in listed.get("breakpoints", [])}
    checker.check(breakpoint_handle in handles, "breakpoint.list includes the new breakpoint")
    checker.equal(listed.get("count"), len(listed.get("breakpoints", [])), "breakpoint.list count matches the array")

    # A range breakpoint needs its second bound, and the error has to say so.
    structured, is_error = client.call_tool(
        "breakpoint.create", {"device": "Main 68000", "address": "0x300", "condition": "greater_and_less"})
    checker.check(is_error, "a range breakpoint without address_end is rejected")
    structured, is_error = client.call_tool(
        "breakpoint.create", {"device": "Main 68000", "address": "0x300", "condition": "nonsense"})
    checker.check(is_error, "an unrecognized breakpoint condition is rejected")

    # A range breakpoint has to be aimed at code that actually runs, so the bounds are
    # derived from where the processor is right now rather than hardcoded. With no ROM
    # loaded the 68000 walks forward through zero-filled memory, so a window starting just
    # below the current PC is certain to be crossed within a frame.
    live_pc = next(
        (p["pc"] for p in client.call_ok(checker, "run.status").get("processors", [])
         if p["instance_name"] == "Main 68000"),
        None,
    )
    checker.check(live_pc is not None, "the 68000's PC is available for aiming a breakpoint")
    window_start = max(0, live_pc - 0x20)
    window_end = live_pc + 0x2000

    ranged = client.call_ok(checker, "breakpoint.create", {
        "device": "Main 68000", "address": window_start, "address_end": window_end,
        "condition": "greater_and_less", "break": False, "log": False,
    })
    checker.equal(ranged.get("condition"), "greater_and_less", "a range breakpoint records its condition")
    checker.equal(ranged.get("address_end"), window_end, "a range breakpoint records its upper bound")
    checker.check(ranged.get("break") is False, "a non-breaking breakpoint records that it will not break")

    # A breakpoint that does not break still counts hits, which is what makes it useful for
    # profiling how often a region runs. This also proves the emulator evaluates breakpoints
    # per instruction during a step, rather than only on an explicit break.
    client.call_ok(checker, "run.step_frames", {"frames": 1})
    listed = client.call_ok(checker, "breakpoint.list")
    ranged_now = next((b for b in listed["breakpoints"] if b["handle"] == ranged["handle"]), {})
    checker.check(ranged_now.get("hit_count", 0) > 0,
                  "a non-breaking breakpoint over executed code counted hits",
                  f"hit_count={ranged_now.get('hit_count')} window={window_start:#x}..{window_end:#x} pc={live_pc:#x}")

    deleted = client.call_ok(checker, "breakpoint.delete", {"handle": breakpoint_handle})
    checker.check(deleted.get("deleted") is True, "breakpoint.delete reports success")

    # The handle must not resolve after deletion. This is the handle table doing its job:
    # a raw pointer would still dereference here.
    structured, is_error = client.call_tool("breakpoint.delete", {"handle": breakpoint_handle})
    checker.check(is_error, "a deleted breakpoint handle no longer resolves")
    structured, is_error = client.call_tool("breakpoint.delete", {"handle": "bp-999999"})
    checker.check(is_error, "a forged breakpoint handle is rejected")

    listed = client.call_ok(checker, "breakpoint.list")
    handles = {b["handle"] for b in listed.get("breakpoints", [])}
    checker.check(breakpoint_handle not in handles, "the deleted breakpoint is gone from the list")

    # ---------------------------------------------------------------------- watchpoints
    print("-- watchpoint.*")
    watch = client.call_ok(checker, "watchpoint.create", {
        "device": "Main 68000", "address": "0xFF0000", "on_read": True, "on_write": True, "break": False,
    })
    watch_handle = watch.get("handle", "")
    checker.check(watch_handle.startswith("wp-"), "watchpoint.create returns an opaque handle", watch_handle)
    checker.check(watch.get("on_read") and watch.get("on_write"), "the watchpoint records its read/write flags")

    structured, is_error = client.call_tool(
        "watchpoint.create", {"device": "Main 68000", "address": "0xFF0000", "on_read": False, "on_write": False})
    checker.check(is_error, "a watchpoint that would never fire is rejected")

    listed = client.call_ok(checker, "watchpoint.list")
    checker.check(watch_handle in {w["handle"] for w in listed.get("watchpoints", [])},
                  "watchpoint.list includes the new watchpoint")

    client.call_ok(checker, "watchpoint.delete", {"handle": watch_handle})
    structured, is_error = client.call_tool("watchpoint.delete", {"handle": watch_handle})
    checker.check(is_error, "a deleted watchpoint handle no longer resolves")

    # ---------------------------------------------------------------------------- trace
    print("-- trace.*")
    enabled = client.call_ok(checker, "trace.enable",
                             {"device": "Main 68000", "length": 500, "disassemble": True})
    checker.check(enabled.get("trace", {}).get("enabled") is True, "trace.enable turns recording on")
    checker.equal(enabled.get("trace", {}).get("length"), 500, "trace.enable sets the buffer length")
    checker.equal(enabled.get("trace", {}).get("recorded"), 0, "trace.enable cleared the buffer")

    client.call_ok(checker, "run.step_frames", {"frames": 1})

    trace = client.call_ok(checker, "trace.get", {"device": "Main 68000", "limit": 50})
    entries = trace.get("entries", [])
    checker.check(len(entries) > 0, "the trace captured entries while the emulator ran",
                  f"total={trace.get('total')}")
    checker.check(len(entries) <= 50, "trace.get honours its limit")
    if entries:
        entry = entries[0]
        for field in ("index", "address", "cycle", "time_ns"):
            checker.check(field in entry, f"a trace entry carries {field}")
        checker.check(
            any("mnemonic" in e for e in entries),
            "trace entries carry disassembly when disassemble is on",
        )
        # Cycle counts must be monotonically non-decreasing; that is what makes a trace
        # usable as a reference for cycle equivalence.
        cycles = [e["cycle"] for e in entries]
        checker.check(all(b >= a for a, b in zip(cycles, cycles[1:])),
                      "trace cycle counts are non-decreasing")
        # Indices are positions in the whole buffer so two reads can be stitched together.
        indices = [e["index"] for e in entries]
        checker.check(indices == sorted(indices), "trace indices are ordered")

    tail = client.call_ok(checker, "trace.get", {"device": "Main 68000", "limit": 5, "from": "end"})
    head = client.call_ok(checker, "trace.get", {"device": "Main 68000", "limit": 5, "from": "start"})
    if tail.get("entries") and head.get("entries"):
        checker.check(
            head["entries"][0]["index"] < tail["entries"][0]["index"],
            "reading from the start returns earlier entries than reading from the end",
        )

    disabled = client.call_ok(checker, "trace.disable", {"device": "Main 68000"})
    checker.check(disabled.get("trace", {}).get("enabled") is False, "trace.disable turns recording off")
    # Disabling must keep what was captured.
    still_there = client.call_ok(checker, "trace.get", {"device": "Main 68000", "limit": 5})
    checker.check(still_there.get("total", 0) > 0, "entries survive trace.disable")

    cleared = client.call_ok(checker, "trace.clear", {"device": "Main 68000"})
    checker.check(cleared.get("cleared", 0) > 0, "trace.clear reports how many entries it discarded")
    after_clear = client.call_ok(checker, "trace.get", {"device": "Main 68000", "limit": 5})
    checker.equal(after_clear.get("total"), 0, "the trace is empty after trace.clear")

    # --------------------------------------------------------------- device reflection
    print("-- device.* (generated from IGenericAccess)")
    described = client.call_ok(checker, "device.describe", {"device": "Main 68000"})
    pages = described.get("pages", [])
    checker.check(len(pages) > 0, "device.describe returns pages")
    page_names = {page["name"] for page in pages}
    checker.check("Registers" in page_names, "the 68000 publishes a Registers page", f"pages: {sorted(page_names)}")

    all_entries = [entry for page in pages for entry in page.get("entries", [])]
    checker.check(len(all_entries) > 0, "device.describe returns entries")
    checker.check(all("path" in e and "kind" in e for e in all_entries),
                  "every described entry has a path and a kind")
    data_entries = [e for e in all_entries if e["kind"] == "data"]
    checker.check(all("type" in e for e in data_entries), "every data entry declares a type")

    # The VDP is not a processor, and device.* must still reach it. That is the whole point
    # of generating these tools from the reflection interface rather than per device.
    vdp = next((d for d in devices if d["class_name"] == "S315-5313"), None)
    if checker.check(vdp is not None, "the VDP is loaded"):
        vdp_described = client.call_ok(checker, "device.describe", {"device": vdp["handle"]})
        vdp_entries = [e for page in vdp_described.get("pages", []) for e in page.get("entries", [])]
        checker.check(len(vdp_entries) > 0, "the VDP publishes reflection data despite not being a processor",
                      f"entries={len(vdp_entries)}")

    # Read one entry by path, then write it and read it back.
    a0_path = next((e["path"] for e in all_entries if e["kind"] == "data" and e["path"].endswith("/A0")), None)
    if checker.check(a0_path is not None, "the A0 register has an addressable path"):
        read = client.call_ok(checker, "device.read", {"device": "Main 68000", "path": a0_path})
        checker.check("value" in read, "device.read returns a value")
        checker.check("display" in read, "device.read returns the device's display form")
        checker.equal(read.get("path"), a0_path, "device.read echoes the path")

        write = client.call_ok(checker, "device.write",
                               {"device": "Main 68000", "path": a0_path, "value": "0x12345678"})
        checker.check("value" in write, "device.write returns the resulting value")
        read_back = client.call_ok(checker, "device.read", {"device": "Main 68000", "path": a0_path})
        checker.equal(read_back.get("value"), 0x12345678, "a register written by path reads back")

        # A number must work as well as a string.
        client.call_ok(checker, "device.write", {"device": "Main 68000", "path": a0_path, "value": 4660})
        read_back = client.call_ok(checker, "device.read", {"device": "Main 68000", "path": a0_path})
        checker.equal(read_back.get("value"), 4660, "a register written as a number reads back")

    structured, is_error = client.call_tool("device.read", {"device": "Main 68000", "path": "No/Such/Path"})
    checker.check(is_error, "an unknown entry path is rejected")

    # ------------------------------------------------------------- active disassembly
    print("-- disasm.* (Active Disassembly, end to end)")
    # This is the section the whole project exists for, so it starts from a known machine
    # rather than inheriting one that every preceding section has been stepping. After a
    # reset the 68000 begins at the reset vector and, with no ROM loaded, walks forward
    # through zero-filled memory at roughly 0x9000 of address space per frame. The recording
    # range below is chosen to comfortably contain the frames this section runs.
    client.call_ok(checker, "session.reset")

    # The Z80 does not implement active disassembly, and the daemon must say so plainly
    # rather than failing obscurely later.
    structured, is_error = client.call_tool("disasm.status", {"device": "Z80"})
    checker.check(is_error, "a processor without active disassembly support is refused")
    checker.check("active disassembly" in structured.get("error", "").lower(),
                  "the unsupported-processor error explains why", structured.get("error", ""))

    # An empty range must be caught rather than silently doing nothing, which is what the
    # SDK does on its own.
    structured, is_error = client.call_tool(
        "disasm.start", {"device": "Main 68000", "start": "0x1000", "end": "0x1000"})
    checker.check(is_error, "an empty recording range is rejected")

    configured = client.call_ok(checker, "disasm.configure", {
        "device": "Main 68000", "start": "0x000000", "end": "0x040000",
        "explore_code_paths": True, "label_substitution": True,
        "detect_jump_tables": True, "detect_offsets": True, "detect_data": True,
    })
    recording = configured.get("state", {}).get("recording", {})
    checker.equal(recording.get("start"), 0x000000, "disasm.configure set the recording start")
    checker.equal(recording.get("end"), 0x040000, "disasm.configure set the recording end")
    options_now = configured.get("state", {}).get("options", {})
    checker.check(options_now.get("explore_code_paths") is True, "disasm.configure set explore_code_paths")
    checker.check(options_now.get("label_substitution") is True, "disasm.configure set label_substitution")
    # Setting the recording range must carry the analysis range with it.
    analysis_range = configured.get("state", {}).get("analysis_range", {})
    checker.equal(analysis_range.get("end"), 0x040000, "the analysis range followed the recording range")

    # Analyzing before anything has been recorded must fail with a message that says what
    # step is missing.
    client.call_ok(checker, "disasm.stop", {"device": "Main 68000"})
    structured, is_error = client.call_tool("disasm.analyze", {"device": "Main 68000"})
    if is_error:
        checker.check("disasm.start" in structured.get("error", ""),
                      "analyzing with nothing recorded points at disasm.start",
                      structured.get("error", ""))

    started = client.call_ok(checker, "disasm.start", {"device": "Main 68000", "clear": True})
    checker.check(started.get("state", {}).get("recording", {}).get("enabled") is True,
                  "disasm.start turns recording on")

    # Run the machine so there is real executed code to classify. This is what makes
    # active disassembly different from a linear sweep: what gets called code is what ran.
    client.call_ok(checker, "run.step_frames", {"frames": 4})

    status = client.call_ok(checker, "disasm.status", {"device": "Main 68000"})
    recorded = status.get("state", {}).get("recording", {}).get("recorded_items", 0)
    checker.check(recorded > 0, "execution was recorded while the emulator ran", f"recorded_items={recorded}")

    analyzed = client.call_ok(checker, "disasm.analyze", {"device": "Main 68000"})
    counts = analyzed.get("state", {}).get("analysis_counts", {})
    checker.check(counts.get("code", 0) > 0, "the analysis classified code", f"counts={counts}")

    # ---- the JSON export, which is the highest-value output of the whole project
    exported = client.call_ok(checker, "disasm.export", {"device": "Main 68000", "format": "json"})
    checker.equal(exported.get("schema"), "exodus.disassembly/1", "the JSON export declares its schema")
    for field in ("processor", "analysis", "regions", "jump_tables", "labels", "totals", "parse"):
        checker.check(field in exported, f"the JSON export has a {field} block")

    regions = exported.get("regions", [])
    checker.check(len(regions) > 0, "the export contains classified regions",
                  f"totals={exported.get('totals')}")

    kinds = {region["kind"] for region in regions}
    checker.check("code" in kinds, "the export classified some regions as code", f"kinds={sorted(kinds)}")

    for region in regions:
        if not checker.check(
            region.get("confidence") in ("observed", "predicted"),
            "every region has a confidence of observed or predicted",
            f"got {region.get('confidence')!r}",
        ):
            break
        if not checker.check(
            isinstance(region.get("start"), int) and "start_hex" in region,
            "every region has a numeric start and a hex companion",
        ):
            break

    # Regions must be address-sorted, which is what makes the list walkable.
    starts = [region["start"] for region in regions]
    checker.check(starts == sorted(starts), "regions are sorted by address")

    # Observed regions are ground truth: the CPU actually executed them.
    observed = [r for r in regions if r["confidence"] == "observed"]
    checker.check(len(observed) > 0, "the export contains observed regions")

    # The parse diagnostics must show the text export was read cleanly.
    parse_info = exported.get("parse", {})
    checker.equal(parse_info.get("lines_skipped"), 0,
                  "the text export parsed with no skipped lines")
    checker.equal(parse_info.get("sections_unknown"), 0,
                  "the text export parsed with no unknown sections")

    # The region count in the graph has to be consistent with what the analysis reported.
    totals = exported.get("totals", {})
    checker.check(totals.get("regions", 0) >= len(regions),
                  "the totals block agrees with the returned regions")

    # An exact cross-check of the parser against the SDK's own counters. The counts in the
    # analysis block come from IProcessor's GetActiveDisassemblyAnalysis*EntryCount methods,
    # while the regions come from parsing the text export. If the parser dropped or
    # duplicated a single entry these would disagree, so this is the assertion that says the
    # graph really is the analysis and not an approximation of it.
    analysis_counts = exported.get("analysis", {}).get("counts", {})
    expected_regions = sum(
        analysis_counts.get(key, 0)
        for key in ("code", "predicted_code", "offset", "predicted_offset", "data", "predicted_data")
    )
    checker.equal(totals.get("regions"), expected_regions,
                  "the parsed region count exactly matches the SDK's own entry counters")

    # Every region must fall inside the range that was analyzed.
    analysis_start = exported.get("analysis", {}).get("start", 0)
    analysis_end = exported.get("analysis", {}).get("end", 0)
    checker.check(
        all(analysis_start <= r["start"] < analysis_end for r in regions),
        "every region lies inside the analyzed range",
        f"range={analysis_start:#x}..{analysis_end:#x}",
    )

    # COVERAGE GAP, recorded deliberately rather than left silent.
    #
    # This module has no game ROM, so the 68000 executes zero-filled memory and never reads
    # a data table, follows an offset, or branches through a jump table. The analysis
    # therefore produces code entries only, and the offset, data, array, label and
    # jump-table paths through both the SDK's analysis and this daemon's graph builder are
    # NOT exercised by this run. The assertions below pin that down, so that if a ROM is
    # ever loaded here and those sections start being populated, this check fails and
    # whoever changed it is forced to extend the coverage above rather than silently
    # gaining untested output.
    unexercised = {
        "offset": analysis_counts.get("offset", 0) + analysis_counts.get("predicted_offset", 0),
        "data": analysis_counts.get("data", 0) + analysis_counts.get("predicted_data", 0),
        "label": analysis_counts.get("label", 0) + analysis_counts.get("predicted_label", 0),
        "jump_tables": len(exported.get("jump_tables", [])),
    }
    checker.check(
        all(count == 0 for count in unexercised.values()),
        "the offset/data/label/jump-table paths are known-unexercised with no ROM loaded",
        f"got {unexercised}; if this now has content, extend the assertions to cover it",
    )

    # Any jump table must carry resolved targets, not just entry addresses.
    for table in exported.get("jump_tables", []):
        checker.check(table.get("entry_count", 0) >= 2, "a jump table has at least two entries")
        checker.check(
            table.get("classification") in ("jump_table", "pointer_table", "mixed", "unknown"),
            "a jump table carries a classification",
            f"got {table.get('classification')!r}",
        )
        targets = table.get("targets", [])
        checker.equal(len(targets), table.get("entry_count"), "a jump table's targets match its entry count")
        if targets:
            checker.check("target" in targets[0] or "address" in targets[0],
                          "a jump table target carries an address")
        break

    for label in exported.get("labels", []):
        checker.check("address" in label, "a label carries an address")
        checker.check("reference_count" in label, "a label carries a reference count")
        break

    # Capping must truncate honestly rather than silently.
    capped = client.call_ok(checker, "disasm.export",
                            {"device": "Main 68000", "format": "json", "max_regions": 5})
    checker.check(len(capped.get("regions", [])) <= 5, "max_regions caps the inline region array")
    if totals.get("regions", 0) > 5:
        checker.check(capped.get("truncated") is True, "a capped export says it was truncated")

    # The file exports, including the SDK's own three formats.
    export_dir = os.path.join(options.repo_root, "mcp", "tests", "build")
    os.makedirs(export_dir, exist_ok=True)

    json_path = os.path.join(export_dir, "analysis.json")
    written = client.call_ok(checker, "disasm.export",
                             {"device": "Main 68000", "format": "json", "path": json_path})
    checker.check(written.get("written") is True, "the JSON export writes to a file")
    if checker.check(os.path.exists(json_path), "the JSON export file exists"):
        with open(json_path, "r", encoding="utf-8") as stream:
            on_disk = json.load(stream)
        checker.equal(on_disk.get("schema"), "exodus.disassembly/1", "the written JSON parses and declares its schema")
        # Writing to a file lifts the region cap, so the file must have at least as many
        # regions as the capped inline response.
        file_regions = on_disk.get("regions", [])
        checker.check(
            len(file_regions) >= len(regions),
            "the file export is not capped",
            f"file={len(file_regions)} inline={len(regions)}",
        )
        checker.equal(len(file_regions), on_disk.get("totals", {}).get("regions"),
                      "the uncapped file export contains every region")

        # These counts are checked against the file rather than the inline response because
        # the inline one is deliberately capped, and a capped head of an address-sorted list
        # says nothing about the totals.
        #
        # Both confidence levels have to be present and to mean what they say: observed
        # entries are addresses the emulated CPU really executed, predicted ones were
        # inferred by explore_code_paths following branches into code that never ran. A run
        # producing only one of the two would not be exercising the analysis at all.
        file_observed = [r for r in file_regions if r["confidence"] == "observed"]
        file_predicted = [r for r in file_regions if r["confidence"] == "predicted"]
        checker.check(len(file_predicted) > 0,
                      "the analysis inferred code that never executed (explore_code_paths)",
                      f"observed={len(file_observed)} predicted={len(file_predicted)}")
        checker.equal(len(file_observed), analysis_counts.get("code"),
                      "the observed region count matches the SDK's observed code counter")
        checker.equal(len(file_predicted), analysis_counts.get("predicted_code"),
                      "the predicted region count matches the SDK's predicted code counter")

    for export_format, extension in (("asm", "asm"), ("text", "txt"), ("idc", "idc")):
        path = os.path.join(export_dir, f"analysis.{extension}")
        written = client.call_ok(checker, "disasm.export",
                                 {"device": "Main 68000", "format": export_format, "path": path})
        checker.check(written.get("written") is True, f"the {export_format} export reports success")
        checker.check(os.path.exists(path) and os.path.getsize(path) > 0,
                      f"the {export_format} export produced a non-empty file")

    # The SDK's own formats have nowhere to go without a path, and the error must say so.
    structured, is_error = client.call_tool("disasm.export", {"device": "Main 68000", "format": "idc"})
    checker.check(is_error, "an idc export without a path is rejected")
    structured, is_error = client.call_tool("disasm.export", {"device": "Main 68000", "format": "nonsense"})
    checker.check(is_error, "an unknown export format is rejected")

    client.call_ok(checker, "disasm.stop", {"device": "Main 68000"})

    # -------------------------------------------------------------------- reset/shutdown
    print("-- session.reset / session.shutdown")
    reset = client.call_ok(checker, "session.reset")
    checker.check(reset.get("handles_invalidated") is False, "session.reset keeps handles valid")
    checker.equal(reset.get("run", {}).get("state"), "stopped", "the emulator is stopped after a reset")
    # A handle issued before the reset must still work.
    client.call_ok(checker, "cpu.registers", {"device": handle_68000})
    checker.check(True, "a device handle still resolves after session.reset")

    shutdown = client.call_ok(checker, "session.shutdown")
    checker.check(shutdown.get("handles_invalidated") is True, "session.shutdown invalidates handles")
    checker.equal(shutdown.get("run", {}).get("state"), "no_module", "there is no module after shutdown")

    # Handles from the previous session must not resolve against a new one.
    structured, is_error = client.call_tool("cpu.registers", {"device": handle_68000})
    checker.check(is_error, "a handle from a shut-down session no longer resolves")

    # The daemon stays up and can load again.
    reloaded = client.call_ok(checker, "session.load_module", {"path": options.module})
    checker.check(reloaded.get("device_count", 0) > 0, "a module can be loaded again after shutdown")
    new_handle = next((d["handle"] for d in reloaded.get("devices", []) if d["instance_name"] == "Main 68000"), "")
    checker.check(
        new_handle != handle_68000,
        "handles are not reused across a reload",
        f"old={handle_68000} new={new_handle}",
    )


if __name__ == "__main__":
    sys.exit(main())
