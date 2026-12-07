#include <GameClasses.h>
#include "SkillUI.h"

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <string>
#include <cwchar>
#include <cmath>
#include <chrono>
#include <unordered_map>
#include <unordered_set>
#include <Windows.h>
#include <utility>

#include <PCX.h>
#include <ObjectClass.h>
#include <BuildingTypeClass.h>
#include <DisplayClass.h>
#include <WWMouseClass.h>
#include <Drawing.h>
#include <MouseClass.h>
#include <Surface.h>
#include <StringTable.h>
#include <VocClass.h>
#include <VoxClass.h>
#include <CCToolTip.h>
#include <FileSystem.h>
#include <FileFormats/SHP.h>

#include <Common/INI/INI.h>
#include <Ext/Helper/CastEx.h>
#include <Ext/Helper/Scripts.h>
#include <Ext/Helper/StringEx.h>
#include <Ext/Skill/CommandUI.h>
#include <Ext/Common/PlacementManager.h>
#include <Ext/Skill/SkillCastEvent.h>
#include <Ext/Skill/SkillStatus.h>
#include <Ext/Skill/SkillTypeData.h>
#include <Extension/TechnoExt.h>
#include <Extension/TechnoTypeExt.h>
#include <Utilities/Debug.h>
#include <Utilities/Macro.h>

SkillUIManager SkillUIManager::Instance{};
namespace
{
	constexpr int GadgetVtableSlots = 33;

	void** GetEngineGadgetVtable()
	{
		static void** cached = nullptr;
		if (!cached)
		{
			GadgetClass* probe = GameCreate<GadgetClass>(
				0, 0, 1, 1, static_cast<GadgetFlag>(0), false);
			if (probe)
			{
				cached = *reinterpret_cast<void***>(probe);
				GameDelete(probe);
			}
		}
		return cached;
	}

	void InstallSkillGadgetVtable(void* self, bool bar)
	{
		void** engine = GetEngineGadgetVtable();
		if (!engine || !self)
		{
			return;
		}

		static void* buttonVtable[GadgetVtableSlots]{};
		static void* barVtable[GadgetVtableSlots]{};
		static bool buttonReady = false;
		static bool barReady = false;

		void** table = bar ? barVtable : buttonVtable;
		bool& ready = bar ? barReady : buttonReady;
		void** own = *reinterpret_cast<void***>(self);

		if (!ready)
		{
			for (int i = 0; i < GadgetVtableSlots; ++i)
			{
				table[i] = engine[i];
			}
			ready = true;
		}

		table[0] = own[0];
		table[27] = own[27]; // Draw
		table[28] = own[28]; // OnMouseEnter
		table[29] = own[29]; // OnMouseLeave
		if (bar)
		{
			table[32] = own[32]; // Clicked
		}
		else
		{
			table[31] = own[31]; // Action
		}

		*reinterpret_cast<void***>(self) = table;
	}

	bool CallEngineGadgetAction(GadgetClass* self, GadgetFlag flags,
		DWORD* key, KeyModifier modifier)
	{
		void** engine = GetEngineGadgetVtable();
		if (!engine)
		{
			return false;
		}
		using ActionFn = bool(__thiscall*)(GadgetClass*, GadgetFlag, DWORD*, KeyModifier);
		return reinterpret_cast<ActionFn>(engine[31])(self, flags, key, modifier);
	}
}

namespace
{
	struct RangeCircleArc
	{
		CoordStruct Center{};
		double From = 0.0;
		double To = 0.0;
	};

	struct RangeCircleCache
	{
		uint64_t SkillId = 0;
		int Radius = 0;
		int Cooldown = 0;
		std::vector<CoordStruct> Centers{};
		std::vector<RangeCircleArc> Arcs{};
	};

	RangeCircleCache g_RangeCircleCache{};
}

namespace
{
	bool TryResolveScreenPosition(const CommandSetData* set, int width, int height, int& x, int& y)
	{
		if (!set)
		{
			return false;
		}
		const RectangleStruct& view = DSurface::ViewBounds.get();
		const std::string anchor = uppercase(set->ScreenAnchor);
		x = view.X + set->X;
		y = view.Y + set->Y;
		if (anchor == "TOPLEFT")
		{
			return true;
		}
		if (anchor == "TOPRIGHT")
		{
			x = view.X + view.Width + set->X - width;
			return true;
		}
		if (anchor == "BOTTOMLEFT")
		{
			y = view.Y + view.Height + set->Y - height;
			return true;
		}
		if (anchor == "BOTTOMRIGHT")
		{
			x = view.X + view.Width + set->X - width;
			y = view.Y + view.Height + set->Y - height;
			return true;
		}
		if (anchor == "TOPCENTER")
		{
			x = view.X + (view.Width - width) / 2 + set->X;
			return true;
		}
		if (anchor == "BOTTOMCENTER")
		{
			x = view.X + (view.Width - width) / 2 + set->X;
			y = view.Y + view.Height + set->Y - height;
			return true;
		}
		return false;
	}
	void PlaySkillFailSound(const SkillTypeData* data)
	{
		if (!data)
		{
			Debug::Log("[SkillFail] no data\n");
			return;
		}
		if (!data->FailEva.empty())
		{
			Debug::Log("[SkillFail] eva=%s\n", data->FailEva.c_str());
			VoxClass::Play(data->FailEva.c_str());
			return;
		}
		if (data->FailSound.empty())
		{
			Debug::Log("[SkillFail] no fail sound\n");
			return;
		}
		const int index = VocClass::FindIndex(data->FailSound.c_str());
		Debug::Log("[SkillFail] sound=%s index=%d\n", data->FailSound.c_str(), index);
		if (index >= 0)
		{
			VocClass::PlayGlobal(index, 0x2000, 1.0f);
		}
	}
	int ClampInt(int value, int minValue, int maxValue)
	{
		return std::max(minValue, std::min(value, maxValue));
	}

	using GScreenButtonFn = bool(__thiscall*)(GScreenClass*, GadgetClass*);
	static const GScreenButtonFn GScreenAddButton = reinterpret_cast<GScreenButtonFn>(0x4F4410);
	static const GScreenButtonFn GScreenRemoveButton = reinterpret_cast<GScreenButtonFn>(0x4F4450);
	MouseCursorType BuiltinCursor(const std::string& name)
	{
		static const std::map<std::string, MouseCursorType> names{
			{ "DEFAULT", MouseCursorType::Default },
			{ "MOVE", MouseCursorType::Move },
			{ "NOMOVE", MouseCursorType::NoMove },
			{ "SELECT", MouseCursorType::Select },
			{ "ATTACK", MouseCursorType::Attack },
			{ "ATTACKOUTOFRANGE", MouseCursorType::AttackOutOfRange },
			{ "ATTACKOUTOFRANGE2", MouseCursorType::AttackOutOfRange2 },
			{ "ENTER", MouseCursorType::Enter },
			{ "NOENTER", MouseCursorType::NoEnter },
			{ "DEPLOY", MouseCursorType::Deploy },
			{ "NODEPLOY", MouseCursorType::NoDeploy },
			{ "SELL", MouseCursorType::Sell },
			{ "SELLUNIT", MouseCursorType::SellUnit },
			{ "NOSELL", MouseCursorType::NoSell },
			{ "REPAIR", MouseCursorType::Repair },
			{ "ENGINEERREPAIR", MouseCursorType::EngineerRepair },
			{ "NOREPAIR", MouseCursorType::NoRepair },
			{ "DISGUISE", MouseCursorType::Disguise },
			{ "IVANBOMB", MouseCursorType::IvanBomb },
			{ "MINDCONTROL", MouseCursorType::MindControl },
			{ "CRUSH", MouseCursorType::Crush },
			{ "SPYTECH", MouseCursorType::SpyTech },
			{ "SPYPOWER", MouseCursorType::SpyPower },
			{ "PARADROP", MouseCursorType::ParaDrop },
			{ "LIGHTNINGSTORM", MouseCursorType::LightningStorm },
			{ "DETONATE", MouseCursorType::Detonate },
			{ "DEMOLISH", MouseCursorType::Demolish },
			{ "NUKE", MouseCursorType::Nuke },
			{ "IRONCURTAIN", MouseCursorType::IronCurtain },
			{ "CHRONOSPHERE", MouseCursorType::Chronosphere },
			{ "DISARM", MouseCursorType::Disarm },
			{ "FORCESHIELD", MouseCursorType::ForceShield },
			{ "NOFORCESHIELD", MouseCursorType::NoForceShield },
			{ "GENETICMUTATOR", MouseCursorType::GeneticMutator },
			{ "AIRSTRIKE", MouseCursorType::AirStrike },
			{ "PSYCHICDOMINATOR", MouseCursorType::PsychicDominator },
		};
		auto it = names.find(uppercase(name));
		return it != names.end() ? it->second : MouseCursorType::Default;
	}

	bool ParseCursorInt(const std::string& text, int& value)
	{
		if (text.empty())
		{
			return false;
		}
		char* end = nullptr;
		const long parsed = std::strtol(text.c_str(), &end, 10);
		if (end == text.c_str())
		{
			return false;
		}
		value = static_cast<int>(parsed);
		return true;
	}

	MouseCursor ParseCursorDef(const std::string& value)
	{
		MouseCursor cursor{};
		std::vector<std::string> parts{};
		std::string current{};
		for (char ch : value)
		{
			if (ch == ',')
			{
				parts.push_back(current);
				current.clear();
			}
			else
			{
				current.push_back(ch);
			}
		}
		parts.push_back(current);

		int frame = 0;
		int count = 1;
		int interval = 0;
		int miniFrame = -1;
		int miniCount = -1;
		if (parts.size() > 0) ParseCursorInt(parts[0], frame);
		if (parts.size() > 1) ParseCursorInt(parts[1], count);
		if (parts.size() > 2) ParseCursorInt(parts[2], interval);
		if (parts.size() > 3) ParseCursorInt(parts[3], miniFrame);
		if (parts.size() > 4) ParseCursorInt(parts[4], miniCount);

		cursor.Frame = frame;
		cursor.Count = count;
		cursor.Interval = interval;
		cursor.MiniFrame = miniFrame;
		cursor.MiniCount = miniCount;
		cursor.HotX = MouseHotSpotX::Center;
		cursor.HotY = MouseHotSpotY::Middle;

		if (parts.size() > 5)
		{
			if (_stricmp(parts[5].c_str(), "LEFT") == 0) cursor.HotX = MouseHotSpotX::Left;
			else if (_stricmp(parts[5].c_str(), "RIGHT") == 0) cursor.HotX = MouseHotSpotX::Right;
		}
		if (parts.size() > 6)
		{
			if (_stricmp(parts[6].c_str(), "TOP") == 0) cursor.HotY = MouseHotSpotY::Top;
			else if (_stricmp(parts[6].c_str(), "BOTTOM") == 0) cursor.HotY = MouseHotSpotY::Bottom;
		}
		return cursor;
	}

	const std::map<std::string, MouseCursor>& CustomCursors()
	{
		static std::map<std::string, MouseCursor> cursors{};
		static bool loaded = false;
		if (!loaded)
		{
			loaded = true;
			if (INIBufferReader* reader = INI::GetSection(INI::Rules, "MouseCursors"))
			{
				if (INILinkedBuffer* linked = reader->GetLinkedBuffer())
				{
					for (const auto& [key, value] : linked->GetAllUnparsed())
					{
						if (!key.empty() && !value.empty())
						{
							cursors[uppercase(key)] = ParseCursorDef(value);
						}
					}
				}
			}
		}
		return cursors;
	}

	MouseCursorType ResolveCursor(const std::string& name, MouseCursorType fallback)
	{
		if (name.empty())
		{
			return fallback;
		}

		const std::string key = uppercase(name);
		if (key == "ATTACK") return MouseCursorType::Attack;
		if (key == "ATTACKOUTOFRANGE") return MouseCursorType::AttackOutOfRange;
		if (key == "DEFAULT") return MouseCursorType::Default;
		if (key == "MOVE") return MouseCursorType::Move;
		if (key == "NOMOVE") return MouseCursorType::NoMove;
		if (key == "SELECT") return MouseCursorType::Select;
		if (key == "ENTER") return MouseCursorType::Enter;
		if (key == "NOENTER") return MouseCursorType::NoEnter;

		int numeric = 0;
		if (ParseCursorInt(name, numeric))
		{
			return static_cast<MouseCursorType>(numeric);
		}

		const auto& custom = CustomCursors();
		auto it = custom.find(key);
		if (it != custom.end())
		{
			MouseCursor* pCursor = const_cast<MouseCursor*>(&it->second);
			return reinterpret_cast<MouseCursorType&>(pCursor);
		}

		return BuiltinCursor(name) == MouseCursorType::Default ? fallback : BuiltinCursor(name);
	}


}

static void RetargetPendingCaster(SkillStatus* status, const SkillTypeData* data,
	uint8_t kind, const CellStruct& cell, TargetClass target)
{
	if (!status || !data)
	{
		return;
	}
	if (data->Type == SkillType::Production)
	{
		status->RequestPlaceProduction(data->Id, cell);
		return;
	}
	status->RequestCast(data->Id, kind, cell, target, false);
}
static bool IsEligibleCaster(SkillStatus* status, uint64_t skillId)
{
	if (!status || !status->HasSkill(skillId))
	{
		return false;
	}
	const bool canCast = status->CanCast(skillId);
	const bool readyNext = status->GetReadyNextCount(skillId) > 0
		&& status->CanExecuteReadyNext(skillId);
	if (!canCast && !readyNext)
	{
		return false;
	}
	if (canCast && status->IsReadyNextBlocked(skillId))
	{
		return false;
	}
	return !status->HasPendingCast();
}

static TechnoClass* PickNearestCaster(const std::vector<TechnoClass*>& units,
	const CellStruct& cell)
{
	const CoordStruct target = CellClass::Cell2Coord(cell);
	TechnoClass* nearest = nullptr;
	double nearestDistance = 0.0;
	for (TechnoClass* unit : units)
	{
		if (!unit)
		{
			continue;
		}
		const CoordStruct pos = unit->GetCoords();
		const double dx = static_cast<double>(pos.X - target.X);
		const double dy = static_cast<double>(pos.Y - target.Y);
		const double distance = dx * dx + dy * dy;
		if (!nearest || distance < nearestDistance)
		{
			nearest = unit;
			nearestDistance = distance;
		}
	}
	return nearest;
}

static SkillStatus* FindNearestPendingCaster(const std::vector<TechnoClass*>& units,
	const CellStruct& cell)
{
	std::vector<TechnoClass*> pending{};
	for (TechnoClass* unit : units)
	{
		if (!unit)
		{
			continue;
		}
		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (status && status->HasPendingCast())
		{
			pending.push_back(unit);
		}
	}
	TechnoClass* nearest = PickNearestCaster(pending, cell);
	if (!nearest)
	{
		return nullptr;
	}
	TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(nearest);
	return ext ? ext->GetScript<SkillStatus>() : nullptr;
}
static bool RetargetPendingCasters(const SkillTypeData* data,
	const std::vector<TechnoClass*>& pool, uint8_t kind,
	const CellStruct& cell, TargetClass target)
{
	if (!data || pool.empty())
	{
		return false;
	}
	std::vector<SkillStatus*> pending{};
	for (TechnoClass* unit : pool)
	{
		TechnoExt::ExtData* ext = unit ? TechnoExt::ExtMap.Find(unit) : nullptr;
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (status && status->HasPendingCast())
		{
			pending.push_back(status);
		}
	}
	if (pending.empty())
	{
		return false;
	}
	int retargeted = 0;
	if (data->SelectCaster == SkillSelectCaster::All)
	{
		for (SkillStatus* status : pending)
		{
			RetargetPendingCaster(status, data, kind, cell, target);
			++retargeted;
		}
	}
	else
	{
		RetargetPendingCaster(pending.front(), data, kind, cell, target);
		retargeted = 1;
	}
	Debug::Log("[SkillRetarget] skill=%s mode=%d pending=%d retargeted=%d cell=%d,%d\n",
		data->ID.c_str(), static_cast<int>(data->SelectCaster),
		static_cast<int>(pending.size()), retargeted, cell.X, cell.Y);
	return retargeted > 0;
}

static TechnoClass* ChooseCasterFromPool(const SkillTypeData* skill,
	const std::vector<TechnoClass*>& pool, const CellStruct& cell, TechnoClass* exclude)
{
	std::vector<TechnoClass*> candidates{};
	for (TechnoClass* unit : pool)
	{
		if (!unit || (exclude && unit == exclude))
		{
			continue;
		}
		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (!status)
		{
			continue;
		}
		const bool hasSkill = status->HasSkill(skill->Id);
		const bool canCast = status->CanCast(skill->Id);
		const bool readyNext = status->CanExecuteReadyNext(skill->Id);
		const bool pending = status->HasPendingCast();
		const int prodState = static_cast<int>(status->GetProductionState(skill->Id));
		const int readyCount = status->GetProductionReadyCount(skill->Id);
		Debug::Log("[SkillPool] unit=%s skill=%llu has=%d cast=%d ready=%d pending=%d state=%d count=%d\n",
			unit->GetTechnoType() ? unit->GetTechnoType()->ID : "none",
			static_cast<unsigned long long>(skill->Id), hasSkill ? 1 : 0, canCast ? 1 : 0,
			readyNext ? 1 : 0, pending ? 1 : 0, prodState, readyCount);
		if (IsEligibleCaster(status, skill->Id))
		{
			candidates.push_back(unit);
		}
	}
	if (candidates.empty())
	{
		return nullptr;
	}
	if (skill->SelectCaster == SkillSelectCaster::Nearest)
	{
		return PickNearestCaster(candidates, cell);
	}
	return candidates[static_cast<size_t>(std::rand()) % candidates.size()];
}

static void FilterCasterUnits(const SkillTypeData* skill,
	std::vector<TechnoClass*>& units, const CellStruct& cell)
{
	if (!skill || skill->SelectCaster != SkillSelectCaster::Nearest || units.size() < 2)
	{
		return;
	}

	std::vector<TechnoClass*> eligible{};
	for (TechnoClass* unit : units)
	{
		if (!unit)
		{
			continue;
		}
		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (IsEligibleCaster(status, skill->Id))
		{
			eligible.push_back(unit);
		}
	}

	units.clear();
	if (eligible.empty())
	{
		return;
	}
	if (TechnoClass* nearest = PickNearestCaster(eligible, cell))
	{
		units.push_back(nearest);
	}
}
namespace
{
	bool IsCommandButtonVisible(CommandButtonData* button, SkillStatus* ownerStatus, bool hasParentSet)
	{
		if (!button || !ownerStatus)
		{
			return false;
		}

		if (button->Action == CommandAction::CastSkill)
		{
			if (button->SkillId == 0
				|| !ownerStatus->HasSkill(button->SkillId)
				|| !ownerStatus->IsVisible(button->SkillId))
			{
				return false;
			}
		}
		else if (button->Action == CommandAction::OpenSet)
		{
			if (button->CommandSet.empty())
			{
				return false;
			}
		}
		else if (button->Action == CommandAction::Back || button->Action == CommandAction::Cancel)
		{
			if (!hasParentSet)
			{
				return false;
			}
		}
		else if (button->Action == CommandAction::Nothing)
		{
			// display-only button; no skill and no action
		}
		else
		{
			return false;
		}

		const bool requirementsOk = ownerStatus->CheckRequirements(
			button->RequireAE, button->RequireMark, button->RequireMode);
		return requirementsOk || button->OnFail != SkillOnFail::Hide;
	}

		CommandButtonData* PickSlotButton(const std::vector<std::string>& ids, SkillStatus* status, bool hasParentSet)
	{
		if (!status)
		{
			return nullptr;
		}
		CommandButtonData* fallback = nullptr;
		for (const std::string& id : ids)
		{
			CommandButtonData* button = CommandSetRegistry::GetButton(id);
			if (!button || !IsCommandButtonVisible(button, status, hasParentSet))
			{
				continue;
			}
			if (button->Action == CommandAction::CastSkill)
			{
				SkillTypeData* skill = SkillTypeRegistry::Get(button->SkillId);
				if (!skill)
				{
					continue;
				}
				const SkillAvailability availability = status->EvaluateAvailability(skill);
				if (availability == SkillAvailability::Hide)
				{
					continue;
				}
				if (availability == SkillAvailability::Disable)
				{
					if (!fallback)
					{
						fallback = button;
					}
					continue;
				}
			}
			return button;
		}
		return fallback;
	}

}

uint64_t SkillUIManager::EnsurePanelId(SkillPanel& panel)
{
	if (!panel.Id)
	{
		panel.Id = this->NextPanelId++;
	}
	return panel.Id;
}

void SkillUIManager::RegisterPanelSubscriptions(SkillPanel& panel)
{
	if (!panel.Set)
	{
		return;
	}
	const uint64_t panelId = this->EnsurePanelId(panel);
	this->UnregisterPanelSubscriptions(panel);
	for (SkillButton* button : panel.Buttons)
	{
		if (!button || !button->Button || button->Disabled
			|| button->Button->Action != CommandAction::CastSkill
			|| !button->Button->SkillId)
		{
			continue;
		}
		for (TechnoClass* unit : button->Units)
		{
			if (!unit)
			{
				continue;
			}
			auto& refs = this->Subscriptions[unit][button->Button->SkillId];
			const bool exists = std::any_of(refs.begin(), refs.end(),
				[&](const SubscriptionRef& ref) { return ref.PanelId == panelId; });
			if (!exists)
			{
				refs.push_back(SubscriptionRef{ panelId, panel.Type });
			}
		}
	}
}

void SkillUIManager::UnregisterPanelSubscriptions(SkillPanel& panel)
{
	if (!panel.Id)
	{
		return;
	}
	const uint64_t panelId = panel.Id;
	for (auto unitIt = this->Subscriptions.begin(); unitIt != this->Subscriptions.end();)
	{
		for (auto skillIt = unitIt->second.begin(); skillIt != unitIt->second.end();)
		{
			auto& refs = skillIt->second;
			refs.erase(std::remove_if(refs.begin(), refs.end(),
				[&](const SubscriptionRef& ref) { return ref.PanelId == panelId; }),
				refs.end());
			skillIt = refs.empty() ? unitIt->second.erase(skillIt) : std::next(skillIt);
		}
		unitIt = unitIt->second.empty() ? this->Subscriptions.erase(unitIt) : std::next(unitIt);
	}
}

bool SkillUIManager::HasSubscription(TechnoClass* unit)
{
	if (!unit)
	{
		return false;
	}
	auto it = SkillUIManager::Instance.Subscriptions.find(unit);
	if (it == SkillUIManager::Instance.Subscriptions.end())
	{
		return false;
	}
	for (const auto& [skillId, refs] : it->second)
	{
		if (!refs.empty())
		{
			return true;
		}
	}
	return false;
}

bool SkillUIManager::ShouldReport(TechnoClass* unit, uint64_t skillId)
{
	if (!unit || !skillId)
	{
		return false;
	}
	auto unitIt = SkillUIManager::Instance.Subscriptions.find(unit);
	if (unitIt == SkillUIManager::Instance.Subscriptions.end())
	{
		return false;
	}
	auto skillIt = unitIt->second.find(skillId);
	return skillIt != unitIt->second.end() && !skillIt->second.empty();
}

void SkillUIManager::EnqueueReport(TechnoClass* unit, uint64_t skillId, uint8_t kind,
	int oldValue, int newValue, bool structural, const char* source)
{
	if (!unit)
	{
		return;
	}
	if (!structural && !SkillUIManager::ShouldReport(unit, skillId))
	{
		return;
	}
	for (SkillUiPendingReport& report : SkillUIManager::Instance.PendingReports)
	{
		if (report.Unit == unit && report.SkillId == skillId)
		{
			report.Kind = kind;
			report.NewValue = newValue;
			report.Structural = report.Structural || structural;
			report.Source = source;
			return;
		}
	}
	SkillUIManager::Instance.PendingReports.push_back(
		SkillUiPendingReport{ unit, skillId, kind, oldValue, newValue, structural, source });
}

void SkillUIManager::EnqueueLifecycle(TechnoClass* unit, const char* source)
{
	if (!unit || !HasSubscription(unit))
	{
		return;
	}
	Debug::Log("[SkillLifecycle] unit=%p type=%s source=%s\n",
		unit,
		unit->GetTechnoType() ? unit->GetTechnoType()->ID : "none",
		source ? source : "");
	EnqueueReport(unit, 0, static_cast<uint8_t>(SkillUiChangeKind::UnitLifecycle),
		1, 0, true, source);
}

void SkillUIManager::FlushReports()
{
	if (this->PendingReports.empty())
	{
		return;
	}
	std::vector<SkillUiPendingReport> pending = std::move(this->PendingReports);
	this->PendingReports.clear();
	for (const SkillUiPendingReport& report : pending)
	{
		if (!report.Structural && !ShouldReport(report.Unit, report.SkillId))
		{
			continue;
		}
		SkillUiReport::Emit(report.Unit, report.SkillId,
			static_cast<SkillUiChangeKind>(report.Kind),
			report.OldValue, report.NewValue, 0, 0,
			report.Structural, report.Source);
		OnSkillChanged(report.Unit, report.SkillId);
	}
}

static SkillContribution BuildContribution(TechnoClass* unit, SkillStatus* status,
	uint64_t skillId, SkillRuntime* runtime, const SkillTypeData* data)
{
	SkillContribution contribution{};
	contribution.Unit = unit;
	contribution.SkillId = skillId;
	contribution.Visible = status->IsVisible(skillId);
	contribution.CanCast = contribution.Visible && status->CanCast(skillId);
	contribution.Charges = runtime->ChargeCount;
	const int now = static_cast<int>(SkillPerf::Frames);
	contribution.Cooldown = runtime->CooldownExpire > 0
		? std::max(0, runtime->CooldownExpire - now) : 0;
	contribution.ChargeTimer = runtime->ChargeExpire > 0
		? std::max(0, runtime->ChargeExpire - now) : 0;
	contribution.Production = data->Type == SkillType::Production;
	if (contribution.Production)
	{
		contribution.Orders = status->GetProductionOrderCount(skillId);
		contribution.Active = status->IsProductionActive(skillId) ? 1 : 0;
		contribution.Held = status->IsProductionHeld(skillId) ? 1 : 0;
		contribution.NoFunds = status->IsProductionNoFunds(skillId) ? 1 : 0;
		contribution.Ready = status->GetProductionReadyCount(skillId);
		contribution.Progress = status->GetProductionProgress(skillId);
		contribution.ProductionDuration = data->ProductionDuration;
	}
	return contribution;
}

void SkillUIManager::OnSkillChanged(TechnoClass* unit, uint64_t skillId)
{
	if (!unit || !skillId)
	{
		return;
	}
	TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
	SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
	if (!status || !status->HasSkill(skillId))
	{
		return;
	}
	SkillRuntime* runtime = status->GetRuntime(skillId);
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!runtime || !data)
	{
		return;
	}
	SkillContribution contribution = BuildContribution(unit, status, skillId, runtime, data);
	auto existing = std::find_if(SkillUIManager::Instance.Contributions.begin(),
		SkillUIManager::Instance.Contributions.end(),
		[&](const SkillContribution& item)
		{
			return item.Unit == unit && item.SkillId == skillId;
		});
	if (existing != SkillUIManager::Instance.Contributions.end())
	{
		*existing = contribution;
	}
	else
	{
		SkillUIManager::Instance.Contributions.push_back(contribution);
	}

	auto updatePanel = [&](SkillPanel& panel)
	{
		const bool panelHasUnit =
			std::find(panel.Units.begin(), panel.Units.end(), unit) != panel.Units.end();
		if (panelHasUnit)
		{
			panel.Aggregates[skillId] =
				SkillUIManager::Instance.BuildAggregate(panel.Units, skillId);
		}
		for (SkillButton* button : panel.Buttons)
		{
			if (!button || !button->Button || button->Button->SkillId != skillId)
			{
				continue;
			}
			if (std::find(button->Units.begin(), button->Units.end(), unit)
				!= button->Units.end())
			{
				button->RefreshAvailability();
			}
		}
	};
	if (SkillUIManager::Instance.Targeting
		&& SkillUIManager::Instance.TargetingSkill == skillId)
	{
		auto& pool = SkillUIManager::Instance.TargetingPool;
		auto it = std::find(pool.begin(), pool.end(), unit);
		const bool usable = IsEligibleCaster(status, skillId);
		if (usable && it == pool.end())
		{
			pool.push_back(unit);
		}
		else if (!usable && it != pool.end())
		{
			pool.erase(it);
		}
	}
	if (SkillUIManager::Instance.Visible)
	{
		updatePanel(SkillUIManager::Instance.UnitPanel);
		for (SkillPanel& panel : SkillUIManager::Instance.TypedPanels)
		{
			updatePanel(panel);
		}
	}
	for (SkillPanel& panel : SkillUIManager::Instance.GlobalPanels)
	{
		updatePanel(panel);
	}
}

void SkillUIManager::EnsureContributions(const std::vector<TechnoClass*>& units)
{
	bool changed = this->ContributionsDirty || units.size() != this->ContributionUnits.size();
	if (!changed)
	{
		for (size_t i = 0; i < units.size(); ++i)
		{
			if (units[i] != this->ContributionUnits[i])
			{
				changed = true;
				break;
			}
		}
	}
	if (!changed)
	{
		return;
	}
	this->RescanContributions(units);
}

void SkillUIManager::RescanContributions(const std::vector<TechnoClass*>& units)
{
	this->ContributionUnits = units;
	this->ContributionsDirty = false;
	for (TechnoClass* unit : units)
	{
		if (!unit)
		{
			continue;
		}
		this->Contributions.erase(
			std::remove_if(this->Contributions.begin(), this->Contributions.end(),
				[&](const SkillContribution& contribution)
				{
					return contribution.Unit == unit;
				}),
			this->Contributions.end());
		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (!status)
		{
			continue;
		}
		for (const auto& [skillId, data] : SkillTypeRegistry::GetAll())
		{
			SkillRuntime* runtime = status->GetRuntime(skillId);
			if (!runtime)
			{
				continue;
			}
			this->Contributions.push_back(
				BuildContribution(unit, status, skillId, runtime, &data));
		}
	}
}

SkillAggregate SkillUIManager::BuildAggregate(
	const std::vector<TechnoClass*>& units, uint64_t skillId) const
{
	SkillAggregate aggregate{};
	for (const SkillContribution& contribution : this->Contributions)
	{
		if (contribution.SkillId != skillId)
		{
			continue;
		}
		if (std::find(units.begin(), units.end(), contribution.Unit) == units.end())
		{
			continue;
		}
		aggregate.Visible = aggregate.Visible || contribution.Visible;
		aggregate.CanCast = aggregate.CanCast || contribution.CanCast;
		aggregate.TotalCharges += contribution.Charges;
		const int inFlight = (contribution.Active > 0 || contribution.Held > 0
			|| contribution.NoFunds > 0) ? 1 : 0;
		aggregate.TotalOrders += contribution.Orders + inFlight;
		aggregate.TotalActive += contribution.Active;
		aggregate.TotalHeld += contribution.Held;
		aggregate.TotalNoFunds += contribution.NoFunds;
		aggregate.TotalReady += contribution.Ready;
		if (contribution.Cooldown > 0
			&& (aggregate.MinCooldown < 0 || contribution.Cooldown < aggregate.MinCooldown))
		{
			aggregate.MinCooldown = contribution.Cooldown;
		}
		if (contribution.ChargeTimer > 0
			&& (aggregate.MinChargeTimer < 0 || contribution.ChargeTimer < aggregate.MinChargeTimer))
		{
			aggregate.MinChargeTimer = contribution.ChargeTimer;
		}
		if (contribution.Production
			&& (contribution.Orders > 0 || contribution.Active > 0
				|| contribution.Held > 0 || contribution.NoFunds > 0))
		{
			const int duration = std::max(1, contribution.ProductionDuration);
			const int remain = std::clamp(duration - contribution.Progress, 0, duration);
			if (aggregate.ProductionRemain < 0 || remain < aggregate.ProductionRemain)
			{
				aggregate.ProductionRemain = remain;
			}
			aggregate.ProductionDuration = std::max(aggregate.ProductionDuration, duration);
		}
		if (contribution.CanCast)
		{
			aggregate.Casters.push_back(contribution.Unit);
		}
	}
	if (aggregate.TotalHeld > 0)
	{
		aggregate.ProdState = SkillProductionState::OnHoldManual;
	}
	else if (aggregate.TotalActive > 0)
	{
		aggregate.ProdState = SkillProductionState::Producing;
	}
	else if (aggregate.TotalNoFunds > 0)
	{
		aggregate.ProdState = SkillProductionState::OnHoldNoFunds;
	}
	else if (aggregate.TotalReady > 0)
	{
		aggregate.ProdState = SkillProductionState::Ready;
	}
	return aggregate;
}

SkillButton::SkillButton(int slot, int x, int y, int width, int height)
	: GadgetClass(x, y, width, height, static_cast<GadgetFlag>(static_cast<int>(GadgetFlag::LeftPress) | static_cast<int>(GadgetFlag::RightPress)), false)
	, Slot(slot)
{
	InstallSkillGadgetVtable(this, false);
}

void SkillButton::RefreshAvailability()
{
	if (!this->Button || this->Button->Action != CommandAction::CastSkill
		|| !this->Button->SkillId || this->Units.empty())
	{
		this->Availability = SkillAggregate{};
		this->AvailabilityValid = false;
		this->CastDisabled = false;
		return;
	}

	this->Availability = SkillUIManager::Instance.BuildAggregate(
		this->Units, this->Button->SkillId);
	this->AvailabilityValid = true;
	this->CastDisabled = !this->Availability.CanCast;
}

static SHPStruct* GetPanelCloak(CommandSetData* set)
{
	if (set)
	{
		if (!set->CloakLoaded)
		{
			set->CloakLoaded = true;
			set->CloakSHP = FileSystem::LoadSHPFile(set->Cloak.c_str());
		}
		return set->CloakSHP;
	}
	static SHPStruct* fallback = nullptr;
	static bool loaded = false;
	if (!loaded)
	{
		loaded = true;
		fallback = FileSystem::LoadSHPFile("gclock2.shp");
	}
	return fallback;
}

static SHPStruct* GetPanelDarken(CommandSetData* set)
{
	if (set)
	{
		if (!set->DarkenLoaded)
		{
			set->DarkenLoaded = true;
			set->DarkenSHP = FileSystem::LoadSHPFile(set->Darken.c_str());
		}
		return set->DarkenSHP;
	}
	static SHPStruct* fallback = nullptr;
	static bool loaded = false;
	if (!loaded)
	{
		loaded = true;
		fallback = FileSystem::LoadSHPFile("darken.shp");
	}
	return fallback;
}

bool SkillButton::Draw(bool forced)
{
	if (!forced)
	{
		return false;
	}

	if ((!SkillUIManager::Instance.Visible && !this->GlobalPanel)
		|| !this->Button || this->Units.empty())
	{
		return false;
	}

	const bool cast = this->Button->Action == CommandAction::CastSkill;
	const uint64_t skillId = this->Button->SkillId;
	SkillStatus* status = nullptr;
	SkillRuntime* runtime = nullptr;
	SkillTypeData* skill = nullptr;

	if (cast)
	{
		skill = SkillTypeRegistry::Get(skillId);
		for (TechnoClass* unit : this->Units)
		{
			TechnoExt::ExtData* unitExt = unit ? TechnoExt::ExtMap.Find(unit) : nullptr;
			SkillStatus* unitStatus = unitExt ? unitExt->GetScript<SkillStatus>() : nullptr;
			SkillRuntime* unitRuntime = unitStatus ? unitStatus->GetRuntime(skillId) : nullptr;
			if (unitStatus && unitRuntime && unitStatus->HasSkill(skillId))
			{
				status = unitStatus;
				runtime = unitRuntime;
				break;
			}
		}
		if (!runtime || !skill || !status)
		{
			return false;
		}

		if (status->EvaluateAvailability(skill) == SkillAvailability::Hide)
		{
			return false;
		}
	}

	SkillAggregate fallback{};
	const SkillAggregate* aggregate = nullptr;
	if (cast)
	{
		if (this->AvailabilityValid)
		{
			aggregate = &this->Availability;
		}
		else
		{
			fallback = SkillUIManager::Instance.BuildAggregate(this->Units, skillId);
			aggregate = &fallback;
		}
	}
	int totalCharges = aggregate ? aggregate->TotalCharges : 0;
	const bool noCharges = cast && skill && skill->MaxCharges > 0 && totalCharges <= 0;
	const bool isProduction = cast && skill && skill->Type == SkillType::Production;
	SkillProductionState prodState = aggregate
		? aggregate->ProdState : SkillProductionState::Idle;
	const bool productionBuilding = isProduction
		&& (prodState == SkillProductionState::Producing
			|| prodState == SkillProductionState::OnHoldManual
			|| prodState == SkillProductionState::OnHoldNoFunds);
	int totalOrders = aggregate ? aggregate->TotalOrders : 0;
	int totalActive = aggregate ? aggregate->TotalActive : 0;
	int totalHeld = aggregate ? aggregate->TotalHeld : 0;
	int totalNoFunds = aggregate ? aggregate->TotalNoFunds : 0;
	int totalReady = aggregate ? aggregate->TotalReady : 0;
	int productionRemain = aggregate ? aggregate->ProductionRemain : -1;
	int productionDuration = aggregate ? aggregate->ProductionDuration : 0;
	int chargeRemain = aggregate ? aggregate->MinChargeTimer : -1;
	int chargeDuration = skill ? skill->ChargeTime : 0;
	int cooldownRemain = aggregate ? aggregate->MinCooldown : -1;
	int cooldownDuration = skill ? skill->Cooldown : 0;
	int indicatorRemain = std::max(chargeRemain, cooldownRemain);
	int indicatorDuration = chargeRemain >= cooldownRemain ? chargeDuration : cooldownDuration;
	if (productionRemain >= 0)
	{
		indicatorRemain = productionRemain;
		indicatorDuration = productionDuration;
	}
	DSurface* surface = DSurface::Composite;
	if (!surface)
	{
		return false;
	}
	RectangleStruct rect{ this->X, this->Y, this->Width, this->Height };
	surface->FillRect(&rect, Drawing::RGB_To_Int(32, 32, 32));
	if (!this->Button->Icon.empty())
	{
		if (!this->Button->IconSHPLoaded)
		{
			this->Button->IconSHPLoaded = true;
			this->Button->IconSHP = FileSystem::LoadSHPFile(this->Button->Icon.c_str());
		}
		if (this->Button->IconSHP)
		{
			Point2D location{ this->X, this->Y };
			RectangleStruct bounds = surface->GetRect();
			surface->DrawSHP(FileSystem::CAMEO_PAL, this->Button->IconSHP,
				this->Button->IconFrame, &location, &bounds,
				BlitterFlags::bf_400, 0, 0, ZGradient::Ground, 1000,
				0, nullptr, 0, 0, 0);
		}
	}
	else if (!this->Button->IconPCX.empty())
	{
		if (!this->Button->IconLoaded)
		{
			this->Button->IconLoaded = true;
			PCX::Instance->LoadFile(this->Button->IconPCX.c_str());
			this->Button->IconSurface = PCX::Instance->GetSurface(this->Button->IconPCX.c_str());
		}
		if (this->Button->IconSurface)
		{
			RectangleStruct iconRect{ this->X, this->Y, this->Width, this->Height };
			PCX::Instance->BlitToSurface(&iconRect, surface, this->Button->IconSurface);
		}
	}
	const bool castBlocked = cast && this->CastDisabled;
	if (noCharges || castBlocked)
	{
		CommandSetData* panelSet = this->Panel ? this->Panel->Set : nullptr;
		SHPStruct* darken = GetPanelDarken(panelSet);
		if (darken)
		{
			Point2D location{ this->X, this->Y };
			RectangleStruct bounds{ 0, 0,
				this->X + this->Width, this->Y + this->Height };
			surface->DrawSHP(FileSystem::SIDEBAR_PAL, darken, 0, &location, &bounds,
				BlitterFlags::bf_400 | BlitterFlags::Darken, 0, 0,
				ZGradient::Ground, 1000, 0, nullptr, 0, 0, 0);
		}
	}
	if (productionBuilding)
	{
		int liveRemain = -1;
		int liveDuration = productionDuration;
		for (TechnoClass* unit : this->Units)
		{
			TechnoExt::ExtData* unitExt = unit ? TechnoExt::ExtMap.Find(unit) : nullptr;
			SkillStatus* unitStatus = unitExt ? unitExt->GetScript<SkillStatus>() : nullptr;
			if (!unitStatus || !unitStatus->HasSkill(skillId))
			{
				continue;
			}
			if (!unitStatus->IsProductionActive(skillId)
				&& !unitStatus->IsProductionHeld(skillId)
				&& !unitStatus->IsProductionNoFunds(skillId)
				&& !unitStatus->HasProductionOrder(skillId))
			{
				continue;
			}
			const int duration = std::max(1, skill->ProductionDuration);
			const int progress = std::clamp(unitStatus->GetProductionProgress(skillId), 0, duration);
			const int remain = std::clamp(duration - progress, 0, duration);
			if (liveRemain < 0 || remain < liveRemain)
			{
				liveRemain = remain;
				liveDuration = duration;
			}
		}
		if (liveRemain >= 0)
		{
			productionRemain = liveRemain;
			productionDuration = liveDuration;
		}
	}

	int clockRemain = productionBuilding ? productionRemain : -1;
	int clockDuration = productionDuration;
	if (!productionBuilding && cast && skill)
	{
		int maxCharge = -1;
		int maxCooldown = -1;
		for (TechnoClass* unit : this->Units)
		{
			TechnoExt::ExtData* unitExt = unit ? TechnoExt::ExtMap.Find(unit) : nullptr;
			SkillStatus* unitStatus = unitExt ? unitExt->GetScript<SkillStatus>() : nullptr;
			SkillRuntime* unitRuntime = unitStatus ? unitStatus->GetRuntime(skillId) : nullptr;
			if (!unitRuntime)
			{
				continue;
			}
			if (skill->MaxCharges > 0 && skill->ChargeTime > 0
				&& unitRuntime->ChargeCount < skill->MaxCharges)
			{
				maxCharge = std::max(maxCharge, std::max(0,
					unitRuntime->ChargeExpire - static_cast<int>(SkillPerf::Frames)));
			}
			if (unitRuntime->Cooldown > 0)
			{
				maxCooldown = std::max(maxCooldown, std::max(0,
					unitRuntime->CooldownExpire - static_cast<int>(SkillPerf::Frames)));
			}
		}
		if (maxCharge > 0 && maxCooldown > 0)
		{
			if (maxCharge <= maxCooldown)
			{
				clockRemain = maxCharge;
				clockDuration = skill->ChargeTime;
			}
			else
			{
				clockRemain = maxCooldown;
				clockDuration = skill->Cooldown;
			}
		}
		else if (maxCharge > 0)
		{
			clockRemain = maxCharge;
			clockDuration = skill->ChargeTime;
		}
		else if (maxCooldown > 0)
		{
			clockRemain = maxCooldown;
			clockDuration = skill->Cooldown;
		}
	}

	if (clockRemain > 0 || (productionBuilding && productionRemain >= 0))
	{
		CommandSetData* panelSet = this->Panel ? this->Panel->Set : nullptr;
		SHPStruct* clockSHP = GetPanelCloak(panelSet);
		if (clockSHP && clockSHP->Frames > 1)
		{
			static bool clockLogged = false;
			if (!clockLogged)
			{
				clockLogged = true;
				Debug::Log("[GClock] shp=%dx%d button=%dx%d x=%d y=%d\n",
					static_cast<int>(clockSHP->Width),
					static_cast<int>(clockSHP->Height),
					this->Width, this->Height, this->X, this->Y);
			}
			const int duration = std::max(1, clockDuration);
			const int remain = std::clamp(clockRemain < 0 ? 0 : clockRemain, 0, duration);
			const float progress = 1.0f - static_cast<float>(remain) / static_cast<float>(duration);
			const int lastFrame = std::max(1, static_cast<int>(clockSHP->Frames) - 1);
			const int frame = std::clamp(
				1 + static_cast<int>(progress * static_cast<float>(lastFrame - 1)),
				1, lastFrame);
			Point2D location{ this->X, this->Y };
			RectangleStruct bounds{ 0, 0,
				this->X + this->Width, this->Y + this->Height };
			surface->DrawSHP(FileSystem::SIDEBAR_PAL, clockSHP, frame,
				&location, &bounds, BlitterFlags::bf_400 | BlitterFlags::TransLucent50,
				0, 0, ZGradient::Ground, 1000, 0, nullptr, 0, 0, 0);
		}
	}

	if (isProduction)
	{
		const wchar_t* label = nullptr;
		COLORREF color = Drawing::RGB_To_Int(220, 220, 220);
		switch (prodState)
		{
		case SkillProductionState::OnHoldManual:
			label = L"HOLD";
			color = Drawing::RGB_To_Int(255, 220, 80);
			break;
		case SkillProductionState::OnHoldNoFunds:
			label = L"NO FUNDS";
			color = Drawing::RGB_To_Int(255, 80, 80);
			break;
		default:
			break;
		}
		if (label)
		{
			RectangleStruct fullBounds = surface->GetRect();
			Point2D labelPos{ this->X + 2, this->Y + this->Height - 14 };
			surface->DrawText(label, &fullBounds, &labelPos, color, 0,
				TextPrintType::Point8 | TextPrintType::FullShadow);
		}
	}
	surface->DrawRect(&rect, (noCharges || castBlocked)
		? Drawing::RGB_To_Int(90, 90, 90)
		: (this->IsHovering
			? Drawing::RGB_To_Int(240, 220, 120)
			: Drawing::RGB_To_Int(180, 180, 180)));

	RectangleStruct bounds = surface->GetRect();

	if (cast && runtime->Cooldown > 0)
	{
		std::wstring cooldown = std::to_wstring(runtime->Cooldown);
		Point2D cooldownPos{ this->X + 2, this->Y + this->Height - 14 };
		surface->DrawText(cooldown.c_str(), &bounds, &cooldownPos,
			Drawing::RGB_To_Int(255, 220, 120), 0,
			TextPrintType::Point8 | TextPrintType::FullShadow);
	}

	if (cast && skill->MaxCharges > 0)
	{
		std::wstring charges = L"x" + std::to_wstring(totalCharges);
		const int boxWidth = 6 * static_cast<int>(charges.size()) + 4;
		RectangleStruct bg{ this->X + this->Width - boxWidth - 2, this->Y + this->Height - 14, boxWidth, 12 };
		surface->FillRect(&bg, Drawing::RGB_To_Int(0, 0, 0));
		Point2D chargesPos{ bg.X + 2, bg.Y + 1 };
		RectangleStruct fullBounds = surface->GetRect();
		const COLORREF chargeColor = noCharges
			? Drawing::RGB_To_Int(45, 45, 45)
			: Drawing::RGB_To_Int(80, 255, 80);
		surface->DrawText(charges.c_str(), &fullBounds, &chargesPos, chargeColor, 0,
			TextPrintType::Point8 | TextPrintType::FullShadow);
	}

	if (isProduction)
	{
		const int total = totalOrders;
		RectangleStruct fullBounds = surface->GetRect();
		if (total > 1 || (total == 1 && !productionBuilding))
		{
			std::wstring count = std::to_wstring(total);
			Point2D countPos{ this->X + this->Width - 14, this->Y + 2 };
			surface->DrawText(count.c_str(), &fullBounds, &countPos,
				Drawing::RGB_To_Int(255, 255, 0), 0,
				TextPrintType::Point8 | TextPrintType::FullShadow);
		}
		if (totalReady > 0)
		{
			std::wstring ready = std::to_wstring(totalReady);
			const int boxWidth = 6 * static_cast<int>(ready.size()) + 4;
			RectangleStruct bg{ this->X + 2, this->Y + 5, boxWidth, 12 };
			surface->FillRect(&bg, Drawing::RGB_To_Int(0, 0, 0));
			Point2D readyPos{ bg.X + 2, this->Y + 2 };
			surface->DrawText(ready.c_str(), &fullBounds, &readyPos,
				Drawing::RGB_To_Int(80, 255, 80), 0,
				TextPrintType::Point8 | TextPrintType::FullShadow);
		}
	}
	bool autoCastOn = cast && skill && skill->AutoCast && runtime->AutoCastEnabled;
	if (cast && skill && skill->AutoCast && !autoCastOn)
	{
		for (TechnoClass* unit : this->Units)
		{
			TechnoExt::ExtData* unitExt = unit ? TechnoExt::ExtMap.Find(unit) : nullptr;
			SkillStatus* unitStatus = unitExt ? unitExt->GetScript<SkillStatus>() : nullptr;
			if (unitStatus && unitStatus->IsAutoCastEnabled(skillId))
			{
				autoCastOn = true;
				break;
			}
		}
	}
	if (autoCastOn)
	{
		RectangleStruct dot{ this->X + 4, this->Y + this->Height - 8, 4, 4 };
		surface->FillRect(&dot, Drawing::RGB_To_Int(80, 255, 80));
	}

	return true;
}
const wchar_t* SkillButton::GetTooltipText()
{
	if (!this->Button)
	{
		return L"";
	}

	if (!this->Button->UIName.empty())
	{
		if (!this->Button->UITextLoaded)
		{
			this->Button->UITextLoaded = true;
			const wchar_t* csf = StringTable::LoadString(this->Button->UIName.c_str());
			if (csf && *csf && std::wcsncmp(csf, L"MISSING:", 8) != 0)
			{
				this->Button->UIText = csf;
			}
		}
		if (this->Button->UIText)
		{
			return this->Button->UIText;
		}
	}

	if (this->Button->TooltipText.empty())
	{
		std::string label = this->Button->Text;
		if (label.empty())
		{
			if (this->Button->Action == CommandAction::CastSkill && this->Button->SkillId != 0)
			{
				SkillTypeData* skill = SkillTypeRegistry::Get(this->Button->SkillId);
				if (skill)
				{
					label = skill->Name.empty() ? skill->ID : skill->Name;
				}
			}
			if (label.empty())
			{
				label = this->Button->ID;
			}
		}
		this->Button->TooltipText = String2WString(label);
	}

	return this->Button->TooltipText.c_str();
}

void SkillButton::OnMouseEnter()
{
	this->IsHovering = true;
	SkillUIManager::Instance.CurrentButton = this;
	if (CCToolTip* toolTip = CCToolTip::Instance)
	{
		toolTip->SaveTimerDelay();
		toolTip->SetTimerDelay(0);
	}
	if (MouseClass* mouse = MouseClass::Instance)
	{
		mouse->UpdateCursor(MouseCursorType::Default, false);
	}
}

void SkillButton::OnMouseLeave()
{
	this->IsHovering = false;
	if (SkillUIManager::Instance.CurrentButton == this)
	{
		SkillUIManager::Instance.CurrentButton = nullptr;
	}
	if (CCToolTip* toolTip = CCToolTip::Instance)
	{
		toolTip->RestoreTimeDelay();
	}
	if (MouseClass* mouse = MouseClass::Instance)
	{
		mouse->UpdateCursor(MouseCursorType::Default, false);
	}
}

bool SkillButton::Action(GadgetFlag flags, DWORD* pKey, KeyModifier modifier)
{
	Debug::Log("[SkillInput] Action button=%s skill=%llu castDisabled=%d flags=%d\n",
		this->Button ? this->Button->ID.c_str() : "none",
		this->Button ? static_cast<unsigned long long>(this->Button->SkillId) : 0ULL,
		this->CastDisabled ? 1 : 0, static_cast<int>(flags));
	if (static_cast<int>(flags) & static_cast<int>(GadgetFlag::LeftPress))
	{
		SkillUIManager::Instance.OnButtonClick(this);
	}
	else if (static_cast<int>(flags) & static_cast<int>(GadgetFlag::RightPress))
	{
		SkillUIManager::Instance.OnButtonRightClick(this);
	}
	return CallEngineGadgetAction(this, flags, pKey, modifier);
}

SkillBar::SkillBar(int x, int y, int width, int height)
	: GadgetClass(x, y, width, height, static_cast<GadgetFlag>(0), false)
{
	InstallSkillGadgetVtable(this, true);
}

namespace
{
	ConvertClass* GetPanelPalette(const std::string& name)
	{
		if (name.empty())
		{
			return FileSystem::PALETTE_PAL;
		}
		static std::map<std::string, ConvertClass*> cache{};
		auto it = cache.find(name);
		if (it != cache.end())
		{
			return it->second;
		}
		BytePalette* raw = FileSystem::AllocatePalette(name.c_str());
		ConvertClass* convert = nullptr;
		if (raw)
		{
			convert = GameCreate<ConvertClass>(*raw, *raw, DSurface::Primary, 1, false);
			GameDelete(raw);
		}
		if (!convert)
		{
			Debug::Log("[CommandSet] palette [%s] not found, using default\n", name.c_str());
			convert = FileSystem::PALETTE_PAL;
		}
		cache[name] = convert;
		return convert;
	}
}

bool SkillBar::Draw(bool forced)
{
	if (this->Disabled || (!SkillUIManager::Instance.Visible && !this->GlobalPanel))
	{
		return false;
	}

	if (SkillPerf::Frames % 60 == 0)
	{
		int buttons = 0;
		int units = 0;
		if (this->Panel)
		{
			for (SkillButton* button : this->Panel->Buttons)
			{
				if (button && button->Button)
				{
					++buttons;
					units += static_cast<int>(button->Units.size());
				}
			}
		}
		Debug::Log("[PanelDraw] type=%s set=%s global=%d extra=%d buttons=%d units=%d x=%d y=%d w=%d h=%d\n",
			this->Panel ? this->Panel->Type.c_str() : "none",
			this->Panel && this->Panel->Set ? this->Panel->Set->ID.c_str() : "none",
			this->GlobalPanel ? 1 : 0, this->ExtraPanel ? 1 : 0,
			buttons, units, this->X, this->Y, this->Width, this->Height);
	}

	const auto drawStart = std::chrono::steady_clock::now();
	DSurface* surface = DSurface::Composite;
	RectangleStruct rect{ this->X, this->Y, this->Width, this->Height };
	CommandSetData* set = this->Panel ? this->Panel->Set : nullptr;
	bool drewBackground = false;
	if (set && !set->Background.empty())
	{
		if (!set->BackgroundLoaded)
		{
			set->BackgroundLoaded = true;
			set->BackgroundSHP = FileSystem::LoadSHPFile(set->Background.c_str());
			if (!set->BackgroundSHP)
			{
				Debug::Log("[CommandSet] background [%s] not found\n", set->Background.c_str());
			}
		}
		if (set->BackgroundSHP)
		{
			Point2D location{ this->X, this->Y };
			RectangleStruct bounds = surface->GetRect();
			surface->DrawSHP(GetPanelPalette(set->Palette), set->BackgroundSHP, 0,
				&location, &bounds, BlitterFlags::bf_400, 0, 0,
				ZGradient::Ground, 1000, 0, nullptr, 0, 0, 0);
			drewBackground = true;
		}
	}
	if (!drewBackground)
	{
		surface->FillRect(&rect, Drawing::RGB_To_Int(18, 18, 18));
		surface->DrawRect(&rect, Drawing::RGB_To_Int(80, 80, 80));
	}

	const std::vector<SkillButton*>* buttonList = this->Panel
		? &this->Panel->Buttons
		: (this->GlobalPanel ? nullptr : (this->ExtraPanel
			? &SkillUIManager::Instance.ExtraPanel.Buttons : &SkillUIManager::Instance.UnitPanel.Buttons));
	if (!buttonList)
	{
		return false;
	}
	const std::vector<SkillButton*>& buttons = *buttonList;
	for (SkillButton* button : buttons)
	{
		if (button)
		{
			button->Draw(true);
		}
	}

	SkillPerf::DrawUs += static_cast<uint64_t>(
		std::chrono::duration_cast<std::chrono::microseconds>(
			std::chrono::steady_clock::now() - drawStart).count());
	return true;
}

bool SkillBar::Clicked(DWORD* pKey, GadgetFlag flags, int x, int y, KeyModifier modifier)
{
	return false;
}

void SkillBar::OnMouseEnter()
{
	this->IsHovering = true;
}

void SkillBar::OnMouseLeave()
{
	this->IsHovering = false;
}

void SkillUIManager::InitClear()
{
	this->CurrentButton = nullptr;

	for (SkillButton* button : this->UnitPanel.Buttons)
	{
		if (button)
		{
			GScreenRemoveButton(GScreenClass::Instance.get(), button);
			GameDelete(button);
		}
	}
	this->UnitPanel.Buttons.clear();

	if (this->UnitPanel.Bar)
	{
		GScreenRemoveButton(GScreenClass::Instance.get(), this->UnitPanel.Bar);
		GameDelete(this->UnitPanel.Bar);
		this->UnitPanel.Bar = nullptr;
	}

	for (SkillButton* button : this->ExtraPanel.Buttons)
	{
		if (button)
		{
			GScreenRemoveButton(GScreenClass::Instance.get(), button);
			GameDelete(button);
		}
	}
	this->ExtraPanel.Buttons.clear();
	if (this->ExtraPanel.Bar)
	{
		GScreenRemoveButton(GScreenClass::Instance.get(), this->ExtraPanel.Bar);
		GameDelete(this->ExtraPanel.Bar);
		this->ExtraPanel.Bar = nullptr;
	}

	for (SkillPanel& panel : this->GlobalPanels)
	{
		for (SkillButton* button : panel.Buttons)
		{
			if (button)
			{
				GScreenRemoveButton(GScreenClass::Instance.get(), button);
				GameDelete(button);
			}
		}
		panel.Buttons.clear();
		if (panel.Bar)
		{
			GScreenRemoveButton(GScreenClass::Instance.get(), panel.Bar);
			GameDelete(panel.Bar);
			panel.Bar = nullptr;
		}
	}
	for (SkillPanel& panel : this->TypedPanels)
	{
		for (SkillButton* button : panel.Buttons)
		{
			if (button)
			{
				GScreenRemoveButton(GScreenClass::Instance.get(), button);
				GameDelete(button);
			}
		}
		panel.Buttons.clear();
		if (panel.Bar)
		{
			GScreenRemoveButton(GScreenClass::Instance.get(), panel.Bar);
			GameDelete(panel.Bar);
			panel.Bar = nullptr;
		}
	}
	this->TypedPanels.clear();
	this->Contributions.clear();
	this->ContributionUnits.clear();
	this->ContributionsDirty = true;

	this->Visible = false;
	this->Subject = nullptr;
	this->ActiveOverrides.clear();
	this->GlobalSetsRegistered = false;
	this->GlobalDirty = true;
	this->GlobalUnitCount = -1;
}

void SkillUIManager::EnsureDynamicPanel(SkillPanel& panel)
{
	if (panel.Bar)
	{
		return;
	}
	panel.Bar = GameCreate<SkillBar>(0, 0, 10, 10);
	if (panel.Bar)
	{
		panel.Bar->Panel = &panel;
		panel.Bar->GlobalPanel = false;
		panel.Bar->Disabled = true;
		GScreenAddButton(GScreenClass::Instance.get(), panel.Bar);
	}
	for (int i = 0; i < this->MaxSlots; ++i)
	{
		SkillButton* button = GameCreate<SkillButton>(
			i, 0, 0, this->ButtonWidth, this->ButtonHeight);
		if (!button)
		{
			break;
		}
		button->Button = nullptr;
		button->Disabled = true;
		GScreenAddButton(GScreenClass::Instance.get(), button);
		panel.Buttons.push_back(button);
	}
}

void SkillUIManager::InitIO()
{
	if (this->UnitPanel.Bar || !this->UnitPanel.Buttons.empty())
	{
		this->InitClear();
	}
	this->TypedPanels.clear();
	this->TypedPanels.reserve(16);

	INIBufferReader* reader = INI::GetSection(INI::Rules, "SkillUI");
	if (reader)
	{
		this->ButtonWidth = reader->Get("UI.ButtonWidth", this->ButtonWidth);
		this->ButtonHeight = reader->Get("UI.ButtonHeight", this->ButtonHeight);
		this->Spacing = reader->Get("UI.Spacing", this->Spacing);
		this->GroupSwitchKey = reader->Get("UI.GroupSwitchKey", this->GroupSwitchKey);
	}

	this->ButtonWidth = ClampInt(this->ButtonWidth, 16, 128);
	this->ButtonHeight = ClampInt(this->ButtonHeight, 16, 128);
	this->Spacing = ClampInt(this->Spacing, 0, 32);
	this->GroupSwitchKey = ClampInt(this->GroupSwitchKey, 1, 255);

	this->UnitPanel.Bar = GameCreate<SkillBar>(0, 0, 10, 10);
	if (this->UnitPanel.Bar)
	{
		this->UnitPanel.Bar->Zap();
		this->UnitPanel.Bar->Panel = &this->UnitPanel;
		this->UnitPanel.Bar->Disabled = true;
		GScreenAddButton(GScreenClass::Instance.get(), this->UnitPanel.Bar);
	}

	for (int i = 0; i < this->MaxSlots; ++i)
	{
		SkillButton* button = GameCreate<SkillButton>(i, 0, 0, this->ButtonWidth, this->ButtonHeight);
		if (!button)
		{
			continue;
		}
		button->Zap();
		button->Button = nullptr;
		button->Disabled = true;
		GScreenAddButton(GScreenClass::Instance.get(), button);
		this->UnitPanel.Buttons.push_back(button);
	}

	this->ExtraPanel.Bar = GameCreate<SkillBar>(0, 0, 10, 10);
	if (this->ExtraPanel.Bar)
	{
		this->ExtraPanel.Bar->Zap();
		this->ExtraPanel.Bar->ExtraPanel = true;
		this->ExtraPanel.Bar->Panel = &this->ExtraPanel;
		this->ExtraPanel.Bar->Disabled = true;
		GScreenAddButton(GScreenClass::Instance.get(), this->ExtraPanel.Bar);
	}
	for (int i = 0; i < this->MaxSlots; ++i)
	{
		SkillButton* button = GameCreate<SkillButton>(i, 0, 0, this->ButtonWidth, this->ButtonHeight);
		if (!button)
		{
			continue;
		}
		button->Zap();
		button->Button = nullptr;
		button->Disabled = true;
		GScreenAddButton(GScreenClass::Instance.get(), button);
		this->ExtraPanel.Buttons.push_back(button);
	}

	this->GlobalPanels.clear();
	this->GlobalPanels.resize(8);
	for (SkillPanel& panel : this->GlobalPanels)
	{
		panel.Bar = GameCreate<SkillBar>(0, 0, 10, 10);
		if (panel.Bar)
		{
			panel.Bar->Zap();
			panel.Bar->GlobalPanel = true;
			panel.Bar->Panel = &panel;
			panel.Bar->Disabled = true;
			GScreenAddButton(GScreenClass::Instance.get(), panel.Bar);
		}
		for (int i = 0; i < this->MaxSlots; ++i)
		{
			SkillButton* button = GameCreate<SkillButton>(i, 0, 0, this->ButtonWidth, this->ButtonHeight);
			if (!button)
			{
				continue;
			}
			button->Zap();
			button->GlobalPanel = true;
			button->Button = nullptr;
			button->Disabled = true;
			GScreenAddButton(GScreenClass::Instance.get(), button);
			panel.Buttons.push_back(button);
		}
	}

}

void SkillUIManager::PruneDeadUnits()
{
	auto alive = [](TechnoClass* unit)
	{
		return unit && unit->IsAlive && !unit->InLimbo;
	};
	auto prunePanel = [&](SkillPanel& panel)
	{
		panel.Units.erase(
			std::remove_if(panel.Units.begin(), panel.Units.end(),
				[&](TechnoClass* unit) { return !alive(unit); }),
			panel.Units.end());
		for (SkillButton* button : panel.Buttons)
		{
			if (!button)
			{
				continue;
			}
			button->Units.erase(
				std::remove_if(button->Units.begin(), button->Units.end(),
					[&](TechnoClass* unit) { return !alive(unit); }),
				button->Units.end());
			button->RefreshAvailability();
		}
		if (panel.Set && panel.Units.empty())
		{
			this->ClearPanel(panel);
		}
	};
	prunePanel(this->UnitPanel);
	prunePanel(this->ExtraPanel);
	for (SkillPanel& panel : this->TypedPanels)
	{
		prunePanel(panel);
	}
	for (SkillPanel& panel : this->GlobalPanels)
	{
		prunePanel(panel);
	}
	this->Contributions.erase(
		std::remove_if(this->Contributions.begin(), this->Contributions.end(),
			[&](const SkillContribution& contribution) { return !alive(contribution.Unit); }),
		this->Contributions.end());
	this->ContributionUnits.erase(
		std::remove_if(this->ContributionUnits.begin(), this->ContributionUnits.end(),
			[&](TechnoClass* unit) { return !alive(unit); }),
		this->ContributionUnits.end());
	for (auto it = this->Subscriptions.begin(); it != this->Subscriptions.end();)
	{
		it = alive(it->first) ? std::next(it) : this->Subscriptions.erase(it);
	}
}

void SkillUIManager::RemoveUnit(TechnoClass* unit)
{
	if (!unit)
	{
		return;
	}
	Debug::Log("[SkillRemove] begin unit=%p\n", unit);
	auto removeUnit = [&](std::vector<TechnoClass*>& units)
	{
		units.erase(std::remove(units.begin(), units.end(), unit), units.end());
	};
	auto removeFromPanel = [&](SkillPanel& panel)
	{
		removeUnit(panel.Units);
		for (SkillButton* button : panel.Buttons)
		{
			if (button)
			{
				removeUnit(button->Units);
				button->RefreshAvailability();
			}
		}
		if (panel.Set && panel.Units.empty())
		{
			this->ClearPanel(panel);
		}
	};
	removeFromPanel(this->UnitPanel);
	removeFromPanel(this->ExtraPanel);
	for (SkillPanel& panel : this->TypedPanels)
	{
		removeFromPanel(panel);
	}
	for (SkillPanel& panel : this->GlobalPanels)
	{
		removeFromPanel(panel);
	}
	Debug::Log("[SkillRemove] panels done unit=%p\n", unit);
	this->Contributions.erase(
		std::remove_if(this->Contributions.begin(), this->Contributions.end(),
			[&](const SkillContribution& contribution) { return contribution.Unit == unit; }),
		this->Contributions.end());
	removeUnit(this->ContributionUnits);
	this->Subscriptions.erase(unit);
	removeUnit(this->SelectedUnits);
	removeUnit(this->ActiveUnits);
	removeUnit(this->TargetingPool);
	if (this->Subject == unit)
	{
		this->Subject = nullptr;
	}
	Debug::Log("[SkillRemove] done unit=%p\n", unit);
}

void SkillUIManager::Hide()
{
	this->Visible = false;
	this->Subscriptions.clear();
	this->PendingReports.clear();
	this->Subject = nullptr;
	this->ActiveGroupType = nullptr;
	this->ActiveUnits.clear();
	this->ActiveOverrides.clear();
	if (this->UnitPanel.Bar)
	{
		this->UnitPanel.Bar->Disabled = true;
	}
	if (this->ExtraPanel.Bar)
	{
		this->ExtraPanel.Bar->Disabled = true;
	}
	for (SkillButton* button : this->ExtraPanel.Buttons)
	{
		if (button)
		{
			button->Button = nullptr;
			button->Subject = nullptr;
			button->Units.clear();
			button->Disabled = true;
		}
	}
	for (SkillButton* button : this->UnitPanel.Buttons)
	{
		if (button)
		{
			button->Button = nullptr;
			button->Subject = nullptr;
			button->Disabled = true;
		}
	}
	for (SkillPanel& panel : this->TypedPanels)
	{
		if (panel.Bar)
		{
			panel.Bar->Disabled = true;
		}
		for (SkillButton* button : panel.Buttons)
		{
			if (button)
			{
				button->Button = nullptr;
				button->Subject = nullptr;
				button->Disabled = true;
			}
		}
	}
}

void SkillUIManager::ProcessHotkeys()
{
	static std::map<int, bool> wasDown{};
	auto scan = [&](const SkillPanel& panel, bool needVisible)
	{
		if (needVisible && !this->Visible)
		{
			return;
		}
		for (SkillButton* button : panel.Buttons)
		{
			if (!button || !button->Button || button->Disabled
				|| button->Button->HotkeyVK == 0)
			{
				continue;
			}
			const int vk = button->Button->HotkeyVK;
			const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
			const bool previous = wasDown[vk];
			wasDown[vk] = down;
			if (down && !previous)
			{
				this->OnButtonClick(button);
			}
		}
	};
	scan(this->UnitPanel, true);
	scan(this->ExtraPanel, true);
	for (const SkillPanel& panel : this->TypedPanels)
	{
		scan(panel, false);
	}
	for (const SkillPanel& panel : this->GlobalPanels)
	{
		scan(panel, false);
	}
}

void SkillUIManager::ValidateActiveSkill()
{
	// Targeting is ended by explicit cancel/target completion, not by a
	// temporary lack of an immediately-castable caster.
}
void SkillUIManager::RefreshHoverButton()
{
	WWMouseClass* mouse = WWMouseClass::Instance;
	if (!mouse)
	{
		this->CurrentButton = nullptr;
		return;
	}
	Point2D point{};
	if (!mouse->GetCoords(&point))
	{
		this->CurrentButton = nullptr;
		return;
	}

	auto over = [&](SkillButton* button) -> bool
	{
		return button && button->Button && !button->Disabled
			&& point.X >= button->X && point.X < button->X + button->Width
			&& point.Y >= button->Y && point.Y < button->Y + button->Height;
	};
	if (over(this->CurrentButton))
	{
		return;
	}
	this->CurrentButton = nullptr;

	auto scan = [&](const std::vector<SkillButton*>& buttons)
	{
		if (this->CurrentButton)
		{
			return;
		}
		for (SkillButton* button : buttons)
		{
			if (over(button))
			{
				this->CurrentButton = button;
				return;
			}
		}
	};
	scan(this->UnitPanel.Buttons);
	scan(this->ExtraPanel.Buttons);
	for (const SkillPanel& panel : this->TypedPanels)
	{
		scan(panel.Buttons);
	}
	for (const SkillPanel& panel : this->GlobalPanels)
	{
		scan(panel.Buttons);
	}

	auto syncHover = [&](const std::vector<SkillButton*>& buttons)
	{
		for (SkillButton* button : buttons)
		{
			if (button)
			{
				button->IsHovering = button == this->CurrentButton;
			}
		}
	};
	syncHover(this->UnitPanel.Buttons);
	syncHover(this->ExtraPanel.Buttons);
	for (const SkillPanel& panel : this->TypedPanels)
	{
		syncHover(panel.Buttons);
	}
	for (const SkillPanel& panel : this->GlobalPanels)
	{
		syncHover(panel.Buttons);
	}
}

void SkillUIManager::InvalidateGlobalPanel()
{
	SkillUIManager::Instance.GlobalDirty = true;
	for (SkillPanel& panel : SkillUIManager::Instance.GlobalPanels)
	{
		}
}

void SkillUIManager::InvalidateAllPanels()
{
	SkillUIManager::Instance.UnitDirty = true;
	SkillUIManager::Instance.ExtraDirty = true;
	SkillUIManager::Instance.GlobalDirty = true;
	SkillUIManager::Instance.ContributionsDirty = true;
	for (SkillPanel& panel : SkillUIManager::Instance.GlobalPanels)
	{
		}
}

void SkillUIManager::ClearPanel(SkillPanel& panel)
{
	this->UnregisterPanelSubscriptions(panel);
	panel.CastCache.clear();
	panel.Aggregates.clear();
	for (SkillButton* button : panel.Buttons)
	{
		if (button)
		{
			button->Button = nullptr;
			button->Subject = nullptr;
			button->Units.clear();
			button->Disabled = true;
			button->AvailabilityValid = false;
			button->Availability = SkillAggregate{};
		}
	}
	if (panel.Bar)
	{
		panel.Bar->Disabled = true;
	}
	panel.Set = nullptr;
	panel.Subject = nullptr;
	panel.Units.clear();
}

bool SkillUIManager::BuildPanel(SkillPanel& panel, CommandSetData* set, SkillStatus* status,
	TechnoClass* subject, const std::vector<TechnoClass*>& units)
{
	std::vector<PanelSlotEntry> entries{};
	if (!set || units.empty())
	{
		return false;
	}
	int slot = 0;
	std::vector<SkillStatus*> ownerStatuses{};
	for (TechnoClass* unit : units)
	{
		TechnoExt::ExtData* ext = unit ? TechnoExt::ExtMap.Find(unit) : nullptr;
		SkillStatus* unitStatus = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (unitStatus
			&& std::find(ownerStatuses.begin(), ownerStatuses.end(), unitStatus) == ownerStatuses.end())
		{
			ownerStatuses.push_back(unitStatus);
		}
	}
	auto add = [&](CommandButtonData* button)
	{
		if (button && slot < this->MaxSlots)
		{
			entries.push_back(PanelSlotEntry{ button, slot++, nullptr });
		}
	};
	if (!set->SlotButtons.empty())
	{
		for (const auto& [slotNumber, ids] : set->SlotButtons)
		{
			for (SkillStatus* ownerStatus : ownerStatuses)
			{
				CommandButtonData* button = PickSlotButton(ids, ownerStatus, true);
				if (button)
				{
					add(button);
					break;
				}
			}
		}
	}
	else
	{
		for (const std::string& id : set->Buttons)
		{
			CommandButtonData* button = CommandSetRegistry::GetButton(id);
			if (!button)
			{
				continue;
			}
			for (SkillStatus* ownerStatus : ownerStatuses)
			{
				if (IsCommandButtonVisible(button, ownerStatus, true))
				{
					add(button);
					break;
				}
			}
		}
	}
	return BuildPanelEntries(panel, set, entries, units.front(), units);
}

bool SkillUIManager::RefreshPanel(SkillPanel& panel, CommandSetData* set,
	SkillStatus* status, TechnoClass* subject, const std::vector<TechnoClass*>& units)
{
	if (!set || units.empty())
	{
		ClearPanel(panel);
		return false;
	}
	subject = units.front();
	if (!BuildPanel(panel, set, status, subject, units))
	{
		return false;
	}
	int count = 0;
	for (SkillButton* button : panel.Buttons)
	{
		if (button && button->Button)
		{
			++count;
		}
	}
	if (count <= 0)
	{
		ClearPanel(panel);
		return false;
	}
	const int columns = set->Columns > 0 ? set->Columns : std::max(1, count);
	const int rows = set->Rows > 0 ? set->Rows : (count + columns - 1) / columns;
	const int spacing = ClampInt(set->Spacing, 0, 32);
	const int gridWidth = columns * ClampInt(set->ButtonWidth, 16, 128)
		+ (columns - 1) * spacing;
	const int gridHeight = rows * ClampInt(set->ButtonHeight, 16, 128)
		+ (rows - 1) * spacing;
	int x = 0;
	int y = 0;
	if (set->Anchor == CommandAnchor::Unit && subject && TacticalClass::Instance)
	{
		Point2D screen{};
		if (TacticalClass::Instance->CoordsToClient(subject->GetCoords(), &screen))
		{
			x = screen.X + set->X;
			y = screen.Y + set->Y;
		}
	}
	else if (!TryResolveScreenPosition(set, gridWidth, gridHeight, x, y))
	{
		ClearPanel(panel);
		return false;
	}
	LayoutPanel(panel, x, y, count);
	return true;
}

bool SkillUIManager::BuildPanelEntries(SkillPanel& panel, CommandSetData* set,
	const std::vector<PanelSlotEntry>& entries, TechnoClass* subject,
	const std::vector<TechnoClass*>& units)
{
	++SkillPerf::PanelBuilds;
	ClearPanel(panel);
	if (!set || entries.empty() || units.empty())
	{
		return false;
	}
	panel.Set = set;
	panel.Subject = units.front();
	panel.Units = units;
	const std::vector<TechnoClass*>& castUnits = units;
	this->EnsureContributions(castUnits);

	for (int i = 0; i < static_cast<int>(panel.Buttons.size()); ++i)
	{
		SkillButton* button = panel.Buttons[i];
		if (!button)
		{
			continue;
		}
		const PanelSlotEntry* entry = nullptr;
		for (const PanelSlotEntry& candidate : entries)
		{
			if (candidate.Slot == i)
			{
				entry = &candidate;
				break;
			}
		}
		if (!entry)
		{
			button->Button = nullptr;
			button->Subject = nullptr;
			button->Units.clear();
			button->CastDisabled = true;
			button->Disabled = true;
			button->AvailabilityValid = false;
			button->Availability = SkillAggregate{};
			continue;
		}
		button->Button = entry->Data;
		button->Subject = nullptr;
		button->Units.clear();
		if (entry->Data->Action == CommandAction::CastSkill)
		{
			for (TechnoClass* unit : castUnits)
			{
				TechnoExt::ExtData* unitExt = unit ? TechnoExt::ExtMap.Find(unit) : nullptr;
				SkillStatus* unitStatus = unitExt ? unitExt->GetScript<SkillStatus>() : nullptr;
				if (unitStatus && unitStatus->HasSkill(entry->Data->SkillId))
				{
					button->Units.push_back(unit);
				}
			}
		}
		else
		{
			button->Units = castUnits;
		}
		button->Panel = &panel;
		button->GlobalPanel = panel.Bar ? panel.Bar->GlobalPanel : false;
		bool anyCanCast = false;
		if (entry->Data->Action == CommandAction::CastSkill)
		{
			const SkillAggregate aggregate = this->BuildAggregate(button->Units, entry->Data->SkillId);
			panel.Aggregates[entry->Data->SkillId] = aggregate;
			anyCanCast = aggregate.CanCast;
			panel.CastCache[entry->Data->SkillId] = anyCanCast;
		}
		button->RefreshAvailability();
		button->Disabled = false;
	}
	this->RegisterPanelSubscriptions(panel);
	return true;
}

void SkillUIManager::LayoutPanel(SkillPanel& panel, int x, int y, int countOverride)
{
	if (!panel.Set || !panel.Bar)
	{
		return;
	}
	int count = countOverride;
	if (count <= 0)
	{
		for (SkillButton* button : panel.Buttons)
		{
			if (button && button->Button)
			{
				++count;
			}
		}
	}
	if (count <= 0)
	{
		panel.Bar->Disabled = true;
		return;
	}

	const int buttonWidth = ClampInt(panel.Set->ButtonWidth, 16, 128);
	const int buttonHeight = ClampInt(panel.Set->ButtonHeight, 16, 128);
	const int spacing = ClampInt(panel.Set->Spacing, 0, 32);
	int columns = panel.Set->Columns > 0 ? panel.Set->Columns : std::max(1, count);
	int rows = panel.Set->Rows > 0 ? panel.Set->Rows : (count + columns - 1) / columns;
	if (panel.Set->Layout == CommandLayout::Horizontal)
	{
		columns = count;
		rows = 1;
	}
	else if (panel.Set->Layout == CommandLayout::Vertical)
	{
		columns = 1;
		rows = count;
	}
	const int gridWidth = columns * buttonWidth + (columns - 1) * spacing;
	const int gridHeight = rows * buttonHeight + (rows - 1) * spacing;

	for (int i = 0; i < static_cast<int>(panel.Buttons.size()); ++i)
	{
		SkillButton* button = panel.Buttons[i];
		if (!button || !button->Button)
		{
			continue;
		}
		const int column = i % columns;
		const int row = i / columns;
		button->SetPosition(x + column * (buttonWidth + spacing),
			y + row * (buttonHeight + spacing));
		button->SetDimension(buttonWidth, buttonHeight);
	}

	panel.Bar->SetPosition(x - 4, y - 4);
	panel.Bar->SetDimension(gridWidth + 8, gridHeight + 8);
	panel.Bar->Disabled = false;
	if (&panel == &this->UnitPanel)
	{
		this->BarX = x - 4;
		this->BarY = y - 4;
		this->BarW = gridWidth + 8;
		this->BarH = gridHeight + 8;
	}
}

void SkillUIManager::UpdateExtraPanel(SkillStatus* status, TechnoClass* subject)
{
	ClearPanel(this->ExtraPanel);
	if (!status || !subject)
	{
		return;
	}

	CommandSetData* set = nullptr;
	for (const std::string& id : status->GetGrantedCommandSets())
	{
		CommandSetData* candidate = CommandSetRegistry::GetOrRegister(id);
		if (!candidate || candidate->Scope != CommandScope::Unit || candidate->IsGlobal)
		{
			continue;
		}
		if (!set || candidate->Priority > set->Priority)
		{
			set = candidate;
		}
	}
	if (!set)
	{
		return;
	}

	if (!BuildPanel(this->ExtraPanel, set, status, subject, { subject }))
	{
		return;
	}
	const RectangleStruct& view = DSurface::ViewBounds.get();
	int count = 0;
	for (SkillButton* button : this->ExtraPanel.Buttons)
	{
		if (button && button->Button)
		{
			++count;
		}
	}
	const int columns = set->Columns > 0 ? set->Columns : std::max(1, count);
	const int spacing = ClampInt(set->Spacing, 0, 32);
	const int gridWidth = columns * ClampInt(set->ButtonWidth, 16, 128) + (columns - 1) * spacing;
	const int gridHeight = ((count + columns - 1) / columns)
		* ClampInt(set->ButtonHeight, 16, 128) + (((count + columns - 1) / columns) - 1) * spacing;
	int x = 0;
	int y = 0;
	if (set->Anchor == CommandAnchor::Unit && subject && TacticalClass::Instance)
	{
		Point2D screen{};
		if (TacticalClass::Instance->CoordsToClient(subject->GetCoords(), &screen))
		{
			x = screen.X + set->X;
			y = screen.Y + set->Y;
		}
	}
	else
	{
		const RectangleStruct& view = DSurface::ViewBounds.get();
		const int right = this->BarW > 0 ? this->BarX + this->BarW : view.X + view.Width - 8;
		const int bottom = this->BarH > 0 ? this->BarY : view.Y + view.Height - 8;
		x = right - gridWidth;
		y = bottom - gridHeight - 6;
	}
	LayoutPanel(this->ExtraPanel, x, y);
}

void SkillUIManager::UpdateGlobalPanel()
{
	const int unitCount = TechnoClass::Array->Count + InfantryClass::Array->Count
		+ UnitClass::Array->Count + BuildingClass::Array->Count + AircraftClass::Array->Count;
	if (unitCount != this->GlobalUnitCount)
	{
		const bool grew = unitCount > this->GlobalUnitCount;
		this->GlobalUnitCount = unitCount;
		if (grew)
		{
			this->GlobalDirty = true;
			this->UnitDirty = true;
			this->ExtraDirty = true;
		}
		else
		{
			this->PruneDeadUnits();
		}
	}

	if (!this->GlobalSetsRegistered)
	{
		for (int i = 0; i < TechnoTypeClass::Array->Count; ++i)
		{
			TechnoTypeClass* type = TechnoTypeClass::Array->GetItem(i);
			TechnoTypeExt::TypeData* typeData = type
				? GetTypeData<TechnoTypeExt, TechnoTypeExt::TypeData>(type) : nullptr;
			if (!typeData)
			{
				continue;
			}
			for (const std::string& setId : typeData->CommandSets)
			{
				CommandSetRegistry::GetOrRegister(setId);
			}
		}
		this->GlobalSetsRegistered = true;
	}

	if (!this->GlobalDirty)
	{
		if (++this->GlobalReconcileTimer < 60)
		{
			return;
		}
		this->GlobalReconcileTimer = 0;
		this->GlobalDirty = true;
	}

	for (SkillPanel& panel : this->GlobalPanels)
	{
		ClearPanel(panel);
	}

	std::vector<CommandSetData*> sets{};
	for (const auto& [id, set] : CommandSetRegistry::GetAllSets())
	{
		if (set.IsGlobal)
		{
			sets.push_back(const_cast<CommandSetData*>(&set));
		}
	}
	std::sort(sets.begin(), sets.end(), [](CommandSetData* a, CommandSetData* b)
	{
		return a->Priority > b->Priority;
	});

	auto collectUnits = [&](CommandSetData* set) -> std::vector<TechnoClass*>
	{
		(void)set;
		std::vector<TechnoClass*> units{};
		auto scanArray = [&](auto* array)
		{
			if (!array)
			{
				return;
			}
			for (int i = 0; i < array->Count; ++i)
			{
				TechnoClass* unit = array->GetItem(i);
				if (!unit || !unit->IsAlive || unit->InLimbo || !unit->Owner
					|| !unit->Owner->IsControlledByCurrentPlayer())
				{
					continue;
				}
				TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
				if (!ext)
				{
					ext = TechnoExt::ExtMap.TryAllocate(unit);
				}
				SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
				if (!status && ext)
				{
					status = ext->FindOrAttach<SkillStatus>();
				}
				if (status && std::find(units.begin(), units.end(), unit) == units.end())
				{
					units.push_back(unit);
				}
			}
		};
		scanArray(TechnoClass::Array.get());
		scanArray(InfantryClass::Array.get());
		scanArray(UnitClass::Array.get());
		scanArray(BuildingClass::Array.get());
		scanArray(AircraftClass::Array.get());
		return units;
	};

	const RectangleStruct& view = DSurface::ViewBounds.get();
	size_t panelIndex = 0;
	for (CommandSetData* set : sets)
	{
		if (panelIndex >= this->GlobalPanels.size())
		{
			break;
		}
		std::vector<TechnoClass*> units = collectUnits(set);
		if (units.empty())
		{
			continue;
		}
		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(units.front());
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (!status)
		{
			continue;
		}
		SkillPanel& panel = this->GlobalPanels[panelIndex];
		if (!this->RefreshPanel(panel, set, status, units.front(), units))
		{
			continue;
		}
		++panelIndex;
	}
	for (size_t i = panelIndex; i < this->GlobalPanels.size(); ++i)
	{
		ClearPanel(this->GlobalPanels[i]);
	}
		this->GlobalReconcileTimer = 0;
this->GlobalDirty = false;
	++SkillPerf::GlobalRebuilds;
	for (const SkillPanel& panel : this->GlobalPanels)
	{
		SkillPerf::GlobalUnitsScanned += panel.Units.size();
	}
}

void SkillUIManager::Update()
{
	++SkillPerf::Frames;
	this->FlushReports();
	if (SkillPerf::Frames % 100 == 0)
	{
		Debug::Log("[Perf] frame=%llu selScan=%llu statusCalls=%llu statusTicks=%llu panelBuilds=%llu anyCalls=%llu anyUnits=%llu globalRebuilds=%llu globalUnits=%llu statusUs=%llu uiUs=%llu drawUs=%llu\n",
			static_cast<unsigned long long>(SkillPerf::Frames),
			static_cast<unsigned long long>(SkillPerf::SelectionScanUnits),
			static_cast<unsigned long long>(SkillPerf::StatusUpdateCalls),
			static_cast<unsigned long long>(SkillPerf::StatusUpdateTicks),
			static_cast<unsigned long long>(SkillPerf::PanelBuilds),
			static_cast<unsigned long long>(SkillPerf::AnyCanCastCalls),
			static_cast<unsigned long long>(SkillPerf::AnyCanCastUnits),
			static_cast<unsigned long long>(SkillPerf::GlobalRebuilds),
			static_cast<unsigned long long>(SkillPerf::GlobalUnitsScanned),
			static_cast<unsigned long long>(SkillPerf::StatusUpdateUs),
			static_cast<unsigned long long>(SkillPerf::UIUpdateUs),
			static_cast<unsigned long long>(SkillPerf::DrawUs));
		SkillPerf::SelectionScanUnits = 0;
		SkillPerf::StatusUpdateCalls = 0;
		SkillPerf::StatusUpdateTicks = 0;
		SkillPerf::PanelBuilds = 0;
		SkillPerf::AnyCanCastCalls = 0;
		SkillPerf::AnyCanCastUnits = 0;
		SkillPerf::GlobalRebuilds = 0;
		SkillPerf::GlobalUnitsScanned = 0;
		SkillPerf::StatusUpdateUs = 0;
		SkillPerf::UIUpdateUs = 0;
		SkillPerf::DrawUs = 0;
		SkillUiReport::LogStats();
	}
	static bool lastShiftDown = false;
	const bool shiftDown = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
	if (shiftDown != lastShiftDown)
	{
		Debug::Log("[SkillPlacement] shift %s\n", shiftDown ? "down" : "up");
		lastShiftDown = shiftDown;
	}

	std::vector<TechnoClass*> currentUnits{};
	for (int i = 0; i < ObjectClass::CurrentObjects->Count; ++i)
	{
		TechnoClass* techno = abstract_cast<TechnoClass*>(ObjectClass::CurrentObjects->GetItem(i));
		if (!techno || !techno->IsAlive || techno->InLimbo)
		{
			continue;
		}
		currentUnits.push_back(techno);
		++SkillPerf::SelectionScanUnits;
	}
	const int selectedNow = static_cast<int>(currentUnits.size());
	TechnoClass* firstNow = currentUnits.empty() ? nullptr : currentUnits.front();
	if (currentUnits != this->SelectedUnits
		|| selectedNow != this->LastSelectedCount)
	{
		const int oldSelectedCount = static_cast<int>(this->SelectedUnits.size());
		this->LastSelectedCount = selectedNow;
		this->LastSelectedSubject = firstNow;
		auto contains = [](const std::vector<TechnoClass*>& list, TechnoClass* unit)
		{
			return std::find(list.begin(), list.end(), unit) != list.end();
		};
		bool onlyDeadRemoved = !this->SelectedUnits.empty()
			&& !currentUnits.empty();
		for (TechnoClass* oldUnit : this->SelectedUnits)
		{
			if (!contains(currentUnits, oldUnit) && oldUnit
				&& oldUnit->IsAlive && !oldUnit->InLimbo)
			{
				onlyDeadRemoved = false;
				break;
			}
		}
		if (onlyDeadRemoved)
		{
			for (TechnoClass* newUnit : currentUnits)
			{
				if (!contains(this->SelectedUnits, newUnit))
				{
					onlyDeadRemoved = false;
					break;
				}
			}
		}
		this->SelectedUnits = currentUnits;
		bool pruneDeadOnly = onlyDeadRemoved && firstNow;
		if (pruneDeadOnly && this->Subject
			&& firstNow->GetTechnoType() != this->Subject->GetTechnoType())
		{
			pruneDeadOnly = false;
		}
		Debug::Log("[PanelSel] old=%d new=%d onlyDead=%d prune=%d subject=%s\n",
			static_cast<int>(oldSelectedCount),
			static_cast<int>(currentUnits.size()),
			onlyDeadRemoved ? 1 : 0,
			pruneDeadOnly ? 1 : 0,
			this->Subject && this->Subject->GetTechnoType()
				? this->Subject->GetTechnoType()->ID : "none");
		for (size_t i = 0; i < currentUnits.size(); ++i)
		{
			TechnoClass* unit = currentUnits[i];
			Debug::Log("[PanelSel] unit[%d]=%s unique=%d health=%d\n",
				static_cast<int>(i),
				unit && unit->GetTechnoType() ? unit->GetTechnoType()->ID : "none",
				unit ? unit->UniqueID : -1,
				unit ? unit->Health : -1);
		}
		if (pruneDeadOnly)
		{
			this->Subject = firstNow;
			this->PruneDeadUnits();
		}
		else
		{
			this->UnitDirty = true;
			this->ExtraDirty = true;
			this->GlobalDirty = true;
			this->ContributionsDirty = true;
			this->ActiveOverrides.clear();
		}
			if (this->Targeting || this->PlacementMode)
		{
			if (!onlyDeadRemoved)
			{
				this->CancelTargetingAndPending();
			}
			else
			{
				auto stillSelected = [&](TechnoClass* unit)
				{
					return unit && unit->IsAlive && !unit->InLimbo
						&& contains(currentUnits, unit);
				};
				this->TargetingPool.erase(
					std::remove_if(this->TargetingPool.begin(), this->TargetingPool.end(),
						[&](TechnoClass* unit) { return !stillSelected(unit); }),
					this->TargetingPool.end());
				if (this->TargetingPool.empty())
				{
					this->CancelTargetingAndPending();
				}
			}
		}
	}
	if (this->Targeting && this->TargetingSkill)
	{
		// TargetingPool is maintained by OnSkillChanged reports:
		// cooldown expiry adds the unit, cast start removes it.
	}
	this->UpdateGlobalPanel();
	this->RefreshHoverButton();
	this->ValidateActiveSkill();
	ProcessTargetingInput();
	if (this->PlacementMode)
	{
		const SkillTypeData* skill = SkillTypeRegistry::Get(this->PlacementSkill);
		MouseCursorType cursor = ResolveCursor(
			skill ? skill->CursorInRange : "Attack", MouseCursorType::Attack);
		bool haveCell = false;
		CellStruct cell{};
		if (WWMouseClass* mouse = WWMouseClass::Instance)
		{
			Point2D point{};
			if (mouse->GetCoords(&point))
			{
				if (TacticalClass* tactical = TacticalClass::Instance)
				{
					cell = CellClass::Coord2Cell(tactical->ClientToCoords(point));
					haveCell = true;
				}
			}
		}
		SkillStatus* status = nullptr;
		if (TechnoExt::ExtData* ext = this->Subject ? TechnoExt::ExtMap.Find(this->Subject) : nullptr)
		{
			status = ext->GetScript<SkillStatus>();
		}
		if (!status && !this->TargetingPool.empty())
		{
			if (TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(this->TargetingPool.front()))
			{
				status = ext->GetScript<SkillStatus>();
			}
		}
		if (!haveCell)
		{
			cursor = ResolveCursor(skill ? skill->CursorNoCast : "NoMove",
				MouseCursorType::NoMove);
		}
		else if (status && skill
			&& !status->IsInRange(cell, skill->Range, skill->MinRange))
		{
			cursor = ResolveCursor(skill->CursorOutOfRange,
				MouseCursorType::AttackOutOfRange);
		}

		if (haveCell && skill)
		{
			const std::string buildingType = !skill->ProductionBuildingType.empty()
				? skill->ProductionBuildingType : skill->SpawnType;
			BuildingTypeClass* type = BuildingTypeClass::Find(buildingType.c_str());
			HouseClass* owner = HouseClass::CurrentPlayer;
			const bool canPlace = type && owner && type->CanCreateHere(cell, owner);
			static bool lastCanPlace = true;
			if (canPlace != lastCanPlace)
			{
				Debug::Log("[SkillPlacement] cursor %s cell=%d,%d type=%s\n",
					canPlace ? "can-place" : "cannot-place",
					cell.X, cell.Y, buildingType.c_str());
				lastCanPlace = canPlace;
			}
		}
		if (MouseClass* mouse = MouseClass::Instance)
		{
			mouse->UpdateCursor(cursor, false);
		}
	}
	else if (this->Targeting && MouseClass::Instance)
	{
		const SkillTypeData* skill = SkillTypeRegistry::Get(this->TargetingSkill);
		MouseCursorType cursor = ResolveCursor(skill ? skill->CursorInRange : "Attack", MouseCursorType::Attack);
		if (skill && !skill->GlobalRange && skill->Range > 0
			&& skill->Type != SkillType::Self)
		{
			CellStruct targetCell{};
			bool haveCell = false;
			ObjectClass* hoverObject = nullptr;
			if (WWMouseClass* mouse = WWMouseClass::Instance)
			{
				Point2D point{};
				if (mouse->GetCoords(&point))
				{
					if (TacticalClass* tactical = TacticalClass::Instance)
					{
						const CoordStruct world = tactical->ClientToCoords(point);
						targetCell = CellClass::Coord2Cell(world);
						haveCell = true;
						if (this->TargetingKind == 2 || this->TargetingKind == 3)
						{
							if (CellClass* pCell = MapClass::Instance->GetCellAt(targetCell))
							{
								hoverObject = pCell->GetContent();
								if (hoverObject)
								{
									targetCell = CellClass::Coord2Cell(hoverObject->GetCoords());
								}
							}
						}
					}
				}
			}

			TechnoClass* caster = this->Subject;
			TechnoExt::ExtData* casterExt = caster ? TechnoExt::ExtMap.Find(caster) : nullptr;
			SkillStatus* casterStatus = casterExt ? casterExt->GetScript<SkillStatus>() : nullptr;
			if ((!casterStatus || !casterStatus->CanCast(this->TargetingSkill))
				&& !this->TargetingPool.empty())
			{
				caster = this->TargetingPool.front();
				casterExt = TechnoExt::ExtMap.Find(caster);
				casterStatus = casterExt ? casterExt->GetScript<SkillStatus>() : nullptr;
			}

			if (TechnoClass* hoverTechno = abstract_cast<TechnoClass*>(hoverObject))
			{
				hoverTechno->IsMouseHovering = true;
			}

			bool invalidTarget = false;
			if (this->TargetingKind == 2)
			{
				invalidTarget = !hoverObject || !casterStatus
					|| !casterStatus->IsValidTarget(this->TargetingSkill, hoverObject);
			}
			else if (this->TargetingKind == 3 && hoverObject)
			{
				invalidTarget = !casterStatus
					|| !casterStatus->IsValidTarget(this->TargetingSkill, hoverObject);
			}

			if (invalidTarget
				|| (haveCell && casterStatus && casterStatus->IsTooClose(targetCell, skill->MinRange)))
			{
				cursor = ResolveCursor(skill->CursorNoCast, MouseCursorType::NoMove);
			}
			else if (haveCell && casterStatus && !casterStatus->IsInRange(targetCell, skill->Range, skill->MinRange))
			{
				cursor = ResolveCursor(skill->CursorOutOfRange, MouseCursorType::AttackOutOfRange);
			}
		}
		MouseClass::Instance->UpdateCursor(cursor, false);
	}
	if (GetAsyncKeyState(this->GroupSwitchKey) & 0x8000)
	{
		this->UnitDirty = true;
	}

	const bool rebuildUnit = this->UnitDirty;
	const bool rebuildExtra = this->ExtraDirty;
	this->UnitDirty = false;
	this->ExtraDirty = false;
	if (!rebuildUnit && !rebuildExtra)
	{
		return;
	}
	struct CasterGroup
	{
		TechnoTypeClass* Type;
		std::vector<TechnoClass*> Units;
	};

	int selectedCount = 0;
	std::vector<CasterGroup> groups{};
	for (int i = 0; i < ObjectClass::CurrentObjects->Count; ++i)
	{
		TechnoClass* techno = abstract_cast<TechnoClass*>(ObjectClass::CurrentObjects->GetItem(i));
		if (!techno || !techno->IsAlive || techno->InLimbo)
		{
			continue;
		}

		TechnoTypeClass* type = techno->GetTechnoType();
		if (!type)
		{
			continue;
		}

		TechnoExt::ExtData* skillExt = TechnoExt::ExtMap.Find(techno);
		SkillStatus* skillStatus = skillExt ? skillExt->GetScript<SkillStatus>() : nullptr;
		if (!skillStatus || !skillStatus->HasAnySkill())
		{
			continue;
		}

		++selectedCount;
		auto it = std::find_if(groups.begin(), groups.end(),
			[type](const CasterGroup& group) { return group.Type == type; });
		if (it == groups.end())
		{
			groups.push_back(CasterGroup{ type, { techno } });
		}
		else
		{
			it->Units.push_back(techno);
		}
	}

	if (groups.empty())
	{
		this->Hide();
		return;
	}

	int activeGroup = 0;
	for (int i = 0; i < static_cast<int>(groups.size()); ++i)
	{
		if (groups[i].Type == this->ActiveGroupType)
		{
			activeGroup = i;
			break;
		}
	}

	static bool switchWasDown = false;
	const bool switchDown = (GetAsyncKeyState(this->GroupSwitchKey) & 0x8000) != 0;
	if (switchDown && !switchWasDown && groups.size() > 1)
	{
		activeGroup = (activeGroup + 1) % static_cast<int>(groups.size());
		this->ActiveGroupType = groups[activeGroup].Type;
		this->ActiveOverrides.clear();
		}
	switchWasDown = switchDown;

	if (this->ActiveGroupType != groups[activeGroup].Type)
	{
		this->ActiveOverrides.clear();
		}
	this->ActiveGroupType = groups[activeGroup].Type;
	this->ActiveUnits = groups[activeGroup].Units;
	TechnoClass* subject = this->ActiveUnits.front();

	if (subject != this->Subject)
	{
		this->ActiveOverrides.clear();
		}

	TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(subject);
	SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
	if (!status)
	{
		this->Hide();
		return;
	}

	TechnoTypeExt::TypeData* typeData = GetTypeData<TechnoTypeExt, TechnoTypeExt::TypeData>(subject->GetTechnoType());
	const std::vector<std::string> grantedSets = status->GetGrantedCommandSets();

	CommandSetData* set = nullptr;
	if (!set)
	{
		std::vector<std::string> candidateIds{};
		for (TechnoClass* unit : this->ActiveUnits)
		{
			if (!unit)
			{
				continue;
			}
			TechnoTypeExt::TypeData* unitTypeData =
				GetTypeData<TechnoTypeExt, TechnoTypeExt::TypeData>(unit->GetTechnoType());
			if (unitTypeData)
			{
				for (const std::string& id : unitTypeData->CommandSets)
				{
					if (std::find(candidateIds.begin(), candidateIds.end(), id) == candidateIds.end())
					{
						candidateIds.push_back(id);
					}
				}
			}
			TechnoExt::ExtData* unitExt = TechnoExt::ExtMap.Find(unit);
			SkillStatus* unitStatus = unitExt ? unitExt->GetScript<SkillStatus>() : nullptr;
			if (unitStatus)
			{
				for (const std::string& id : unitStatus->GetGrantedCommandSets())
				{
					if (std::find(candidateIds.begin(), candidateIds.end(), id) == candidateIds.end())
					{
						candidateIds.push_back(id);
					}
				}
			}
		}
		for (const std::string& id : this->ActiveOverrides)
		{
			if (std::find(candidateIds.begin(), candidateIds.end(), id) == candidateIds.end())
			{
				candidateIds.push_back(id);
			}
		}
		for (const std::string& id : candidateIds)
		{
			CommandSetData* candidate = CommandSetRegistry::GetOrRegister(id);
			if (!candidate || candidate->Scope != CommandScope::Unit
				|| candidate->IsGlobal || !candidate->Type.empty())
			{
				continue;
			}
			if (!set || candidate->Priority > set->Priority)
			{
				set = candidate;
			}
		}
	}

	if (!set)
	{
		static CommandSetData fallback{};
		fallback.ID = "__DefaultUnitSet";
		fallback.Scope = CommandScope::Unit;
		fallback.Layout = CommandLayout::Grid;
		fallback.ScreenAnchor = "BottomRight";
		fallback.X = -8;
		fallback.Y = -8;
		fallback.ButtonWidth = 60;
		fallback.ButtonHeight = 48;
		fallback.Columns = 1;
		fallback.Rows = 1;
		fallback.Spacing = 4;
		set = &fallback;
	}

	if (set->Scope == CommandScope::Unit
		&& uppercase(set->VisibleSelection) == "SINGLE"
		&& selectedCount != 1)
	{
		this->Hide();
		return;
	}

	std::vector<TechnoClass*> panelUnits = this->ActiveUnits;
	Debug::Log("[PanelSet] set=%s group=%s priority=%d selected=%d overrides=%d\n",
		set->ID.c_str(), set->Group.c_str(), set->Priority,
		static_cast<int>(panelUnits.size()),
		static_cast<int>(this->ActiveOverrides.size()));
	this->RefreshPanel(this->UnitPanel, set, status, subject, panelUnits);

	std::vector<std::pair<std::string, CommandSetData*>> typedSets{};
	for (TechnoClass* unit : panelUnits)
	{
		if (!unit)
		{
			continue;
		}
		std::vector<std::string> ids{};
		TechnoTypeExt::TypeData* unitTypeData =
			GetTypeData<TechnoTypeExt, TechnoTypeExt::TypeData>(unit->GetTechnoType());
		if (unitTypeData)
		{
			ids.insert(ids.end(), unitTypeData->CommandSets.begin(), unitTypeData->CommandSets.end());
		}
		TechnoExt::ExtData* unitExt = TechnoExt::ExtMap.Find(unit);
		SkillStatus* unitStatus = unitExt ? unitExt->GetScript<SkillStatus>() : nullptr;
		if (unitStatus)
		{
			const auto granted = unitStatus->GetGrantedCommandSets();
			ids.insert(ids.end(), granted.begin(), granted.end());
		}
		for (const std::string& id : ids)
		{
			CommandSetData* candidate = CommandSetRegistry::GetOrRegister(id);
			if (!candidate || candidate->Scope != CommandScope::Unit
				|| candidate->IsGlobal || candidate->Group.empty())
			{
				continue;
			}
			auto found = std::find_if(typedSets.begin(), typedSets.end(),
				[&](const auto& entry) { return entry.first == candidate->Group; });
			if (found == typedSets.end())
			{
				typedSets.push_back({ candidate->Group, candidate });
			}
			else if (candidate->Priority > found->second->Priority
				|| (candidate->Priority == found->second->Priority
					&& candidate->Combine && !found->second->Combine))
			{
				if (candidate->Priority == found->second->Priority)
				{
					Debug::Log("[SkillGroup] conflict group=%s keep=%s drop=%s priority=%d combine=%d/%d\n",
						candidate->Group.c_str(), candidate->ID.c_str(),
						found->second->ID.c_str(), candidate->Priority,
						candidate->Combine ? 1 : 0, found->second->Combine ? 1 : 0);
				}
				found->second = candidate;
			}
			else if (candidate->Priority == found->second->Priority)
			{
				Debug::Log("[SkillGroup] conflict group=%s keep=%s drop=%s priority=%d combine=%d/%d\n",
					candidate->Group.c_str(), found->second->ID.c_str(),
					candidate->ID.c_str(), candidate->Priority,
					found->second->Combine ? 1 : 0, candidate->Combine ? 1 : 0);
			}
		}
	}

	for (const std::string& id : this->ActiveOverrides)
	{
		CommandSetData* candidate = CommandSetRegistry::GetOrRegister(id);
		if (!candidate || candidate->Scope != CommandScope::Unit
			|| candidate->IsGlobal || candidate->Group.empty())
		{
			continue;
		}
		auto found = std::find_if(typedSets.begin(), typedSets.end(),
			[&](const auto& entry) { return entry.first == candidate->Group; });
		if (found == typedSets.end())
		{
			typedSets.push_back({ candidate->Group, candidate });
		}
		else if (candidate->Priority > found->second->Priority
			|| (candidate->Priority == found->second->Priority
				&& candidate->Combine && !found->second->Combine))
		{
			if (candidate->Priority == found->second->Priority)
			{
				Debug::Log("[SkillGroup] conflict group=%s keep=%s drop=%s priority=%d combine=%d/%d\n",
					candidate->Group.c_str(), candidate->ID.c_str(),
					found->second->ID.c_str(), candidate->Priority,
					candidate->Combine ? 1 : 0, found->second->Combine ? 1 : 0);
			}
			found->second = candidate;
		}
		else if (candidate->Priority == found->second->Priority)
		{
			Debug::Log("[SkillGroup] conflict group=%s keep=%s drop=%s priority=%d combine=%d/%d\n",
				candidate->Group.c_str(), found->second->ID.c_str(),
				candidate->ID.c_str(), candidate->Priority,
				found->second->Combine ? 1 : 0, candidate->Combine ? 1 : 0);
		}
	}

	for (auto& [type, typedSet] : typedSets)
	{
		SkillPanel* panel = nullptr;
		for (SkillPanel& candidate : this->TypedPanels)
		{
			if (candidate.Type == type)
			{
				panel = &candidate;
				break;
			}
		}
		if (!panel && this->TypedPanels.size() < 16)
		{
			this->TypedPanels.emplace_back();
			panel = &this->TypedPanels.back();
			panel->Type = type;
			this->EnsureDynamicPanel(*panel);
		}
		if (panel)
		{
			this->RefreshPanel(*panel, typedSet, status, subject, panelUnits);
		}
	}
	for (SkillPanel& panel : this->TypedPanels)
	{
		const bool active = std::any_of(typedSets.begin(), typedSets.end(),
			[&](const auto& entry) { return entry.first == panel.Type; });
		if (!active)
		{
			this->ClearPanel(panel);
		}
	}

	const RectangleStruct& layoutView = DSurface::ViewBounds.get();
	int stackBottom = (this->UnitPanel.Bar && !this->UnitPanel.Bar->Disabled)
		? this->UnitPanel.Bar->Y
		: layoutView.Y + layoutView.Height - 8;
	for (SkillPanel& panel : this->TypedPanels)
	{
		if (!panel.Bar || panel.Bar->Disabled || !panel.Set)
		{
			continue;
		}
		const bool overlayUnit = panel.Type == "UNIT"
			&& this->UnitPanel.Bar && !this->UnitPanel.Bar->Disabled;
		const int targetX = overlayUnit ? this->UnitPanel.Bar->X : panel.Bar->X;
		const int targetY = overlayUnit
			? this->UnitPanel.Bar->Y
			: std::max(layoutView.Y, stackBottom - panel.Bar->Height - this->Spacing);
		const int dx = targetX - panel.Bar->X;
		const int dy = targetY - panel.Bar->Y;
		if (dx != 0 || dy != 0)
		{
			panel.Bar->SetPosition(targetX, targetY);
			for (SkillButton* button : panel.Buttons)
			{
				if (button && button->Button)
				{
					button->SetPosition(button->X + dx, button->Y + dy);
				}
			}
		}
		if (!overlayUnit)
		{
			stackBottom = targetY;
		}
	}

	this->ClearPanel(this->ExtraPanel);
	this->Subject = subject;
	this->Visible = true;
}

void SkillUIManager::OnButtonClick(SkillButton* button)
{
	Debug::Log("[SkillInput] OnButtonClick button=%s skill=%llu visible=%d units=%d selected=%d\n",
		button && button->Button ? button->Button->ID.c_str() : "none",
		button && button->Button ? static_cast<unsigned long long>(button->Button->SkillId) : 0ULL,
		this->Visible ? 1 : 0,
		button ? static_cast<int>(button->Units.size()) : 0,
		static_cast<int>(this->SelectedUnits.size()));
	if (!button || !button->Button || button->Units.empty())
	{
		return;
	}
	if (!this->Visible && button->Units.empty())
	{
		return;
	}

	if (this->Targeting)
	{
		this->CancelTargeting();
	}

	const bool overrideUnits = button->GlobalPanel || !button->Units.empty();
	const std::vector<TechnoClass*> savedSelected = this->SelectedUnits;
	const std::vector<TechnoClass*> savedActive = this->ActiveUnits;
	if (overrideUnits)
	{
		this->SelectedUnits = button->Units;
		this->ActiveUnits = button->Units;
	}
	struct UnitRestore
	{
		SkillUIManager* Manager;
		bool Active;
		std::vector<TechnoClass*> Selected;
		std::vector<TechnoClass*> Units;
		~UnitRestore()
		{
			if (Active)
			{
				Manager->SelectedUnits = Selected;
				Manager->ActiveUnits = Units;
			}
		}
	} restore{ this, overrideUnits, savedSelected, savedActive };

	switch (button->Button->Action)
	{
	case CommandAction::OpenSet:
		this->OpenSet(button->Button->CommandSet);
		return;

	case CommandAction::Back:
		this->Back();
		return;

	case CommandAction::Cancel:
		this->Cancel();
		return;

	case CommandAction::CastSkill:
		break;

	default:
		return;
	}

	if (button->Button->SkillId == 0)
	{
		return;
	}

	const SkillTypeData* skill = SkillTypeRegistry::Get(button->Button->SkillId);
	if (skill && skill->Type == SkillType::Production)
	{
		const std::vector<TechnoClass*>& prodUnits =
			this->SelectedUnits.empty() ? this->ActiveUnits : this->SelectedUnits;
		std::vector<SkillStatus*> statuses{};
		for (TechnoClass* unit : prodUnits)
		{
			if (!unit)
			{
				continue;
			}
			TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
			SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
			if (status && status->HasSkill(button->Button->SkillId))
			{
				statuses.push_back(status);
			}
		}
		if (statuses.empty())
		{
			Debug::Log("[SkillClick] production skill=%llu units=%d statuses=0\n",
				static_cast<unsigned long long>(button->Button->SkillId),
				static_cast<int>(prodUnits.size()));
			return;
		}
		Debug::Log("[SkillClick] production skill=%llu units=%d statuses=%d\n",
			static_cast<unsigned long long>(button->Button->SkillId),
			static_cast<int>(prodUnits.size()), static_cast<int>(statuses.size()));
		for (SkillStatus* status : statuses)
		{
			Debug::Log("[SkillClick] caster=%s state=%d ready=%d next=%llu pending=%d\n",
				status->pTechno && status->pTechno->GetTechnoType() ? status->pTechno->GetTechnoType()->ID : "none",
				static_cast<int>(status->GetProductionState(button->Button->SkillId)),
				status->GetProductionReadyCount(button->Button->SkillId),
				static_cast<unsigned long long>(status->TakeReadyNextSkill(button->Button->SkillId)),
				status->HasPendingCast() ? 1 : 0);
		}

				// Left click on a held production resumes every held caster.
		bool resumed = false;
		for (SkillStatus* status : statuses)
		{
			if (status->IsProductionHeld(button->Button->SkillId))
			{
				Debug::Log("[SkillHold] left resume skill=%llu\n",
					static_cast<unsigned long long>(button->Button->SkillId));
				status->ResumeProduction(button->Button->SkillId);
				resumed = true;
			}
		}
		if (resumed)
		{
			return;
		}

// Ready has priority: placement never adds a new order.
		for (SkillStatus* status : statuses)
		{
			if (status->GetProductionReadyCount(button->Button->SkillId) <= 0
				|| status->HasPendingCast())
			{
				continue;
			}
			const uint64_t nextSkill = status->TakeReadyNextSkill(button->Button->SkillId);
				status->SetPendingReadyProduction(button->Button->SkillId);
			if (nextSkill)
			{
				const SkillTypeData* next = SkillTypeRegistry::Get(nextSkill);
				if (next)
				{
					const std::vector<TechnoClass*> savedSelected = this->SelectedUnits;
					const std::vector<TechnoClass*> savedActive = this->ActiveUnits;
					const std::vector<TechnoClass*> allCasters = prodUnits;
					this->SelectedUnits.clear();
					this->ActiveUnits = allCasters;
					this->BeginTargeting(nextSkill, next->AllowGround ? 3 : 2, true);
					this->SelectedUnits = savedSelected;
					this->ActiveUnits = savedActive;
					return;
				}
			}
			this->BeginPlacement(button->Button->SkillId);
			return;
		}

		const bool forceAll = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
		if (skill->SelectCaster == SkillSelectCaster::Nearest && !forceAll)
		{
			CellStruct anchor{};
			if (this->Subject)
			{
				anchor = CellClass::Coord2Cell(this->Subject->GetCoords());
			}
			if (WWMouseClass* mouse = WWMouseClass::Instance)
			{
				if (CellClass* cell = MapClass::Instance->GetTargetCell(mouse->XY1))
				{
					anchor = cell->MapCoords;
					}
			}
			std::vector<TechnoClass*> eligible{};
			for (SkillStatus* status : statuses)
			{
				if (status && status->pTechno
					&& IsEligibleCaster(status, button->Button->SkillId))
				{
					eligible.push_back(status->pTechno);
				}
			}
			TechnoClass* nearestUnit = PickNearestCaster(eligible, anchor);
			if (nearestUnit)
			{
				for (SkillStatus* status : statuses)
				{
					if (status && status->pTechno == nearestUnit)
					{
						status->AddProductionOrder(button->Button->SkillId);
						break;
					}
				}
			}
		}
		else
		{
			for (SkillStatus* status : statuses)
			{
				if (status && status->CanCast(button->Button->SkillId))
				{
					status->AddProductionOrder(button->Button->SkillId);
				}
			}
		}
		return;
	}
	if (skill && skill->Type != SkillType::Self)
	{
		this->BeginTargeting(button->Button->SkillId,
			skill->AllowGround ? 3 : 2);
		return;
	}

	const std::vector<TechnoClass*>& castUnits =
		this->SelectedUnits.empty() ? this->ActiveUnits : this->SelectedUnits;
	for (TechnoClass* unit : castUnits)
	{
		if (!unit)
		{
			continue;
		}

		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
		if (!ext)
		{
			continue;
		}

		SkillStatus* status = ext->GetScript<SkillStatus>();
		if (!status || !status->HasSkill(button->Button->SkillId)
			|| !status->CanCast(button->Button->SkillId))
		{
			continue;
		}

		SkillCastEvent::Raise(unit, button->Button->SkillId,
			SkillCastEvent::TargetKind::Self, CellStruct{}, nullptr);
	}
}

void SkillUIManager::OnButtonRightClick(SkillButton* button)
{
	Debug::Log("[SkillInput] OnRightClick button=%s skill=%llu visible=%d units=%d selected=%d\n",
		button && button->Button ? button->Button->ID.c_str() : "none",
		button && button->Button ? static_cast<unsigned long long>(button->Button->SkillId) : 0ULL,
		this->Visible ? 1 : 0,
		button ? static_cast<int>(button->Units.size()) : 0,
		static_cast<int>(this->SelectedUnits.size()));
	if (!button || !button->Button || button->Button->Action != CommandAction::CastSkill)
	{
		return;
	}
	if (!this->Visible && button->Units.empty())
	{
		return;
	}
	SkillUIManager::InvalidateGlobalPanel();

	const bool overrideUnits = button->GlobalPanel || !button->Units.empty();
	const std::vector<TechnoClass*> savedSelected = this->SelectedUnits;
	const std::vector<TechnoClass*> savedActive = this->ActiveUnits;
	if (overrideUnits)
	{
		this->SelectedUnits = button->Units;
		this->ActiveUnits = button->Units;
	}
	struct UnitRestore
	{
		SkillUIManager* Manager;
		bool Active;
		std::vector<TechnoClass*> Selected;
		std::vector<TechnoClass*> Units;
		~UnitRestore()
		{
			if (Active)
			{
				Manager->SelectedUnits = Selected;
				Manager->ActiveUnits = Units;
			}
		}
	} restore{ this, overrideUnits, savedSelected, savedActive };

	const SkillTypeData* skill = SkillTypeRegistry::Get(button->Button->SkillId);
	if (skill && skill->Type == SkillType::Production)
	{
		std::vector<SkillStatus*> statuses{};
		auto collect = [&](TechnoClass* unit)
		{
			if (!unit)
			{
				return;
			}
			TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
			SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
			if (status && status->HasSkill(button->Button->SkillId))
			{
				statuses.push_back(status);
			}
		};

		const std::vector<TechnoClass*>& units =
			this->SelectedUnits.empty() ? this->ActiveUnits : this->SelectedUnits;
		if (units.empty())
		{
			collect(this->Subject);
		}
		else
		{
			for (TechnoClass* unit : units)
			{
				collect(unit);
			}
		}

		if (statuses.empty())
		{
			return;
		}

		bool hasActive = false;
		bool hasExecuting = false;
		bool hasHold = false;
		bool hasReady = false;
		int holdCount = 0;
		for (SkillStatus* status : statuses)
		{
			const bool activeFlag = status->IsProductionActive(button->Button->SkillId);
			Debug::Log("[SkillHold] unit=%s queue=%d ready=%d active=%d held=%d nofunds=%d\n",
				status->pTechno && status->pTechno->GetTechnoType()
					? status->pTechno->GetTechnoType()->ID : "none",
				status->GetProductionOrderCount(button->Button->SkillId),
				status->GetProductionReadyCount(button->Button->SkillId),
				activeFlag ? 1 : 0,
				status->IsProductionHeld(button->Button->SkillId) ? 1 : 0,
				status->IsProductionNoFunds(button->Button->SkillId) ? 1 : 0);
			if (status->IsProductionHeld(button->Button->SkillId))
			{
				hasHold = true;
				++holdCount;
			}
			if (status->GetProductionReadyCount(button->Button->SkillId) > 0)
			{
				hasReady = true;
			}
			if (activeFlag || status->IsProductionNoFunds(button->Button->SkillId))
			{
				hasActive = true;
				hasExecuting = true;
			}
		}
		Debug::Log("[SkillHold] aggregate exec=%d active=%d hold=%d holdCount=%d ready=%d\n",
			hasExecuting ? 1 : 0, hasActive ? 1 : 0, hasHold ? 1 : 0,
			holdCount, hasReady ? 1 : 0);

		if (hasExecuting)
		{
			for (SkillStatus* status : statuses)
			{
				if (status->IsProductionActive(button->Button->SkillId)
					|| status->IsProductionNoFunds(button->Button->SkillId))
				{
					status->SuspendProduction(button->Button->SkillId, true);
				}
			}
			Debug::Log("[SkillHold] suspend all producing\n");
			return;
		}

		if (hasActive && !hasHold)
		{
			Debug::Log("[SkillHold] production without hold, cancel refused\n");
			return;
		}
		for (SkillStatus* status : statuses)
		{
			if (status->GetProductionOrderCount(button->Button->SkillId) > 0)
			{
				Debug::Log("[SkillHold] cancel one queued\n");
				status->CancelQueuedProduction(button->Button->SkillId);
				return;
			}
		}
		if (hasHold)
		{
			for (SkillStatus* status : statuses)
			{
				if (status->IsProductionHeld(button->Button->SkillId))
				{
					Debug::Log("[SkillHold] cancel one held\n");
					status->CancelProductionOrder(button->Button->SkillId);
					return;
				}
			}
		}
		if (hasReady)
		{
			for (SkillStatus* status : statuses)
			{
				if (status->GetProductionReadyCount(button->Button->SkillId) > 0)
				{
					Debug::Log("[SkillHold] cancel one ready\n");
					status->CancelProductionReady(button->Button->SkillId);
					return;
				}
			}
		}
		Debug::Log("[SkillHold] nothing to hold or cancel\n");
		return;
	}

	if (!skill || !skill->AutoCast)
	{
		return;
	}

	std::vector<SkillStatus*> statuses{};
	bool anyEnabled = false;
	auto collect = [&](TechnoClass* unit)
	{
		if (!unit)
		{
			return;
		}

		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
		if (!ext)
		{
			return;
		}

		if (SkillStatus* status = ext->GetScript<SkillStatus>())
		{
			if (status->HasSkill(button->Button->SkillId))
			{
				statuses.push_back(status);
				anyEnabled = anyEnabled || status->IsAutoCastEnabled(button->Button->SkillId);
			}
		}
	};

	const std::vector<TechnoClass*>& autoUnits =
		this->SelectedUnits.empty() ? this->ActiveUnits : this->SelectedUnits;
	if (autoUnits.empty())
	{
		collect(this->Subject);
	}
	else
	{
		for (TechnoClass* unit : autoUnits)
		{
			collect(unit);
		}
	}

	if (statuses.empty())
	{
		return;
	}

	const bool desired = !anyEnabled;
	for (SkillStatus* status : statuses)
	{
		status->SetAutoCastEnabled(button->Button->SkillId, desired);
	}
}
void SkillUIManager::OpenSet(const std::string& id)
{
	CommandSetData* next = CommandSetRegistry::GetOrRegister(id);
	if (!next)
	{
		return;
	}
	if (std::find(this->ActiveOverrides.begin(), this->ActiveOverrides.end(), id)
		== this->ActiveOverrides.end())
	{
		this->ActiveOverrides.push_back(id);
	}
	Debug::Log("[SkillSet] open id=%s overrides=%d\n",
		id.c_str(), static_cast<int>(this->ActiveOverrides.size()));
	this->UnitDirty = true;
}

void SkillUIManager::Cancel()
{
	this->ActiveOverrides.clear();
	this->UnitDirty = true;
}

void SkillUIManager::BeginTargeting(uint64_t skillId, uint8_t targetKind, bool singleCaster)
{
	const SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data || data->Type == SkillType::Self)
	{
		return;
	}

	this->TargetingPool.clear();
	const std::vector<TechnoClass*>& candidates = this->SelectedUnits.empty() ? this->ActiveUnits : this->SelectedUnits;
	for (TechnoClass* unit : candidates)
	{
		if (!unit)
		{
			continue;
		}
		{
			TechnoExt::ExtData* logExt = TechnoExt::ExtMap.Find(unit);
			SkillStatus* logStatus = logExt ? logExt->GetScript<SkillStatus>() : nullptr;
			SkillRuntime* logRuntime = logStatus ? logStatus->GetRuntime(skillId) : nullptr;
			Debug::Log("[SkillTarget] candidate unit=%s unique=%d health=%d costHealth=%d skill=%llu canCast=%d pending=%d cd=%d charge=%d ready=%d\n",
				unit->GetTechnoType() ? unit->GetTechnoType()->ID : "none",
				unit->UniqueID, unit->Health, data ? data->CostHealth : 0,
				static_cast<unsigned long long>(skillId),
				logStatus && logStatus->CanCast(skillId) ? 1 : 0,
				logStatus && logStatus->HasPendingCast() ? 1 : 0,
				logRuntime ? logRuntime->Cooldown : -1,
				logRuntime ? logRuntime->ChargeCount : -1,
				logStatus ? logStatus->GetProductionReadyCount(skillId) : -1);
		}
		if (!unit)
		{
			continue;
		}
		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
		SkillStatus* unitStatus = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (IsEligibleCaster(unitStatus, skillId))
		{
			this->TargetingPool.push_back(unit);
		}
	}
	if (this->TargetingPool.empty() && this->Subject)
	{
		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(this->Subject);
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (IsEligibleCaster(status, skillId))
		{
			this->TargetingPool.push_back(this->Subject);
		}
	}
	if (this->TargetingPool.empty())
	{
		return;
	}

	this->TargetingSingle = singleCaster;
	this->Targeting = true;
	this->TargetingSkill = skillId;
	this->RepeatRemaining = 0;
	if (!data->SpawnType.empty())
	{
		for (TechnoClass* unit : this->TargetingPool)
		{
			TechnoExt::ExtData* ext = unit ? TechnoExt::ExtMap.Find(unit) : nullptr;
			SkillStatus* unitStatus = ext ? ext->GetScript<SkillStatus>() : nullptr;
			if (unitStatus)
			{
				this->RepeatRemaining += unitStatus->GetReadyNextCount(skillId);
			}
		}
	}
	this->TargetingKind = targetKind;
	this->TargetingWaitRelease = true;
	this->SuppressNextClick = false;
	this->TargetClickCellValid = false;
	if (MouseClass* mouse = MouseClass::Instance)
	{
		mouse->UpdateCursor(MouseCursorType::Attack, false);
	}
}

void SkillUIManager::BeginPlacement(uint64_t skillId, TechnoClass* exclude)
{
	const SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data || data->Type != SkillType::Production
		|| data->ProductionMode != SkillProductionMode::Building)
	{
		return;
	}
	this->TargetingPool.clear();
	std::vector<TechnoClass*> candidates{};
	if (exclude && !this->TargetingPool.empty())
	{
		candidates = this->TargetingPool;
	}
	else
	{
		candidates = this->SelectedUnits.empty() ? this->ActiveUnits : this->SelectedUnits;
	}
	for (TechnoClass* unit : candidates)
	{
		if (!unit)
		{
			continue;
		}
		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
		SkillStatus* unitStatus = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (unitStatus && unitStatus->HasSkill(skillId)
			&& unitStatus->GetProductionReadyCount(skillId) > 0)
		{
			this->TargetingPool.push_back(unit);
		}
	}
	if (this->TargetingPool.empty() && this->Subject)
	{
		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(this->Subject);
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (status && status->HasSkill(skillId)
			&& status->GetProductionReadyCount(skillId) > 0)
		{
			this->TargetingPool.push_back(this->Subject);
		}
	}
	if (this->TargetingPool.empty())
	{
		return;
	}

	this->TargetingSingle = true;

	if (this->TargetingPool.size() > 1)
	{
		std::vector<TechnoClass*> available{};
		for (TechnoClass* unit : this->TargetingPool)
		{
			TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
			SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
			if (status && IsEligibleCaster(status, skillId))
			{
				available.push_back(unit);
			}
		}
		if (exclude && available.size() > 1)
		{
			available.erase(std::remove(available.begin(), available.end(), exclude), available.end());
		}
		if (available.empty())
		{
			return;
		}
		TechnoClass* chosen = nullptr;
		if (data->SelectCaster == SkillSelectCaster::Nearest)
		{
			CellStruct anchor{};
			if (this->Subject)
			{
				anchor = CellClass::Coord2Cell(this->Subject->GetCoords());
			}
			if (WWMouseClass* mouse = WWMouseClass::Instance)
			{
				if (CellClass* cell = MapClass::Instance->GetTargetCell(mouse->XY1))
				{
					anchor = cell->MapCoords;
				}
			}
			chosen = PickNearestCaster(available, anchor);
		}
		else
		{
			chosen = available[static_cast<size_t>(std::rand()) % available.size()];
		}
		this->TargetingPool.clear();
		if (chosen)
		{
			this->TargetingPool.push_back(chosen);
		}
	}

	this->Targeting = false;
	this->TargetingSkill = skillId;
	this->TargetingKind = 3;
	this->TargetingWaitRelease = true;
	this->SuppressNextClick = false;
	this->TargetClickCellValid = false;
	this->Visible = true;
	Debug::Log("[SkillUI] BeginPlacement skill=%llu units=%d\n",
		static_cast<unsigned long long>(skillId), static_cast<int>(this->TargetingPool.size()));
	this->PlacementMode = true;
	this->PlacementSkill = skillId;
	if (MouseClass* mouse = MouseClass::Instance)
	{
		mouse->UpdateCursor(MouseCursorType::Attack, false);
	}
}

void SkillUIManager::EndPlacement()
{
	this->PlacementMode = false;
	this->PlacementSkill = 0;
	this->EndTargeting();
}
void SkillUIManager::CancelTargeting()
{
	this->PlacementMode = false;
	this->PlacementSkill = 0;
	this->Targeting = false;
	this->TargetingSkill = 0;
	this->TargetingKind = 0;
	this->RepeatRemaining = 0;
	this->TargetingPool.clear();
	this->TargetingSingle = false;
	this->TargetingWaitRelease = true;
	this->TargetClickCellValid = false;
	if (MouseClass* mouse = MouseClass::Instance)
	{
		mouse->UpdateCursor(MouseCursorType::Default, false);
	}
}

void SkillUIManager::EndTargeting()
{
	this->Targeting = false;
	this->TargetingSkill = 0;
	this->TargetingKind = 0;
	this->RepeatRemaining = 0;
	this->TargetingPool.clear();
	this->TargetingSingle = false;
	this->TargetingWaitRelease = true;
	this->TargetClickCellValid = false;
	if (MouseClass* mouse = MouseClass::Instance)
	{
		mouse->UpdateCursor(MouseCursorType::Default, false);
	}
}
namespace
{
	std::vector<CellStruct> GetFoundationCells(BuildingTypeClass* type, const CellStruct& origin)
	{
		std::vector<CellStruct> cells{};
		if (!type)
		{
			return cells;
		}
		const int width = type->GetFoundationWidth();
		const int height = type->GetFoundationHeight(false);
		if (width <= 0 || height <= 0)
		{
			cells.push_back(origin);
			return cells;
		}
		for (int y = 0; y < height; ++y)
		{
			for (int x = 0; x < width; ++x)
			{
				const CellStruct offset = type->FoundationData
					? type->FoundationData[y * width + x]
					: CellStruct{ static_cast<short>(x), static_cast<short>(y) };
				cells.push_back(origin + offset);
			}
		}
		return cells;
	}

	bool IsHardBlockedCell(CellClass* pCell, HouseClass* owner, int baseHeight, int baseLevel, bool placeAnywhere)
	{
		if (!pCell)
		{
			return true;
		}
		if (placeAnywhere)
		{
			return false;
		}
		if (pCell->LandType == LandType::Water || pCell->LandType == LandType::Rock
			|| pCell->LandType == LandType::Wall)
		{
			return true;
		}
		if (baseHeight >= 0 && (pCell->Height != baseHeight || pCell->Level != baseLevel))
		{
			return true;
		}
		if (pCell->OverlayTypeIndex >= 0)
		{
			OverlayTypeClass* overlay = OverlayTypeClass::Array->GetItemOrDefault(pCell->OverlayTypeIndex);
			if (overlay && (overlay->Wall || overlay->Tiberium || overlay->Crate
				|| overlay->IsVeins || overlay->IsVeinholeMonster))
			{
				return true;
			}
		}
		if (TerrainClass* terrain = pCell->GetTerrain(false))
		{
			if (!(terrain->Type && terrain->Type->IsFlammable))
			{
				return true;
			}
		}
		for (ObjectClass* object = pCell->FirstObject; object; object = object->NextObject)
		{
			TechnoClass* techno = abstract_cast<TechnoClass*>(object);
			if (!techno || !techno->IsAlive || techno->InLimbo)
			{
				continue;
			}
			return true;
		}
		return false;
	}

	void DrawFoundationBlockers(BuildingTypeClass* type, CellStruct origin,
		HouseClass* owner, TacticalClass* tactical, DSurface* surface)
	{
		if (!type || !tactical || !surface)
		{
			return;
		}
		const std::vector<CellStruct> cells = GetFoundationCells(type, origin);
		CellClass* base = MapClass::Instance->TryGetCellAt(origin);
		const int baseHeight = base ? static_cast<int>(base->Height) : -1;
		const int baseLevel = base ? static_cast<int>(base->Level) : -1;
		std::vector<bool> hard{};
		hard.reserve(cells.size());
		bool anyHard = false;
		bool anySoft = false;
		for (const CellStruct& cell : cells)
		{
			CellClass* pCell = MapClass::Instance->TryGetCellAt(cell);
			const bool blocked = IsHardBlockedCell(pCell, owner, baseHeight, baseLevel, type->PlaceAnywhere);
			hard.push_back(blocked);
			anyHard = anyHard || blocked;
			if (!blocked && pCell)
			{
				if (pCell->GetTerrain(false))
				{
					anySoft = true;
				}
				for (ObjectClass* object = pCell->FirstObject; object; object = object->NextObject)
				{
					if (abstract_cast<TechnoClass*>(object))
					{
						anySoft = true;
					}
				}
			}
		}
		if (!type->PlaceAnywhere && !type->CanCreateHere(origin, owner) && !anyHard && !anySoft)
		{
			std::fill(hard.begin(), hard.end(), true);
			anyHard = true;
		}
		static CellStruct loggedOrigin{ -32768, -32768 };
		static bool loggedHard = false;
		if (origin.X != loggedOrigin.X || origin.Y != loggedOrigin.Y || anyHard != loggedHard)
		{
			loggedOrigin = origin;
			loggedHard = anyHard;
			Debug::Log("[SkillPreview] footprint type=%s origin=%d,%d cells=%d anyHard=%d\n",
				type->ID, origin.X, origin.Y,
				static_cast<int>(cells.size()), anyHard ? 1 : 0);
			for (size_t i = 0; i < cells.size(); ++i)
			{
				CellClass* pCell = MapClass::Instance->TryGetCellAt(cells[i]);
				Debug::Log("[SkillPreview] cell=%d,%d hard=%d land=%d overlay=%d flags=%X\n",
					cells[i].X, cells[i].Y, hard[i] ? 1 : 0,
					pCell ? static_cast<int>(pCell->LandType) : -1,
					pCell ? pCell->OverlayTypeIndex : -1,
					pCell ? pCell->OccupationFlags : 0);
			}
		}
		ColorStruct red{ 255, 0, 0 };
		ColorStruct green{ 0, 255, 0 };
		for (size_t i = 0; i < cells.size(); ++i)
		{
			CellClass* pCell = MapClass::Instance->TryGetCellAt(cells[i]);
			if (!pCell)
			{
				continue;
			}
			ColorStruct* color = hard[i] ? &red : &green;
			const CoordStruct base = CellClass::Cell2Coord(cells[i]);
const int cornerX[4] = { -128, 128, 128, -128 };
const int cornerY[4] = { -128, -128, 128, 128 };
const Point2D cornerSub[4] = { { 0, 0 }, { 255, 0 }, { 255, 255 }, { 0, 255 } };
Point2D pts[4];
for (int k = 0; k < 4; ++k)
{
	CoordStruct corner{ base.X + cornerX[k], base.Y + cornerY[k], pCell->GetFloorHeight(cornerSub[k]) };
	pts[k] = tactical->CoordsToClient(corner);
}
int minY = pts[0].Y;
int maxY = pts[0].Y;
for (int k = 1; k < 4; ++k)
{
	minY = std::min(minY, pts[k].Y);
	maxY = std::max(maxY, pts[k].Y);
}
std::vector<int> crossings{};
for (int y = minY; y <= maxY; ++y)
{
	crossings.clear();
	for (int k = 0; k < 4; ++k)
	{
		const int n = (k + 1) % 4;
		if ((pts[k].Y <= y && pts[n].Y > y) || (pts[n].Y <= y && pts[k].Y > y))
		{
			const double t = static_cast<double>(y - pts[k].Y) / static_cast<double>(pts[n].Y - pts[k].Y);
			crossings.push_back(static_cast<int>(pts[k].X + t * (pts[n].X - pts[k].X)));
		}
	}
	std::sort(crossings.begin(), crossings.end());
	for (size_t c = 0; c + 1 < crossings.size(); c += 2)
	{
		RectangleStruct row{ crossings[c], y, std::max(1, crossings[c + 1] - crossings[c]), 1 };
		surface->FillRectTrans(&row, color, 80);
	}
}
}
}
}
void SkillUIManager::DrawPlacementPreview()
{	static uint64_t previewLogSkill = 0;
	const uint64_t previewSkillNow = this->PlacementMode ? this->PlacementSkill : this->TargetingSkill;
	if (previewSkillNow != previewLogSkill)
	{
		previewLogSkill = previewSkillNow;
		Debug::Log("[SkillPreview] enter placement=%d targeting=%d skill=%llu\n",
			this->PlacementMode ? 1 : 0, this->Targeting ? 1 : 0,
			static_cast<unsigned long long>(previewSkillNow));
	}
	if (!this->PlacementMode && !this->Targeting)
	{
		return;
	}

	const uint64_t skillId = this->PlacementMode
		? this->PlacementSkill : this->TargetingSkill;
	const SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	std::string buildingType = !data ? std::string() :
		(!data->ProductionBuildingType.empty()
			? data->ProductionBuildingType : data->SpawnType);
	if (!data || buildingType.empty())
	{
		return;
	}

	if (!this->PlacementMode && data->SpawnType.empty())
	{
		return;
	}

	const SkillStageData* previewStage = nullptr;
	if (data)
	{
		if (!data->Cast.SpawnUnitPreviewSHP.empty())
		{
			previewStage = &data->Cast;
		}
		else if (!data->Channel.SpawnUnitPreviewSHP.empty())
		{
			previewStage = &data->Channel;
		}
		else if (!data->Windup.SpawnUnitPreviewSHP.empty())
		{
			previewStage = &data->Windup;
		}
	}
	TechnoTypeClass* previewType = TechnoTypeClass::Find(buildingType.c_str());
	BuildingTypeClass* type = BuildingTypeClass::Find(buildingType.c_str());
	bool customDrawn = false;
	if (previewStage)		Debug::Log("[SkillPreview] configured file=%s\n",
			previewStage->SpawnUnitPreviewSHP.c_str());
	if (previewStage)
	{
		Debug::Log("[SkillPreview] load file=%s\n",
			previewStage->SpawnUnitPreviewSHP.c_str());		SHPStruct* previewImage = FileSystem::LoadSHPFile(
			previewStage->SpawnUnitPreviewSHP.c_str());
		if (!previewImage)
		{
			Debug::Log("[SkillPreview] SpawnUnitPreviewSHP [%s] not found\n",
				previewStage->SpawnUnitPreviewSHP.c_str());
			return;
		}
		WWMouseClass* mouse = WWMouseClass::Instance;
		TacticalClass* tactical = TacticalClass::Instance;
		HouseClass* owner = HouseClass::CurrentPlayer;
		if (!mouse || !tactical || !owner)
		{
			return;
		}
		Point2D mousePoint{};
		if (!mouse->GetCoords(&mousePoint))
		{
			return;
		}
		const CoordStruct world = tactical->ClientToCoords(mousePoint);
		const CellStruct cell = CellClass::Coord2Cell(world);
		CellClass* pCell = MapClass::Instance->GetCellAt(cell);
		if (!pCell)
		{
			return;
		}
		const CellStruct origin = PlacementManager::GetBuildingAnchor(type, cell);
		const int frames = std::max(1, static_cast<int>(previewImage->Frames));
		const int low = std::clamp(previewStage->PreviewLow, 0, frames - 1);
		const int high = std::clamp(previewStage->PreviewHigh, low, frames - 1);
		static const SHPStruct* animImage = nullptr;
		static int animFrame = 0;
		static int animTimer = 0;
		if (animImage != previewImage)
		{
			animImage = previewImage;
			animFrame = 0;
			animTimer = 0;
		}
		if (++animTimer >= std::max(1, previewStage->AnimRate))
		{
			animTimer = 0;
			animFrame = (animFrame + 1) % (high - low + 1);
		}
		const int frame = low + animFrame;
		ConvertClass* palette = previewStage->SpawnUnitPreviewPalette.empty()
			? nullptr : GetPanelPalette(previewStage->SpawnUnitPreviewPalette);
		if (!palette)
		{
			DynamicVectorClass<ColorScheme*>* palettes = previewType->Palette;
			const int colorIndex = owner->ColorSchemeIndex;
			ColorScheme* scheme = palettes
				? palettes->Items[colorIndex] : ColorScheme::Array->Items[colorIndex];
			palette = scheme ? scheme->LightConvert : nullptr;
		}
		if (!palette)
		{
			return;
		}
		const BlitterFlags flags = BlitterFlags::TransLucent75
			| BlitterFlags::Centered | BlitterFlags::Nonzero | BlitterFlags::MultiPass;
		RectangleStruct rect = DSurface::Temp->GetRect();
		rect.Height -= 32;
		Point2D point = tactical->CoordsToClient(
			CellClass::Cell2Coord(origin, 1 + pCell->GetFloorHeight(Point2D::Empty)));
		point.Y -= 15;
		DSurface::Temp->DrawSHP(palette, previewImage, frame, &point, &rect, flags,
			0, 0, ZGradient::Ground, 1000, 0, nullptr, 0, 0, 0);
		customDrawn = true;
	}
	if (!type)
	{
		if (customDrawn)
		{
			return;
		}
		TechnoTypeClass* spawnType = TechnoTypeClass::Find(buildingType.c_str());
		if (!spawnType)
		{
			return;
		}
		SHPStruct* image = spawnType->GetImage();
		WWMouseClass* mouse = WWMouseClass::Instance;
		TacticalClass* tactical = TacticalClass::Instance;
		HouseClass* owner = HouseClass::CurrentPlayer;
		if (!mouse || !tactical || !owner)
		{
			return;
		}
		Point2D mousePoint{};
		if (!mouse->GetCoords(&mousePoint))
		{
			return;
		}
		const CoordStruct world = tactical->ClientToCoords(mousePoint);
		const CellStruct cell = CellClass::Coord2Cell(world);
		CellClass* pCell = MapClass::Instance->GetCellAt(cell);
		if (!pCell)
		{
			return;
		}
		int frame = 0;
		const BlitterFlags flags = BlitterFlags::TransLucent75
			| BlitterFlags::Centered | BlitterFlags::Nonzero | BlitterFlags::MultiPass;
		RectangleStruct rect = DSurface::Temp->GetRect();
		rect.Height -= 32;
		Point2D point = tactical->CoordsToClient(
			CellClass::Cell2Coord(cell, 1 + pCell->GetFloorHeight(Point2D::Empty)));
		point.Y -= 15;
		const int colorIndex = owner->ColorSchemeIndex;
		ConvertClass* palette = nullptr;
		DynamicVectorClass<ColorScheme*>* palettes = spawnType->Palette;
		ColorScheme* scheme = palettes
			? palettes->Items[colorIndex] : ColorScheme::Array->Items[colorIndex];
		palette = scheme ? scheme->LightConvert : nullptr;
		if (!palette)
		{
			return;
		}
		DSurface::Temp->DrawSHP(palette, image, frame, &point, &rect, flags,
			0, 0, ZGradient::Ground, 1000, 0, nullptr, 0, 0, 0);
		return;
	}	if (!type)
	{
		return;
	}

	WWMouseClass* mouse = WWMouseClass::Instance;
	TacticalClass* tactical = TacticalClass::Instance;
	HouseClass* owner = HouseClass::CurrentPlayer;
	if (!mouse || !tactical || !owner)
	{
		return;
	}

	Point2D mousePoint{};
	if (!mouse->GetCoords(&mousePoint))
	{
		return;
	}

	const CoordStruct world = tactical->ClientToCoords(mousePoint);
	const CellStruct cell = CellClass::Coord2Cell(world);
	CellClass* pCell = MapClass::Instance->GetCellAt(cell);
	if (!pCell)
	{
		return;
	}

		const CellStruct origin = PlacementManager::GetBuildingAnchor(type, cell);
		DrawFoundationBlockers(type, origin, owner, tactical, DSurface::Temp);
		if (customDrawn)
		{
			return;
		}

SHPStruct* image = type->LoadBuildup();
	int frame = 0;
	if (image)
	{
		frame = std::max(0, static_cast<int>(image->Frames / 2) - 1);
	}
	else
	{
		image = type->GetImage();
	}
	if (!image)
	{
		return;
	}

	const BlitterFlags flags = BlitterFlags::TransLucent75
		| BlitterFlags::Centered | BlitterFlags::Nonzero | BlitterFlags::MultiPass;
	RectangleStruct rect = DSurface::Temp->GetRect();
	rect.Height -= 32;
	Point2D point = tactical->CoordsToClient(
		CellClass::Cell2Coord(origin, 1 + pCell->GetFloorHeight(Point2D::Empty)));
	point.Y -= 15;

	const int colorIndex = owner->ColorSchemeIndex;
	DynamicVectorClass<ColorScheme*>* palettes = type->Palette;
	ColorScheme* scheme = palettes
		? palettes->Items[colorIndex] : ColorScheme::Array->Items[colorIndex];
	ConvertClass* palette = scheme ? scheme->LightConvert : nullptr;
	if (!palette)
	{
		return;
	}
	DSurface::Temp->DrawSHP(palette, image, frame, &point, &rect, flags,
		0, 0, ZGradient::Ground, 1000, 0, nullptr, 0, 0, 0);
}
void SkillUIManager::DrawRangeCircles()
{
	if (!this->Visible)
	{
		return;
	}

	const SkillTypeData* skill = nullptr;
	std::vector<TechnoClass*> units{};
	if (this->Targeting)
	{
		skill = SkillTypeRegistry::Get(this->TargetingSkill);
		units = this->TargetingPool;
	}
	else if (this->CurrentButton && this->CurrentButton->IsHovering
		&& this->CurrentButton->Button
		&& this->CurrentButton->Button->Action == CommandAction::CastSkill)
	{
		skill = SkillTypeRegistry::Get(this->CurrentButton->Button->SkillId);
		const std::vector<TechnoClass*>& rangeUnits =
			this->SelectedUnits.empty() ? this->ActiveUnits : this->SelectedUnits;
		for (TechnoClass* unit : rangeUnits)
		{
			TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
			SkillStatus* unitStatus = ext ? ext->GetScript<SkillStatus>() : nullptr;
			if (unitStatus && unitStatus->HasSkill(this->CurrentButton->Button->SkillId))
			{
				units.push_back(unit);
			}
		}
	}

	if (!skill || skill->Type == SkillType::Self || skill->GlobalRange)
	{
		return;
	}

	TacticalClass* tactical = TacticalClass::Instance;
	DSurface* surface = DSurface::Composite;
	if (!tactical || !surface)
	{
		return;
	}

	const int fullSegments = 96;
	auto drawArc = [&](const CoordStruct& center, int radius, double from, double to, COLORREF color)
	{
		const double span = to - from;
		if (radius <= 0 || span <= 0.0)
		{
			return;
		}

		const int segments = std::max(2, static_cast<int>(std::ceil(fullSegments * span / (2.0 * 3.14159265358979323846))));
		Point2D previous{};
		bool hasPrevious = false;
		for (int i = 0; i <= segments; ++i)
		{
			const double angle = from + span * static_cast<double>(i) / segments;
			CoordStruct point = center;
			point.X += static_cast<int>(std::cos(angle) * radius);
			point.Y += static_cast<int>(std::sin(angle) * radius);

			Point2D screen{};
			if (tactical->CoordsToClient(point, &screen))
			{
				if (hasPrevious)
				{
					surface->DrawLine(&previous, &screen, color);
				}
				previous = screen;
				hasPrevious = true;
			}
			else
			{
				hasPrevious = false;
			}
		}
	};

	auto drawCircle = [&](const CoordStruct& center, int radius, COLORREF color)
	{
		drawArc(center, radius, 0.0, 2.0 * 3.14159265358979323846, color);
	};

	const double twoPi = 2.0 * 3.14159265358979323846;
	if (skill->RangeCircle && skill->Range > 0 && !units.empty())
	{
		const int radius = skill->Range * 256;
		const double diameter = static_cast<double>(radius) * 2.0;
		const COLORREF color = Drawing::RGB_To_Int(255, 0, 0);

		std::vector<CoordStruct> centers{};
		for (TechnoClass* unit : units)
		{
			if (!unit)
			{
				continue;
			}

			const CoordStruct center = unit->GetCoords();
			bool duplicate = false;
			for (const CoordStruct& existing : centers)
			{
				const double dx = static_cast<double>(center.X - existing.X);
				const double dy = static_cast<double>(center.Y - existing.Y);
				if (dx * dx + dy * dy < 1.0)
				{
					duplicate = true;
					break;
				}
			}
			if (!duplicate)
			{
				centers.push_back(center);
			}
		}

		if (!skill->RangeCircleCombine)
		{
			for (const CoordStruct& center : centers)
			{
				drawCircle(center, radius, color);
			}
		}
		else
		{
		RangeCircleCache& cache = g_RangeCircleCache;
		bool keyChanged = cache.SkillId != skill->Id || cache.Radius != radius
			|| cache.Centers.size() != centers.size();
		bool centersChanged = keyChanged;
		if (!centersChanged)
		{
			for (size_t i = 0; i < centers.size(); ++i)
			{
				const double dx = static_cast<double>(centers[i].X - cache.Centers[i].X);
				const double dy = static_cast<double>(centers[i].Y - cache.Centers[i].Y);
				if (dx * dx + dy * dy > 4.0)
				{
					centersChanged = true;
					break;
				}
			}
		}

		if (keyChanged || centersChanged || cache.Cooldown <= 0)
		{
			cache.SkillId = skill->Id;
			cache.Radius = radius;
			cache.Centers = centers;
			cache.Cooldown = 10;
			cache.Arcs.clear();

			if (centers.size() == 1)
			{
				cache.Arcs.push_back(RangeCircleArc{ centers.front(), 0.0, twoPi });
			}
			else if (centers.size() > 1)
			{
				std::vector<std::vector<size_t>> neighbors(centers.size());
				if (centers.size() <= 8)
				{
					for (size_t i = 0; i < centers.size(); ++i)
					{
						for (size_t j = 0; j < centers.size(); ++j)
						{
							if (i != j)
							{
								neighbors[i].push_back(j);
							}
						}
					}
				}
				else
				{
					const int bucketSize = std::max(1, static_cast<int>(diameter));
					std::map<std::pair<int, int>, std::vector<size_t>> grid{};
					auto bucketOf = [bucketSize](const CoordStruct& p)
					{
						return std::make_pair(
							static_cast<int>(std::floor(static_cast<double>(p.X) / bucketSize)),
							static_cast<int>(std::floor(static_cast<double>(p.Y) / bucketSize)));
					};
					for (size_t i = 0; i < centers.size(); ++i)
					{
						grid[bucketOf(centers[i])].push_back(i);
					}
					for (size_t i = 0; i < centers.size(); ++i)
					{
						const auto [bx, by] = bucketOf(centers[i]);
						for (int ox = -1; ox <= 1; ++ox)
						{
							for (int oy = -1; oy <= 1; ++oy)
							{
								auto it = grid.find({ bx + ox, by + oy });
								if (it == grid.end())
								{
									continue;
								}
								for (size_t j : it->second)
								{
									if (i != j)
									{
										neighbors[i].push_back(j);
									}
								}
							}
						}
					}
				}

				for (size_t i = 0; i < centers.size(); ++i)
				{
					const CoordStruct center = centers[i];
					std::vector<std::pair<double, double>> covered{};
					for (size_t j : neighbors[i])
					{
						const double dx = static_cast<double>(centers[j].X - center.X);
						const double dy = static_cast<double>(centers[j].Y - center.Y);
						const double distance = std::sqrt(dx * dx + dy * dy);
						if (distance < 1.0 || distance >= diameter)
						{
							continue;
						}

						const double ratio = std::clamp(distance / diameter, -1.0, 1.0);
						const double theta = std::atan2(dy, dx);
						const double alpha = std::acos(ratio);
						double start = theta - alpha;
						double end = theta + alpha;
						while (start < 0.0) { start += twoPi; end += twoPi; }
						while (start >= twoPi) { start -= twoPi; end -= twoPi; }
						if (end <= twoPi)
						{
							covered.emplace_back(start, end);
						}
						else
						{
							covered.emplace_back(start, twoPi);
							covered.emplace_back(0.0, end - twoPi);
						}
					}

					std::sort(covered.begin(), covered.end());
					std::vector<std::pair<double, double>> merged{};
					for (const auto& interval : covered)
					{
						if (merged.empty() || interval.first > merged.back().second)
						{
							merged.push_back(interval);
						}
						else if (interval.second > merged.back().second)
						{
							merged.back().second = interval.second;
						}
					}

					if (merged.size() == 1
						&& merged.front().first <= 1.0e-6
						&& merged.front().second >= twoPi - 1.0e-6)
					{
						continue;
					}

					double cursor = 0.0;
					for (const auto& interval : merged)
					{
						if (interval.first > cursor)
						{
							cache.Arcs.push_back(RangeCircleArc{ center, cursor, interval.first });
						}
						cursor = std::max(cursor, interval.second);
					}
					if (cursor < twoPi)
					{
						cache.Arcs.push_back(RangeCircleArc{ center, cursor, twoPi });
					}
				}
			}
		}
		else if (cache.Cooldown > 0)
		{
			--cache.Cooldown;
		}

		for (const RangeCircleArc& arc : cache.Arcs)
		{
			drawArc(arc.Center, radius, arc.From, arc.To, color);
		}
		}
	}

	if (this->Targeting && skill->PreviewRange > 0)
	{
		if (WWMouseClass* mouse = WWMouseClass::Instance)
		{
			Point2D point{};
			if (mouse->GetCoords(&point))
			{
				const CoordStruct world = tactical->ClientToCoords(point);
				const CellStruct cell = CellClass::Coord2Cell(world);
				const CoordStruct center = CellClass::Cell2Coord(cell);
				drawCircle(center, skill->PreviewRange * 256, Drawing::RGB_To_Int(255, 255, 0));
			}
		}
	}
}void SkillUIManager::CancelTargetingAndPending()
{
	for (TechnoClass* unit : this->TargetingPool)
	{
		if (!unit)
		{
			continue;
		}

		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
		if (!ext)
		{
			continue;
		}

		if (SkillStatus* status = ext->GetScript<SkillStatus>())
		{
			status->CancelPendingCast();
		}
	}

	this->CancelTargeting();
}
bool SkillUIManager::IsTargeting() const
{
	return this->Targeting || this->PlacementMode;
}

bool SkillUIManager::ConsumeSuppressClick()
{
	const bool value = this->SuppressNextClick;
	this->SuppressNextClick = false;
	return value;
}

void SkillUIManager::ProcessTargetingInput()
{
	if (!this->Targeting && !this->PlacementMode)
	{
		return;
	}

	static bool leftWasDown = false;
	static bool rightWasDown = false;
	static bool rightDragging = false;
	static Point2D rightStart{};

	if (this->PlacementMode)
	{
		const bool escDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
		const bool rmbDown = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
		if (escDown || (rmbDown && !rightWasDown))
		{
			rightWasDown = rmbDown;
			this->EndPlacement();
			return;
		}
		rightWasDown = rmbDown;

		const bool lmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
		if (this->TargetingWaitRelease)
		{
			if (!lmbDown)
			{
				this->TargetingWaitRelease = false;
			}
			leftWasDown = lmbDown;
			return;
		}

		if (lmbDown && !leftWasDown)
		{
			const bool shiftHeld = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
			TechnoClass* used = nullptr;
			CellStruct cell{};
			bool haveCell = false;
			if (this->TargetClickCellValid)
			{
				cell = this->TargetClickCell;
				this->TargetClickCellValid = false;
				haveCell = true;
			}
			else if (WWMouseClass* mouse = WWMouseClass::Instance)
			{
				if (CellClass* targetCell = MapClass::Instance->GetTargetCell(mouse->XY1))
				{
					cell = targetCell->MapCoords;
					haveCell = true;
				}
			}
			if (haveCell)
			{
				Debug::Log("[SkillPlacement] click release skill=%llu cell=%d,%d casters=%d shift=%d\n",
					static_cast<unsigned long long>(this->PlacementSkill),
					cell.X, cell.Y, static_cast<int>(this->TargetingPool.size()),
					(GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0 ? 1 : 0);
				const SkillTypeData* placementSkill =
					SkillTypeRegistry::Get(this->PlacementSkill);
				std::vector<TechnoClass*> casters = this->TargetingPool;
				FilterCasterUnits(placementSkill, casters, cell);
				for (TechnoClass* unit : casters)
				{
					if (!unit)
					{
						continue;
					}
					TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
					SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
					if (status)
					{
						if (!used)
						{
							used = unit;
						}
						status->RequestPlaceProduction(this->PlacementSkill, cell);
					}
				}
			}
			this->SuppressNextClick = true;
			if (shiftHeld && used)
			{
				this->BeginPlacement(this->PlacementSkill, used);
				if (this->TargetingPool.empty())
				{
					this->EndPlacement();
				}
			}
			else
			{
				this->EndPlacement();
			}
		}
		leftWasDown = lmbDown;
		return;
	}


	if (this->IsMouseOver())
	{
		leftWasDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
		return;
	}

	if (GetAsyncKeyState(VK_ESCAPE) & 0x8000)
	{
		this->CancelTargetingAndPending();
		return;
	}

	const bool rightDown = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
	if (rightDown && !rightWasDown)
	{
		rightDragging = false;
		rightWasDown = true;
		if (WWMouseClass* mouse = WWMouseClass::Instance)
		{
			mouse->GetCoords(&rightStart);
			if (MouseClass* mouseClass = MouseClass::Instance)
			{
				unsigned char* raw = reinterpret_cast<unsigned char*>(mouseClass);
				*reinterpret_cast<int*>(raw + 0x5550) = rightStart.X;
				*reinterpret_cast<int*>(raw + 0x5554) = rightStart.Y;
				raw[0x5558] = 1;
			}
		}
	}
	if (rightDown)
	{
		if (WWMouseClass* mouse = WWMouseClass::Instance)
		{
			Point2D current{};
			if (mouse->GetCoords(&current)
				&& (std::abs(current.X - rightStart.X) > 4
					|| std::abs(current.Y - rightStart.Y) > 4))
			{
				rightDragging = true;
			}
			if (rightDragging)
			{
				Point2D* camera = reinterpret_cast<Point2D*>(0x00886FA0);
				int point[2] = { current.X - camera->X, current.Y - camera->Y };
				reinterpret_cast<void(__thiscall*)(void*, int*)>(0x00693440)(
					MouseClass::Instance, point);
				Debug::Log("[SkillDrag] call 693440 point=%d,%d\n", point[0], point[1]);
			}
		}
		return;
	}
	if (rightWasDown)
	{
		rightWasDown = false;
		if (MouseClass* mouseClass = MouseClass::Instance)
		{
			reinterpret_cast<unsigned char*>(mouseClass)[0x5558] = 0;
		}
		if (!rightDragging)
		{
			this->CancelTargeting();
			return;
		}
		rightDragging = false;
		this->TargetingWaitRelease = true;
	}

	const bool leftDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
	if (this->TargetingWaitRelease)
	{
		if (!leftDown)
		{
			this->TargetingWaitRelease = false;
		}
		leftWasDown = leftDown;
		return;
	}

	if (leftDown && !leftWasDown)
	{
		CellStruct cell{};
		bool haveCell = false;
		if (this->TargetClickCellValid)
		{
			cell = this->TargetClickCell;
			this->TargetClickCellValid = false;
			haveCell = true;
		}
		else if (WWMouseClass* mouse = WWMouseClass::Instance)
		{
			if (CellClass* targetCell = MapClass::Instance->GetTargetCell(mouse->XY1))
			{
				cell = targetCell->MapCoords;
				haveCell = true;
			}
		}
		if (!haveCell)
		{
			return;
		}

		const SkillTypeData* data = SkillTypeRegistry::Get(this->TargetingSkill);
		TechnoClass* selfCaster = nullptr;
		uint8_t kind = this->TargetingKind;
		CellClass* pCell = MapClass::Instance->GetCellAt(cell);
		TargetClass target{};
		if (kind == 2 || kind == 3)
		{
			ObjectClass* object = pCell ? pCell->GetContent() : nullptr;
			if (object)
			{
				TechnoClass* objectTechno = abstract_cast<TechnoClass*>(object);
				bool clickedCaster = false;
				for (TechnoClass* unit : this->TargetingPool)
				{
					if (unit == objectTechno)
					{
						clickedCaster = true;
						break;
					}
				}
				if (!clickedCaster)
				{
					for (TechnoClass* unit : this->SelectedUnits)
					{
						if (unit == objectTechno)
						{
							clickedCaster = true;
							break;
						}
					}
				}
				if (clickedCaster && data)
				{
					if (!data->UseOnSelf)
					{
						PlaySkillFailSound(data);
						this->TargetingWaitRelease = true;
						this->SuppressNextClick = true;
						leftWasDown = leftDown;
						return;
					}
					selfCaster = objectTechno;
					kind = 2;
					target = TargetClass(objectTechno);
				}
				else
				{
					TechnoClass* caster = this->TargetingPool.empty()
						? this->Subject
						: this->TargetingPool.front();
					TechnoExt::ExtData* casterExt = caster ? TechnoExt::ExtMap.Find(caster) : nullptr;
					SkillStatus* casterStatus = casterExt ? casterExt->GetScript<SkillStatus>() : nullptr;
					if (!casterStatus || !casterStatus->IsValidTarget(this->TargetingSkill, object))
					{
						Debug::Log("[SkillUI] invalid target for skill\n");
						leftWasDown = leftDown;
						return;
					}

					kind = 2;
					target = TargetClass(object);
				}
			}
			else if (kind == 3)
			{
				kind = 1;
				target = TargetClass(cell);
			}
			else
			{
				leftWasDown = leftDown;
				return;
			}
		}
		else
		{
			kind = 1;
			target = TargetClass(cell);
		}

		std::vector<TechnoClass*> casters{};
		Debug::Log("[SkillTarget] click skill=%llu single=%d pool=%d units=%d\n",
			static_cast<unsigned long long>(this->TargetingSkill),
			this->TargetingSingle ? 1 : 0,
			static_cast<int>(this->TargetingPool.size()),
			static_cast<int>(this->TargetingPool.size()));
		if (this->TargetingSingle)
		{
			TechnoClass* chosen = ChooseCasterFromPool(data, this->TargetingPool, cell, nullptr);
			if (!chosen)
			{
				if (RetargetPendingCasters(data, this->TargetingPool, kind, cell, target))
				{
					this->TargetingWaitRelease = true;
					this->SuppressNextClick = true;
					return;
				}
				PlaySkillFailSound(data);
				this->TargetingWaitRelease = true;
				this->SuppressNextClick = true;
				return;
			}
			casters.push_back(chosen);
		}
		else
		{
			casters = this->TargetingPool;
			if (kind != 0)
			{
				FilterCasterUnits(data, casters, cell);
			}
		}
		Debug::Log("[SkillTarget] casters=%d\n", static_cast<int>(casters.size()));
			if (casters.empty())
			{
				if (RetargetPendingCasters(data, this->TargetingPool, kind, cell, target))
				{
					this->TargetingWaitRelease = true;
					this->SuppressNextClick = true;
					return;
				}
				PlaySkillFailSound(data);
				this->TargetingWaitRelease = true;
				this->SuppressNextClick = true;
				return;
			}
		Debug::Log("[SkillPlacement] target click skill=%llu cell=%d,%d kind=%d casters=%d shift=%d\n",
			static_cast<unsigned long long>(this->TargetingSkill), cell.X, cell.Y,
			static_cast<int>(kind), static_cast<int>(casters.size()),
			(GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0 ? 1 : 0);
		bool raised = false;
		for (TechnoClass* unit : casters)
		{
			TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
			SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
			if (!IsEligibleCaster(status, this->TargetingSkill))
			{
				continue;
			}

			CellStruct castCell = cell;
			AbstractClass* castTarget = kind == 2
				? static_cast<AbstractClass*>(pCell->GetContent())
				: static_cast<AbstractClass*>(pCell);
			uint8_t castKind = kind;
			if (selfCaster && unit == selfCaster)
			{
				castKind = 0;
				castCell = CellClass::Coord2Cell(unit->GetCoords());
				castTarget = unit;
			}
			SkillCastEvent::Raise(unit, this->TargetingSkill,
				static_cast<SkillCastEvent::TargetKind>(castKind), castCell, castTarget);
			raised = true;
		}
		if (!raised)
		{
			if (RetargetPendingCasters(data, this->TargetingPool, kind, cell, target))
			{
				this->TargetingWaitRelease = true;
				this->SuppressNextClick = true;
				return;
			}
			PlaySkillFailSound(data);
			this->TargetingWaitRelease = true;
			this->SuppressNextClick = true;
			return;
		}
		this->SuppressNextClick = true;
		const bool shiftHeld = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
		const SkillTypeData* keepSkill = SkillTypeRegistry::Get(this->TargetingSkill);
		const bool hasNextCaster = keepSkill
			&& ChooseCasterFromPool(keepSkill, this->TargetingPool, cell, nullptr) != nullptr;
		bool keepTargeting = shiftHeld || (data && data->Repeat);
		if (!keepTargeting)
		{
			this->EndTargeting();
		}
		else
		{
			this->TargetingWaitRelease = true;
			if (MouseClass* mouse = MouseClass::Instance)
	{
		mouse->UpdateCursor(MouseCursorType::Attack, false);
	}
		}
	}

	leftWasDown = leftDown;
}

void SkillUIManager::Back()
{
	if (this->ActiveOverrides.empty())
	{
		this->UnitDirty = true;
		return;
	}
	Debug::Log("[SkillSet] back overrides=%d\n",
		static_cast<int>(this->ActiveOverrides.size()));
	this->ActiveOverrides.pop_back();
	this->UnitDirty = true;
}

bool SkillUIManager::IsMouseOver() const
{
	WWMouseClass* mouse = WWMouseClass::Instance;
	if (!mouse)
	{
		return false;
	}

	Point2D point{};
	if (!mouse->GetCoords(&point))
	{
		return false;
	}

	if (this->Visible && this->UnitPanel.Bar
		&& point.X >= this->BarX && point.X < this->BarX + this->BarW
		&& point.Y >= this->BarY && point.Y < this->BarY + this->BarH)
	{
		return true;
	}

	if (this->ExtraPanel.Bar && !this->ExtraPanel.Bar->Disabled
		&& point.X >= this->ExtraPanel.Bar->X
		&& point.X < this->ExtraPanel.Bar->X + this->ExtraPanel.Bar->Width
		&& point.Y >= this->ExtraPanel.Bar->Y
		&& point.Y < this->ExtraPanel.Bar->Y + this->ExtraPanel.Bar->Height)
	{
		return true;
	}

	for (const SkillPanel& panel : this->TypedPanels)
	{
		if (panel.Bar && !panel.Bar->Disabled
			&& point.X >= panel.Bar->X
			&& point.X < panel.Bar->X + panel.Bar->Width
			&& point.Y >= panel.Bar->Y
			&& point.Y < panel.Bar->Y + panel.Bar->Height)
		{
			return true;
		}
	}

	for (const SkillPanel& panel : this->GlobalPanels)
	{
		if (panel.Bar && !panel.Bar->Disabled
			&& point.X >= panel.Bar->X
			&& point.X < panel.Bar->X + panel.Bar->Width
			&& point.Y >= panel.Bar->Y
			&& point.Y < panel.Bar->Y + panel.Bar->Height)
		{
			return true;
		}
	}

	return false;
}

void SkillUIManager::OnGScreenRender(EventSystem* sender, Event e, void* args)
{
	if (args == EventArgsLate)
	{
		try
		{
			SkillUIManager::Instance.DrawRangeCircles();
			SkillUIManager::Instance.DrawPlacementPreview();
		}
		catch (...)
		{
		}
		return;
	}

	try
	{
		const auto uiStart = std::chrono::steady_clock::now();
		SkillUIManager::Instance.Update();
		SkillPerf::UIUpdateUs += static_cast<uint64_t>(
			std::chrono::duration_cast<std::chrono::microseconds>(
				std::chrono::steady_clock::now() - uiStart).count());
		SkillUIManager::Instance.ProcessHotkeys();
	}
	catch (const std::exception& ex)
	{
		Debug::Log("[SkillUI] Update exception: %s\n", ex.what());
		SkillUIManager::Instance.Hide();
	}
	catch (...)
	{
		Debug::Log("[SkillUI] Update unknown exception\n");
		SkillUIManager::Instance.Hide();
	}
}
