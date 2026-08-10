cmake_minimum_required(VERSION 3.20)

if(WIN32)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

project(ExodusCore LANGUAGES CXX)

if(NOT WIN32 AND NOT CMAKE_GENERATOR MATCHES "Ninja")
    message(FATAL_ERROR "The Linux core build requires the Ninja generator")
endif()

if(NOT WIN32 AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "The Linux core build requires clang++")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(WIN32)
    add_compile_definitions(UNICODE _UNICODE)
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo MinSizeRel)
endif()

find_package(Threads REQUIRED)
if(WIN32)
    unset(EXPAT_LIBRARY CACHE)
    unset(EXPAT_LIBRARY_DEBUG CACHE)
    unset(EXPAT_LIBRARY_RELEASE CACHE)
    find_package(EXPAT REQUIRED)
    find_package(ZLIB REQUIRED)
    find_package(PNG REQUIRED)
    find_package(JPEG REQUIRED)
    set(EXODUS_EXPAT_TARGET EXPAT::EXPAT)
    set(EXODUS_ZLIB_TARGET ZLIB::ZLIB)
    set(EXODUS_PNG_TARGET PNG::PNG)
    set(EXODUS_JPEG_TARGET JPEG::JPEG)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(EXPAT REQUIRED IMPORTED_TARGET expat)
    pkg_check_modules(ZLIB REQUIRED IMPORTED_TARGET zlib)
    pkg_check_modules(PNG REQUIRED IMPORTED_TARGET libpng)
    pkg_check_modules(JPEG REQUIRED IMPORTED_TARGET libjpeg)
    set(EXODUS_EXPAT_TARGET PkgConfig::EXPAT)
    set(EXODUS_ZLIB_TARGET PkgConfig::ZLIB)
    set(EXODUS_PNG_TARGET PkgConfig::PNG)
    set(EXODUS_JPEG_TARGET PkgConfig::JPEG)
endif()

set(EXODUS_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${EXODUS_GENERATED_DIR}")

# CMake requires at least one translation unit for a real static archive. Several
# MSBuild projects contain only headers/templates, so give them a build-tree-only
# source without altering the original source tree.
file(WRITE "${EXODUS_GENERATED_DIR}/empty.cpp"
    "// Generated placeholder for source-less MSBuild static-library projects.\n")

# The original Image project includes libtiff unconditionally. Linux core builds
# intentionally disable that optional codec: TIFFClientOpen always fails, which
# preserves the existing LoadTIFFImage false-return path without a libtiff link.
file(WRITE "${EXODUS_GENERATED_DIR}/tiffio.h" [=[
#pragma once

#include <stddef.h>
#include <stdint.h>

typedef struct tiff TIFF;
typedef void* thandle_t;
typedef ptrdiff_t tmsize_t;
typedef uint64_t toff_t;
typedef uint32_t uint32;
typedef uint64_t uint64;

typedef tmsize_t (*TIFFReadWriteProc)(thandle_t, void*, tmsize_t);
typedef uint64 (*TIFFSeekProc)(thandle_t, uint64, int);
typedef int (*TIFFCloseProc)(thandle_t);
typedef uint64 (*TIFFSizeProc)(thandle_t);
typedef int (*TIFFMapFileProc)(thandle_t, void**, toff_t*);
typedef void (*TIFFUnmapFileProc)(thandle_t, void*, toff_t);

static inline TIFF* TIFFClientOpen(const char*, const char*, thandle_t,
    TIFFReadWriteProc, TIFFReadWriteProc, TIFFSeekProc, TIFFCloseProc,
    TIFFSizeProc, TIFFMapFileProc, TIFFUnmapFileProc)
{
    return (TIFF*)0;
}

static inline int TIFFGetField(TIFF*, uint32, ...)
{
    return 0;
}

static inline int TIFFReadRGBAImage(TIFF*, uint32, uint32, uint32*, int)
{
    return 0;
}

#define TIFFTAG_IMAGEWIDTH 256
#define TIFFTAG_IMAGELENGTH 257
#define TIFFGetR(pixel) ((uint32)(pixel) & 0xffU)
#define TIFFGetG(pixel) (((uint32)(pixel) >> 8U) & 0xffU)
#define TIFFGetB(pixel) (((uint32)(pixel) >> 16U) & 0xffU)
#define TIFFGetA(pixel) (((uint32)(pixel) >> 24U) & 0xffU)
]=])

function(exodus_static_library target project_dir)
    set(sources ${ARGN})
    if(NOT sources)
        set(sources "${EXODUS_GENERATED_DIR}/empty.cpp")
    else()
        list(TRANSFORM sources PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/${project_dir}/")
    endif()

    add_library("${target}" STATIC ${sources})
    target_include_directories("${target}"
        PUBLIC
            "${CMAKE_CURRENT_SOURCE_DIR}/Support Libraries"
            "${CMAKE_CURRENT_SOURCE_DIR}/ExodusSDK"
            "${CMAKE_CURRENT_SOURCE_DIR}/Devices"
        PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/${project_dir}"
    )
    target_compile_features("${target}" PUBLIC cxx_std_17)
    target_compile_definitions("${target}"
        PUBLIC
            _STATICLIB
            "$<$<CONFIG:Debug>:_DEBUG>"
            "$<$<NOT:$<CONFIG:Debug>>:_SECURE_SCL=0>"
            "$<$<NOT:$<CONFIG:Debug>>:NDEBUG>"
    )
endfunction()

# Support Libraries. Source lists are the ClCompile entries in each .vcxproj.
exodus_static_library(MarshalSupport "Support Libraries/MarshalSupport")
exodus_static_library(ThinContainers "Support Libraries/ThinContainers")
exodus_static_library(CallbackSupport "Support Libraries/CallbackSupport")
exodus_static_library(DataConversion "Support Libraries/DataConversion")
exodus_static_library(Debug "Support Libraries/Debug"
    CrashReport.cpp
    Threading.cpp
)
exodus_static_library(Stream "Support Libraries/Stream"
    Buffer.cpp
    File.cpp
    Stream.cpp
    WAVFile.cpp
)
exodus_static_library(StreamInterface "Support Libraries/StreamInterface")
exodus_static_library(HierarchicalStorage "Support Libraries/HierarchicalStorage"
    HierarchicalStorageAttribute.cpp
    HierarchicalStorageNode.cpp
    HierarchicalStorageTree.cpp
)
exodus_static_library(HierarchicalStorageInterface "Support Libraries/HierarchicalStorageInterface")
exodus_static_library(Image "Support Libraries/Image"
    Image.cpp
    ImageSet.cpp
)
exodus_static_library(ImageInterface "Support Libraries/ImageInterface")
exodus_static_library(ThreadLib "Support Libraries/ThreadLib"
    MemoryBarrier.cpp
    ReadWriteLock.cpp
    ReferenceCounter.cpp
    ThreadLib.cpp
)
exodus_static_library(ZIP "Support Libraries/ZIP"
    Deflate.cpp
    ZIPArchive.cpp
    ZIPFileEntry.cpp
)

# Exodus SDK.
exodus_static_library(DeviceInterface "ExodusSDK/DeviceInterface"
    LogEntry.cpp
)
exodus_static_library(Device "ExodusSDK/Device"
    Device.cpp
)
exodus_static_library(Processor "ExodusSDK/Processor"
    Breakpoint.cpp
    OpcodeInfo.cpp
    Processor.cpp
    Watchpoint.cpp
)
exodus_static_library(GenericAccess "ExodusSDK/GenericAccess"
    GenericAccessCommandInfo.cpp
    GenericAccessDataInfo.cpp
    GenericAccessDataValueBool.cpp
    GenericAccessDataValueDouble.cpp
    GenericAccessDataValueFilePath.cpp
    GenericAccessDataValueFloat.cpp
    GenericAccessDataValueFolderPath.cpp
    GenericAccessDataValueInt.cpp
    GenericAccessDataValueString.cpp
    GenericAccessDataValueUInt.cpp
    GenericAccessGroup.cpp
    GenericAccessGroupCollectionEntry.cpp
    GenericAccessGroupCommandEntry.cpp
    GenericAccessGroupDataEntry.cpp
    GenericAccessGroupSingleSelectionList.cpp
    GenericAccessPage.cpp
)
exodus_static_library(SystemInterface "ExodusSDK/SystemInterface"
    EmbeddedROMInfo.cpp
    ModuleSettingInfo.cpp
    ModuleSettingOptionInfo.cpp
)
exodus_static_library(ExtensionInterface "ExodusSDK/ExtensionInterface"
    ConnectorInfo.cpp
    LoadedModuleInfo.cpp
    MenuHandlerBase.cpp
    ViewBase.cpp
    ViewPresenterBase.cpp
)
exodus_static_library(TimedBuffers "ExodusSDK/TimedBuffers")
exodus_static_library(Extension "ExodusSDK/Extension"
    Extension.cpp
)

# Emulation devices.
exodus_static_library(M68000 "Devices/M68000"
    EffectiveAddress.cpp
    interface.cpp
    M68000.cpp
    M68000Instruction.cpp
)
exodus_static_library(Z80 "Devices/Z80"
    EffectiveAddress.cpp
    interface.cpp
    Z80.cpp
    Z80Instruction.cpp
)
exodus_static_library(315-5313 "Devices/315-5313"
    interface.cpp
    S315-5313_General.cpp
    S315-5313_Ports.cpp
    S315-5313_Rendering.cpp
    S315-5313_Timing.cpp
)
exodus_static_library(YM2612 "Devices/YM2612"
    interface.cpp
    YM2612.cpp
)
exodus_static_library(SN76489 "Devices/SN76489"
    interface.cpp
    SN76489.cpp
)
exodus_static_library(Memory "Devices/Memory"
    interface.cpp
    MemoryRead.cpp
    MemoryWrite.cpp
    RAM16.cpp
    RAM16Variable.cpp
    RAM32.cpp
    RAM32Variable.cpp
    RAM8.cpp
    RAM8Variable.cpp
    ROM16.cpp
    ROM16Variable.cpp
    ROM32.cpp
    ROM32Variable.cpp
    ROM8.cpp
    ROM8Variable.cpp
    SharedRAM.cpp
    TimedBufferInt.cpp
    TimedBufferIntDevice.cpp
)
exodus_static_library(MD1600IO "Devices/MD1600IO"
    A10000.cpp
    interface.cpp
    MDBusArbiter.cpp
    MDControl3.cpp
    MDControl6.cpp
)

# Extensions.
#
# Extensions/ as a whole is not in this build, because every *Menus project under it is
# Win32 GUI code with no headless meaning. MDExtensions is the exception: it contains
# MegaDriveROMLoader, which is what turns a cartridge image into a loadable module
# definition, and without which no ROM-capable module can even be constructed. Its only
# Win32 dependency was the interactive file dialog and the message boxes, both of which are
# now compiled out on non-Windows targets.
#
# FileOpenMenuHandler.cpp is deliberately absent: it is purely the File menu entry that
# calls into the loader, and the loader is reached through LoadROMFileFromPath here instead.
exodus_static_library(MDExtensions "Extensions/MDExtensions"
    interface.cpp
    MegaDriveROMLoader.cpp
)
if(WIN32)
    target_sources(MDExtensions PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Extensions/MDExtensions/FileOpenMenuHandler.cpp")
endif()

# Headless system core. System_Wnd.cpp is an unconditional ClCompile item in
# System.vcxproj, so it remains in the derived source list for the porting work.
exodus_static_library(System "System"
    BusInterface.cpp
    ClockSource.cpp
    DataRemapTable.cpp
    DeviceContext.cpp
    ExecutionManager.cpp
    interface.cpp
    ModuleManager.cpp
    System.cpp
    System_Wnd.cpp
)

# Public/private package dependencies and ProjectReference edges, restricted to
# the requested core target set. WindowsSupport and AudioStream edges are
# deliberately absent because those projects are outside the Linux core scope.
target_link_libraries(Debug PUBLIC Stream ThreadLib ZIP DataConversion)
target_link_libraries(Stream PUBLIC StreamInterface Debug)
target_link_libraries(HierarchicalStorageInterface PUBLIC
    StreamInterface MarshalSupport ${EXODUS_EXPAT_TARGET})
target_link_libraries(HierarchicalStorage PUBLIC
    HierarchicalStorageInterface Stream ${EXODUS_EXPAT_TARGET})
target_link_libraries(ImageInterface PUBLIC StreamInterface)
target_link_libraries(Image PUBLIC
    ImageInterface StreamInterface Debug Stream ${EXODUS_PNG_TARGET} ${EXODUS_JPEG_TARGET})
target_include_directories(Image BEFORE PUBLIC "${EXODUS_GENERATED_DIR}")
target_link_libraries(ThreadLib PUBLIC Threads::Threads)
target_link_libraries(ZIP PUBLIC StreamInterface Stream ${EXODUS_ZLIB_TARGET})

target_link_libraries(DeviceInterface PUBLIC
    StreamInterface ImageInterface MarshalSupport HierarchicalStorageInterface
    DataConversion)
target_link_libraries(Device PUBLIC DeviceInterface)
target_link_libraries(Processor PUBLIC
    DeviceInterface HierarchicalStorageInterface Device ThinContainers
    DataConversion MarshalSupport ThreadLib Stream)
target_link_libraries(GenericAccess PUBLIC MarshalSupport ThreadLib DataConversion)
target_link_libraries(SystemInterface PUBLIC ExtensionInterface MarshalSupport)
target_link_libraries(ExtensionInterface PUBLIC
    StreamInterface HierarchicalStorageInterface MarshalSupport DeviceInterface
    CallbackSupport)
target_link_libraries(TimedBuffers PUBLIC HierarchicalStorageInterface Debug)
target_link_libraries(Extension PUBLIC ExtensionInterface)

target_link_libraries(M68000 PUBLIC GenericAccess Processor)
target_link_libraries(Z80 PUBLIC GenericAccess Processor)
target_link_libraries(315-5313 PUBLIC Device GenericAccess Image)
target_link_libraries(YM2612 PUBLIC Device GenericAccess Stream)
target_link_libraries(SN76489 PUBLIC Device GenericAccess Stream)
target_link_libraries(Memory PUBLIC Device)
target_link_libraries(MD1600IO PUBLIC Device)
target_link_libraries(MDExtensions PUBLIC
    Extension ExtensionInterface HierarchicalStorage Stream DataConversion)
# So that the static extension registry can include "MDExtensions/MegaDriveROMLoader.h" the
# same way the device registry includes "M68000/M68000.h".
target_include_directories(MDExtensions PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Extensions")
target_link_libraries(System PUBLIC
    DeviceInterface ExtensionInterface HierarchicalStorage Image Stream)

set(EXODUS_CORE_LIBRARIES
    MarshalSupport
    ThinContainers
    CallbackSupport
    DataConversion
    Debug
    Stream
    StreamInterface
    HierarchicalStorage
    HierarchicalStorageInterface
    Image
    ImageInterface
    ThreadLib
    ZIP
    DeviceInterface
    Device
    Processor
    GenericAccess
    SystemInterface
    ExtensionInterface
    TimedBuffers
    Extension
    M68000
    Z80
    315-5313
    YM2612
    SN76489
    Memory
    MD1600IO
    MDExtensions
    System
)

# Headless host and probe executable.
#
# host/ implements IGUIExtensionInterface and IViewManager, which is the role
# Exodus/ExodusInterface.cpp plays in the Windows build. That file is 4000 lines of Win32
# and is excluded here; only the two platform independent helpers below are reused from
# that directory.
add_executable(exodus-probe
    "${CMAKE_CURRENT_SOURCE_DIR}/host/ExodusProbe.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/host/HeadlessHost.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/host/HeadlessHostConfig.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/host/HeadlessViewManager.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/host/StaticDeviceRegistry.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/host/StaticExtensionRegistry.cpp"
    # The concrete IDeviceInfo and IExtensionInfo passed across the device and extension
    # registration interfaces. They contain no platform specific code, so they are reused
    # rather than duplicated under host/.
    "${CMAKE_CURRENT_SOURCE_DIR}/Exodus/DeviceInfo.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Exodus/ExtensionInfo.cpp"
    # The path handling half of WindowsSupport, which the system and device libraries call
    # into. It is compiled directly into the executable rather than being added as another
    # static library, so that static archive ordering cannot leave those references
    # unresolved.
    "${CMAKE_CURRENT_SOURCE_DIR}/Support Libraries/WindowsSupport/PathFunctions.cpp"
    # The audio output backend the YM2612 and SN76489 render threads call into. Its POSIX
    # implementation is a no-op sink, which is what a headless analysis build wants, but the
    # symbols still have to exist. Compiled into the executable for the same reason as the
    # path functions above.
    "${CMAKE_CURRENT_SOURCE_DIR}/Support Libraries/AudioStream/AudioStream.cpp"
)
target_include_directories(exodus-probe
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/host"
        "${CMAKE_CURRENT_SOURCE_DIR}/Exodus"
        "${CMAKE_CURRENT_SOURCE_DIR}/System"
)
target_link_libraries(exodus-probe PRIVATE ${EXODUS_CORE_LIBRARIES})
if(WIN32)
    target_sources(exodus-probe PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Support Libraries/WindowsSupport/WindowFunctions.cpp")
    target_link_libraries(exodus-probe PRIVATE
        winmm version dwmapi opengl32 comctl32)
endif()


# MCP daemon.
#
# Serves the emulation core's analysis tooling over the Model Context Protocol on stdio.
# It reuses the same headless host as exodus-probe, so the host sources and the two
# platform helpers below are listed again here rather than being factored into a shared
# object library, which would mean restructuring the targets above.
add_executable(exodus-mcpd
    "${CMAKE_CURRENT_SOURCE_DIR}/mcp/Main.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/mcp/Json.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/mcp/TextCodec.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/mcp/Transport.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/mcp/Server.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/mcp/Session.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/mcp/ToolRegistry.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/mcp/Tools.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/mcp/ToolsSession.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/mcp/ToolsCpu.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/mcp/ToolsBreakpoint.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/mcp/ToolsTrace.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/mcp/ToolsDevice.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/mcp/ToolsDisasm.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/mcp/GenericAccessBridge.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/mcp/DisassemblyGraph.cpp"
    # Shared with exodus-probe. See the comments on that target for why each is here.
    "${CMAKE_CURRENT_SOURCE_DIR}/host/HeadlessHost.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/host/HeadlessHostConfig.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/host/HeadlessViewManager.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/host/StaticDeviceRegistry.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/host/StaticExtensionRegistry.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Exodus/DeviceInfo.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Exodus/ExtensionInfo.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Support Libraries/WindowsSupport/PathFunctions.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Support Libraries/AudioStream/AudioStream.cpp"
)
target_include_directories(exodus-mcpd
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/mcp"
        "${CMAKE_CURRENT_SOURCE_DIR}/host"
        "${CMAKE_CURRENT_SOURCE_DIR}/Exodus"
        "${CMAKE_CURRENT_SOURCE_DIR}/System"
)
target_link_libraries(exodus-mcpd PRIVATE ${EXODUS_CORE_LIBRARIES})
