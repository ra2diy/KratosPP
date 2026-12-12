#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <list>
#include <map>
#include <set>
#include <deque>
#include <algorithm>
#include <iterator>
#include <unordered_map>
#include <unordered_set>

#include <GadgetClass.h>
#include <TargetClass.h>
#include <TechnoClass.h>

#include <Common/EventSystems/EventSystem.h>
#include <Ext/Skill/SkillTypeData.h>

enum class SkillUiChangeKind : uint8_t;
enum class SkillAvailabilityChangeReason : uint8_t
{
	AttachEffect,
	Veterancy,
	CommandSet
};
struct SkillPanel;

void SkillOwnerHook_Install(TechnoClass* unit);

class SkillStatus;
class TechnoTypeClass;
struct CommandButtonData;
struct CommandSetData;

struct SkillClockState
{
	int Remain = -1;
	int Duration = 0;
	bool Production = false;
};

struct SkillAggregate
{
	bool Visible = false;
	bool CanCast = false;
	int TotalCharges = 0;
	int TotalOrders = 0;
	int TotalActive = 0;
	int TotalHeld = 0;
	int TotalNoFunds = 0;
	int TotalReady = 0;
	int TotalAutoCast = 0;
	SkillProductionState ProdState = SkillProductionState::Idle;
};

struct UnitKey
{
	DWORD UniqueID = 0;

	UnitKey() = default;

	explicit UnitKey(TechnoClass* ptr)
		: UniqueID(ptr ? ptr->UniqueID : 0)
	{
	}

	explicit UnitKey(DWORD uniqueId)
		: UniqueID(uniqueId)
	{
	}

	bool operator==(const UnitKey& other) const
	{
		return UniqueID == other.UniqueID;
	}

	bool operator!=(const UnitKey& other) const
	{
		return !(*this == other);
	}

	bool operator<(const UnitKey& other) const
	{
		return UniqueID < other.UniqueID;
	}

	bool IsValid() const
	{
		return UniqueID != 0;
	}

	TechnoClass* Resolve() const;
};

struct CooldownEntry
{
	UnitKey Unit{};
	int Deadline = 0;

	bool operator<(const CooldownEntry& other) const
	{
		if (Deadline != other.Deadline)
		{
			return Deadline < other.Deadline;
		}
		return Unit < other.Unit;
	}
};

class CooldownStore
{
public:
	void Push(uint64_t skillId, const UnitKey& unit, int deadline)
	{
		Erase(skillId, unit);
		Entries[skillId].insert(CooldownEntry{ unit, deadline });
		Deadlines[{ unit, skillId }] = deadline;
	}

	void Erase(uint64_t skillId, const UnitKey& unit)
	{
		auto known = Deadlines.find({ unit, skillId });
		if (known == Deadlines.end())
		{
			return;
		}
		auto skill = Entries.find(skillId);
		if (skill != Entries.end())
		{
			skill->second.erase(CooldownEntry{ unit, known->second });
			if (skill->second.empty())
			{
				Entries.erase(skill);
			}
		}
		Deadlines.erase(known);
	}

	const CooldownEntry* TopForSkill(uint64_t skillId) const
	{
		auto skill = Entries.find(skillId);
		return skill == Entries.end() || skill->second.empty()
			? nullptr : &*skill->second.begin();
	}

	bool TryGetDeadline(uint64_t skillId, const UnitKey& unit, int& deadline) const
	{
		auto known = Deadlines.find({ unit, skillId });
		if (known == Deadlines.end())
		{
			return false;
		}
		deadline = known->second;
		return true;
	}

	void EraseUnit(const UnitKey& unit)
	{
		for (auto it = Deadlines.begin(); it != Deadlines.end();)
		{
			if (it->first.first == unit)
			{
				auto skill = Entries.find(it->first.second);
				if (skill != Entries.end())
				{
					skill->second.erase(CooldownEntry{ unit, it->second });
					if (skill->second.empty())
					{
						Entries.erase(skill);
					}
				}
				it = Deadlines.erase(it);
			}
			else
			{
				++it;
			}
		}
	}

	void Clear()
	{
		Entries.clear();
		Deadlines.clear();
	}

	bool Empty() const
	{
		return Entries.empty();
	}

private:
	std::map<uint64_t, std::set<CooldownEntry>> Entries{};
	std::map<std::pair<UnitKey, uint64_t>, int> Deadlines{};
};

class CooldownView : public CooldownStore
{
};

enum class SkillInvalidateBit : uint8_t
{
	Local = 1 << 0,
	Display = 1 << 1
};

enum class SkillInvalidateReason : uint8_t
{
	LocalGroups,
	GlobalGroups,
	HouseConditions,
	DisplayCycle,
	All
};

enum class SkillUiEventType : uint8_t
{
	SelectionChanged,
	UnitOwnerChanged,
	UnitLimboChanged,
	UnitAvailabilityChanged,
	SkillReport,
	HouseTechChanged,
	HouseInventoryChanged
};

struct SkillUiEvent
{
	SkillUiEventType Type = SkillUiEventType::SelectionChanged;
	UnitKey Key{};
	DWORD UnitId = 0;
	DWORD HouseId = 0;
	uint64_t SkillId = 0;
	int OldValue = 0;
	int NewValue = 0;
	bool Structural = false;
	std::string Source{};
	SkillUiChangeKind Kind = static_cast<SkillUiChangeKind>(0);
	bool HasOwner = false;
	DWORD OldOwnerId = 0;
	DWORD NewOwnerId = 0;
	bool HasSelection = false;
	std::vector<DWORD> OldSelection{};
	std::vector<DWORD> NewSelection{};
};

struct ButtonPreset
{
	uint64_t SkillId = 0;
	CommandButtonData* Button = nullptr;
	const CommandSetData* Set = nullptr;
	std::vector<std::string> ChoiceIds{};
	int Slot = 0;
};

struct GroupPreset
{
	std::string GroupId{};
	int Priority = 0;
	const CommandSetData* BaseSet = nullptr;
	std::vector<const CommandSetData*> AddSets{};
	std::vector<ButtonPreset> Buttons{};
};

struct UnitContribution
{
	UnitKey Unit{};
	uint64_t SkillId = 0;
	bool Visible = false;
	bool CanCast = false;
	bool AutoCast = false;
	int Charges = 0;
	int ChargeRemain = -1;
	int ChargeDeadline = 0;
	bool Production = false;
	int Orders = 0;
	int Active = 0;
	int Held = 0;
	int NoFunds = 0;
	int Ready = 0;
	int Progress = 0;
	int ProductionDuration = 0;
	int ProductionDeadline = 0;
};

using SkillContribution = UnitContribution;

struct ButtonRuntime
{
	uint64_t SkillId = 0;
	CommandButtonData* Button = nullptr;
	std::map<UnitKey, UnitContribution> Contributions{};
	SkillAggregate Aggregate{};
	bool Dirty = true;
};

struct UnitRuntime
{
	UnitKey Unit{};
};

struct GroupRuntime
{
	std::string PresetId{};
	std::vector<CommandSetData*> Sets{};
	bool Global = false;
	std::map<UnitKey, UnitRuntime> Members{};
	std::vector<UnitKey> MemberOrder{};
	UnitKey Focus{};
	CooldownView Cooldowns{};
	std::vector<ButtonRuntime> Buttons{};
	bool Dirty = true;
	bool Dormant = false;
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
	void RefreshAvailability(const std::vector<TechnoClass*>& units);
	void EnsureIcon();
	ButtonRuntime* Runtime();
	bool HasOtherButtonContribution(TechnoClass* unit) const;
	void ApplyContribution(TechnoClass* unit, const SkillContribution* newValue);
	void RemoveContribution(TechnoClass* unit);
	SkillClockState ComputeClock(const SkillAggregate* aggregate,
		const SkillTypeData* skill) const;

	int Slot = -1;
	CommandButtonData* Button = nullptr;
	CommandSetData* Set = nullptr;
	bool CastDisabled = false;
	bool LayoutVisible = true;
	bool SidebarSurface = false;
	int SurfaceOffsetX = 0;
	int SurfaceOffsetY = 0;
	bool GlobalPanel = false;
	bool InGScreen = false;
	bool LeftPressed = false;
	uint64_t PanelId = 0;
	uint64_t ButtonId = 0;
	SkillPanel* GetPanel() const;
};

struct SkillPanel;

class SkillBar : public GadgetClass
{
public:
	SkillBar(int x, int y, int width, int height);
	~SkillBar() override;

	virtual bool Draw(bool forced) override;
	virtual bool Clicked(DWORD* pKey, GadgetFlag flags, int x, int y, KeyModifier modifier) override;

	bool GlobalPanel = false;
	bool InGScreen = false;
	bool SidebarSurface = false;
	int SurfaceOffsetX = 0;
	int SurfaceOffsetY = 0;
	uint64_t PanelId = 0;
	SkillPanel* GetPanel() const;
};

struct PanelSlotEntry
{
	CommandButtonData* Data = nullptr;
	CommandSetData* Set = nullptr;
	int Slot = 0;
};

struct SkillPanel
{
	uint64_t Id = 0;
	std::string Group{};
	bool Global = false;
	bool Combine = false;
	CommandSetData* Set = nullptr;
	std::vector<CommandSetData*> Sets{};
	SkillBar* Bar = nullptr;
	std::vector<SkillButton*> Buttons{};
	int LayoutX = 0;
	int LayoutY = 0;
	int VisibleStartRow = 0;
	int VisibleStartColumn = 0;
};

struct SkillSetOverride
{
	std::string Id{};
	std::vector<UnitKey> Units{};
};

// Panel identity is Group only. Global is a candidate attribute,
// not part of the identity key; one active panel exists per Group.
class SkillUIManager
{
public:
	static SkillUIManager Instance;

	void InitClear();
	void DetachReferences();
	void InitIO();
	void Update();
	void RebuildGroupPresets();
	const std::list<SkillPanel>& GetPanels() const;
	SkillPanel* FindPanel(const std::string& group);
	GroupRuntime* FindOrCreateGroup(const std::string& groupId, bool global,
		CommandSetData* seedSet = nullptr);
	TechnoClass* GroupFocus(const std::string& groupId) const;
	TechnoClass* FirstSelectedGroupMember(const std::string& groupId) const;
	TechnoClass* PanelRepresentative(const std::string& groupId) const;
	TechnoClass* ActivePanelFocus() const;
	void UpdateUnitAnchoredPanels();
	std::vector<TechnoClass*> ActivePanelUnits() const;
	std::vector<TechnoClass*> PanelUnitsForRebuild() const;
	std::vector<TechnoClass*> PanelUnitsForScope(
		const std::vector<TechnoClass*>& scope) const;
	std::vector<TechnoClass*> PanelUnitsForScope(
		const std::vector<UnitKey>& scope) const;
	void AddUnitToGroup(GroupRuntime& group, TechnoClass* unit);
	void RecomputeGroupFocus(GroupRuntime& group);
	void SortGroupSets(GroupRuntime& group);
	static UnitKey MakeUnitKey(TechnoClass* unit);
	static TechnoClass* FindUnitById(DWORD uniqueId);
	static HouseClass* FindHouseById(DWORD uniqueId);
	void EnsureGlobalCarrierIndex();
	void RefreshGlobalForUnit(TechnoClass* unit, bool collect = true,
		int eligibleOverride = -1);
	static void RegisterGlobalUnit(TechnoClass* unit);
	static void UnregisterGlobalUnit(TechnoClass* unit);
	void RebuildGlobalIndex();
	void RebuildGlobalIndexForUnit(const UnitKey& key);
	void RebuildGroupsForUnits(const std::vector<TechnoClass*>& units, bool global,
		const std::set<std::string>* onlyGroups);
	bool CollectGroupsForUnits(const std::vector<TechnoClass*>& units, bool global,
		const std::set<std::string>* onlyGroups = nullptr);
	void ApplyGroups(bool fullGlobalRefresh);
	void Invalidate(SkillInvalidateReason reason,
		const std::string& groupId = {});
	void MarkHouseConditionsDirty();
	void RefreshDirtyButtons();
	void SyncRuntimeContribution(TechnoClass* unit, uint64_t skillId,
		bool markDirty = true);
	ButtonRuntime* EnsureButtonRuntime(const std::string& groupId,
		CommandButtonData* button);
	const ButtonRuntime* FindButtonRuntime(const std::string& groupId,
		CommandButtonData* button) const;
	bool ValidateGroups() const;
	bool PanelHasVisibleButton(const SkillPanel& panel) const;
	bool GroupHasVisibleButton(const GroupRuntime& group) const;
	void RefreshLocalForUnit(TechnoClass* unit);
	void RemoveUnitFromGroupScope(TechnoClass* unit, bool global);
	void AddLocalUnit(TechnoClass* unit);
	void RemoveLocalUnit(TechnoClass* unit);
	void SortLocalGroups();
	void ApplyLocalSelectionDelta(const std::vector<TechnoClass*>& previous,
		const std::vector<TechnoClass*>& current);
	void RebuildActivePanels();
	void EnsureDisplayedGroup();
	void CycleDisplayedGroup();
	void ReleasePanelButtons(SkillPanel& panel);
	void RegisterButton(SkillButton* button);
	void UnregisterButton(SkillButton* button);
	SkillButton* FindButtonById(uint64_t buttonId) const;
	void ReindexButtonUnits(SkillButton* button);
	void CancelPendingForUnits(const std::vector<TechnoClass*>* scope = nullptr);
	void RefreshHoverButton();
	void ProcessHotkeys();
	void ClearPanel(SkillPanel& panel);
	void ValidatePanelOwnership(const SkillPanel& panel) const;
	bool BuildPanel(SkillPanel& panel, const std::vector<CommandSetData*>& sets,
		const std::vector<TechnoClass*>& units);
	bool BuildPanelEntries(SkillPanel& panel, CommandSetData* baseSet,
		const std::vector<CommandSetData*>& sets,
		const std::vector<PanelSlotEntry>& entries,
		const std::vector<TechnoClass*>& units);
	bool RefreshPanel(SkillPanel& panel, const std::vector<CommandSetData*>& sets,
		const std::vector<TechnoClass*>& units);
	static void RequestPlayerTargeting(uint64_t skillId, uint8_t targetKind,
		const std::vector<TechnoClass*>& casters);
	static void OnSkillChanged(TechnoClass* unit, uint64_t skillId, bool structural,
		SkillUiChangeKind kind);
	static void NotifySelectionChanged();
	static void NotifyUnitRemoved(TechnoClass* unit);
	static void EnqueueSkillUiEvent(SkillUiEventType type, TechnoClass* unit,
		HouseClass* oldOwner = nullptr, HouseClass* newOwner = nullptr,
		int oldValue = 0, int newValue = 0);
	static void NotifyHouseTechChanged(HouseClass* house);
	static void NotifyHouseInventoryChanged(HouseClass* house);
	static void NotifyUnitAvailabilityChanged(TechnoClass* unit,
		SkillAvailabilityChangeReason reason = SkillAvailabilityChangeReason::CommandSet);
	void FlushSkillUiEvents();
	void ApplySelectionFromEngine(const SkillUiEvent* payload = nullptr);
	void RemoveUnit(TechnoClass* unit);
	static bool IsUnitReported(TechnoClass* unit);
	static bool ShouldReport(TechnoClass* unit, uint64_t skillId);
	static void EnqueueReport(TechnoClass* unit, uint64_t skillId,
		int oldValue, int newValue, bool structural, const char* source,
		SkillUiChangeKind kind);
	void LayoutPanel(SkillPanel& panel, int x, int y, int countOverride = 0);
	bool ApplyGroupViewport(SkillPanel& panel, int x, int y, int columns,
		int width, int height, int spacing, bool useSlot);
	static void OnGadgetDestroyed(GadgetClass* gadget);

	void OnButtonClick(SkillButton* button);
	void OnButtonRightClick(SkillButton* button);
	void OpenSet(const std::string& id,
		const std::vector<TechnoClass*>& scope);
	void Back();
	void Cancel(const std::vector<TechnoClass*>* scope = nullptr);
	void BeginTargeting(uint64_t skillId, uint8_t targetKind, bool singleCaster = false,
		const std::vector<TechnoClass*>* casters = nullptr);
	void BeginPlacement(uint64_t skillId, TechnoClass* exclude = nullptr,
		const std::vector<TechnoClass*>* casters = nullptr);
	void EndPlacement();
	void CancelTargeting();
	void EndTargeting();
	void DrawRangeCircles();
	void DrawCastQueueLines();
	void DrawPlacementPreview();
	void ProcessTargetingInput();
	bool IsTargeting() const;
	bool ConsumeSuppressClick();
	bool ScrollPanelAt(const Point2D& point, int direction);
	bool IsMouseOver() const;

	static void OnGScreenRender(EventSystem* sender, Event e, void* args);
	static void OnObjectUnInit(EventSystem* sender, Event e, void* args);
	static void OnLoadGame(EventSystem* sender, Event e, void* args);

	std::list<SkillPanel> Panels{};
	std::vector<uint64_t> ActivePanels{};
	std::map<std::string, GroupPreset> GroupPresets{};
	std::map<std::string, GroupRuntime> Groups{};
	std::vector<std::string> GroupCreationOrder{};
	std::map<UnitKey, uint64_t> UnitCreationOrder{};
	uint64_t NextUnitCreationOrder = 0;
	uint64_t GroupInvariantFailures = 0;
	std::deque<SkillUiEvent> SkillUiEvents{};
	std::set<UnitKey> RetiredUnits{};
	std::map<UnitKey, std::vector<std::string>> GlobalCarrierIndex{};
	inline static const std::string GlobalAllGroupsKey{ "\x01ALL" };
	std::set<std::string> DirtyGlobalGroups{};
	bool IsGlobalIndexReady() const
	{
		return this->DirtyGlobalGroups.find(this->GlobalAllGroupsKey)
			== this->DirtyGlobalGroups.end();
	}
	std::vector<SkillSetOverride> ActiveOverrides{};
	uint64_t CurrentButtonId = 0;
	SkillButton* GetCurrentButton() const;
	SkillPanel* FindPanelById(uint64_t panelId) const;
	bool GlobalSetsReady = false;
	uint8_t InvalidateMask = 0;
	std::string DisplayedGroup{};
	bool DisplayPinned = false;
	int FocusKey = 0xC0;
	int LastSelectedCount = -1;

	bool Visible = false;
	std::vector<UnitKey> SelectedUnits{};
	bool Targeting = false;
	bool TargetingRepeat = false;
	bool PlacementMode = false;
	uint64_t PlacementSkill = 0;
	uint64_t TargetingSkill = 0;
	uint8_t TargetingKind = 0;
	int RepeatRemaining = 0;
	std::vector<UnitKey> TargetingPool{};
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
	bool UnitUsesAttachConditions(TechnoClass* unit) const;
	bool UnitUsesVeterancyConditions(TechnoClass* unit) const;

	struct SubscriptionRef
	{
		uint64_t PanelId = 0;
		uint64_t ButtonId = 0;
	};

	void ResetTargetingState();
	void RefreshTargetingCounters();
	void Hide();
	void EnsureDynamicPanel(SkillPanel& panel);
	uint64_t EnsurePanelId(SkillPanel& panel);
	void RegisterPanelSubscriptions(SkillPanel& panel);
	void UnregisterPanelSubscriptions(SkillPanel& panel);
	void SyncButtonSubscriptions(SkillButton* button);
	void RemoveButtonSubscriptions(SkillButton* button);
	void RefreshCostWatchers(const std::vector<TechnoClass*>& units);

	std::unordered_map<DWORD,
		std::unordered_map<uint64_t, std::vector<SubscriptionRef>>> Subscriptions{};
	std::vector<SkillButton*> ButtonsForSkill(uint64_t skillId) const;
	std::vector<SkillButton*> ButtonsForUnit(TechnoClass* unit) const;
	std::vector<TechnoClass*> ButtonUnits(SkillButton* button) const;
	std::vector<TechnoClass*> ButtonScope(SkillButton* button) const;
	uint64_t NextPanelId = 1;
	uint64_t NextButtonId = 1;
};
