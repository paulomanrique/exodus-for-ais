#ifndef __MEGADRIVEROMLOADER_H__
#define __MEGADRIVEROMLOADER_H__
#include "Extension/Extension.pkg"

class MegaDriveROMLoader :public Extension
{
public:
	// Constructors
	MegaDriveROMLoader(const std::wstring& implementationName, const std::wstring& instanceName, unsigned int moduleID);
	~MegaDriveROMLoader();

	// ROM loading functions
	void LoadROMFile();
	// Loads a specific ROM file, without asking the user to pick one. This is everything
	// LoadROMFile does once a file has been chosen: build the module definition, write it
	// out, and load it into the running system. LoadROMFile is implemented in terms of this
	// function, so the two paths cannot drift apart.
	//
	// It exists because LoadROMFile is menu driven, and its very first step is an
	// interactive open file dialog. A headless host has no user to present that dialog to,
	// so SelectExistingFile returns false there and LoadROMFile can never get past it. This
	// entry point is how a caller that already knows the path - a command line option, or an
	// automation interface - loads a cartridge.
	//
	// Returns false if the ROM could not be read, the generated module could not be written,
	// or the system refused to load it. In every case the reason is written to the system
	// event log first.
	bool LoadROMFileFromPath(const std::wstring& romFilePath);
	void UnloadROMFile();

	// Window functions
	// Menu handling is Win32 only. On other platforms the Extension base class
	// implementations are inherited: RegisterSystemMenuHandler returns false, meaning "this
	// extension contributes no menus", and AddSystemMenuItems is never called as a result.
	// Nothing else about the extension depends on them.
#ifdef _WIN32
	virtual bool RegisterSystemMenuHandler();
	virtual void AddSystemMenuItems(SystemMenu systemMenu, IMenuSegment& menuSegment);
#endif

private:
	// Structures
	struct MegaDriveROMHeader;

	// View and menu classes
#ifdef _WIN32
	class FileOpenMenuHandler;
	friend class FileOpenMenuHandler;
#endif

private:
	// ROM loading functions
	void UnloadROMFileFromModulePath(const std::wstring& targetROMModulePath) const;

	// Error reporting
	// Reports a failure to the caller. The system event log is the channel that works on
	// every host, and is the only one a headless client can read, so everything goes there.
	// On Windows the interactive message box the original code showed is kept as well, so
	// that a user driving the File menu still gets told to their face.
	void ReportError(const std::wstring& text) const;

	// ROM module generation
	bool BuildROMFileModuleFromFile(const std::wstring& filePath, IHierarchicalStorageNode& node, std::wstring& romName);
	bool SaveOutputROMModule(IHierarchicalStorageTree& tree, const std::wstring& filePath);

	// ROM analysis functions
	bool LoadROMHeaderFromFile(const std::wstring& filePath, MegaDriveROMHeader& romHeader) const;
	static bool AutoDetectRegionCode(const MegaDriveROMHeader& romHeader, std::wstring& regionCode);
	static bool AutoDetectBackupRAMSupport(const MegaDriveROMHeader& romHeader, unsigned int& sramStartLocation, unsigned int& sramByteSize, bool& linkedToEvenAddress, bool& linkedToOddAddress, bool& sram16Bit, std::vector<unsigned char>& initialRAMData);
	static bool StringStartsWith(const std::string& targetString, const std::string& compareString);

private:
	// Menu handling
#ifdef _WIN32
	FileOpenMenuHandler* _menuHandler;
#endif

	// Loaded ROM info
	std::list<std::wstring> _currentlyLoadedROMModuleFilePaths;
};

#include "MegaDriveROMLoader.inl"
#endif
