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

struct SkillCastAttempt
{
	bool Active = false;
	uint64_t SkillId = 0;
	std::vector<TechnoClass*> Casters{};
	TargetClass Target{};
	CellStruct Cell{};
	uint8_t Kind = 0;
	int EnqueuedAt = 0;
};

struct SkillPlacementAttempt
{
	bool Active = false;
	uint64_t SkillId = 0;
	std::vector<TechnoClass*> Casters{};
	std::vector<int> ReadyBefore{};
	int EnqueuedAt = 0;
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
	TechnoClass* Ptr = nullptr;
	DWORD UniqueID = 0;

	UnitKey() = default;

	UnitKey(TechnoClass* ptr)
		: Ptr(ptr), UniqueID(ptr ? ptr->UniqueID : 0)
	{
	}

	UnitKey(TechnoClass* ptr, DWORD uniqueId)
		: Ptr(ptr), UniqueID(uniqueId)
	{
	}

	operator TechnoClass*() const
	{
		return Ptr;
	}

	TechnoClass* operator->() const
	{
		return Ptr;
	}

	bool operator==(const UnitKey& other) const
	{
		return Ptr == other.Ptr && UniqueID == other.UniqueID;
	}

	bool operator!=(const UnitKey& other) const
	{
		return !(*this == other);
	}

	bool operator<(const UnitKey& other) const
	{
		if (UniqueID != other.UniqueID)
		{
			return UniqueID < other.UniqueID;
		}
		return Ptr < other.Ptr;
	}

	bool IsValid() const
	{
		return Ptr != nullptr;
	}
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

class CooldownHeap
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

class CooldownView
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

private:
	std::map<uint64_t, std::set<CooldownEntry>> Entries{};
	std::map<std::pair<UnitKey, uint64_t>, int> Deadlines{};
};

enum class SkillUiEventType : uint8_t
{
	SelectionChanged,
	UnitCreated,
	UnitOwnerChanged,
	UnitLimboChanged,
	UnitUnInit,
	SkillReport,
	HouseTechChanged
};

struct SkillUiEvent
{
	SkillUiEventType Type = SkillUiEventType::SelectionChanged;
	TechnoClass* Unit = nullptr;
	HouseClass* House = nullptr;
	uint64_t SkillId = 0;
	uint8_t Kind = 0;
	int OldValue = 0;
	int NewValue = 0;
	bool Structural = false;
	const char* Source = nullptr;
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
	bool IsGlobal = false;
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
	int CooldownRemain = -1;
	int ChargeRemain = -1;
	bool Production = false;
	int Orders = 0;
	int Active = 0;
	int Held = 0;
	int NoFunds = 0;
	int Ready = 0;
	int Progress = 0;
	int ProductionDuration = 0;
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
	std::map<uint64_t, UnitContribution> Contributions{};
};

struct GroupRuntime
{
	GroupPreset* Preset = nullptr;
	std::vector<CommandSetData*> Sets{};
	bool Global = false;
	bool Attached = false;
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
	void RefreshAvailability();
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
	TechnoClass* Subject = nullptr;
	std::vector<TechnoClass*> Units{};
	bool IsHovering = false;
	bool CastDisabled = false;
	bool GlobalPanel = false;
	bool InGScreen = false;
	bool LeftPressed = false;
	SkillPanel* Panel = nullptr;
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
	CommandSetData* Set = nullptr;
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
	std::vector<CommandSetData*> Sets{};
	SkillBar* Bar = nullptr;
	std::vector<SkillButton*> Buttons{};
	TechnoClass* Subject = nullptr;
	std::vector<TechnoClass*> Units{};
};

// Panel identity is Group only. Global/Attached are candidate attributes,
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
	GroupRuntime* FindOrCreateGroup(const std::string& groupId);
	void AddUnitToGroup(GroupRuntime& group, TechnoClass* unit);
	void RemoveUnitFromGroup(GroupRuntime& group, const UnitKey& unit);
	void RecomputeGroupFocus(GroupRuntime& group);
	void SortGroupSets(GroupRuntime& group);
	static UnitKey MakeUnitKey(TechnoClass* unit);
	void EnsureGlobalCarrierIndex();
	void RefreshGlobalCandidatesForUnit(TechnoClass* unit);
	static void RegisterGlobalUnit(TechnoClass* unit);
	static void UnregisterGlobalUnit(TechnoClass* unit);
	static void RegisterPlacedBuilding(TechnoClass* building, TechnoClass* owner);
	static void UnregisterPlacedBuilding(TechnoClass* building);
	std::vector<TechnoClass*> GetGlobalCarrierUnits() const;
	void RebuildGroupsForUnits(const std::vector<TechnoClass*>& units, bool global);
	bool CollectGroupsForUnits(const std::vector<TechnoClass*>& units, bool global);
	void ApplyGroups(bool localDirty, bool globalDirty);
	void SyncRuntimeContribution(TechnoClass* unit, uint64_t skillId,
		const UnitContribution* value);
	ButtonRuntime* EnsureButtonRuntime(const std::string& groupId,
		CommandButtonData* button);
	const ButtonRuntime* FindButtonRuntime(const std::string& groupId,
		CommandButtonData* button) const;
	bool ValidateGroups() const;
	bool PanelHasVisibleButton(const SkillPanel& panel) const;
	bool GroupHasVisibleButton(const GroupRuntime& group) const;
	void RefreshLocalCandidatesForUnit(TechnoClass* unit);
	void RemoveUnitFromLocalGroups(TechnoClass* unit);
	void ApplyLocalSelectionDelta(const std::vector<TechnoClass*>& previous,
		const std::vector<TechnoClass*>& current);
	void RebuildActivePanels();
	void EnsureDisplayedGroup();
	void CycleDisplayedGroup();
	void ReleasePanelButtons(SkillPanel& panel);
	void RegisterButton(SkillButton* button);
	void UnregisterButton(SkillButton* button);
	void ReindexButtonUnits(SkillButton* button);
	void CancelPendingForUnits();
	void RefreshHoverButton();
	void ProcessHotkeys();
	void ClearPanel(SkillPanel& panel);
	bool BuildPanel(SkillPanel& panel, const std::vector<CommandSetData*>& sets,
		TechnoClass* subject, const std::vector<TechnoClass*>& units);
	bool BuildPanelEntries(SkillPanel& panel, CommandSetData* baseSet,
		const std::vector<CommandSetData*>& sets,
		const std::vector<PanelSlotEntry>& entries, TechnoClass* subject,
		const std::vector<TechnoClass*>& units);
	bool RefreshPanel(SkillPanel& panel, const std::vector<CommandSetData*>& sets,
		const std::vector<TechnoClass*>& units);
	static void OnSkillChanged(TechnoClass* unit, uint64_t skillId, bool structural = false,
		uint8_t kind = 0);
	static void NotifySelectionChanged();
	static void RequestLocalRebuild();
	static void NotifyGlobalStateChanged();
	static void EnqueueSkillUiEvent(SkillUiEventType type, TechnoClass* unit);
	static void NotifyHouseTechChanged(HouseClass* house);
	void FlushSkillUiEvents();
	void ApplySelectionFromEngine();
	void RemoveUnit(TechnoClass* unit);
	static bool ShouldReport(TechnoClass* unit, uint64_t skillId);
	static void EnqueueReport(TechnoClass* unit, uint64_t skillId, uint8_t kind,
		int oldValue, int newValue, bool structural, const char* source);
	void LayoutPanel(SkillPanel& panel, int x, int y, int countOverride = 0);
	static void OnGadgetDestroyed(GadgetClass* gadget);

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
	void BeginCastAttempt(uint64_t skillId, uint8_t kind, CellStruct cell,
		TargetClass target, const std::vector<TechnoClass*>& casters);
	bool UpdateCastAttempt();
	void FailCastAttempt(const char* reason);
	void BeginPlacementAttempt(uint64_t skillId, const std::vector<TechnoClass*>& casters,
		const std::vector<int>& readyBefore);
	bool UpdatePlacementAttempt();
	void DrawRangeCircles();
	void DrawPlacementPreview();
	void ProcessTargetingInput();
	bool IsTargeting() const;
	bool ConsumeSuppressClick();
	bool IsMouseOver() const;

	static void OnGScreenRender(EventSystem* sender, Event e, void* args);
	static void OnObjectUnInit(EventSystem* sender, Event e, void* args);

	std::list<SkillPanel> Panels{};
	std::vector<SkillPanel*> ActivePanels{};
	std::map<std::string, GroupPreset> GroupPresets{};
	std::map<std::string, GroupRuntime> Groups{};
	std::vector<std::string> GroupCreationOrder{};
	std::map<UnitKey, uint64_t> UnitCreationOrder{};
	uint64_t NextUnitCreationOrder = 0;
	uint64_t GroupInvariantFailures = 0;
	std::deque<SkillUiEvent> SkillUiEvents{};
	std::map<UnitKey, std::vector<std::string>> GlobalCarrierIndex{};
	std::unordered_map<TechnoClass*, TechnoClass*> PlacedBuildingOwners{};
	CooldownHeap Cooldowns{};
	std::vector<std::string> ActiveOverrides{};
	SkillButton* CurrentButton = nullptr;
	bool GlobalSetsRegistered = false;
	bool GlobalIndexInitialized = false;
	bool GlobalTargetedRefresh = false;
	bool LocalRefreshRequested = false;
	bool LocalApplyRequested = false;
	bool DisplayCycleRequested = false;
	std::string DisplayedGroup{};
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
	SkillCastAttempt CastAttempt{};
	SkillPlacementAttempt PlacementAttempt{};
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
	SkillAggregate BuildAggregateFromContributions(
		const std::unordered_map<TechnoClass*, SkillContribution>& contributions,
		uint64_t skillId) const;

	std::unordered_map<TechnoClass*,
		std::unordered_map<uint64_t, std::vector<SubscriptionRef>>> Subscriptions{};
	std::vector<SkillButton*> ButtonsForSkill(uint64_t skillId) const;
	std::vector<SkillButton*> ButtonsForUnit(TechnoClass* unit) const;
	uint64_t NextPanelId = 1;
};
