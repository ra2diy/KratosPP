#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <GeneralStructures.h>
#include <Ext/Skill/SkillTypeData.h>

class BSurface;
struct SHPStruct;

enum class CommandAction : int
{
	CastSkill = 0,
	OpenSet = 1,
	Back = 2,
	ChannelTogglePause = 3,
	ChannelCancel = 4,
	Cancel = 5,
	Nothing = 6
};

enum class CommandAnchor : int
{
	Screen = 0,
	Unit = 1
};

enum class CommandStackMode : int
{
	Replace = 0,
	Add = 1
};

enum class CommandLayout : int
{
	Horizontal = 0,
	Vertical = 1,
	Grid = 2
};

inline constexpr const char* DefaultCommandGroup = "THISPANELISBLESSEDBYKENOSIS";

/// <summary>
/// CommandButton：按钮身份在按钮上，按钮绑定 Skill；技能本身不持有 PCX 图标。
/// </summary>
struct CommandButtonData
{
	std::string ID{};

	CommandAction Action = CommandAction::CastSkill;
	std::string Skill{};
	uint64_t SkillId = 0;
	std::string CommandSet{};

	std::string Icon{};
	int IconFrame = 0;
	SHPStruct* IconSHP = nullptr;
	bool IconSHPLoaded = false;

	std::string IconPCX{};
	BSurface* IconSurface = nullptr;
	bool IconLoaded = false;

	std::string UIName{};
	const wchar_t* UIText = nullptr;
	bool UITextLoaded = false;

	std::string Text{};
	std::string Description{};
	std::wstring TooltipText{};
	std::string Hotkey{};
	int HotkeyVK = 0;

	std::vector<std::string> RequireAE{};
	std::vector<std::string> RequireMark{};
	SkillRequireMode RequireMode = SkillRequireMode::All;
	SkillOnFail OnFail = SkillOnFail::Hide;
};

/// <summary>
/// CommandSet：按钮列表 + 布局。单位类型用 CommandSets= 绑定顶层 Set。
/// </summary>
struct CommandSetData
{
	std::string ID{};

	bool IsGlobal = false;
	int Priority = 0;

	CommandAnchor Anchor = CommandAnchor::Screen;
	std::string ScreenAnchor{ "BottomRight" };
	int X = -8;
	int Y = -8;

	CommandLayout Layout = CommandLayout::Grid;
	int Columns = 0;
	int Rows = 0;
	int ButtonWidth = 60;
	int ButtonHeight = 48;
	int Spacing = 4;
	std::string Background{};
	std::string Palette{};
	SHPStruct* BackgroundSHP = nullptr;
	bool BackgroundLoaded = false;
	std::string Cloak{ "gclock2.shp" };
	std::string Darken{ "darken.shp" };
	SHPStruct* CloakSHP = nullptr;
	SHPStruct* DarkenSHP = nullptr;
	bool CloakLoaded = false;
	bool DarkenLoaded = false;

	std::string VisibleSelection{ "Any" };
	std::string Group{};
	bool Combine = false;
	CommandStackMode StackMode = CommandStackMode::Replace;
	Point2D StackOffset{ 0, 0 };

	std::vector<std::string> Buttons{};
	std::map<int, std::vector<std::string>> SlotButtons{};
	std::vector<std::string> RequireAE{};
	std::vector<std::string> RequireMark{};
	SkillRequireMode RequireMode = SkillRequireMode::All;
};

/// <summary>
/// 引用即注册：CommandSet/CommandButton 都不需要额外的类型列表。
/// </summary>
class CommandSetRegistry
{
public:
	static CommandSetData* GetOrRegister(const std::string& id);
	static CommandButtonData* GetButton(const std::string& id);
	static const std::map<std::string, CommandSetData>& GetAllSets();
	static const std::map<std::string, CommandButtonData>& GetAllButtons();
	static void Clear();

private:
	inline static std::map<std::string, CommandSetData> _sets{};
	inline static std::map<std::string, CommandButtonData> _buttons{};
};
