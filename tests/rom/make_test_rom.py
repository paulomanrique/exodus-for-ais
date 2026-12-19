#!/usr/bin/env python3
"""Generate the Mega Drive test cartridge used to exercise ROM loading.

There is no ROM in this repository and none is downloaded. This script emits one
instead, which is better than a commercial cartridge for the job: every byte of
it is known, so the instruction stream the 68000 is expected to execute can be
predicted exactly, and a trace can be checked against that prediction rather
than merely eyeballed.

The generated image is a valid 32KB Mega Drive cartridge:

  0x0000  vector table. Initial SSP and PC, then every remaining vector pointing
          at the trap handler, so any unexpected exception parks the CPU
          somewhere obvious instead of running off into the weeds.
  0x0100  standard cartridge header, "SEGA MEGA DRIVE" through the region code.
          The region is "U", which makes MegaDriveROMLoader's region autodetect
          fire and emit a System.SelectSettingOption element - a code path that
          is skipped entirely by a "JUE" ROM.
  0x0200  the program.
  0x0280  a JUMP TABLE of four 16-bit offsets relative to the table's own base
          address, dispatched through JMP (A0,D2.W). This is the classic Sega
          dispatch idiom, and is what Active Disassembly's jump-table and offset
          reconstruction exists to recover.
  0x0300  a DATA TABLE of 16 bytes, indexed with MOVE.B (A6,D0.W),D1, which is
          what its data-array detection exists to recover.
  0x0400  the four dispatch handlers.
  0x0480  the loop tail, which stores results to work RAM.
  0x04A0  a subroutine, reached by BSR and returning by RTS, so the run also
          exercises the stack and produces a real call edge.
  0x04B0  the trap handler: BRA to itself.

WHAT IT COMPUTES

The program masks interrupts, then loops forever over indices 0..3. Each index
selects a handler through the jump table, and each handler folds the indexed
byte from the data table into the D3 accumulator in a different way:

  index 0  D3 += data[0]      (1)
  index 1  D4 = data[1]; D4 = D4*2 via the subroutine; D3 += D4
  index 2  D3 ^= data[2]      (3)
  index 3  D3 -= data[3]      (4)

Starting from D3 = 0 that gives 1, 5, 6, 2 within the first pass, so D3 is 2 at
the end of it. The second pass runs 3, 7, 4, 0, ending at 0, and from there the
end-of-pass value alternates 2, 0, 2, 0, ... forever.

At the end of each pass the program writes D3 to 0xFF0000 and the pass counter
to 0xFF0004, both as longwords, so the result is observable from outside without
a debugger.

Usage:
    make_test_rom.py <output.bin>
"""

import struct
import sys

# ---------------------------------------------------------------------------- layout
ROM_SIZE = 0x8000

ADDR_CODE = 0x0200
ADDR_LOOP = 0x0218
ADDR_JUMP_TABLE = 0x0280
ADDR_DATA_TABLE = 0x0300
ADDR_HANDLER = [0x0400, 0x0420, 0x0440, 0x0460]
ADDR_TAIL = 0x0480
ADDR_SUBROUTINE = 0x04A0
ADDR_TRAP = 0x04B0

ADDR_RAM_RESULT = 0x00FF0000
ADDR_RAM_PASS_COUNT = 0x00FF0004
INITIAL_SSP = 0x00FFFE00

DATA_TABLE = [0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
              0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80]


# ---------------------------------------------------------------------------- helpers
def words(*values):
    """Assemble a list of 16-bit words into big-endian bytes."""
    return b"".join(struct.pack(">H", value & 0xFFFF) for value in values)


def branch_displacement(instruction_address, target_address):
    """16-bit displacement for a .W branch, which is relative to the extension word."""
    displacement = target_address - (instruction_address + 2)
    if not (-0x8000 <= displacement <= 0x7FFF):
        raise ValueError("branch out of range: 0x%04X -> 0x%04X" % (instruction_address, target_address))
    return displacement & 0xFFFF


def place(image, address, data):
    """Write data into the image at a fixed address, refusing to overwrite anything."""
    end = address + len(data)
    if end > len(image):
        raise ValueError("segment at 0x%04X runs past the end of the ROM" % address)
    if image[address:end] != bytearray(len(data)):
        raise ValueError("segment at 0x%04X overlaps something already placed" % address)
    image[address:end] = data


# ---------------------------------------------------------------------------- program
def build_program():
    """Returns a list of (address, bytes) segments making up the 68000 program."""
    segments = []

    # Initialization. The interrupt mask is set to 7 first, so that the VDP's
    # display interrupts cannot perturb the run: a trace of this ROM has to be
    # reproducible to be worth comparing against.
    segments.append((ADDR_CODE, words(
        0x46FC, 0x2700,                                     # MOVE.W  #$2700,SR
        0x41F9, ADDR_JUMP_TABLE >> 16, ADDR_JUMP_TABLE,     # LEA     (jump_table).L,A0
        0x4DF9, ADDR_DATA_TABLE >> 16, ADDR_DATA_TABLE,     # LEA     (data_table).L,A6
        0x7000,                                             # MOVEQ   #0,D0   ; index
        0x7200,                                             # MOVEQ   #0,D1   ; datum
        0x7600,                                             # MOVEQ   #0,D3   ; accumulator
        0x7A00,                                             # MOVEQ   #0,D5   ; pass counter
        # loop:                                             (ADDR_LOOP)
        0x1236, 0x0000,                                     # MOVE.B  (A6,D0.W),D1
        0x3400,                                             # MOVE.W  D0,D2
        0xD442,                                             # ADD.W   D2,D2   ; word index
        0x3430, 0x2000,                                     # MOVE.W  (A0,D2.W),D2
        0x4EF0, 0x2000,                                     # JMP     (A0,D2.W)
    )))

    # The jump table itself. Each entry is the handler's offset from the table
    # base, which is what A0 holds, so the dispatch above is position independent
    # in exactly the way a real Mega Drive game's tables are.
    segments.append((ADDR_JUMP_TABLE, words(
        *[handler - ADDR_JUMP_TABLE for handler in ADDR_HANDLER]
    )))

    segments.append((ADDR_DATA_TABLE, bytes(DATA_TABLE)))

    # Handler 0: D3 += D1
    address = ADDR_HANDLER[0]
    segments.append((address, words(
        0xD641,                                             # ADD.W   D1,D3
        0x6000, branch_displacement(address + 2, ADDR_TAIL),  # BRA.W   tail
    )))

    # Handler 1: D4 = D1 * 2, through the subroutine, then D3 += D4
    address = ADDR_HANDLER[1]
    segments.append((address, words(
        0x3801,                                             # MOVE.W  D1,D4
        0x6100, branch_displacement(address + 2, ADDR_SUBROUTINE),  # BSR.W   double
        0xD644,                                             # ADD.W   D4,D3
        0x6000, branch_displacement(address + 8, ADDR_TAIL),  # BRA.W   tail
    )))

    # Handler 2: D3 ^= D1
    address = ADDR_HANDLER[2]
    segments.append((address, words(
        0xB343,                                             # EOR.W   D1,D3
        0x6000, branch_displacement(address + 2, ADDR_TAIL),  # BRA.W   tail
    )))

    # Handler 3: D3 -= D1
    address = ADDR_HANDLER[3]
    segments.append((address, words(
        0x9641,                                             # SUB.W   D1,D3
        0x6000, branch_displacement(address + 2, ADDR_TAIL),  # BRA.W   tail
    )))

    # Loop tail: advance the index, and at the end of a pass publish the result
    # to work RAM and start over.
    segments.append((ADDR_TAIL, words(
        0x5240,                                             # ADDQ.W  #1,D0
        0x0C40, 0x0004,                                     # CMPI.W  #4,D0
        0x6600, branch_displacement(ADDR_TAIL + 6, ADDR_LOOP),  # BNE.W   loop
        0x23C3, ADDR_RAM_RESULT >> 16, ADDR_RAM_RESULT,     # MOVE.L  D3,(result).L
        0x23C5, ADDR_RAM_PASS_COUNT >> 16, ADDR_RAM_PASS_COUNT,  # MOVE.L  D5,(pass_count).L
        0x5285,                                             # ADDQ.L  #1,D5
        0x7000,                                             # MOVEQ   #0,D0
        0x6000, branch_displacement(ADDR_TAIL + 0x1A, ADDR_LOOP),  # BRA.W   loop
    )))

    # double: D4 *= 2
    segments.append((ADDR_SUBROUTINE, words(
        0xD844,                                             # ADD.W   D4,D4
        0x4E75,                                             # RTS
    )))

    # trap: park here. Every unused exception vector points at this.
    segments.append((ADDR_TRAP, words(
        0x60FE,                                             # BRA.S   trap
    )))

    return segments


# ---------------------------------------------------------------------------- header
def build_header(sram=False):
    """The 0x100 byte cartridge header at 0x100. Checksum is filled in later.

    With sram, the header declares 32 KB of 8-bit backup RAM on the odd bytes
    of $200001-$20FFFF ("RA", $F8, $20), for the loader's SRAM mapping."""
    def fixed(text, length):
        encoded = text.encode("ascii")
        if len(encoded) > length:
            raise ValueError("header field %r does not fit in %d bytes" % (text, length))
        return encoded + b" " * (length - len(encoded))

    header = b""
    header += fixed("SEGA MEGA DRIVE", 16)                          # 0x100
    header += fixed("(C)EXOD 2026.AUG", 16)                         # 0x110
    header += fixed("EXODUS ROM LOADER TEST CARTRIDGE", 48)         # 0x120 domestic title
    header += fixed("EXODUS ROM LOADER TEST CARTRIDGE", 48)         # 0x150 overseas title
    header += fixed("GM 00000000-00", 14)                           # 0x180 serial
    header += struct.pack(">H", 0)                                  # 0x18E checksum, patched below
    header += fixed("J", 16)                                        # 0x190 device support
    header += struct.pack(">II", 0x00000000, ROM_SIZE - 1)          # 0x1A0 ROM start/end
    header += struct.pack(">II", 0x00FF0000, 0x00FFFFFF)            # 0x1A8 RAM start/end
    # 0x1B0 backup RAM. The first two bytes must NOT be "RA", or the loader
    # detects SRAM and generates a RAM8 device and two extra bus mappings for a
    # cartridge that has none.
    if sram:
        header += b"RA" + bytes([0xF8, 0x20])
        header += struct.pack(">II", 0x00200001, 0x0020FFFF)       # 0x1B4 backup RAM start/end
    else:
        header += fixed("", 4)
        header += struct.pack(">II", 0, 0)                          # 0x1B4 backup RAM start/end
    header += fixed("", 4)                                          # 0x1BC modem support
    header += fixed("", 48)                                         # 0x1C0 notes
    # 0x1F0 region. A single "U" rather than "JUE" so that the loader's region
    # autodetection has something to detect.
    header += fixed("U", 16)

    assert len(header) == 0x100, len(header)
    return header


def mega_drive_checksum(image):
    """Sum of every 16-bit big-endian word from 0x200 to the end of the image."""
    total = 0
    for offset in range(0x200, len(image), 2):
        total += struct.unpack_from(">H", image, offset)[0]
    return total & 0xFFFF


# ---------------------------------------------------------------------------- main
def build_rom(sram=False):
    image = bytearray(ROM_SIZE)

    # Vector table. Vector 0 is the initial supervisor stack pointer and vector 1
    # the initial PC; the 68000 reads both from the cartridge at reset, which is
    # what makes the CPU execute this ROM rather than the zero-filled address
    # space it runs when no cartridge is present.
    struct.pack_into(">I", image, 0x000, INITIAL_SSP)
    struct.pack_into(">I", image, 0x004, ADDR_CODE)
    for vector in range(2, 64):
        struct.pack_into(">I", image, vector * 4, ADDR_TRAP)

    place(image, 0x100, build_header(sram))

    for address, data in build_program():
        place(image, address, data)

    struct.pack_into(">H", image, 0x18E, mega_drive_checksum(image))
    return bytes(image)


def main(argv):
    if len(argv) != 2:
        sys.stderr.write("usage: make_test_rom.py <output.bin>\n")
        return 2
    with open(argv[1], "wb") as output:
        output.write(build_rom())
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
