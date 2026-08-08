#include "GenericAccessBridge.h"
#include "TextCodec.h"
#include "GenericAccess/GenericAccess.pkg"
#include <list>

namespace ExodusMcp {

namespace {

// A bound on how deep the group tree is walked. The tree is built by the device and is
// shallow in practice, but a cyclic or pathological tree must not take the daemon down.
const unsigned int MaximumGroupDepth = 24;

//----------------------------------------------------------------------------------------------------------------------
std::string DataTypeName(IGenericAccessDataValue::DataType dataType)
{
	switch (dataType)
	{
	case IGenericAccessDataValue::DataType::Bool:       return "bool";
	case IGenericAccessDataValue::DataType::Int:        return "int";
	case IGenericAccessDataValue::DataType::UInt:       return "uint";
	case IGenericAccessDataValue::DataType::Float:      return "float";
	case IGenericAccessDataValue::DataType::Double:     return "double";
	case IGenericAccessDataValue::DataType::String:     return "string";
	case IGenericAccessDataValue::DataType::FilePath:   return "file_path";
	case IGenericAccessDataValue::DataType::FolderPath: return "folder_path";
	}
	return "unknown";
}

//----------------------------------------------------------------------------------------------------------------------
std::string IntDisplayModeName(IGenericAccessDataValue::IntDisplayMode displayMode)
{
	switch (displayMode)
	{
	case IGenericAccessDataValue::IntDisplayMode::Binary:      return "binary";
	case IGenericAccessDataValue::IntDisplayMode::Octal:       return "octal";
	case IGenericAccessDataValue::IntDisplayMode::Decimal:     return "decimal";
	case IGenericAccessDataValue::IntDisplayMode::Hexadecimal: return "hexadecimal";
	}
	return "unknown";
}

//----------------------------------------------------------------------------------------------------------------------
std::string PageTypeName(IGenericAccessPage::Type pageType)
{
	switch (pageType)
	{
	case IGenericAccessPage::Type::Settings: return "settings";
	case IGenericAccessPage::Type::Debug:    return "debug";
	}
	return "unknown";
}

//----------------------------------------------------------------------------------------------------------------------
// Joins a parent path and a component. An empty component is skipped rather than producing
// a doubled separator, because a device is free to publish an unnamed group.
std::string JoinPath(const std::string& parentPath, const std::string& component)
{
	if (component.empty())
	{
		return parentPath;
	}
	if (parentPath.empty())
	{
		return component;
	}
	return parentPath + "/" + component;
}

} // namespace

//----------------------------------------------------------------------------------------------------------------------
// Constructors
//----------------------------------------------------------------------------------------------------------------------
GenericAccessBridge::GenericAccessBridge(IGenericAccess& target)
:_target(target)
{ }

//----------------------------------------------------------------------------------------------------------------------
// Tree walking
//----------------------------------------------------------------------------------------------------------------------
void GenericAccessBridge::WalkGroup(const IGenericAccessGroup& group, const std::string& parentPath, std::vector<ResolvedEntry>& entries, unsigned int depth) const
{
	if (depth > MaximumGroupDepth)
	{
		return;
	}

	// Marshal::Ret has to be materialized before it can be walked.
	std::list<IGenericAccessGroupEntry*> groupEntries = group.GetEntries();
	for (IGenericAccessGroupEntry* groupEntry : groupEntries)
	{
		if (groupEntry == 0)
		{
			continue;
		}

		switch (groupEntry->GetGroupEntryType())
		{
		case IGenericAccessGroupEntry::GroupEntryType::Group:{
			const IGenericAccessGroup* childGroup = dynamic_cast<const IGenericAccessGroup*>(groupEntry);
			if (childGroup != 0)
			{
				WalkGroup(*childGroup, JoinPath(parentPath, ToUtf8(childGroup->GetName())), entries, depth + 1);
			}
			break;}
		case IGenericAccessGroupEntry::GroupEntryType::Collection:{
			// A collection is a group whose children are keyed at runtime. It is walked as
			// a group; the keys become path components like any other name.
			const IGenericAccessGroupCollectionEntry* collection = dynamic_cast<const IGenericAccessGroupCollectionEntry*>(groupEntry);
			if (collection != 0)
			{
				WalkGroup(*collection, JoinPath(parentPath, ToUtf8(collection->GetName())), entries, depth + 1);
			}
			break;}
		case IGenericAccessGroupEntry::GroupEntryType::Data:{
			const IGenericAccessGroupDataEntry* dataEntry = dynamic_cast<const IGenericAccessGroupDataEntry*>(groupEntry);
			if (dataEntry != 0)
			{
				ResolvedEntry resolved;
				resolved.entry = groupEntry;
				resolved.dataID = dataEntry->GetDataID();
				resolved.hasDataID = true;
				resolved.isCommand = false;
				resolved.name = ToUtf8(dataEntry->GetName());
				resolved.path = JoinPath(parentPath, resolved.name);
				entries.push_back(resolved);
			}
			break;}
		case IGenericAccessGroupEntry::GroupEntryType::SingleSelectionList:{
			// A selection list is a data entry with an enumerated set of permitted values.
			// It is reachable for reading and writing exactly like a plain data entry; the
			// permitted values are reported by DescribePages.
			const IGenericAccessGroupSingleSelectionList* selectionList = dynamic_cast<const IGenericAccessGroupSingleSelectionList*>(groupEntry);
			if (selectionList != 0)
			{
				ResolvedEntry resolved;
				resolved.entry = groupEntry;
				resolved.dataID = selectionList->GetDataID();
				resolved.hasDataID = true;
				resolved.isCommand = false;
				resolved.name = ToUtf8(selectionList->GetName());
				resolved.path = JoinPath(parentPath, resolved.name);
				entries.push_back(resolved);
			}
			break;}
		case IGenericAccessGroupEntry::GroupEntryType::Command:{
			const IGenericAccessGroupCommandEntry* commandEntry = dynamic_cast<const IGenericAccessGroupCommandEntry*>(groupEntry);
			if (commandEntry != 0)
			{
				ResolvedEntry resolved;
				resolved.entry = groupEntry;
				resolved.commandID = commandEntry->GetCommandID();
				resolved.isCommand = true;
				resolved.name = ToUtf8(commandEntry->GetName());
				resolved.path = JoinPath(parentPath, resolved.name);
				entries.push_back(resolved);
			}
			break;}
		}
	}
}

//----------------------------------------------------------------------------------------------------------------------
std::vector<GenericAccessBridge::ResolvedEntry> GenericAccessBridge::CollectEntries() const
{
	std::vector<ResolvedEntry> entries;
	unsigned int pageCount = _target.GetGenericAccessPageCount();
	for (unsigned int pageNo = 0; pageNo < pageCount; ++pageNo)
	{
		const IGenericAccessPage* page = _target.GetGenericAccessPage(pageNo);
		if (page == 0)
		{
			continue;
		}
		const IGenericAccessGroup* contentRoot = page->GetContentRoot();
		if (contentRoot == 0)
		{
			continue;
		}
		WalkGroup(*contentRoot, ToUtf8(page->GetName()), entries, 0);
	}
	return entries;
}

//----------------------------------------------------------------------------------------------------------------------
bool GenericAccessBridge::Resolve(const std::string& path, ResolvedEntry& resolved, std::string& errorMessage) const
{
	std::vector<ResolvedEntry> entries = CollectEntries();
	for (const ResolvedEntry& entry : entries)
	{
		if (entry.path == path)
		{
			resolved = entry;
			return true;
		}
	}

	// A path that does not resolve is almost always a near miss, so the error names the
	// closest candidates rather than just saying no.
	std::string suggestions;
	unsigned int suggestionCount = 0;
	for (const ResolvedEntry& entry : entries)
	{
		if ((entry.name == path) || (entry.path.find(path) != std::string::npos))
		{
			if (suggestionCount >= 8)
			{
				suggestions += ", ...";
				break;
			}
			suggestions += suggestionCount++ ? ", " : "";
			suggestions += "\"" + entry.path + "\"";
		}
	}
	errorMessage = "no entry at path \"" + path + "\"";
	if (suggestionCount > 0)
	{
		errorMessage += "; did you mean " + suggestions + "?";
	}
	else
	{
		errorMessage += "; call device.describe to list the available paths";
	}
	return false;
}

//----------------------------------------------------------------------------------------------------------------------
// Value conversion
//----------------------------------------------------------------------------------------------------------------------
Json GenericAccessBridge::DescribeDataInfo(unsigned int dataID) const
{
	Json info = Json::MakeObject();
	const IGenericAccessDataInfo* dataInfo = _target.GetGenericDataInfo(dataID);
	if (dataInfo == 0)
	{
		return info;
	}

	IGenericAccessDataValue::DataType dataType = dataInfo->GetType();
	info.Set("type", DataTypeName(dataType));
	info.Set("read_only", dataInfo->GetReadOnly());

	// Limits, reported only for the type they apply to, so that a caller is not handed a
	// meaningless range.
	switch (dataType)
	{
	case IGenericAccessDataValue::DataType::Int:
		info.Set("min", dataInfo->GetIntMinValue());
		info.Set("max", dataInfo->GetIntMaxValue());
		info.Set("display", IntDisplayModeName(dataInfo->GetIntDisplayMode()));
		break;
	case IGenericAccessDataValue::DataType::UInt:
		info.Set("min", dataInfo->GetUIntMinValue());
		info.Set("max", dataInfo->GetUIntMaxValue());
		info.Set("display", IntDisplayModeName(dataInfo->GetIntDisplayMode()));
		break;
	case IGenericAccessDataValue::DataType::Float:
		info.Set("min", (double)dataInfo->GetFloatMinValue());
		info.Set("max", (double)dataInfo->GetFloatMaxValue());
		break;
	case IGenericAccessDataValue::DataType::Double:
		info.Set("min", dataInfo->GetDoubleMinValue());
		info.Set("max", dataInfo->GetDoubleMaxValue());
		break;
	case IGenericAccessDataValue::DataType::String:
		info.Set("max_length", dataInfo->GetStringMaxLength());
		break;
	default:
		break;
	}
	return info;
}

//----------------------------------------------------------------------------------------------------------------------
Json GenericAccessBridge::ReadEntryValue(const ResolvedEntry& resolved) const
{
	Json value = Json::MakeObject();
	if (!resolved.hasDataID)
	{
		return value;
	}

	const IGenericAccessDataInfo* dataInfo = _target.GetGenericDataInfo(resolved.dataID);
	if (dataInfo == 0)
	{
		value.Set("readable", false);
		return value;
	}
	const IGenericAccess::DataContext* dataContext = resolved.entry->GetDataContext();

	// The read is done through the concrete value type the device declares, so that the
	// typed value is available as a number rather than only as text. The display settings
	// are then applied on top, which is what turns a 68000 register into the hexadecimal
	// string the device intends it to be read as. Both forms are reported: the number is
	// what a program computes with, the display string is how the device says to show it.
	bool readSucceeded = false;
	switch (dataInfo->GetType())
	{
	case IGenericAccessDataValue::DataType::Bool:{
		GenericAccessDataValueBool dataValue;
		readSucceeded = _target.ReadGenericData(resolved.dataID, dataContext, dataValue);
		if (readSucceeded)
		{
			_target.ApplyGenericDataValueDisplaySettings(resolved.dataID, dataValue);
			value.Set("value", dataValue.GetValue());
			value.Set("display", ToUtf8(dataValue.GetValueString()));
		}
		break;}
	case IGenericAccessDataValue::DataType::Int:{
		GenericAccessDataValueInt dataValue;
		readSucceeded = _target.ReadGenericData(resolved.dataID, dataContext, dataValue);
		if (readSucceeded)
		{
			_target.ApplyGenericDataValueDisplaySettings(resolved.dataID, dataValue);
			value.Set("value", dataValue.GetValue());
			value.Set("display", ToUtf8(dataValue.GetValueString()));
		}
		break;}
	case IGenericAccessDataValue::DataType::UInt:{
		GenericAccessDataValueUInt dataValue;
		readSucceeded = _target.ReadGenericData(resolved.dataID, dataContext, dataValue);
		if (readSucceeded)
		{
			_target.ApplyGenericDataValueDisplaySettings(resolved.dataID, dataValue);
			value.Set("value", dataValue.GetValue());
			value.Set("display", ToUtf8(dataValue.GetValueString()));
		}
		break;}
	case IGenericAccessDataValue::DataType::Float:{
		GenericAccessDataValueFloat dataValue;
		readSucceeded = _target.ReadGenericData(resolved.dataID, dataContext, dataValue);
		if (readSucceeded)
		{
			_target.ApplyGenericDataValueDisplaySettings(resolved.dataID, dataValue);
			value.Set("value", (double)dataValue.GetValue());
			value.Set("display", ToUtf8(dataValue.GetValueString()));
		}
		break;}
	case IGenericAccessDataValue::DataType::Double:{
		GenericAccessDataValueDouble dataValue;
		readSucceeded = _target.ReadGenericData(resolved.dataID, dataContext, dataValue);
		if (readSucceeded)
		{
			_target.ApplyGenericDataValueDisplaySettings(resolved.dataID, dataValue);
			value.Set("value", dataValue.GetValue());
			value.Set("display", ToUtf8(dataValue.GetValueString()));
		}
		break;}
	default:{
		// String, file path and folder path all read as text, and there is no second form
		// to report.
		std::wstring textValue;
		readSucceeded = _target.ReadGenericData(resolved.dataID, dataContext, textValue);
		if (readSucceeded)
		{
			value.Set("value", ToUtf8(textValue));
			value.Set("display", ToUtf8(textValue));
		}
		break;}
	}

	value.Set("readable", readSucceeded);
	if (dataInfo->GetLockingSupported())
	{
		value.Set("locked", _target.GetGenericDataLocked(resolved.dataID, dataContext));
	}
	if (dataInfo->GetHighlightUsed())
	{
		// The device raises this to say the value changed recently. It is what drives the
		// highlight in the Windows debugger, and it is a cheap change detector here.
		value.Set("changed", _target.GetGenericDataHighlightState(resolved.dataID, dataContext));
	}
	return value;
}

//----------------------------------------------------------------------------------------------------------------------
// Description
//----------------------------------------------------------------------------------------------------------------------
Json GenericAccessBridge::DescribePages(bool includeValues) const
{
	std::vector<ResolvedEntry> entries = CollectEntries();

	Json pages = Json::MakeArray();
	unsigned int pageCount = _target.GetGenericAccessPageCount();
	for (unsigned int pageNo = 0; pageNo < pageCount; ++pageNo)
	{
		const IGenericAccessPage* page = _target.GetGenericAccessPage(pageNo);
		if (page == 0)
		{
			continue;
		}
		std::string pageName = ToUtf8(page->GetName());

		Json pageObject = Json::MakeObject();
		pageObject.Set("name", pageName);
		pageObject.Set("title", ToUtf8(page->GetTitle()));
		pageObject.Set("type", PageTypeName(page->GetPageType()));

		// The tree is flattened into a path-addressed list rather than reproduced as
		// nested JSON. The nesting is presentation: it exists so the Windows debugger can
		// draw collapsible groups. What a caller needs is the set of paths it can pass to
		// device.read and device.write, and the path already carries the structure.
		Json pageEntries = Json::MakeArray();
		std::string pagePrefix = pageName + "/";
		for (const ResolvedEntry& entry : entries)
		{
			bool inThisPage = (entry.path == pageName) || (entry.path.compare(0, pagePrefix.size(), pagePrefix) == 0);
			if (!inThisPage)
			{
				continue;
			}

			Json entryObject = Json::MakeObject();
			entryObject.Set("path", entry.path);
			entryObject.Set("name", entry.name);
			entryObject.Set("kind", entry.isCommand? "command": "data");
			if (entry.isCommand)
			{
				const IGenericAccessCommandInfo* commandInfo = _target.GetGenericCommandInfo(entry.commandID);
				entryObject.Set("can_execute", (commandInfo != 0)? commandInfo->GetCanExecute(): false);
			}
			else
			{
				Json dataInfo = DescribeDataInfo(entry.dataID);
				for (const auto& member : dataInfo.Members())
				{
					entryObject.Set(member.first, member.second);
				}
				if (includeValues)
				{
					Json value = ReadEntryValue(entry);
					for (const auto& member : value.Members())
					{
						entryObject.Set(member.first, member.second);
					}
				}
			}
			pageEntries.Push(entryObject);
		}
		pageObject.Set("entries", pageEntries);
		pageObject.Set("entry_count", pageEntries.Size());
		pages.Push(pageObject);
	}
	return pages;
}

//----------------------------------------------------------------------------------------------------------------------
Json GenericAccessBridge::ReadPageValues(const std::string& pageName) const
{
	Json values = Json::MakeArray();
	std::string pagePrefix = pageName + "/";
	for (const ResolvedEntry& entry : CollectEntries())
	{
		if (entry.isCommand)
		{
			continue;
		}
		if (!pageName.empty())
		{
			bool inThisPage = (entry.path == pageName) || (entry.path.compare(0, pagePrefix.size(), pagePrefix) == 0);
			if (!inThisPage)
			{
				continue;
			}
		}

		Json entryObject = Json::MakeObject();
		entryObject.Set("path", entry.path);
		entryObject.Set("name", entry.name);
		Json dataInfo = DescribeDataInfo(entry.dataID);
		if (dataInfo.Has("type"))
		{
			entryObject.Set("type", dataInfo["type"]);
		}
		Json value = ReadEntryValue(entry);
		for (const auto& member : value.Members())
		{
			entryObject.Set(member.first, member.second);
		}
		values.Push(entryObject);
	}
	return values;
}

//----------------------------------------------------------------------------------------------------------------------
Json GenericAccessBridge::ListPaths() const
{
	Json paths = Json::MakeArray();
	for (const ResolvedEntry& entry : CollectEntries())
	{
		Json pathObject = Json::MakeObject();
		pathObject.Set("path", entry.path);
		pathObject.Set("kind", entry.isCommand? "command": "data");
		paths.Push(pathObject);
	}
	return paths;
}

//----------------------------------------------------------------------------------------------------------------------
// Read, write and execute
//----------------------------------------------------------------------------------------------------------------------
bool GenericAccessBridge::ReadEntry(const std::string& path, Json& value, std::string& errorMessage) const
{
	ResolvedEntry resolved;
	if (!Resolve(path, resolved, errorMessage))
	{
		return false;
	}
	if (resolved.isCommand)
	{
		errorMessage = "\"" + path + "\" is a command, not a data entry; use device.execute_command";
		return false;
	}

	value = ReadEntryValue(resolved);
	value.Set("path", resolved.path);
	Json dataInfo = DescribeDataInfo(resolved.dataID);
	for (const auto& member : dataInfo.Members())
	{
		if (!value.Has(member.first))
		{
			value.Set(member.first, member.second);
		}
	}
	if (!value["readable"].AsBool(true))
	{
		errorMessage = "the device refused to read \"" + path + "\"";
		return false;
	}
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
bool GenericAccessBridge::WriteEntry(const std::string& path, const Json& value, std::string& errorMessage)
{
	ResolvedEntry resolved;
	if (!Resolve(path, resolved, errorMessage))
	{
		return false;
	}
	if (resolved.isCommand)
	{
		errorMessage = "\"" + path + "\" is a command, not a data entry; use device.execute_command";
		return false;
	}

	const IGenericAccessDataInfo* dataInfo = _target.GetGenericDataInfo(resolved.dataID);
	if (dataInfo == 0)
	{
		errorMessage = "the device published no type information for \"" + path + "\"";
		return false;
	}
	if (dataInfo->GetReadOnly())
	{
		errorMessage = "\"" + path + "\" is read-only";
		return false;
	}
	const IGenericAccess::DataContext* dataContext = resolved.entry->GetDataContext();

	// A string is handed to the device to parse with its own display mode, so a value
	// written as "0x1234" lands correctly on an entry the device displays in hexadecimal.
	// Anything else is written as its own type, with the device's limits applied first so
	// that an out of range value is clamped the way the device would clamp it rather than
	// being rejected here.
	bool writeSucceeded = false;
	if (value.IsString())
	{
		writeSucceeded = _target.WriteGenericData(resolved.dataID, dataContext, FromUtf8(value.AsString()));
	}
	else if (value.IsBool())
	{
		GenericAccessDataValueBool dataValue(value.AsBool());
		_target.ApplyGenericDataValueLimitSettings(resolved.dataID, dataValue);
		writeSucceeded = _target.WriteGenericData(resolved.dataID, dataContext, dataValue);
	}
	else if (value.IsNumber())
	{
		switch (dataInfo->GetType())
		{
		case IGenericAccessDataValue::DataType::Bool:{
			GenericAccessDataValueBool dataValue(value.AsInteger() != 0);
			_target.ApplyGenericDataValueLimitSettings(resolved.dataID, dataValue);
			writeSucceeded = _target.WriteGenericData(resolved.dataID, dataContext, dataValue);
			break;}
		case IGenericAccessDataValue::DataType::Int:{
			GenericAccessDataValueInt dataValue((int)value.AsInteger());
			_target.ApplyGenericDataValueLimitSettings(resolved.dataID, dataValue);
			writeSucceeded = _target.WriteGenericData(resolved.dataID, dataContext, dataValue);
			break;}
		case IGenericAccessDataValue::DataType::Float:{
			GenericAccessDataValueFloat dataValue((float)value.AsReal());
			_target.ApplyGenericDataValueLimitSettings(resolved.dataID, dataValue);
			writeSucceeded = _target.WriteGenericData(resolved.dataID, dataContext, dataValue);
			break;}
		case IGenericAccessDataValue::DataType::Double:{
			GenericAccessDataValueDouble dataValue(value.AsReal());
			_target.ApplyGenericDataValueLimitSettings(resolved.dataID, dataValue);
			writeSucceeded = _target.WriteGenericData(resolved.dataID, dataContext, dataValue);
			break;}
		default:{
			GenericAccessDataValueUInt dataValue((unsigned int)value.AsInteger());
			_target.ApplyGenericDataValueLimitSettings(resolved.dataID, dataValue);
			writeSucceeded = _target.WriteGenericData(resolved.dataID, dataContext, dataValue);
			break;}
		}
	}
	else
	{
		errorMessage = "\"value\" must be a number, a boolean, or a string the device can parse";
		return false;
	}

	if (!writeSucceeded)
	{
		errorMessage = "the device refused the write to \"" + path + "\"";
		return false;
	}
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
bool GenericAccessBridge::ExecuteCommand(const std::string& path, std::string& errorMessage)
{
	ResolvedEntry resolved;
	if (!Resolve(path, resolved, errorMessage))
	{
		return false;
	}
	if (!resolved.isCommand)
	{
		errorMessage = "\"" + path + "\" is a data entry, not a command; use device.read or device.write";
		return false;
	}

	const IGenericAccessCommandInfo* commandInfo = _target.GetGenericCommandInfo(resolved.commandID);
	if ((commandInfo != 0) && !commandInfo->GetCanExecute())
	{
		errorMessage = "the device reports that \"" + path + "\" cannot be executed right now";
		return false;
	}

	if (!_target.ExecuteGenericCommand(resolved.commandID, resolved.entry->GetDataContext()))
	{
		errorMessage = "the device refused to execute \"" + path + "\"";
		return false;
	}
	return true;
}

} // namespace ExodusMcp
