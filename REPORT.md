# Linux core CMake report

## Result

The requested configure command succeeds:

```text
cmake -B build -G Ninja -DCMAKE_CXX_COMPILER=clang++
```

It configured with CMake's Ninja generator, clang++ 21.1.8, and C++17. A
subsequent `ninja -C build -j2` invoked the compiler for real project sources
and stopped at the expected unported Windows dependency: `ThreadLib` includes
`WindowsSupport/WindowsSupport.pkg`, which reaches `Windows.h`.

## Targets

All requested modules are real static-library targets. Projects with no
`ClCompile` items use one empty translation unit generated under the build
directory; no repository `.cpp`, `.h`, or `.inl` source was changed.

- Support Libraries: `MarshalSupport`, `ThinContainers`, `CallbackSupport`,
  `DataConversion`, `Debug`, `Stream`, `StreamInterface`,
  `HierarchicalStorage`, `HierarchicalStorageInterface`, `Image`,
  `ImageInterface`, `ThreadLib`, `ZIP`
- ExodusSDK: `DeviceInterface`, `Device`, `Processor`, `GenericAccess`,
  `SystemInterface`, `ExtensionInterface`, `TimedBuffers`, `Extension`
- Devices: `M68000`, `Z80`, `315-5313`, `YM2612`, `SN76489`, `Memory`,
  `MD1600IO`
- System: `System`
- Link probe: `exodus-probe`

`exodus-probe` has a build-directory-generated `main()` that returns zero and
links every core static library. No targets were created for `Exodus/`,
`Extensions/`, `WindowsControls`, `WindowsSupport`, `Third/`, `AudioStream`, or
test projects/directories.

## Include roots

The shared include roots come from `IncludeReference.props` and, importantly,
are the umbrella-header parent directories:

- `Support Libraries/`
- `ExodusSDK/`
- `Devices/`

Each library also gets its own project directory as a private include path.
`Image` additionally publishes the build-generated TIFF compatibility-header
directory so dependants that include `Image/Image.pkg` see the same disabled
TIFF API.

## Preprocessor definitions

The static Linux configuration carries over these applicable property-sheet
definitions:

- `_STATICLIB` from `StaticLibDefines.props` and
  `ExportExodusStaticInterface.props`
- `_DEBUG` for the Debug configuration, from `DebugOptimizationLLVM.props`
- `_SECURE_SCL=0` and `NDEBUG` for non-Debug configurations, from
  `ReleaseOptimizationLLVM.props`

`EX_DLLINTERFACE` is never defined. The Windows platform markers `WIN32` and
`_WINDOWS`, although present beside the configuration definitions in the
original optimization property sheets, were intentionally not carried into a
Linux build.

## Third-party dependencies and TIFF

The build requires all installed dependencies through pkg-config imported
targets:

- `expat` for `HierarchicalStorage`
- `zlib` for `ZIP`
- `libpng` and `libjpeg` for `Image`

No source-tree copy under `Third/` is referenced. Since libtiff is unavailable
and the existing image headers include `tiffio.h` unconditionally, CMake
generates a minimal build-tree `tiffio.h` shim. Its `TIFFClientOpen` and decode
operations always fail, preserving the existing `LoadTIFFImage()` false-result
path and requiring no libtiff headers or library. No source file was patched.

## Unresolved or deliberately unmapped MSBuild metadata

- Twelve requested projects have `ProjectReference` edges to excluded
  projects. `Debug`, `Image`, `ImageInterface`, `Stream`, `ThreadLib`, `ZIP`,
  `DeviceInterface`, `ExtensionInterface`, `Processor`, and `TimedBuffers`
  reference `WindowsSupport`; `SN76489` and `YM2612` reference `AudioStream`.
  Those target edges were omitted to honor the requested core target list.
  The remaining source-level includes are expected porting failures.
- `System_Wnd.cpp` is an unconditional `ClCompile` item in `System.vcxproj`.
  It remains in the derived source list because the MSBuild project provides
  no condition that identifies it as removable for a headless build.
- The MSBuild projects define only Windows Win32/x64 configurations, including
  MSVC runtime selection, PGO modes, Windows output paths, manifests, and
  DLL/static variants. Those Windows-only settings have no direct Linux CMake
  mapping; CMake uses its normal Debug/Release-family configurations and all
  requested module targets are static.
- MSVC `#pragma comment(lib, ...)` auto-link metadata is not meaningful to
  clang on Linux. Its supported third-party equivalents are represented by
  the pkg-config target links above.

