#include "CommandUI.h"

#include <utility>

#include <Common/INI/INI.h>
#include <Ext/Helper/StringEx.h>
#include <Utilities/Debug.h>

namespace
{
	std::string Canonical(const std::string& id)
	{
		std::string value = id;
		trim(value);
		return uppercase(value);
	}

	std::string ReadString(INIBufferReader* reader, const char* key, const char* def = "")
	{
		const std::string full = std::string("UI.") + key;
		return reader->Get<std::string>(full.c_str(), def);
	}

	int ReadInt(INIBufferReader* reader, const char* key, int def)
	{
		const std::string full = std::string("UI.") + key;
		return reader->Get<int>(full.c_str(), def);
	}

	int ParseHotkey(const std::string& value)
	{
		const std::string key = uppercase(value);
		if (key.size() == 1)
		{
			const char c = key[0];
			if (c >= 'A' && c <= 'Z') return c;
			if (c >= '0' && c <= '9') return c;
		}
		if (key.size() >= 2 && key[0] == 'F')
		{
			const int n = std::atoi(key.c_str() + 1);
			if (n >= 1 && n <= 12) return VK_F1 + n - 1;
		}
		if (key == "SPACE") return VK_SPACE;
		if (key == "TAB") return VK_TAB;
		if (key == "ENTER") return VK_RETURN;
		if (key == "ESC" || key == "ESCAPE") return VK_ESCAPE;
		return 0;
	}

	CommandAction ParseAction(const std::string& value)
	{
		const std::string action = uppercase(value);
		if (action == "OPENSET") return CommandAction::OpenSet;
		if (action == "BACK") return CommandAction::Back;
		if (action == "CHANNELTOGGLEPAUSE") return CommandAction::Nothing;
		if (action == "CHANNELCANCEL") return CommandAction::Nothing;
		if (action == "CANCEL") return CommandAction::Cancel;
		if (action == "NOTHING") return CommandAction::Nothing;
		return CommandAction::CastSkill;
	}

	CommandAnchor ParseAnchor(const std::string& value)
	{
		const std::string anchor = uppercase(value);
		if (anchor == "UNIT") return CommandAnchor::Unit;
		return CommandAnchor::Screen;
	}

	CommandLayout ParseLayout(const std::string& value)
	{
		const std::string layout = uppercase(value);
		if (layout == "HORIZONTAL") return CommandLayout::Horizontal;
		if (layout == "VERTICAL") return CommandLayout::Vertical;
		return CommandLayout::Grid;
	}

	int ParseGroupScrollMode(const std::string& value)
	{
		const std::string mode = uppercase(value);
		if (mode == "ROWS" || mode == "ROW")
		{
			return 1;
		}
		if (mode == "COLUMNS" || mode == "COLUMN" || mode == "COLS" || mode == "COL")
		{
			return 2;
		}
		return 0;
	}

	int ParseTabIndex(const std::string& value)
	{
		std::string key = uppercase(value);
		trim(key);
		if (key.empty())
		{
			return -1;
		}
		if (key.size() == 1 && key[0] >= '0' && key[0] <= '3')
		{
			return key[0] - '0';
		}
		if (key == "STRUCTURES" || key == "STRUCTURE" || key == "TECH"
			|| key == "RESOURCE" || key == "RESOURE" || key == "POWER"
			|| key == "INFRASTRUCTURE" || key == "DONTCARE")
		{
			return 0;
		}
		if (key == "DEFENSES" || key == "DEFENCE" || key == "DEFENSES"
			|| key == "DEFENSE" || key == "COMBAT")
		{
			return 1;
		}
		if (key == "INFANTRY")
		{
			return 2;
		}
		if (key == "UNITS" || key == "UNIT" || key == "AIRCRAFT")
		{
			return 3;
		}
		return -1;
	}
}

CommandSetData* CommandSetRegistry::GetOrRegister(const std::string& id)
{
	const std::string canonical = Canonical(id);
	if (canonical.empty())
	{
		return nullptr;
	}

	auto existing = _sets.find(canonical);
	if (existing != _sets.end())
	{
		return &existing->second;
	}
	if (_invalidSets.find(canonical) != _invalidSets.end())
	{
		return nullptr;
	}

	std::string section = id;
	trim(section);
	if (section.empty())
	{
		return nullptr;
	}

	INIBufferReader* reader = INI::GetSection(INI::Rules, section.c_str());
	if (!reader)
	{
		return nullptr;
	}

	std::string probe;
	INILinkedBuffer* linked = reader->GetLinkedBuffer();
	if (!linked
		|| (!linked->GetUnparsed("UI.Buttons", probe)
			&& !linked->GetUnparsed("UI.Slot1", probe)
			&& !linked->GetUnparsed("UI.Layout", probe)
			&& !linked->GetUnparsed("UI.Collect", probe)
			&& !linked->GetUnparsed("UI.CollectTags", probe)
			&& !linked->GetUnparsed("UI.OverrideOriginal", probe)))
	{
		return nullptr;
	}

	CommandSetData data{};
	data.ID = section;
	data.IsGlobal = reader->Get("UI.IsGlobal", false);
	data.Collector = reader->Get("UI.Collect", false);
	data.CollectTags = reader->GetList<std::string>("UI.CollectTags", {});
	data.OverrideOriginal = reader->Get("UI.OverrideOriginal", false);
	data.OriginalTab = ParseTabIndex(ReadString(reader, "OriginalTab", ""));
	data.MaxRows = std::max(0, ReadInt(reader, "MaxRows", 0));
	data.MaxColumns = std::max(0, ReadInt(reader, "MaxColumns", 0));
	data.ScrollMode = ParseGroupScrollMode(ReadString(reader, "ScrollMode", "None"));
	data.ScrollStep = std::max(1, ReadInt(reader, "ScrollStep", 1));
	data.Priority = ReadInt(reader, "Priority", 0);
	data.Anchor = ParseAnchor(ReadString(reader, "Anchor", "Screen"));
	data.ScreenAnchor = ReadString(reader, "ScreenAnchor", "BottomRight");
	data.X = ReadInt(reader, "X", data.X);
	data.Y = ReadInt(reader, "Y", data.Y);
	data.Layout = ParseLayout(ReadString(reader, "Layout", "Grid"));
	data.Columns = ReadInt(reader, "Columns", 0);
	data.Rows = ReadInt(reader, "Rows", 0);
	data.ButtonWidth = ReadInt(reader, "ButtonWidth", data.ButtonWidth);
	data.ButtonHeight = ReadInt(reader, "ButtonHeight", data.ButtonHeight);
	data.Spacing = ReadInt(reader, "Spacing", data.Spacing);
	data.Background = ReadString(reader, "Background", "");
	data.Palette = ReadString(reader, "Palette", "");
	data.Cloak = ReadString(reader, "Cloak", "gclock2.shp");
	data.Darken = ReadString(reader, "Darken", "darken.shp");
	const std::string groupText = ReadString(reader, "Group", "");
	data.GroupSection = groupText;
	const std::string rawGroup = uppercase(groupText);
	data.Group = !rawGroup.empty() ? rawGroup : "THISPANELISBLESSEDBYKENOSIS";
	const std::string combine = uppercase(ReadString(reader, "Combine", "No"));
	data.Combine = combine == "YES" || combine == "TRUE" || combine == "1";
	const std::string stackMode = uppercase(ReadString(reader, "StackMode", "Replace"));
	data.StackMode = stackMode == "ADD" ? CommandStackMode::Add : CommandStackMode::Replace;
	data.StackOffset = reader->GetRange("UI.StackOffset", Point2D{ 0, 0 });
	data.Buttons = reader->GetList<std::string>("UI.Buttons", {});
	for (int slot = 1; slot <= 32; ++slot)
	{
		const std::string key = "Slot" + std::to_string(slot);
		const std::string slotButton = ReadString(reader, key.c_str(), "");
		if (!slotButton.empty())
		{
			std::vector<std::string> ids{};
			std::string idList = slotButton;
			split(idList, ",", &ids);
			data.SlotButtons[slot] = ids;
		}
	}
	auto [inserted, ok] = _sets.emplace(canonical, std::move(data));
	if (!ok)
	{
		return nullptr;
	}

	_invalidSets.erase(canonical);
	const std::string& groupSection = inserted->second.GroupSection.empty()
		? inserted->second.Group : inserted->second.GroupSection;
	if (SkillGroupData* group = SkillGroupRegistry::GetOrRegister(groupSection))
	{
		if (group->OverrideOriginal && !inserted->second.IsGlobal)
		{
			group->HasNonGlobalMember = true;
			Debug::Log("[SkillUI] group [%s] has OverrideOriginal but set [%s] is not global; "
				"the set will be ignored by the original sidebar\n",
				group->ID.c_str(), inserted->second.ID.c_str());
		}
	}
	return &inserted->second;
}

SkillGroupData* SkillGroupRegistry::GetOrRegister(const std::string& id)
{
	const std::string canonical = Canonical(id);
	if (canonical.empty())
	{
		return nullptr;
	}
	auto existing = _groups.find(canonical);
	if (existing != _groups.end())
	{
		return &existing->second;
	}

	SkillGroupData data{};
	data.ID = canonical;
	std::string section = id;
	trim(section);
	INIBufferReader* reader = section.empty() ? nullptr : INI::GetSection(INI::Rules, section.c_str());
	if (reader)
	{
		std::string probe;
		INILinkedBuffer* linked = reader->GetLinkedBuffer();
		const bool hasGroupKey = linked && (linked->GetUnparsed("UI.OverrideOriginal", probe)
			|| linked->GetUnparsed("UI.OriginalTab", probe)
			|| linked->GetUnparsed("UI.MaxRows", probe)
			|| linked->GetUnparsed("UI.MaxColumns", probe)
			|| linked->GetUnparsed("UI.ScrollMode", probe)
			|| linked->GetUnparsed("UI.ScrollStep", probe));
		if (hasGroupKey)
		{
			data.HasSection = true;
			data.OverrideOriginal = reader->Get("UI.OverrideOriginal", false);
			data.OriginalTab = ParseTabIndex(ReadString(reader, "OriginalTab", ""));
			data.MaxRows = std::max(0, ReadInt(reader, "MaxRows", 0));
			data.MaxColumns = std::max(0, ReadInt(reader, "MaxColumns", 0));
			data.ScrollMode = ParseGroupScrollMode(ReadString(reader, "ScrollMode", "None"));
			data.ScrollStep = std::max(1, ReadInt(reader, "ScrollStep", 1));
			const std::string sectionGroup = uppercase(ReadString(reader, "Group", ""));
			if (!sectionGroup.empty() && sectionGroup != canonical)
			{
				Debug::Log("[SkillUI] group section [%s] declares UI.Group=%s; ignored, section name wins\n",
					section.c_str(), sectionGroup.c_str());
			}
		}
	}
	auto [inserted, ok] = _groups.emplace(canonical, std::move(data));
	return ok ? &inserted->second : nullptr;
}

SkillGroupData* SkillGroupRegistry::Find(const std::string& id)
{
	const std::string canonical = Canonical(id);
	auto it = _groups.find(canonical);
	return it == _groups.end() ? nullptr : &it->second;
}

const std::map<std::string, SkillGroupData>& SkillGroupRegistry::GetAll()
{
	return _groups;
}

void SkillGroupRegistry::Clear()
{
	_groups.clear();
}

CommandButtonData* CommandSetRegistry::GetButton(const std::string& id)
{
	const std::string canonical = Canonical(id);
	if (canonical.empty())
	{
		return nullptr;
	}

	auto existing = _buttons.find(canonical);
	if (existing != _buttons.end())
	{
		return &existing->second;
	}
	if (_invalidButtons.find(canonical) != _invalidButtons.end())
	{
		return nullptr;
	}

	std::string section = id;
	trim(section);
	if (section.empty())
	{
		return nullptr;
	}

	INIBufferReader* reader = INI::GetSection(INI::Rules, section.c_str());
	if (!reader)
	{
		return nullptr;
	}

	std::string probe;
	if (!reader->TryGet<std::string>("UI.Action", probe)
		&& !reader->TryGet<std::string>("UI.Skill", probe)
		&& !reader->TryGet<std::string>("UI.Icon", probe)
		&& !reader->TryGet<std::string>("UI.IconPCX", probe)
		&& !reader->TryGet<std::string>("UI.UIName", probe)
		&& !reader->TryGet<std::string>("UI.Text", probe))
	{
		return nullptr;
	}

	CommandButtonData data{};
	data.ID = section;
	data.Action = ParseAction(ReadString(reader, "Action", "CastSkill"));
	data.Skill = ReadString(reader, "Skill", "");
	data.CommandSet = ReadString(reader, "CommandSet", "");
	data.Tags = reader->GetList<std::string>("UI.Tags", {});
	data.CollectPriority = ReadInt(reader, "CollectPriority", 0);
	data.Icon = ReadString(reader, "Icon", "");
	data.IconFrame = ReadInt(reader, "IconFrame", 0);
	data.IconPCX = ReadString(reader, "IconPCX", "");
	data.UIName = ReadString(reader, "UIName", "");
	data.Text = ReadString(reader, "Text", "");
	data.Description = ReadString(reader, "Description", "");
	data.Hotkey = ReadString(reader, "Hotkey", "");
	data.HotkeyVK = ParseHotkey(data.Hotkey);
	data.RequireAE = reader->GetList<std::string>("UI.RequireAE", {});
	data.RequireMark = reader->GetList<std::string>("UI.RequireMark", {});
	data.RequireMode = uppercase(ReadString(reader, "RequireMode", "All")) == "ANY"
		? SkillRequireMode::Any : SkillRequireMode::All;
	data.OnFail = uppercase(ReadString(reader, "OnFail", "Hide")) == "DISABLE"
		? SkillOnFail::Disable : SkillOnFail::Hide;
	data.OverrideGoTo = ParseTabIndex(ReadString(reader, "OverrideGoTo", ""));

	if (!data.Skill.empty())
	{
		SkillTypeData* skill = SkillTypeRegistry::GetOrRegister(data.Skill);
		if (skill)
		{
			data.SkillId = skill->Id;
		}
		else
		{

		}
	}

	auto [inserted, ok] = _buttons.emplace(canonical, std::move(data));
	if (!ok)
	{
		return nullptr;
	}

	_invalidButtons.erase(canonical);
	return &inserted->second;
}

void CommandSetRegistry::EnsureAllButtonsRegistered()
{
	for (const auto& [id, set] : _sets)
	{
		(void)id;
		for (const std::string& buttonId : set.Buttons)
		{
			GetButton(buttonId);
		}
		for (const auto& [slot, ids] : set.SlotButtons)
		{
			(void)slot;
			for (const std::string& buttonId : ids)
			{
				GetButton(buttonId);
			}
		}
	}

	const auto rules = INI::GetRules();
	for (const std::string& fileName : rules)
	{
		INIFileBuffer* file = INIBufferManager::FindFile(fileName);
		if (!file)
		{
			continue;
		}
		for (const std::string& section : file->GetSectionNames())
		{
			INIBufferReader* reader = INI::GetSection(INI::Rules, section.c_str());
			if (!reader)
			{
				continue;
			}
			INILinkedBuffer* linked = reader->GetLinkedBuffer();
			std::string probe;
			if (linked && (linked->GetUnparsed("UI.Tags", probe)
				|| linked->GetUnparsed("UI.CollectPriority", probe)))
			{
				GetButton(section);
			}
		}
	}
}

const std::map<std::string, CommandSetData>& CommandSetRegistry::GetAllSets()
{
	return _sets;
}

const std::map<std::string, CommandButtonData>& CommandSetRegistry::GetAllButtons()
{
	return _buttons;
}

void CommandSetRegistry::Clear()
{
	SkillGroupRegistry::Clear();
	_sets.clear();
	_buttons.clear();
	_invalidSets.clear();
	_invalidButtons.clear();
}
