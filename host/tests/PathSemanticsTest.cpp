// Checks the POSIX behaviour of the path functions in Support Libraries/WindowsSupport.
//
// These functions used to hardcode Windows path semantics, which compiled on Linux but
// produced Windows shaped paths, so the daemon could not load a file by a POSIX path. This
// test pins the behaviour that replaced it. It is deliberately standalone: the functions
// under test have no dependencies beyond the standard library, so the test does not need
// the rest of the build to be working.
#include "WindowsSupport/PathFunctions.h"
#include <iostream>
#include <string>
#include <vector>

namespace {

unsigned int failureCount = 0;

void Check(bool condition, const std::string& description)
{
	if (!condition)
	{
		std::cout << "FAIL: " << description << '\n';
		++failureCount;
	}
}

void CheckEqual(const std::wstring& actual, const std::wstring& expected, const std::string& description)
{
	if (actual != expected)
	{
		std::wcout << L"FAIL: ";
		std::cout << description;
		std::wcout << L" (expected \"" << expected << L"\", got \"" << actual << L"\")\n";
		++failureCount;
	}
}

void TestSeparator()
{
	CheckEqual(PathCombinePaths(L"/home/user", L"rom.bin"), L"/home/user/rom.bin", "PathCombinePaths uses a forward slash");
	CheckEqual(PathCombinePaths(L"/home/user/", L"rom.bin"), L"/home/user/rom.bin", "PathCombinePaths does not double an existing separator");
	CheckEqual(PathCombinePaths(L"", L"rom.bin"), L"rom.bin", "PathCombinePaths with an empty head returns the tail");
	CheckEqual(PathCombinePaths(L"/", L"home"), L"/home", "PathCombinePaths against the root does not double the separator");

	// A backslash is an ordinary character in a POSIX file name, and must not be treated
	// as a separator.
	CheckEqual(PathGetFileName(L"/tmp/back\\slash.bin"), L"back\\slash.bin", "PathGetFileName does not split on a backslash");
	CheckEqual(PathGetDirectory(L"/tmp/back\\slash.bin"), L"/tmp/", "PathGetDirectory does not split on a backslash");
	CheckEqual(PathCombinePaths(L"/tmp/dir\\", L"file.bin"), L"/tmp/dir\\/file.bin", "PathCombinePaths does not treat a trailing backslash as a separator");
}

void TestRelativeAndAbsolute()
{
	Check(!PathIsRelativePath(L"/home/user/rom.bin"), "a leading slash means absolute");
	Check(!PathIsRelativePath(L"/"), "the root directory is absolute");
	Check(PathIsRelativePath(L"Modules/rom.bin"), "a bare name is relative");
	Check(PathIsRelativePath(L"./rom.bin"), "a leading dot is relative");
	Check(PathIsRelativePath(L"../rom.bin"), "a leading double dot is relative");
	Check(PathIsRelativePath(L""), "an empty path is relative");

	// There are no drive letters and no UNC paths on a POSIX system. Both of these are
	// ordinary relative paths here, and used to be misreported as absolute.
	Check(PathIsRelativePath(L"C:\\Modules\\rom.bin"), "a drive letter is not absolute on POSIX");
	Check(PathIsRelativePath(L"X:relative"), "a colon in the second character is not a drive specifier");
	Check(!PathIsRelativePath(L"//server/share/rom.bin"), "a leading double slash is the root, not a UNC prefix");
}

void TestSplitAndRebuild()
{
	std::vector<std::wstring> absoluteComponents = SplitPathIntoComponents(L"/home/user/Modules/rom.bin");
	Check(absoluteComponents.size() == 5, "an absolute path splits into a root plus its elements");
	if (absoluteComponents.size() == 5)
	{
		CheckEqual(absoluteComponents[0], L"/", "the first component of an absolute path is the root");
		CheckEqual(absoluteComponents[1], L"home", "the second component of an absolute path");
		CheckEqual(absoluteComponents[4], L"rom.bin", "the last component of an absolute path");
	}
	CheckEqual(BuildPathFromComponents(absoluteComponents), L"/home/user/Modules/rom.bin", "an absolute path survives a split and rebuild");

	std::vector<std::wstring> relativeComponents = SplitPathIntoComponents(L"Modules/rom.bin");
	Check(relativeComponents.size() == 2, "a relative path splits into just its elements");
	CheckEqual(BuildPathFromComponents(relativeComponents), L"Modules/rom.bin", "a relative path survives a split and rebuild");

	std::vector<std::wstring> rootComponents = SplitPathIntoComponents(L"/");
	Check(rootComponents.size() == 1, "the root directory splits into a single component");
	CheckEqual(BuildPathFromComponents(rootComponents), L"/", "the root directory survives a split and rebuild");

	// Repeated separators collapse, matching the way the kernel resolves them.
	CheckEqual(BuildPathFromComponents(SplitPathIntoComponents(L"/home//user///rom.bin")), L"/home/user/rom.bin", "repeated separators collapse");
}

void TestBasePaths()
{
	Check(PathStartsWithBasePath(L"/home/user", L"/home/user/Modules"), "a path starts with its own base path");
	Check(!PathStartsWithBasePath(L"/home/user", L"/home/other"), "an unrelated path does not start with the base path");

	// Paths are case sensitive here, unlike on Windows.
	Check(!PathStartsWithBasePath(L"/home/user", L"/HOME/USER/Modules"), "base path matching is case sensitive on POSIX");

	CheckEqual(PathRemoveBasePath(L"/home/user", L"/home/user/Modules/rom.bin"), L"Modules/rom.bin", "PathRemoveBasePath strips the base and the separator");

	std::wstring relativePath;
	Check(PathBuildRelativePathToTarget(L"/home/user/Modules", L"/home/user/Captures/trace.txt", true, relativePath), "a relative path can be built between two absolute paths");
	CheckEqual(relativePath, L"../Captures/trace.txt", "the relative path walks up and back down");

	Check(PathBuildRelativePathToTarget(L"/a/b", L"/c/d", false, relativePath), "two absolute paths always share the root");
	CheckEqual(relativePath, L"../../c/d", "unrelated absolute paths are related through the root");
}

void TestWorkingDirectory()
{
	std::wstring workingDirectory = PathGetCurrentWorkingDirectory();
	Check(!workingDirectory.empty(), "the working directory can be read");
	Check(!PathIsRelativePath(workingDirectory), "the working directory is an absolute path");
}

} // namespace

int main()
{
	TestSeparator();
	TestRelativeAndAbsolute();
	TestSplitAndRebuild();
	TestBasePaths();
	TestWorkingDirectory();

	if (failureCount > 0)
	{
		std::cout << failureCount << " check(s) failed\n";
		return 1;
	}
	std::cout << "All path semantics checks passed\n";
	return 0;
}
