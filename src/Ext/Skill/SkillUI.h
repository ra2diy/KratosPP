#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>

#include <GadgetClass.h>
#include <TechnoClass.h>

#include <Common/EventSystems/EventSystem.h>
#include <Ext/Skill/SkillTypeData.h>
struct SkillPanel;

class SkillStatus;
class TechnoTypeClass;
struct CommandButtonData;
struct CommandSetData;

struct SkillAggregate
{
	bool Visible = false;
	bool CanCast = false;
	int TotalCharges = 0;
	int MinCooldown = -1;
	int MinChargeTimer = -1;
	int TotalOrders = 0;
	int TotalActive = 0;
	int TotalHeld = 0;
	int TotalNoFunds = 0;
	int TotalReady = 0;
	int ProductionRemain = -1;
	int ProductionDuration = 0;
	SkillProductionState ProdState = SkillProductionState::Idle;
	std::vector<TechnoClass*> Casters{};
};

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
	void RefreshAvailability();

	int Slot = -1;
	CommandButtonData* Button = nullptr;
	TechnoClass* Subject = nullptr;
	std::vector<TechnoClass*> Units{};
	bool IsHovering = false;
	bool CastDisabled = false;
	bool GlobalPanel = false;
	bool LeftPressed = false;
	SkillPanel* Panel = nullptr;
	SkillAggregate Availability{};
	bool AvailabilityValid = false;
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

struct SkillContribution
{
	TechnoClass* Unit = nullptr;
	uint64_t SkillId = 0;
	bool Visible = false;
	bool CanCast = false;
	int Charges = 0;
	int Cooldown = 0;
	int ChargeTimer = 0;
	bool Production = false;
	int Orders = 0;
	int Active = 0;
	int Held = 0;
	int NoFunds = 0;
	int Ready = 0;
	int Progress = 0;
	int ProductionDuration = 0;
};

struct SkillPanel
{
	uint64_t Id = 0;
	std::string Type{};
	CommandSetData* Set = nullptr;
	SkillBar* Bar = nullptr;
	std::vector<SkillButton*> Buttons{};
	TechnoClass* Subject = nullptr;
	std::vector<TechnoClass*> Units{};
	std::unordered_map<uint64_t, bool> CastCache{};
	std::unordered_map<uint64_t, SkillAggregate> Aggregates{};
};

struct SkillUiPendingReport
{
	TechnoClass* Unit = nullptr;
	uint64_t SkillId = 0;
	uint8_t Kind = 0;
	int OldValue = 0;
	int NewValue = 0;
	bool Structural = false;
	const char* Source = nullptr;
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
	bool RefreshPanel(SkillPanel& panel, CommandSetData* set, SkillStatus* status,
		TechnoClass* subject, const std::vector<TechnoClass*>& units);
	static void OnSkillChanged(TechnoClass* unit, uint64_t skillId);
	static bool HasSubscription(TechnoClass* unit);
	void RemoveUnit(TechnoClass* unit);
	static bool ShouldReport(TechnoClass* unit, uint64_t skillId);
	static void EnqueueReport(TechnoClass* unit, uint64_t skillId, uint8_t kind,
		int oldValue, int newValue, bool structural, const char* source);
	static void EnqueueLifecycle(TechnoClass* unit, const char* source);
	void FlushReports();
	void LayoutPanel(SkillPanel& panel, int x, int y, int countOverride = 0);
	static void InvalidateGlobalPanel();
	static void InvalidateAllPanels();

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
	void ProcessTargetingInput();
	bool IsTargeting() const;
	bool ConsumeSuppressClick();
	bool IsMouseOver() const;

	static void OnGScreenRender(EventSystem* sender, Event e, void* args);

	SkillPanel UnitPanel{};
	SkillPanel ExtraPanel{};
	std::vector<SkillPanel> TypedPanels{};
	std::vector<SkillPanel> GlobalPanels{};
	std::vector<std::string> ActiveOverrides{};
	SkillButton* CurrentButton = nullptr;
	bool GlobalSetsRegistered = false;
	bool GlobalDirty = true;
	bool UnitDirty = true;
	bool ExtraDirty = true;
	TechnoClass* LastSelectedSubject = nullptr;
	int LastSelectedCount = -1;
	int GlobalUnitCount = -1;
	int GlobalReconcileTimer = 0;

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
	std::vector<TechnoClass*> TargetingPool{};
	bool TargetingSingle = false;
	bool TargetingWaitRelease = true;
	bool SuppressNextClick = false;
	CellStruct TargetClickCell{};
	bool TargetClickCellValid = false;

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
	friend class SkillButton;

	struct SubscriptionRef
	{
		uint64_t PanelId = 0;
		std::string Group{};
	};

	void PruneDeadUnits();
	void Hide();
	void EnsureDynamicPanel(SkillPanel& panel);
	SkillStatus* GetSubjectStatus() const;
	uint64_t EnsurePanelId(SkillPanel& panel);
	void RegisterPanelSubscriptions(SkillPanel& panel);
	void UnregisterPanelSubscriptions(SkillPanel& panel);
	void EnsureContributions(const std::vector<TechnoClass*>& units);
	void RescanContributions(const std::vector<TechnoClass*>& units);
	SkillAggregate BuildAggregate(const std::vector<TechnoClass*>& units, uint64_t skillId) const;

	std::vector<SkillContribution> Contributions{};
	std::vector<TechnoClass*> ContributionUnits{};
	std::unordered_map<TechnoClass*,
		std::unordered_map<uint64_t, std::vector<SubscriptionRef>>> Subscriptions{};
	std::vector<SkillUiPendingReport> PendingReports{};
	uint64_t NextPanelId = 1;
	bool ContributionsDirty = true;
};
