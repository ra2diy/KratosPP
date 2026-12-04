#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <GadgetClass.h>
#include <TechnoClass.h>

#include <Common/EventSystems/EventSystem.h>

class SkillStatus;
class TechnoTypeClass;
class BuildingTypeClass;
struct CommandButtonData;
struct CommandSetData;

class SkillButton : public GadgetClass
{
public:
	SkillButton(int slot, int x, int y, int width, int height);
	~SkillButton() override = default;

	virtual bool Draw(bool forced) override;
	virtual void OnMouseEnter() override;
	virtual void OnMouseLeave() override;
	virtual bool Action(GadgetFlag flags, DWORD* pKey, KeyModifier modifier) override;
	const wchar_t* GetTooltipText();

	int Slot = -1;
	CommandButtonData* Button = nullptr;
	TechnoClass* Subject = nullptr;
	std::vector<TechnoClass*> Units{};
	bool IsHovering = false;
	bool CastDisabled = false;
	bool GlobalPanel = false;
	bool LeftPressed = false;
};

struct SkillPanel;

class SkillBar : public GadgetClass
{
public:
	SkillBar(int x, int y, int width, int height);
	~SkillBar() override = default;

	virtual bool Draw(bool forced) override;
	virtual bool Clicked(DWORD* pKey, GadgetFlag flags, int x, int y, KeyModifier modifier) override;
	virtual void OnMouseEnter() override;
	virtual void OnMouseLeave() override;

	bool IsHovering = false;
	bool GlobalPanel = false;
	bool ExtraPanel = false;
	SkillPanel* Panel = nullptr;
};

struct PanelSlotEntry
{
	CommandButtonData* Data = nullptr;
	int Slot = 0;
	TechnoClass* Subject = nullptr;
};

struct PlacementGhost
{
	TechnoClass* Caster = nullptr;
	uint64_t SkillId = 0;
	BuildingTypeClass* Type = nullptr;
	CellStruct Origin{};
};

struct SkillPanel
{
	CommandSetData* Set = nullptr;
	SkillBar* Bar = nullptr;
	std::vector<SkillButton*> Buttons{};
	TechnoClass* Subject = nullptr;
	std::vector<TechnoClass*> Units{};
};

class SkillUIManager
{
public:
	static SkillUIManager Instance;

	void InitClear();
	void InitIO();
	void Update();
	void UpdateGlobalPanel();
	void RefreshHoverButton();
	void ProcessHotkeys();
	void ValidateActiveSkill();
	void UpdateExtraPanel(SkillStatus* status, TechnoClass* subject);
	void ClearPanel(SkillPanel& panel);
	bool BuildPanel(SkillPanel& panel, CommandSetData* set, SkillStatus* status,
		TechnoClass* subject, const std::vector<TechnoClass*>& units);
	bool BuildPanelEntries(SkillPanel& panel, CommandSetData* set,
		const std::vector<PanelSlotEntry>& entries, TechnoClass* subject,
		const std::vector<TechnoClass*>& units);
	void LayoutPanel(SkillPanel& panel, int x, int y, int countOverride = 0);
	static void InvalidateGlobalPanel();

	void OnButtonClick(SkillButton* button);
	void OnButtonRightClick(SkillButton* button);
	void OpenSet(const std::string& id);
	void Back();
	void Cancel();
	void BeginTargeting(uint64_t skillId, uint8_t targetKind, bool singleCaster = false);
	void BeginPlacement(uint64_t skillId, TechnoClass* exclude = nullptr);
	void EndPlacement();
	void CancelTargeting();
	void CancelTargetingAndPending();
	void EndTargeting();
	void DrawRangeCircles();
	void DrawPlacementPreview();
	void AddPlacementGhost(TechnoClass* caster, uint64_t skillId, const CellStruct& cell);
	void RemoveGhostAt(TechnoClass* caster, uint64_t skillId, const CellStruct& cell);
	void RemoveGhostsFor(TechnoClass* caster);
	bool IsGhostBlocked(BuildingTypeClass* type, const CellStruct& cell) const;
	void ProcessTargetingInput();
	bool IsTargeting() const;
	bool ConsumeSuppressClick();
	bool IsMouseOver() const;

	static void OnGScreenRender(EventSystem* sender, Event e, void* args);

	SkillPanel UnitPanel{};
	SkillPanel ExtraPanel{};
	std::vector<SkillPanel> GlobalPanels{};
	std::vector<PlacementGhost> Ghosts{};
	SkillButton* CurrentButton = nullptr;
	bool GlobalSetsRegistered = false;
	bool GlobalDirty = true;
	int GlobalUnitCount = -1;

	bool Visible = false;
	TechnoClass* Subject = nullptr;
	TechnoTypeClass* ActiveGroupType = nullptr;
	std::vector<TechnoClass*> ActiveUnits{};
	std::vector<TechnoClass*> SelectedUnits{};
	bool Targeting = false;
	bool PlacementMode = false;
	uint64_t PlacementSkill = 0;
	uint64_t TargetingSkill = 0;
	uint8_t TargetingKind = 0;
	int RepeatRemaining = 0;
	std::vector<TechnoClass*> TargetingUnits{};
	std::vector<TechnoClass*> TargetingPool{};
	bool TargetingSingle = false;
	bool TargetingWaitRelease = true;
	bool SuppressNextClick = false;
	CellStruct TargetClickCell{};
	bool TargetClickCellValid = false;
	CommandSetData* CurrentSet = nullptr;
	std::vector<CommandSetData*> SetStack{};
	int SubMenuX = 0;
	int SubMenuY = 0;

	int OffsetX = 8;
	int OffsetY = 8;
	int ButtonWidth = 60;
	int ButtonHeight = 48;
	int Spacing = 4;
	int MaxSlots = 32;
	int GroupSwitchKey = 0xC0; // VK_OEM_3 (~/`)

	int BarX = 0;
	int BarY = 0;
	int BarW = 0;
	int BarH = 0;

private:
	void Hide();
	SkillStatus* GetSubjectStatus() const;
};
