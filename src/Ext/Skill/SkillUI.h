#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <list>
#include <algorithm>
#include <iterator>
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
	int GClockRemain = -1;
	int GClockDuration = 0;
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

class SkillButton : public GadgetClass
{
public:
	SkillButton(int slot, int x, int y, int width, int height);
	~SkillButton() override;

	virtual bool Draw(bool forced) override;
	virtual void OnMouseEnter() override;
	virtual void OnMouseLeave() override;
	virtual bool Action(GadgetFlag flags, DWORD* pKey, KeyModifier modifier) override;
	const wchar_t* GetTooltipText();
	void RefreshAvailability();
	void ApplyContribution(TechnoClass* unit, const SkillContribution* oldValue,
		const SkillContribution* newValue);
	void RemoveContribution(TechnoClass* unit);
	void NormalizeAggregate();
	void RebuildTimerHeap();

	int Slot = -1;
	CommandButtonData* Button = nullptr;
	TechnoClass* Subject = nullptr;
	std::vector<TechnoClass*> Units{};
	bool IsHovering = false;
	bool CastDisabled = false;
	bool GlobalPanel = false;
	bool InGScreen = false;
	bool LeftPressed = false;
	SkillPanel* Panel = nullptr;
	SkillAggregate Availability{};
	bool AvailabilityValid = false;
	std::unordered_map<TechnoClass*, SkillContribution> UnitContributions{};
	struct TimerNode
	{
		int Time = 0;
		TechnoClass* Unit = nullptr;
	};
	std::vector<TimerNode> TimerHeap{};
};

struct SkillPanel;

class SkillBar : public GadgetClass
{
public:
	SkillBar(int x, int y, int width, int height);
	~SkillBar() override;

	virtual bool Draw(bool forced) override;
	virtual bool Clicked(DWORD* pKey, GadgetFlag flags, int x, int y, KeyModifier modifier) override;
	virtual void OnMouseEnter() override;
	virtual void OnMouseLeave() override;

	bool IsHovering = false;
	bool GlobalPanel = false;
	bool InGScreen = false;
	SkillPanel* Panel = nullptr;
};

struct PanelSlotEntry
{
	CommandButtonData* Data = nullptr;
	int Slot = 0;
	TechnoClass* Subject = nullptr;
};

struct SkillPanel
{
	uint64_t Id = 0;
	std::string Group{};
	bool Global = false;
	bool Attached = false;
	CommandSetData* Set = nullptr;
	SkillBar* Bar = nullptr;
	std::vector<SkillButton*> Buttons{};
	TechnoClass* Subject = nullptr;
	std::vector<TechnoClass*> Units{};
	std::unordered_map<uint64_t, bool> CastCache{};
	std::unordered_map<uint64_t, SkillAggregate> Aggregates{};
};

// Panel identity is Group only. Global/Attached are candidate attributes,
// not part of the identity key; one active panel exists per Group.
struct PanelCandidate
{
	std::string Group{};
	CommandSetData* Set = nullptr;
	std::vector<TechnoClass*> Units{};
	bool Global = false;
	bool Attached = false;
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
	void RefreshGlobalCandidates();
	void RefreshGlobalCandidatesForUnit(TechnoClass* unit);
	void AddCandidate(std::vector<PanelCandidate>& candidates,
		CommandSetData* set, const std::vector<TechnoClass*>& units, bool attached);
	void CollectCandidates(const std::vector<TechnoClass*>& units, bool global,
		std::vector<PanelCandidate>& candidates);
	static void RegisterGlobalUnit(TechnoClass* unit);
	static void UnregisterGlobalUnit(TechnoClass* unit);
	void ApplyCandidates(const std::vector<PanelCandidate>& candidates,
		bool localDirty, bool globalDirty);
	void RefreshLocalCandidatesForUnit(TechnoClass* unit);
	void RebuildActivePanels();
	void EnsureFocus();
	void CycleFocus();
	void ReleasePanelButtons(SkillPanel& panel);
	void RegisterButton(SkillButton* button);
	void UnregisterButton(SkillButton* button);
	void ReindexButtonUnits(SkillButton* button);
	void CancelPendingForUnits();
	void RefreshHoverButton();
	void ProcessHotkeys();
	void ValidateActiveSkill();
	void ClearPanel(SkillPanel& panel);
	bool BuildPanel(SkillPanel& panel, CommandSetData* set, SkillStatus* status,
		TechnoClass* subject, const std::vector<TechnoClass*>& units);
	bool BuildPanelEntries(SkillPanel& panel, CommandSetData* set,
		const std::vector<PanelSlotEntry>& entries, TechnoClass* subject,
		const std::vector<TechnoClass*>& units);
	bool RefreshPanel(SkillPanel& panel, CommandSetData* set, SkillStatus* status,
		TechnoClass* subject, const std::vector<TechnoClass*>& units);
	static void OnSkillChanged(TechnoClass* unit, uint64_t skillId, bool structural = false);
	static void NotifySelectionChanged();
	static bool HasSubscription(TechnoClass* unit);
	void RemoveUnit(TechnoClass* unit);
	static bool ShouldReport(TechnoClass* unit, uint64_t skillId);
	static void EnqueueReport(TechnoClass* unit, uint64_t skillId, uint8_t kind,
		int oldValue, int newValue, bool structural, const char* source);
	static void EnqueueLifecycle(TechnoClass* unit, const char* source);
	void FlushReports();
	void LayoutPanel(SkillPanel& panel, int x, int y, int countOverride = 0);
	static void InvalidateGlobalPanel();
	static void RequestGlobalRebuild();
	static void OnGadgetDestroyed(GadgetClass* gadget);
	static void InvalidateAllPanels();

	void OnButtonClick(SkillButton* button);
	void OnButtonRightClick(SkillButton* button);
	void OpenSet(const std::string& id);
	void Back();
	void Cancel();
	void BeginTargeting(uint64_t skillId, uint8_t targetKind, bool singleCaster = false);
	void BeginPlacement(uint64_t skillId, TechnoClass* exclude = nullptr);
	void EndPlacement(bool cancelPending = true);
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

	std::list<SkillPanel> Panels{};
	std::vector<SkillPanel*> ActivePanels{};
	std::unordered_map<uint64_t, std::vector<SkillButton*>> ButtonsBySkill{};
	std::unordered_map<std::string, std::vector<SkillButton*>> ButtonsByGroup{};
	std::unordered_map<TechnoClass*, std::vector<SkillButton*>> ButtonsByUnit{};
	std::vector<PanelCandidate> GlobalCandidates{};
	std::vector<PanelCandidate> LocalCandidates{};
	std::vector<TechnoClass*> GlobalUnits{};
	std::unordered_map<TechnoClass*, std::vector<PanelCandidate>> GlobalUnitCandidates{};
	std::vector<std::string> ActiveOverrides{};
	SkillButton* CurrentButton = nullptr;
	bool GlobalSetsRegistered = false;
	bool GlobalIndexInitialized = false;
	bool GlobalRefreshRequested = false;
	bool GlobalTargetedRefresh = false;
	bool LocalRefreshRequested = false;
	bool LocalApplyRequested = false;
	bool SelectionDirty = true;
	bool FocusCycleRequested = false;
	std::string FocusedGroup{};
	int FocusedPriority = 0;
	int FocusKey = 0xC0;
	TechnoClass* LastSelectedSubject = nullptr;
	int LastSelectedCount = -1;

	bool Visible = false;
	TechnoClass* Subject = nullptr;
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


private:
	friend class SkillButton;

	struct SubscriptionRef
	{
		uint64_t PanelId = 0;
		std::string Group{};
		SkillButton* Button = nullptr;
	};

	void PruneDeadUnits();
	void ResetTargetingState();
	void RefreshTargetingCounters();
	void Hide();
	void EnsureDynamicPanel(SkillPanel& panel);
	SkillStatus* GetSubjectStatus() const;
	uint64_t EnsurePanelId(SkillPanel& panel);
	void RegisterPanelSubscriptions(SkillPanel& panel);
	void UnregisterPanelSubscriptions(SkillPanel& panel);
	void SyncButtonSubscriptions(SkillButton* button);
	void RemoveButtonSubscriptions(SkillButton* button);
	void EnsureContributions(const std::vector<TechnoClass*>& units);
	void RescanContributions(const std::vector<TechnoClass*>& units);
	SkillAggregate BuildAggregate(const std::vector<TechnoClass*>& units, uint64_t skillId) const;
	SkillAggregate BuildAggregateFromContributions(
		const std::unordered_map<TechnoClass*, SkillContribution>& contributions,
		uint64_t skillId) const;

	std::vector<SkillContribution> Contributions{};
	std::vector<TechnoClass*> ContributionUnits{};
	std::unordered_map<TechnoClass*,
		std::unordered_map<uint64_t, std::vector<SubscriptionRef>>> Subscriptions{};
	std::vector<SkillUiPendingReport> PendingReports{};
	uint64_t NextPanelId = 1;
};
