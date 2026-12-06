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
		if (action == "CHANNELTOGGLEPAUSE") return CommandAction::ChannelTogglePause;
		if (action == "CHANNELCANCEL") return CommandAction::ChannelCancel;
		if (action == "CANCEL") return CommandAction::Cancel;
		if (action == "NOTHING") return CommandAction::Nothing;
		return CommandAction::CastSkill;
	}

	CommandScope ParseScope(const std::string& value)
	{
		const std::string scope = uppercase(value);
		if (scope == "GLOBAL") return CommandScope::Global;
		return CommandScope::Unit;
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
			&& !linked->GetUnparsed("UI.Scope", probe)))
	{
		Debug::Log("[CommandSet] [%s] section not found, skipped\n", id.c_str());
		return nullptr;
	}

	CommandSetData data{};
	data.ID = section;
	data.Scope = ParseScope(ReadString(reader, "Scope", "Unit"));
	data.IsGlobal = reader->Get("UI.IsGlobal", false);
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
	data.VisibleSelection = ReadString(reader, "VisibleSelection", "Any");
	const std::string rawGroup = uppercase(ReadString(reader, "Group", ""));
	const std::string rawType = uppercase(ReadString(reader, "Type", ""));
	data.Group = !rawGroup.empty() ? rawGroup
		: (!rawType.empty() ? rawType : "THISPANELISBLESSEDBYKENOSIS");
	data.Type = !rawType.empty() ? rawType : data.Group;
	const std::string combine = uppercase(ReadString(reader, "Combine", "No"));
	data.Combine = combine == "YES" || combine == "TRUE" || combine == "1";
	data.Buttons = reader->GetList<std::string>("UI.Buttons", {});
	for (int slot = 1; slot <= 32; ++slot)
	{
		const std::string key = "Slot" + std::to_string(slot);
		const std::string id = ReadString(reader, key.c_str(), "");
		if (!id.empty())
		{
			std::vector<std::string> ids{};
			std::string idList = id;
			split(idList, ",", &ids);
			data.SlotButtons[slot] = ids;
		}
	}
	data.RequireAE = reader->GetList<std::string>("UI.RequireAE", {});
	data.RequireMark = reader->GetList<std::string>("UI.RequireMark", {});
	data.RequireMode = uppercase(ReadString(reader, "RequireMode", "All")) == "ANY"
		? SkillRequireMode::Any : SkillRequireMode::All;

	auto [inserted, ok] = _sets.emplace(canonical, std::move(data));
	if (!ok)
	{
		return nullptr;
	}

	Debug::Log("[CommandSet] auto-registered [%s] buttons=%d slots=%d\n",
		inserted->second.ID.c_str(), static_cast<int>(inserted->second.Buttons.size()),
		static_cast<int>(inserted->second.SlotButtons.size()));
	return &inserted->second;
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
		Debug::Log("[CommandButton] [%s] section not found, skipped\n", id.c_str());
		return nullptr;
	}

	CommandButtonData data{};
	data.ID = section;
	data.Action = ParseAction(ReadString(reader, "Action", "CastSkill"));
	data.Skill = ReadString(reader, "Skill", "");
	data.CommandSet = ReadString(reader, "CommandSet", "");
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

	if (!data.Skill.empty())
	{
		SkillTypeData* skill = SkillTypeRegistry::GetOrRegister(data.Skill);
		if (skill)
		{
			data.SkillId = skill->Id;
		}
		else
		{
			Debug::Log("[CommandButton] [%s] references unknown skill [%s]\n",
				section.c_str(), data.Skill.c_str());
		}
	}

	auto [inserted, ok] = _buttons.emplace(canonical, std::move(data));
	if (!ok)
	{
		return nullptr;
	}

	Debug::Log("[CommandButton] auto-registered [%s] skill=%s\n",
		inserted->second.ID.c_str(), inserted->second.Skill.c_str());
	return &inserted->second;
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
	_sets.clear();
	_buttons.clear();
}
