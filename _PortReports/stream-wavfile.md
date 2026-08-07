# Stream Linux Port Report

## Changes by file

### `File.inl`

- Kept the existing Win32 `CreateFile` implementation under `_WIN32`.
- Completed the POSIX `open()` flag mapping: read-only, write-only, and read/write access use `O_RDONLY`, `O_WRONLY`, and `O_RDWR`; create/truncate modes use `O_CREAT`, `O_EXCL`, and `O_TRUNC` as appropriate.
- Changed the creation mode passed to `open()` to `0644`.
- Preserved the existing POSIX `int` file descriptor representation, UTF-8 path conversion, EINTR retry, and `-1` invalid-handle convention used by `File.h` and `File.cpp`.

### `WAVFile.h`

- Kept the Windows multimedia include and `HMMIO` member on Windows.
- Added non-Windows fixed-width definitions of `DWORD`, `WORD`, `FOURCC`, `MMCKINFO`, and `WAVEFORMATEX`, with byte packing and format-layout comments following `ImageInterface/BitmapTypes.h`.
- Added the portable `WAVE_FORMAT_PCM` identifier.
- Replaced the non-Windows multimedia handle with a `Stream::File` member and portable data-boundary/chunk-finalization state.

### `WAVFile.inl`

- Kept the existing Windows `CreateFile`/`mmio*` implementation behind `_WIN32`.
- Added explicit little-endian RIFF read/write helpers over `Stream::File`.
- Added portable creation of canonical PCM RIFF/WAVE files (`RIFF`, `fmt `, and `data` chunks).
- Added portable parsing of existing RIFF/WAVE files, including chunk scanning, unknown chunks, odd-byte chunk padding, format validation, data positioning, and sample-count calculation.
- Bounded portable reads to the declared `data` chunk.
- On close, flushes buffered sample data, writes an odd-byte pad when required, and patches the `data` chunk and RIFF sizes through `Stream::File` seeks and writes.

### `WAVFile.cpp`

- Kept the existing Windows `IsAtEnd()` behavior.
- Added a portable `IsAtEnd()` implementation based on the unread byte count in the WAV `data` chunk.

## MMIO replacement

The Windows implementation still uses `HMMIO`, `MMIOINFO`, and the `mmio*` family. The non-Windows implementation uses the already-ported `Stream::File` abstraction for opening, buffered/unbuffered byte I/O, seeking, size queries, and closing. RIFF chunk traversal and chunk-size finalization are implemented directly in `WAVFile` because those operations were previously supplied by `mmioDescend`, `mmioCreateChunk`, and `mmioAscend`.

## Verification

- Configured with `cmake -B build -G Ninja -DCMAKE_CXX_COMPILER=clang++`.
- Ran `ninja -C build -k 0 -j2`.
- `Buffer.cpp`, `File.cpp`, `WAVFile.cpp`, and `Stream.cpp` compiled without errors. No error originated in `Support Libraries/Stream/`.
- Ran a focused WAV round-trip smoke test against the compiled Stream objects: wrote three 16-bit PCM samples, closed and finalized the file, reopened it, verified format metadata and sample count, read the samples back exactly, and reached the data-chunk end.
- The full project build remains blocked by unrelated existing errors, including Win32 time types in `Support Libraries/ZIP/ZIPFileEntry.cpp`, incomplete `HierarchicalStorageInterface` types, BMP portability gaps, and wide-character Expat configuration.

## Stubs and unresolved Stream work

Nothing was stubbed, and no Stream-specific issue remains unresolved. `Stream.h`, `Stream.inl`, `Stream.cpp`, files outside `Support Libraries/Stream/`, and CMake files were not modified.
