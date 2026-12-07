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
	~SkillBar() override;

	virtual bool Draw(bool forced) override;
	virtual bool Clicked(DWORD* pKey, GadgetFlag flags, int x, int y, KeyModifier modifier) override;
	virtual void OnMouseEnter() override;
	virtual void OnMouseLeave() override;

	bool IsHovering = false;
	bool GlobalPanel = false;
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

enum class PanelKind
{
	Unit,
	Local,
	Global
};

struct SkillPanel
{
	uint64_t Id = 0;
	PanelKind Kind = PanelKind::Unit;
	std::string Type{};
	CommandSetData* Set = nullptr;
	SkillBar* Bar = nullptr;
	std::vector<SkillButton*> Buttons{};
	TechnoClass* Subject = nullptr;
	std::vector<TechnoClass*> Units{};
	std::unordered_map<uint64_t, bool> CastCache{};
	std::unordered_map<uint64_t, SkillAggregate> Aggregates{};
};

class PanelView
{
public:
	using BaseIterator = std::list<SkillPanel>::iterator;

	class iterator
	{
	public:
		iterator(BaseIterator it, BaseIterator end, PanelKind kind)
			: It(it), End(end), Kind(kind)
		{
			Skip();
		}
		SkillPanel& operator*() const { return *It; }
		SkillPanel* operator->() const { return &*It; }
		iterator& operator++() { ++It; Skip(); return *this; }
		bool operator!=(const iterator& other) const { return It != other.It; }
	private:
		void Skip()
		{
			while (It != End && It->Kind != Kind)
			{
				++It;
			}
		}
		BaseIterator It;
		BaseIterator End;
		PanelKind Kind;
	};

	PanelView(std::list<SkillPanel>& master, PanelKind kind)
		: Master(master), Kind(kind)
	{
	}

	iterator begin() const { return iterator(Master.begin(), Master.end(), Kind); }
	iterator end() const { return iterator(Master.end(), Master.end(), Kind); }
	size_t size() const
	{
		return static_cast<size_t>(std::count_if(Master.begin(), Master.end(),
			[&](const SkillPanel& panel) { return panel.Kind == Kind; }));
	}
	bool empty() const { return size() == 0; }
	void reserve(size_t) {}
	void clear()
	{
		Master.erase(std::remove_if(Master.begin(), Master.end(),
			[&](const SkillPanel& panel) { return panel.Kind == Kind; }), Master.end());
	}
	SkillPanel& emplace_back()
	{
		Master.emplace_back();
		Master.back().Kind = Kind;
		return Master.back();
	}
	SkillPanel& back()
	{
		for (auto it = Master.rbegin(); it != Master.rend(); ++it)
		{
			if (it->Kind == Kind)
			{
				return *it;
			}
		}
		return UnitPanelFallback();
	}
	SkillPanel& operator[](size_t index)
	{
		size_t current = 0;
		for (SkillPanel& panel : Master)
		{
			if (panel.Kind != Kind)
			{
				continue;
			}
			if (current++ == index)
			{
				return panel;
			}
		}
		return UnitPanelFallback();
	}

private:
	static SkillPanel& UnitPanelFallback()
	{
		static SkillPanel fallback{};
		return fallback;
	}

	std::list<SkillPanel>& Master;
	PanelKind Kind;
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

	std::list<SkillPanel> Panels{};
	PanelView TypedPanels{ Panels, PanelKind::Local };
	PanelView GlobalPanels{ Panels, PanelKind::Global };
	SkillPanel& UnitPanel = Panels.emplace_back();
	std::vector<std::string> ActiveOverrides{};
	SkillButton* CurrentButton = nullptr;
	bool GlobalSetsRegistered = false;
	bool GlobalNeedsRebuild = true;
	bool UnitDirty = true;
	TechnoClass* LastSelectedSubject = nullptr;
	int LastSelectedCount = -1;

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
