#!/usr/bin/env python3
"""Compare two Exodus trace dumps and report the first point where they diverge.

This is the gate for the Linux port: the emulation core is only trustworthy if a
Linux build reproduces the Windows build's execution exactly. A tool that analyses
a game incorrectly is worse than no tool at all, so this comparison is deliberately
strict about the fields that must match and explicit about the one that need not.

Dump format (see README.md), one record per line, tab separated:

    <currentCycle>\t<address>\t<opcode>\t<args>\t<currentTime>

Comparison rules:
  - currentCycle and address must match exactly. These are the emulation ground
    truth; any difference at all means the cores diverged.
  - opcode and args must match exactly by default. They are derived from the same
    tables on both platforms, so a difference means a real disassembly bug -- but
    --ignore-disassembly exists because a formatting-only change is a plausible
    intentional difference and should not mask a cycle divergence.
  - currentTime is a double formatted as text. It is derived from currentCycle, so
    it should agree, but the last digits can differ between compilers' formatting.
    It is compared with a tolerance rather than byte for byte.
"""

import argparse
import sys


class Record:
	__slots__ = ("line_number", "cycle", "address", "opcode", "args", "time")

	def __init__(self, line_number, cycle, address, opcode, args, time):
		self.line_number = line_number
		self.cycle = cycle
		self.address = address
		self.opcode = opcode
		self.args = args
		self.time = time

	def describe(self):
		return "cycle={} address=0x{:X} {} {}".format(self.cycle, self.address, self.opcode, self.args).rstrip()


def parse_dump(path):
	"""Read a trace dump. Malformed lines are fatal rather than skipped: silently
	dropping a record would shift every subsequent comparison and turn a real
	divergence into a spurious one further down."""
	records = []
	with open(path, "r", encoding="utf-8") as handle:
		for line_number, raw in enumerate(handle, start=1):
			line = raw.rstrip("\n").rstrip("\r")
			if not line or line.startswith("#"):
				continue
			fields = line.split("\t")
			if len(fields) != 5:
				sys.exit("{}:{}: expected 5 tab-separated fields, found {}".format(path, line_number, len(fields)))
			try:
				cycle = int(fields[0])
				address = int(fields[1], 16)
				time = float(fields[4])
			except ValueError as error:
				sys.exit("{}:{}: could not parse record: {}".format(path, line_number, error))
			records.append(Record(line_number, cycle, address, fields[2], fields[3], time))
	return records


def compare(reference, candidate, ignore_disassembly, time_tolerance, context):
	"""Return a list of human-readable problems, empty if the dumps agree."""
	problems = []

	for index in range(min(len(reference), len(candidate))):
		want = reference[index]
		got = candidate[index]

		if want.cycle != got.cycle or want.address != got.address:
			problems.append(
				"EXECUTION DIVERGED at record {}\n"
				"  reference: {}\n"
				"  candidate: {}\n"
				"{}".format(index + 1, want.describe(), got.describe(), format_context(reference, candidate, index, context))
			)
			# Once execution diverges, every later record is meaningless -- the two
			# runs are no longer at the same point in the program. Stop here rather
			# than emitting thousands of consequential differences.
			return problems

		if not ignore_disassembly and (want.opcode != got.opcode or want.args != got.args):
			problems.append(
				"DISASSEMBLY DIFFERS at record {} (cycle {}, address 0x{:X})\n"
				"  reference: {} {}\n"
				"  candidate: {} {}".format(
					index + 1, want.cycle, want.address, want.opcode, want.args, got.opcode, got.args
				)
			)

		if abs(want.time - got.time) > time_tolerance:
			problems.append(
				"TIME DIFFERS beyond tolerance at record {} (cycle {}): {} vs {}".format(
					index + 1, want.cycle, want.time, got.time
				)
			)

	if len(reference) != len(candidate):
		problems.append(
			"LENGTH DIFFERS: reference has {} records, candidate has {}. "
			"The common prefix matched, so this is a run-length difference rather "
			"than a divergence -- check that both sides ran the same cycle count.".format(
				len(reference), len(candidate)
			)
		)

	return problems


def format_context(reference, candidate, index, context):
	if context <= 0:
		return ""
	start = max(0, index - context)
	lines = ["  last {} matching records before the divergence:".format(index - start)] if index > start else []
	for previous in range(start, index):
		lines.append("    {}".format(reference[previous].describe()))
	return "\n".join(lines)


def main():
	parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	parser.add_argument("reference", help="trace dump from the known-good build (normally Windows)")
	parser.add_argument("candidate", help="trace dump from the build under test (normally Linux)")
	parser.add_argument(
		"--ignore-disassembly",
		action="store_true",
		help="compare only cycle and address, not the disassembly text",
	)
	parser.add_argument(
		"--time-tolerance",
		type=float,
		default=1e-9,
		help="allowed absolute difference in currentTime (default: 1e-9)",
	)
	parser.add_argument(
		"--context",
		type=int,
		default=5,
		help="matching records to print before a divergence (default: 5)",
	)
	arguments = parser.parse_args()

	reference = parse_dump(arguments.reference)
	candidate = parse_dump(arguments.candidate)

	if not reference:
		sys.exit("reference dump {} contains no records".format(arguments.reference))
	if not candidate:
		sys.exit("candidate dump {} contains no records".format(arguments.candidate))

	problems = compare(reference, candidate, arguments.ignore_disassembly, arguments.time_tolerance, arguments.context)

	if problems:
		for problem in problems:
			print(problem)
			print()
		print("FAILED: {} problem(s) across {} reference records".format(len(problems), len(reference)))
		return 1

	print("PASSED: {} records identical (cycle, address{}, time within {})".format(
		len(reference),
		"" if arguments.ignore_disassembly else ", disassembly",
		arguments.time_tolerance,
	))
	return 0


if __name__ == "__main__":
	sys.exit(main())
