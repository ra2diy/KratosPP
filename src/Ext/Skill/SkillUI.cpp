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
#include <Common/INI/INI.h>
#include <Common/INI/INIBufferManager.h>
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

	void ClearGadgetReferences(GadgetClass* gadget)
	{
		if (!gadget)
		{
			return;
		}
		GadgetClass*& currentOver = *reinterpret_cast<GadgetClass**>(0x8B3E94);
		if (currentOver == gadget)
		{
			currentOver = nullptr;
		}
		if (SkillUIManager::Instance.CurrentButton
			== reinterpret_cast<SkillButton*>(gadget))
		{
			SkillUIManager::Instance.CurrentButton = nullptr;
		}
	}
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

void SkillUIManager::RemoveButtonSubscriptions(SkillButton* button)
{
	if (!button)
	{
		return;
	}
	for (auto unitIt = this->Subscriptions.begin(); unitIt != this->Subscriptions.end();)
	{
		for (auto skillIt = unitIt->second.begin(); skillIt != unitIt->second.end();)
		{
			auto& refs = skillIt->second;
			refs.erase(std::remove_if(refs.begin(), refs.end(),
				[&](const SubscriptionRef& ref) { return ref.Button == button; }),
				refs.end());
			skillIt = refs.empty() ? unitIt->second.erase(skillIt) : std::next(skillIt);
		}
		unitIt = unitIt->second.empty() ? this->Subscriptions.erase(unitIt) : std::next(unitIt);
	}
}

void SkillUIManager::SyncButtonSubscriptions(SkillButton* button)
{
	if (!button || !button->Panel || !button->Button
		|| button->Button->Action != CommandAction::CastSkill
		|| !button->Button->SkillId)
	{
		this->RemoveButtonSubscriptions(button);
		return;
	}
	this->RemoveButtonSubscriptions(button);
	const uint64_t panelId = this->EnsurePanelId(*button->Panel);
	for (TechnoClass* unit : button->Units)
	{
		if (!unit)
		{
			continue;
		}
		auto& refs = this->Subscriptions[unit][button->Button->SkillId];
		const bool exists = std::any_of(refs.begin(), refs.end(),
			[&](const SubscriptionRef& ref) { return ref.Button == button; });
		if (!exists)
		{
			refs.push_back(SubscriptionRef{ panelId, button->Panel->Group, button });
		}
	}
}

void SkillUIManager::RegisterPanelSubscriptions(SkillPanel& panel)
{
	if (!panel.Set)
	{
		return;
	}
	this->EnsurePanelId(panel);
	this->UnregisterPanelSubscriptions(panel);
	for (SkillButton* button : panel.Buttons)
	{
		this->SyncButtonSubscriptions(button);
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
		OnSkillChanged(report.Unit, report.SkillId, report.Structural);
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

void SkillUIManager::OnSkillChanged(TechnoClass* unit, uint64_t skillId, bool structural)
{
	if (!unit || !skillId)
	{
		return;
	}
	TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
	SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
	if (!status)
	{
		return;
	}
	if (!status->HasSkill(skillId))
	{
		auto& contributions = SkillUIManager::Instance.Contributions;
		contributions.erase(
			std::remove_if(contributions.begin(), contributions.end(),
				[&](const SkillContribution& item)
				{
					return item.Unit == unit && item.SkillId == skillId;
				}),
			contributions.end());
		auto it = SkillUIManager::Instance.ButtonsBySkill.find(skillId);
		if (it != SkillUIManager::Instance.ButtonsBySkill.end())
		{
			std::vector<SkillButton*> buttons = it->second;
			for (SkillButton* button : buttons)
			{
				if (!button || !button->Button || button->Button->SkillId != skillId)
				{
					continue;
				}
				button->Units.erase(
					std::remove(button->Units.begin(), button->Units.end(), unit),
					button->Units.end());
				SkillUIManager::Instance.ReindexButtonUnits(button);
				button->RemoveContribution(unit);
			}
		}
		if (SkillUIManager::Instance.Targeting
			|| SkillUIManager::Instance.PlacementMode)
		{
			const bool affectsTarget = skillId == 0
				|| skillId == SkillUIManager::Instance.TargetingSkill;
			if (affectsTarget)
			{
				auto& pool = SkillUIManager::Instance.TargetingPool;
				pool.erase(std::remove(pool.begin(), pool.end(), unit), pool.end());
				if (pool.empty())
				{
					SkillUIManager::Instance.CancelTargetingAndPending();
				}
				else
				{
					SkillUIManager::Instance.RefreshTargetingCounters();
				}
			}
		}
		if (structural)
		{
			SkillUIManager::Instance.RefreshLocalCandidatesForUnit(unit);
		}
		return;
	}
	SkillRuntime* runtime = status->GetRuntime(skillId);
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!runtime || !data)
	{
		return;
	}
	SkillContribution contribution = BuildContribution(unit, status, skillId, runtime, data);
	SkillContribution oldContribution{};
	bool hadOldContribution = false;
	auto existing = std::find_if(SkillUIManager::Instance.Contributions.begin(),
		SkillUIManager::Instance.Contributions.end(),
		[&](const SkillContribution& item)
		{
			return item.Unit == unit && item.SkillId == skillId;
		});
	if (existing != SkillUIManager::Instance.Contributions.end())
	{
		oldContribution = *existing;
		hadOldContribution = true;
		*existing = contribution;
	}
	else
	{
		SkillUIManager::Instance.Contributions.push_back(contribution);
	}

	if (structural)
	{
		SkillUIManager::Instance.RefreshLocalCandidatesForUnit(unit);
	}
	if (SkillUIManager::Instance.Targeting
		&& SkillUIManager::Instance.TargetingSkill == skillId)
	{
		auto& pool = SkillUIManager::Instance.TargetingPool;
		auto it = std::find(pool.begin(), pool.end(), unit);
		const bool usable = IsEligibleCaster(status, skillId);
		const bool stillHasSkill = status && status->HasSkill(skillId);
		if (!stillHasSkill && it != pool.end())
		{
			Debug::Log("[SkillPool] remove lost-skill unit=%s skill=%llu\n",
				unit && unit->GetTechnoType() ? unit->GetTechnoType()->ID : "none",
				static_cast<unsigned long long>(skillId));
			pool.erase(it);
		}
		else if (usable && it == pool.end())
		{
			pool.push_back(unit);
		}
	}

	std::vector<SkillButton*> buttons{};
	if (structural)
	{
		auto it = SkillUIManager::Instance.ButtonsBySkill.find(skillId);
		if (it != SkillUIManager::Instance.ButtonsBySkill.end())
		{
			buttons = it->second;
		}
	}
	else
	{
		auto unitIt = SkillUIManager::Instance.Subscriptions.find(unit);
		if (unitIt != SkillUIManager::Instance.Subscriptions.end())
		{
			auto skillIt = unitIt->second.find(skillId);
			if (skillIt != unitIt->second.end())
			{
				for (const SubscriptionRef& ref : skillIt->second)
				{
					if (ref.Button
						&& std::find(buttons.begin(), buttons.end(), ref.Button) == buttons.end())
					{
						buttons.push_back(ref.Button);
					}
				}
			}
		}
	}
	if (buttons.empty())
	{
		return;
	}
	for (SkillButton* button : buttons)
	{
		if (!button || !button->Button || button->Button->SkillId != skillId)
		{
			continue;
		}
		if (structural && (!button->Panel || !button->Panel->Attached))
		{
			continue;
		}
		const bool containsUnit =
			std::find(button->Units.begin(), button->Units.end(), unit) != button->Units.end();
		if (!containsUnit && !structural)
		{
			continue;
		}
		button->ApplyContribution(unit,
			hadOldContribution ? &oldContribution : nullptr, &contribution);
	}

}

void SkillUIManager::EnsureContributions(const std::vector<TechnoClass*>& units)
{
	bool changed = units.size() != this->ContributionUnits.size();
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

static SkillAggregate BuildAggregateFromList(
	const std::vector<SkillContribution>& contributions, uint64_t skillId)
{
	SkillAggregate aggregate{};
	for (const SkillContribution& contribution : contributions)
	{
		if (contribution.SkillId != skillId)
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

SkillAggregate SkillUIManager::BuildAggregate(
	const std::vector<TechnoClass*>& units, uint64_t skillId) const
{
	std::vector<SkillContribution> selected{};
	for (const SkillContribution& contribution : this->Contributions)
	{
		if (contribution.SkillId == skillId
			&& std::find(units.begin(), units.end(), contribution.Unit) != units.end())
		{
			selected.push_back(contribution);
		}
	}
	return BuildAggregateFromList(selected, skillId);
}

SkillAggregate SkillUIManager::BuildAggregateFromContributions(
	const std::unordered_map<TechnoClass*, SkillContribution>& contributions,
	uint64_t skillId) const
{
	std::vector<SkillContribution> selected{};
	selected.reserve(contributions.size());
	for (const auto& [unit, contribution] : contributions)
	{
		selected.push_back(contribution);
	}
	return BuildAggregateFromList(selected, skillId);
}

SkillButton::~SkillButton()
{
	SkillUIManager::Instance.UnregisterButton(this);
	SkillUIManager::OnGadgetDestroyed(this);
}

SkillButton::SkillButton(int slot, int x, int y, int width, int height)
	: GadgetClass(x, y, width, height, static_cast<GadgetFlag>(static_cast<int>(GadgetFlag::LeftPress) | static_cast<int>(GadgetFlag::RightPress)), false)
	, Slot(slot)
{
	InstallSkillGadgetVtable(this, false);
}

void SkillButton::RefreshAvailability()
{
	this->UnitContributions.clear();
	if (!this->Button || this->Button->Action != CommandAction::CastSkill
		|| !this->Button->SkillId || this->Units.empty())
	{
		this->Availability = SkillAggregate{};
		this->AvailabilityValid = false;
		this->CastDisabled = false;
		return;
	}

	for (TechnoClass* unit : this->Units)
	{
		if (!unit)
		{
			continue;
		}
		auto it = std::find_if(SkillUIManager::Instance.Contributions.begin(),
			SkillUIManager::Instance.Contributions.end(),
			[&](const SkillContribution& contribution)
			{
				return contribution.Unit == unit
					&& contribution.SkillId == this->Button->SkillId;
			});
		if (it != SkillUIManager::Instance.Contributions.end())
		{
			this->UnitContributions[unit] = *it;
		}
	}
	this->Availability = SkillUIManager::Instance.BuildAggregateFromContributions(
		this->UnitContributions, this->Button->SkillId);
	this->RebuildTimerHeap();
	this->AvailabilityValid = true;
	this->CastDisabled = !this->Availability.CanCast;
}

void SkillButton::RebuildTimerHeap()
{
	this->TimerHeap.clear();
	this->Availability.GClockRemain = -1;
	this->Availability.GClockDuration = 0;
	for (const auto& [unit, contribution] : this->UnitContributions)
	{
		if (!unit)
		{
			continue;
		}
		const int time = std::max(contribution.Cooldown, contribution.ChargeTimer);
		if (time <= 0)
		{
			continue;
		}
		this->TimerHeap.push_back(TimerNode{ time, unit });
		std::push_heap(this->TimerHeap.begin(), this->TimerHeap.end(),
			[](const TimerNode& a, const TimerNode& b) { return a.Time > b.Time; });
	}
	if (this->TimerHeap.empty())
	{
		return;
	}
	std::pop_heap(this->TimerHeap.begin(), this->TimerHeap.end(),
		[](const TimerNode& a, const TimerNode& b) { return a.Time > b.Time; });
	const TimerNode top = this->TimerHeap.back();
	std::push_heap(this->TimerHeap.begin(), this->TimerHeap.end(),
		[](const TimerNode& a, const TimerNode& b) { return a.Time > b.Time; });
	this->Availability.GClockRemain = top.Time;
	auto it = this->UnitContributions.find(top.Unit);
	if (it != this->UnitContributions.end())
	{
		const SkillTypeData* data = SkillTypeRegistry::Get(this->Button->SkillId);
		if (data)
		{
			this->Availability.GClockDuration =
				it->second.ChargeTimer >= it->second.Cooldown
					? data->ChargeTime : data->Cooldown;
		}
	}
}

void SkillButton::NormalizeAggregate()
{
	this->Availability.Visible = false;
	this->Availability.CanCast = false;
	this->Availability.MinCooldown = -1;
	this->Availability.MinChargeTimer = -1;
	this->Availability.ProductionRemain = -1;
	this->Availability.ProductionDuration = 0;
	this->Availability.Casters.clear();
	this->Availability.ProdState = SkillProductionState::Idle;

	for (const auto& [unit, contribution] : this->UnitContributions)
	{
		this->Availability.Visible = this->Availability.Visible || contribution.Visible;
		this->Availability.CanCast = this->Availability.CanCast || contribution.CanCast;
		if (contribution.CanCast)
		{
			this->Availability.Casters.push_back(unit);
		}
		if (contribution.Cooldown > 0
			&& (this->Availability.MinCooldown < 0
				|| contribution.Cooldown < this->Availability.MinCooldown))
		{
			this->Availability.MinCooldown = contribution.Cooldown;
		}
		if (contribution.ChargeTimer > 0
			&& (this->Availability.MinChargeTimer < 0
				|| contribution.ChargeTimer < this->Availability.MinChargeTimer))
		{
			this->Availability.MinChargeTimer = contribution.ChargeTimer;
		}
		if (contribution.Production
			&& (contribution.Orders > 0 || contribution.Active > 0
				|| contribution.Held > 0 || contribution.NoFunds > 0))
		{
			const int duration = std::max(1, contribution.ProductionDuration);
			const int remain = std::clamp(duration - contribution.Progress, 0, duration);
			if (this->Availability.ProductionRemain < 0
				|| remain < this->Availability.ProductionRemain)
			{
				this->Availability.ProductionRemain = remain;
			}
			this->Availability.ProductionDuration =
				std::max(this->Availability.ProductionDuration, duration);
		}
	}
	if (this->Availability.TotalHeld > 0)
	{
		this->Availability.ProdState = SkillProductionState::OnHoldManual;
	}
	else if (this->Availability.TotalActive > 0)
	{
		this->Availability.ProdState = SkillProductionState::Producing;
	}
	else if (this->Availability.TotalNoFunds > 0)
	{
		this->Availability.ProdState = SkillProductionState::OnHoldNoFunds;
	}
	else if (this->Availability.TotalReady > 0)
	{
		this->Availability.ProdState = SkillProductionState::Ready;
	}
	this->RebuildTimerHeap();
}

void SkillButton::ApplyContribution(TechnoClass* unit,
	const SkillContribution* oldValue, const SkillContribution* newValue)
{
	if (!unit || !this->Button || this->Button->Action != CommandAction::CastSkill
		|| !this->Button->SkillId)
	{
		return;
	}
	if (newValue
		&& std::find(this->Units.begin(), this->Units.end(), unit) == this->Units.end())
	{
		return;
	}
	if (!oldValue)
	{
		auto it = this->UnitContributions.find(unit);
		if (it != this->UnitContributions.end())
		{
			SkillContribution current = it->second;
			this->ApplyContribution(unit, &current, newValue);
			return;
		}
	}
	auto adjust = [&](const SkillContribution& contribution, int sign)
	{
		this->Availability.TotalCharges += sign * contribution.Charges;
		const int inFlight = (contribution.Active > 0 || contribution.Held > 0
			|| contribution.NoFunds > 0) ? 1 : 0;
		this->Availability.TotalOrders += sign * (contribution.Orders + inFlight);
		this->Availability.TotalActive += sign * contribution.Active;
		this->Availability.TotalHeld += sign * contribution.Held;
		this->Availability.TotalNoFunds += sign * contribution.NoFunds;
		this->Availability.TotalReady += sign * contribution.Ready;
	};
	if (oldValue)
	{
		adjust(*oldValue, -1);
	}
	if (newValue)
	{
		adjust(*newValue, 1);
		this->UnitContributions[unit] = *newValue;
	}
	else
	{
		this->UnitContributions.erase(unit);
	}
	this->AvailabilityValid = true;
	this->NormalizeAggregate();
	this->CastDisabled = !this->Availability.CanCast;
}

void SkillButton::RemoveContribution(TechnoClass* unit)
{
	if (!unit)
	{
		return;
	}
	auto it = this->UnitContributions.find(unit);
	if (it == this->UnitContributions.end())
	{
		return;
	}
	SkillContribution oldValue = it->second;
	this->ApplyContribution(unit, &oldValue, nullptr);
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
	if (this->Panel && !this->Panel->Global
		&& !SkillUIManager::Instance.FocusedGroup.empty()
		&& this->Panel->Group != SkillUIManager::Instance.FocusedGroup)
	{
		return false;
	}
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
	int indicatorRemain = aggregate && aggregate->GClockRemain >= 0
		? aggregate->GClockRemain : std::max(chargeRemain, cooldownRemain);
	int indicatorDuration = aggregate && aggregate->GClockDuration > 0
		? aggregate->GClockDuration
		: (chargeRemain >= cooldownRemain ? chargeDuration : cooldownDuration);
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
	if (this->Panel && !this->Panel->Global
		&& !SkillUIManager::Instance.FocusedGroup.empty()
		&& this->Panel->Group != SkillUIManager::Instance.FocusedGroup)
	{
		return false;
	}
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

SkillBar::~SkillBar()
{
	SkillUIManager::OnGadgetDestroyed(this);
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
	if (this->Panel && !this->Panel->Global
		&& !SkillUIManager::Instance.FocusedGroup.empty()
		&& this->Panel->Group != SkillUIManager::Instance.FocusedGroup)
	{
		return false;
	}
	if (this->Disabled || (!SkillUIManager::Instance.Visible && !this->GlobalPanel))
	{
		if (this->Panel)
		{

		}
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
		Debug::Log("[PanelDraw] type=%s set=%s global=%d buttons=%d units=%d x=%d y=%d w=%d h=%d\n",
			this->Panel ? this->Panel->Group.c_str() : "none",
			this->Panel && this->Panel->Set ? this->Panel->Set->ID.c_str() : "none",
			this->GlobalPanel ? 1 : 0,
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
		? &this->Panel->Buttons : nullptr;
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

void SkillUIManager::ResetTargetingState()
{
	this->Targeting = false;
	this->PlacementMode = false;
	this->PlacementSkill = 0;
	this->TargetingSkill = 0;
	this->TargetingKind = 0;
	this->RepeatRemaining = 0;
	this->TargetingPool.clear();
	this->TargetingSingle = false;
	this->TargetingWaitRelease = true;
	this->SuppressNextClick = false;
	this->TargetClickCell = {};
	this->TargetClickCellValid = false;
}

void SkillUIManager::RefreshTargetingCounters()
{
	if (this->TargetingPool.empty())
	{
		this->TargetingSingle = false;
		this->RepeatRemaining = 0;
		return;
	}
	this->TargetingSingle = this->TargetingSingle || this->TargetingPool.size() == 1;
	this->RepeatRemaining = 0;
	const SkillTypeData* data = SkillTypeRegistry::Get(this->TargetingSkill);
	if (!data || data->SpawnType.empty())
	{
		return;
	}
	for (TechnoClass* unit : this->TargetingPool)
	{
		TechnoExt::ExtData* ext = unit ? TechnoExt::ExtMap.Find(unit) : nullptr;
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (status)
		{
			this->RepeatRemaining += status->GetReadyNextCount(this->TargetingSkill);
		}
	}
}

void SkillUIManager::InitClear()
{
	this->ResetTargetingState();
	this->CurrentButton = nullptr;
	for (SkillPanel& panel : this->Panels)
	{
		this->ReleasePanelButtons(panel);
		if (panel.Bar)
		{
			ClearGadgetReferences(panel.Bar);
			if (panel.Bar->InGScreen)
			{
				GScreenRemoveButton(GScreenClass::Instance.get(), panel.Bar);
				panel.Bar->InGScreen = false;
			}
			GameDelete(panel.Bar);
			panel.Bar = nullptr;
		}
	}
	this->Panels.clear();
	this->ActivePanels.clear();
	this->ButtonsBySkill.clear();
	this->ButtonsByGroup.clear();
	this->ButtonsByUnit.clear();

	this->Contributions.clear();
	this->ContributionUnits.clear();
	this->GlobalCandidates.clear();
	this->LocalCandidates.clear();
	this->GlobalUnits.clear();
	this->GlobalUnitCandidates.clear();
	this->GlobalIndexInitialized = false;
	this->GlobalRefreshRequested = false;
	this->GlobalTargetedRefresh = false;
	this->LocalRefreshRequested = false;
	this->LocalApplyRequested = false;
	this->SelectionDirty = true;
	this->GlobalSetsRegistered = false;
	this->FocusedGroup.clear();
	this->FocusedPriority = 0;
	this->FocusCycleRequested = false;
	this->Visible = false;
	this->Subject = nullptr;
	this->SelectedUnits.clear();
	this->LastSelectedSubject = nullptr;
	this->LastSelectedCount = -1;
	this->ActiveOverrides.clear();
}

void SkillUIManager::EnsureDynamicPanel(SkillPanel& panel)
{
	if (panel.Bar)
	{
		return;
	}
	const bool global = panel.Global;
	panel.Bar = GameCreate<SkillBar>(0, 0, 10, 10);
	if (panel.Bar)
	{
		panel.Bar->Panel = &panel;
		panel.Bar->GlobalPanel = global;
		panel.Bar->Disabled = true;
		panel.Bar->InGScreen = GScreenAddButton(
			GScreenClass::Instance.get(), panel.Bar);
	}
}

void SkillUIManager::InitIO()
{
	this->InitClear();

	INIBufferReader* reader = INI::GetSection(INI::Rules, "SkillUI");
	if (reader)
	{
		this->ButtonWidth = reader->Get("UI.ButtonWidth", this->ButtonWidth);
		this->ButtonHeight = reader->Get("UI.ButtonHeight", this->ButtonHeight);
		this->Spacing = reader->Get("UI.Spacing", this->Spacing);
		this->FocusKey = reader->Get("UI.FocusKey", this->FocusKey);
	}

	this->ButtonWidth = ClampInt(this->ButtonWidth, 16, 128);
	this->ButtonHeight = ClampInt(this->ButtonHeight, 16, 128);
	this->Spacing = ClampInt(this->Spacing, 0, 32);
	this->FocusKey = ClampInt(this->FocusKey, 1, 255);



}

void SkillUIManager::PruneDeadUnits()
{
	auto alive = [](TechnoClass* unit)
	{
		return unit && unit->IsAlive && !unit->InLimbo;
	};
	std::vector<TechnoClass*> dead{};
	auto addDead = [&](TechnoClass* unit)
	{
		if (unit && !alive(unit)
			&& std::find(dead.begin(), dead.end(), unit) == dead.end())
		{
			dead.push_back(unit);
		}
	};
	for (const auto& [unit, buttons] : this->ButtonsByUnit)
	{
		addDead(unit);
	}
	for (TechnoClass* unit : this->ContributionUnits)
	{
		addDead(unit);
	}
	for (TechnoClass* unit : this->SelectedUnits)
	{
		addDead(unit);
	}
	for (TechnoClass* unit : this->TargetingPool)
	{
		addDead(unit);
	}
	addDead(this->Subject);
	for (TechnoClass* unit : dead)
	{
		this->RemoveUnit(unit);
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
	this->SelectionDirty = true;
	auto removeUnit = [&](std::vector<TechnoClass*>& units)
	{
		units.erase(std::remove(units.begin(), units.end(), unit), units.end());
	};
	std::vector<SkillPanel*> panels{};
	auto it = this->ButtonsByUnit.find(unit);
	if (it != this->ButtonsByUnit.end())
	{
		const std::vector<SkillButton*> buttons = it->second;
		for (SkillButton* button : buttons)
		{
			if (!button)
			{
				continue;
			}
			if (button->Panel
				&& std::find(panels.begin(), panels.end(), button->Panel) == panels.end())
			{
				panels.push_back(button->Panel);
			}
			removeUnit(button->Units);
			this->ReindexButtonUnits(button);
			button->RefreshAvailability();
		}
	}
	for (SkillPanel* panel : panels)
	{
		if (!panel)
		{
			continue;
		}
		removeUnit(panel->Units);
		if (panel->Set && panel->Units.empty())
		{
			this->ClearPanel(*panel);
		}
		else
		{
			for (SkillButton* button : panel->Buttons)
			{
				if (button && button->Button && button->Button->Action == CommandAction::CastSkill)
				{
					panel->Aggregates[button->Button->SkillId] =
						this->BuildAggregate(panel->Units, button->Button->SkillId);
				}
			}
		}
	}
	Debug::Log("[SkillRemove] panels done unit=%p\n", unit);
	this->Contributions.erase(
		std::remove_if(this->Contributions.begin(), this->Contributions.end(),
			[&](const SkillContribution& contribution) { return contribution.Unit == unit; }),
		this->Contributions.end());
	removeUnit(this->ContributionUnits);
	this->Subscriptions.erase(unit);
	removeUnit(this->SelectedUnits);
	const bool hadTargetState = this->Targeting || this->PlacementMode;
	removeUnit(this->TargetingPool);
	if (hadTargetState && this->TargetingPool.empty())
	{
		this->CancelTargetingAndPending();
	}
	else if (hadTargetState)
	{
		this->RefreshTargetingCounters();
	}
	if (this->Subject == unit)
	{
		this->Subject = nullptr;
	}
	Debug::Log("[SkillRemove] done unit=%p\n", unit);
}

void SkillUIManager::Hide()
{
	this->CancelPendingForUnits();
	this->ResetTargetingState();
	this->Visible = false;
	this->Subscriptions.clear();
	this->PendingReports.clear();
	this->Subject = nullptr;
	this->ActiveOverrides.clear();
	for (SkillPanel& panel : this->Panels)
	{
		if (panel.Global)
		{
			continue;
		}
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
	this->ActivePanels.clear();
	for (SkillPanel& panel : this->Panels)
	{
		if (panel.Global && panel.Set && panel.Bar && !panel.Buttons.empty())
		{
			this->ActivePanels.push_back(&panel);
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
	for (const SkillPanel* panel : this->ActivePanels)
	{
		if (panel)
		{
			scan(*panel, !panel->Global);
		}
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
	for (const SkillPanel* panel : this->ActivePanels)
	{
		if (panel)
		{
			scan(panel->Buttons);
		}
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
	for (const SkillPanel* panel : this->ActivePanels)
	{
		if (panel)
		{
			syncHover(panel->Buttons);
		}
	}
}

void SkillUIManager::RequestGlobalRebuild()
{
	if (!SkillUIManager::Instance.GlobalIndexInitialized)
	{
		SkillUIManager::Instance.GlobalRefreshRequested = true;
	}
}

void SkillUIManager::OnGadgetDestroyed(GadgetClass* gadget)
{
	if (!gadget)
	{
		return;
	}
	ClearGadgetReferences(gadget);
	for (SkillPanel& panel : SkillUIManager::Instance.Panels)
	{
		if (panel.Bar == gadget)
		{

			panel.Bar = nullptr;
		}
		for (SkillButton*& button : panel.Buttons)
		{
			if (button == gadget)
			{

				button = nullptr;
			}
		}
	}
}

void SkillUIManager::InvalidateGlobalPanel()
{
	RequestGlobalRebuild();
}

void SkillUIManager::InvalidateAllPanels()
{
	// Structural changes are applied through button subscriptions and
	// per-unit Global candidates; no full scan after initialization.
}

void SkillUIManager::RegisterButton(SkillButton* button)
{
	if (!button || !button->Panel)
	{
		return;
	}
	const std::string& group = button->Panel->Group;
	if (!group.empty())
	{
		auto& groupButtons = this->ButtonsByGroup[group];
		if (std::find(groupButtons.begin(), groupButtons.end(), button) == groupButtons.end())
		{
			groupButtons.push_back(button);
		}
	}
	if (button->Button && button->Button->SkillId)
	{
		auto& skillButtons = this->ButtonsBySkill[button->Button->SkillId];
		if (std::find(skillButtons.begin(), skillButtons.end(), button) == skillButtons.end())
		{
			skillButtons.push_back(button);
		}
	}
	for (TechnoClass* unit : button->Units)
	{
		if (!unit)
		{
			continue;
		}
		auto& unitButtons = this->ButtonsByUnit[unit];
		if (std::find(unitButtons.begin(), unitButtons.end(), button) == unitButtons.end())
		{
			unitButtons.push_back(button);
		}
	}
	this->SyncButtonSubscriptions(button);
}

void SkillUIManager::UnregisterButton(SkillButton* button)
{
	if (!button)
	{
		return;
	}
	this->RemoveButtonSubscriptions(button);
	for (auto it = this->ButtonsByGroup.begin(); it != this->ButtonsByGroup.end();)
	{
		auto& buttons = it->second;
		buttons.erase(std::remove(buttons.begin(), buttons.end(), button), buttons.end());
		it = buttons.empty() ? this->ButtonsByGroup.erase(it) : std::next(it);
	}
	for (auto it = this->ButtonsBySkill.begin(); it != this->ButtonsBySkill.end();)
	{
		auto& buttons = it->second;
		buttons.erase(std::remove(buttons.begin(), buttons.end(), button), buttons.end());
		it = buttons.empty() ? this->ButtonsBySkill.erase(it) : std::next(it);
	}
	for (auto it = this->ButtonsByUnit.begin(); it != this->ButtonsByUnit.end();)
	{
		auto& buttons = it->second;
		buttons.erase(std::remove(buttons.begin(), buttons.end(), button), buttons.end());
		it = buttons.empty() ? this->ButtonsByUnit.erase(it) : std::next(it);
	}
}

void SkillUIManager::ReindexButtonUnits(SkillButton* button)
{
	if (!button)
	{
		return;
	}
	for (auto it = this->ButtonsByUnit.begin(); it != this->ButtonsByUnit.end();)
	{
		auto& buttons = it->second;
		buttons.erase(std::remove(buttons.begin(), buttons.end(), button), buttons.end());
		it = buttons.empty() ? this->ButtonsByUnit.erase(it) : std::next(it);
	}
	for (TechnoClass* unit : button->Units)
	{
		if (!unit)
		{
			continue;
		}
		auto& unitButtons = this->ButtonsByUnit[unit];
		if (std::find(unitButtons.begin(), unitButtons.end(), button) == unitButtons.end())
		{
			unitButtons.push_back(button);
		}
	}
	this->SyncButtonSubscriptions(button);
}

void SkillUIManager::ReleasePanelButtons(SkillPanel& panel)
{
	std::vector<SkillButton*> buttons = std::move(panel.Buttons);
	panel.Buttons.clear();
	for (SkillButton* button : buttons)
	{
		if (!button)
		{
			continue;
		}
		this->UnregisterButton(button);
		ClearGadgetReferences(button);
		if (button->InGScreen)
		{
			GScreenRemoveButton(GScreenClass::Instance.get(), button);
			button->InGScreen = false;
		}
		GameDelete(button);
	}
}

void SkillUIManager::ClearPanel(SkillPanel& panel)
{

	this->UnregisterPanelSubscriptions(panel);
	panel.CastCache.clear();
	panel.Aggregates.clear();
	this->ReleasePanelButtons(panel);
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

	if (!set || entries.empty() || units.empty())
	{
		ClearPanel(panel);
		return false;
	}

	const bool setChanged = panel.Set != set;
	if (setChanged)
	{
		this->UnregisterPanelSubscriptions(panel);
		panel.Aggregates.clear();
		panel.CastCache.clear();
		this->ReleasePanelButtons(panel);
	}

	std::vector<SkillButton*> oldButtons{};
	if (!setChanged)
	{
		oldButtons = std::move(panel.Buttons);
		panel.Buttons.clear();
	}
	std::unordered_set<uint64_t> desiredSkills{};

	panel.Set = set;
	panel.Subject = units.front();
	panel.Units = units;
	const std::vector<TechnoClass*>& castUnits = units;

	this->EnsureContributions(castUnits);

	auto releaseButton = [&](SkillButton* button)
	{
		if (!button)
		{
			return;
		}
		this->UnregisterButton(button);
		ClearGadgetReferences(button);
		if (button->InGScreen)
		{
			GScreenRemoveButton(GScreenClass::Instance.get(), button);
			button->InGScreen = false;
		}
		GameDelete(button);
	};

	for (const PanelSlotEntry& entry : entries)
	{
		if (!entry.Data || static_cast<int>(panel.Buttons.size()) >= this->MaxSlots)
		{
			continue;
		}

		SkillButton* button = nullptr;
		for (auto it = oldButtons.begin(); it != oldButtons.end(); ++it)
		{
			if (*it && (*it)->Button == entry.Data)
			{
				button = *it;
				oldButtons.erase(it);
				break;
			}
		}

		if (!button)
		{
			button = GameCreate<SkillButton>(
				entry.Slot, 0, 0, this->ButtonWidth, this->ButtonHeight);
			if (!button)
			{
				continue;
			}
			button->Button = entry.Data;
			button->Disabled = false;
			button->InGScreen = GScreenAddButton(
				GScreenClass::Instance.get(), button);
		}
		else
		{
			this->UnregisterButton(button);
			button->Button = entry.Data;
		}

		button->Slot = entry.Slot;
		button->Subject = nullptr;
		button->Units.clear();
		if (entry.Data->Action == CommandAction::CastSkill)
		{
			for (TechnoClass* unit : castUnits)
			{
				TechnoExt::ExtData* unitExt = unit ? TechnoExt::ExtMap.Find(unit) : nullptr;
				SkillStatus* unitStatus = unitExt ? unitExt->GetScript<SkillStatus>() : nullptr;
				if (unitStatus && unitStatus->HasSkill(entry.Data->SkillId))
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
		button->GlobalPanel = panel.Global;
		button->Disabled = false;
		button->RefreshAvailability();
		if (entry.Data->Action == CommandAction::CastSkill)
		{
			const SkillAggregate aggregate =
				this->BuildAggregate(button->Units, entry.Data->SkillId);
			panel.Aggregates[entry.Data->SkillId] = aggregate;
			panel.CastCache[entry.Data->SkillId] = aggregate.CanCast;
			desiredSkills.insert(entry.Data->SkillId);
		}
		this->RegisterButton(button);
		panel.Buttons.push_back(button);
	}

	for (SkillButton* button : oldButtons)
	{
		releaseButton(button);
	}
	if (panel.Buttons.empty())
	{
		ClearPanel(panel);
		return false;
	}
	for (auto it = panel.Aggregates.begin(); it != panel.Aggregates.end();)
	{
		it = desiredSkills.find(it->first) == desiredSkills.end()
			? panel.Aggregates.erase(it) : std::next(it);
	}
	for (auto it = panel.CastCache.begin(); it != panel.CastCache.end();)
	{
		it = desiredSkills.find(it->first) == desiredSkills.end()
			? panel.CastCache.erase(it) : std::next(it);
	}

	this->RegisterPanelSubscriptions(panel);
	return !panel.Buttons.empty();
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
}

void SkillUIManager::AddCandidate(std::vector<PanelCandidate>& candidates,
	CommandSetData* set, const std::vector<TechnoClass*>& units, bool attached)
{
	if (!set || set->Group.empty() || units.empty())
	{
		return;
	}
	auto found = std::find_if(candidates.begin(), candidates.end(),
		[&](const PanelCandidate& candidate)
		{
			return candidate.Group == set->Group && candidate.Set == set;
		});
	if (found == candidates.end())
	{
		candidates.push_back(PanelCandidate{
			set->Group, set, units, set->IsGlobal, attached });
		return;
	}
	found->Attached = found->Attached || attached;
	for (TechnoClass* unit : units)
	{
		if (unit && std::find(found->Units.begin(), found->Units.end(), unit)
			== found->Units.end())
		{
			found->Units.push_back(unit);
		}
	}
}

void SkillUIManager::CollectCandidates(const std::vector<TechnoClass*>& units,
	bool global, std::vector<PanelCandidate>& candidates)
{
	for (TechnoClass* unit : units)
	{
		if (!unit)
		{
			continue;
		}
		TechnoTypeExt::TypeData* typeData =
			GetTypeData<TechnoTypeExt, TechnoTypeExt::TypeData>(unit->GetTechnoType());
		if (typeData)
		{
			for (const std::string& id : typeData->CommandSets)
			{
				CommandSetData* set = CommandSetRegistry::GetOrRegister(id);
				if (set && set->IsGlobal == global)
				{
					this->AddCandidate(candidates, set, { unit }, false);
				}
			}
		}
		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (!status)
		{
			continue;
		}
		for (const std::string& id : status->GetGrantedCommandSets())
		{
			CommandSetData* set = CommandSetRegistry::GetOrRegister(id);
			if (set && set->IsGlobal == global)
			{
				this->AddCandidate(candidates, set, { unit }, true);
			}
		}
	}
}

void SkillUIManager::RegisterGlobalUnit(TechnoClass* unit)
{
	if (!unit)
	{
		return;
	}
	auto& units = SkillUIManager::Instance.GlobalUnits;
	if (std::find(units.begin(), units.end(), unit) == units.end())
	{
		units.push_back(unit);
	}
	if (SkillUIManager::Instance.GlobalIndexInitialized)
	{
		SkillUIManager::Instance.RefreshGlobalCandidatesForUnit(unit);
	}
}

void SkillUIManager::UnregisterGlobalUnit(TechnoClass* unit)
{
	if (!unit)
	{
		return;
	}
	auto& units = SkillUIManager::Instance.GlobalUnits;
	units.erase(std::remove(units.begin(), units.end(), unit), units.end());
	if (SkillUIManager::Instance.GlobalIndexInitialized)
	{
		SkillUIManager::Instance.RefreshGlobalCandidatesForUnit(unit);
	}
}

void SkillUIManager::RefreshGlobalCandidatesForUnit(TechnoClass* unit)
{
	if (!unit || !this->GlobalIndexInitialized)
	{
		return;
	}
	std::vector<std::string> groups{};
	auto addGroup = [&](const std::string& group)
	{
		if (!group.empty() && std::find(groups.begin(), groups.end(), group) == groups.end())
		{
			groups.push_back(group);
		}
	};
	auto oldIt = this->GlobalUnitCandidates.find(unit);
	if (oldIt != this->GlobalUnitCandidates.end())
	{
		for (const PanelCandidate& candidate : oldIt->second)
		{
			addGroup(candidate.Group);
		}
		this->GlobalUnitCandidates.erase(oldIt);
	}
	const bool tracked = std::find(this->GlobalUnits.begin(), this->GlobalUnits.end(), unit)
		!= this->GlobalUnits.end();
	std::vector<PanelCandidate> fresh{};
	if (tracked && unit->IsAlive && !unit->InLimbo && unit->Owner
		&& unit->Owner->IsControlledByCurrentPlayer())
	{
		this->CollectCandidates({ unit }, true, fresh);
		for (const PanelCandidate& candidate : fresh)
		{
			addGroup(candidate.Group);
		}
		this->GlobalUnitCandidates[unit] = fresh;
	}
	for (const std::string& group : groups)
	{
		this->GlobalCandidates.erase(
			std::remove_if(this->GlobalCandidates.begin(), this->GlobalCandidates.end(),
				[&](const PanelCandidate& candidate) { return candidate.Group == group; }),
			this->GlobalCandidates.end());
	}
	for (const auto& [owner, candidates] : this->GlobalUnitCandidates)
	{
		for (const PanelCandidate& candidate : candidates)
		{
			if (std::find(groups.begin(), groups.end(), candidate.Group) != groups.end())
			{
				this->AddCandidate(this->GlobalCandidates, candidate.Set,
					candidate.Units, candidate.Attached);
			}
		}
	}
	this->GlobalTargetedRefresh = true;
}

void SkillUIManager::RefreshGlobalCandidates()
{
	if (!this->GlobalSetsRegistered)
	{
		const auto rules = INI::GetRules();
		if (!rules.empty())
		{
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
					if (reader && reader->Get<bool>("UI.IsGlobal", false))
					{
						CommandSetRegistry::GetOrRegister(section);
					}
				}
			}
			this->GlobalSetsRegistered = true;
		}
	}

	this->GlobalCandidates.clear();
	this->GlobalUnitCandidates.clear();
	if (!this->GlobalIndexInitialized)
	{
		this->GlobalUnits.clear();
		auto scanArray = [&](auto* array)
		{
			if (!array)
			{
				return;
			}
			for (int i = 0; i < array->Count; ++i)
			{
				TechnoClass* unit = array->GetItem(i);
				if (unit && unit->IsAlive)
				{
					this->GlobalUnits.push_back(unit);
				}
			}
		};
		scanArray(TechnoClass::Array.get());
		scanArray(InfantryClass::Array.get());
		scanArray(UnitClass::Array.get());
		scanArray(BuildingClass::Array.get());
		scanArray(AircraftClass::Array.get());
		this->GlobalIndexInitialized = true;
	}
	for (TechnoClass* unit : this->GlobalUnits)
	{
		if (!unit || !unit->IsAlive || unit->InLimbo || !unit->Owner
			|| !unit->Owner->IsControlledByCurrentPlayer())
		{
			continue;
		}
		std::vector<PanelCandidate> candidates{};
		this->CollectCandidates({ unit }, true, candidates);
		this->GlobalUnitCandidates[unit] = candidates;
		for (const PanelCandidate& candidate : candidates)
		{
			this->AddCandidate(this->GlobalCandidates, candidate.Set,
				candidate.Units, candidate.Attached);
		}
	}
}

static std::vector<SkillPanel*> FocusPanels()
{
	std::vector<SkillPanel*> active{};
	for (SkillPanel& panel : SkillUIManager::Instance.Panels)
	{
		if (panel.Global || !panel.Set || !panel.Bar || panel.Buttons.empty())
		{
			continue;
		}
		active.push_back(&panel);
	}
	std::sort(active.begin(), active.end(),
		[](const SkillPanel* a, const SkillPanel* b)
		{
			if (a->Set->Priority != b->Set->Priority)
			{
				return a->Set->Priority > b->Set->Priority;
			}
			return a->Group < b->Group;
		});
	return active;
}

void SkillUIManager::RefreshLocalCandidatesForUnit(TechnoClass* unit)
{
	if (!unit
		|| std::find(this->SelectedUnits.begin(), this->SelectedUnits.end(), unit)
			== this->SelectedUnits.end())
	{
		return;
	}
	for (auto it = this->LocalCandidates.begin(); it != this->LocalCandidates.end();)
	{
		it->Units.erase(std::remove(it->Units.begin(), it->Units.end(), unit), it->Units.end());
		it = it->Units.empty() ? this->LocalCandidates.erase(it) : std::next(it);
	}
	this->CollectCandidates({ unit }, false, this->LocalCandidates);
	for (const std::string& id : this->ActiveOverrides)
	{
		CommandSetData* set = CommandSetRegistry::GetOrRegister(id);
		if (set && !set->IsGlobal)
		{
			this->AddCandidate(this->LocalCandidates, set, { unit }, false);
		}
	}
	this->LocalApplyRequested = true;
}

void SkillUIManager::EnsureFocus()
{
	const std::vector<SkillPanel*> active = FocusPanels();
	if (active.empty())
	{
		this->FocusedGroup.clear();
		this->FocusedPriority = 0;
		return;
	}
	for (SkillPanel* panel : active)
	{
		if (panel->Group == this->FocusedGroup)
		{
			this->FocusedPriority = panel->Set->Priority;
			return;
		}
	}
	SkillPanel* next = nullptr;
	for (SkillPanel* panel : active)
	{
		if (panel->Set->Priority < this->FocusedPriority)
		{
			next = panel;
			break;
		}
	}
	if (!next)
	{
		next = active.front();
	}
	this->FocusedGroup = next->Group;
	this->FocusedPriority = next->Set->Priority;
}

void SkillUIManager::CycleFocus()
{
	const std::vector<SkillPanel*> active = FocusPanels();
	if (active.empty())
	{
		this->FocusedGroup.clear();
		this->FocusedPriority = 0;
		return;
	}
	size_t current = active.size();
	for (size_t i = 0; i < active.size(); ++i)
	{
		if (active[i]->Group == this->FocusedGroup)
		{
			current = i;
			break;
		}
	}
	if (current == active.size())
	{
		this->EnsureFocus();
		return;
	}
	const size_t next = (current + 1) % active.size();
	this->FocusedGroup = active[next]->Group;
	this->FocusedPriority = active[next]->Set->Priority;
}

void SkillUIManager::RebuildActivePanels()
{
	this->ActivePanels.clear();
	auto deactivate = [&](SkillPanel& panel)
	{
		if (panel.Bar)
		{
			panel.Bar->Disabled = true;
			if (panel.Bar->InGScreen)
			{
				ClearGadgetReferences(panel.Bar);
				GScreenRemoveButton(GScreenClass::Instance.get(), panel.Bar);
				panel.Bar->InGScreen = false;
			}
		}
		for (SkillButton* button : panel.Buttons)
		{
			if (button && button->InGScreen)
			{
				ClearGadgetReferences(button);
				GScreenRemoveButton(GScreenClass::Instance.get(), button);
				button->InGScreen = false;
			}
		}
	};
	auto activate = [&](SkillPanel& panel)
	{
		if (panel.Bar)
		{
			panel.Bar->Disabled = false;
			if (!panel.Bar->InGScreen)
			{
				panel.Bar->InGScreen = GScreenAddButton(
					GScreenClass::Instance.get(), panel.Bar);
			}
		}
		for (SkillButton* button : panel.Buttons)
		{
			if (button && !button->InGScreen)
			{
				button->Disabled = false;
				button->InGScreen = GScreenAddButton(
					GScreenClass::Instance.get(), button);
			}
		}
	};
	for (SkillPanel& panel : this->Panels)
	{
		const bool active = panel.Global
			|| (!this->FocusedGroup.empty() && panel.Group == this->FocusedGroup);
		if (!active || !panel.Set || !panel.Bar || panel.Buttons.empty())
		{
			deactivate(panel);
			continue;
		}
		activate(panel);
		this->ActivePanels.push_back(&panel);
	}
}

void SkillUIManager::ApplyCandidates(const std::vector<PanelCandidate>& candidates,
	bool localDirty, bool globalDirty)
{
	std::unordered_set<std::string> active{};
	bool anyLocal = false;
	std::vector<PanelCandidate> winners{};
	for (const PanelCandidate& candidate : candidates)
	{
		if (!candidate.Set || candidate.Units.empty())
		{
			continue;
		}
		auto found = std::find_if(winners.begin(), winners.end(),
			[&](const PanelCandidate& current)
			{
				return current.Group == candidate.Group;
			});
		if (found == winners.end())
		{
			winners.push_back(candidate);
			continue;
		}
		if (found->Set == candidate.Set)
		{
			for (TechnoClass* unit : candidate.Units)
			{
				if (unit && std::find(found->Units.begin(), found->Units.end(), unit)
					== found->Units.end())
				{
					found->Units.push_back(unit);
				}
			}
			found->Attached = found->Attached || candidate.Attached;
			continue;
		}
		const bool higher = candidate.Set->Priority > found->Set->Priority
			|| (candidate.Set->Priority == found->Set->Priority
				&& candidate.Set->Combine && !found->Set->Combine);
		if (higher)
		{
			*found = candidate;
		}
	}
	for (const PanelCandidate& candidate : winners)
	{
		if (!candidate.Set || candidate.Units.empty())
		{
			continue;
		}
		const bool dirty = candidate.Global ? globalDirty : localDirty;
		if (!candidate.Global)
		{
			anyLocal = true;
		}
		SkillPanel* panel = nullptr;
		for (SkillPanel& existing : this->Panels)
		{
			if (existing.Group == candidate.Group)
			{
				panel = &existing;
				break;
			}
		}
		if (!panel && dirty && this->Panels.size() < 32)
		{
			this->Panels.emplace_back();
			panel = &this->Panels.back();
			panel->Group = candidate.Group;
			this->EnsureDynamicPanel(*panel);
		}
		if (!panel)
		{
			continue;
		}
		active.insert(candidate.Group);
		if (!dirty)
		{
			continue;
		}
		if (!panel->Bar)
		{
			this->EnsureDynamicPanel(*panel);
		}
		panel->Global = candidate.Global;
		panel->Attached = candidate.Attached;
		if (panel->Bar)
		{
			panel->Bar->GlobalPanel = panel->Global;
		}
		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(candidate.Units.front());
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (status)
		{
			this->RefreshPanel(*panel, candidate.Set, status,
				candidate.Units.front(), candidate.Units);
		}
	}
	for (SkillPanel& panel : this->Panels)
	{
		const bool dirty = panel.Global ? globalDirty : localDirty;
		if (dirty && active.find(panel.Group) == active.end())
		{
			this->ClearPanel(panel);
		}
	}
	if (localDirty)
	{
		if (this->FocusCycleRequested)
		{
			this->FocusCycleRequested = false;
			this->CycleFocus();
		}
		else
		{
			this->EnsureFocus();
		}
		for (const SkillPanel& panel : this->Panels)
		{
			if (panel.Group == this->FocusedGroup && panel.Subject)
			{
				this->Subject = panel.Subject;
				break;
			}
		}
	}

	if (localDirty)
	{
		const RectangleStruct& view = DSurface::ViewBounds.get();
		SkillPanel* basePanel = nullptr;
		for (SkillPanel& panel : this->Panels)
		{
			if (!panel.Global && panel.Bar && !panel.Bar->Disabled && panel.Set)
			{
				basePanel = &panel;
				break;
			}
		}
		int stackBottom = basePanel ? basePanel->Bar->Y : view.Y + view.Height - 8;
		for (SkillPanel& panel : this->Panels)
		{
			if (panel.Global || !panel.Bar || panel.Bar->Disabled || !panel.Set)
			{
				continue;
			}
			if (&panel == basePanel)
			{
				continue;
			}
			const int targetY = std::max(view.Y, stackBottom - panel.Bar->Height - this->Spacing);
			const int dy = targetY - panel.Bar->Y;
			if (dy != 0)
			{
				panel.Bar->SetPosition(panel.Bar->X, targetY);
				for (SkillButton* button : panel.Buttons)
				{
					if (button)
					{
						button->SetPosition(button->X, button->Y + dy);
					}
				}
			}
			stackBottom = targetY;
		}
	}
	this->Visible = anyLocal;
	this->RebuildActivePanels();
}

void SkillUIManager::NotifySelectionChanged()
{
	SkillUIManager::Instance.SelectionDirty = true;
}

void SkillUIManager::Update()
{
	++SkillPerf::Frames;
	this->FlushReports();
	const bool fullGlobalRefresh = !this->GlobalIndexInitialized
		|| this->GlobalRefreshRequested;
	const bool targetedGlobalRefresh = this->GlobalTargetedRefresh;
	this->GlobalTargetedRefresh = false;
	if (fullGlobalRefresh)
	{
		this->GlobalRefreshRequested = false;
		this->RefreshGlobalCandidates();
	}
	const bool globalRefresh = fullGlobalRefresh || targetedGlobalRefresh;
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
	int selectedNow = 0;
	TechnoClass* firstNow = nullptr;
	bool selectionChanged = false;
	if (this->SelectionDirty)
	{
		this->SelectionDirty = false;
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
		selectedNow = static_cast<int>(currentUnits.size());
		firstNow = currentUnits.empty() ? nullptr : currentUnits.front();
		selectionChanged = currentUnits != this->SelectedUnits
			|| selectedNow != this->LastSelectedCount;
	}
	else
	{
		currentUnits = this->SelectedUnits;
		selectedNow = static_cast<int>(currentUnits.size());
		firstNow = currentUnits.empty() ? nullptr : currentUnits.front();
	}
	if (selectionChanged)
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
			this->LocalRefreshRequested = true;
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
				this->RefreshTargetingCounters();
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
				TechnoClass* hoverTechno = abstract_cast<TechnoClass*>(hoverObject);
				if (!hoverTechno && skill && skill->AllowGround)
				{
					invalidTarget = false;
				}
				else
				{
					invalidTarget = !casterStatus
						|| !casterStatus->IsValidTarget(this->TargetingSkill, hoverObject);
				}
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
	static bool focusWasDown = false;
	const bool focusDown = (GetAsyncKeyState(this->FocusKey) & 0x8000) != 0;
	if (focusDown && !focusWasDown)
	{
		this->FocusCycleRequested = true;
	}
	focusWasDown = focusDown;

	const bool localRefresh = selectionChanged || this->LocalRefreshRequested;
	this->LocalRefreshRequested = false;
	const bool localApply = this->LocalApplyRequested;
	this->LocalApplyRequested = false;
	if (!localRefresh && !localApply && !globalRefresh && !this->FocusCycleRequested)
	{
		return;
	}
	if (this->FocusCycleRequested && !localRefresh && !globalRefresh)
	{
		this->CycleFocus();
		this->FocusCycleRequested = false;
		this->RebuildActivePanels();
		for (const SkillPanel& panel : this->Panels)
		{
			if (panel.Group == this->FocusedGroup && panel.Subject)
			{
				this->Subject = panel.Subject;
				break;
			}
		}
		return;
	}
	if (this->FocusCycleRequested)
	{
		this->LocalRefreshRequested = true;
	}

	if (localRefresh)
	{
		std::vector<TechnoClass*> panelUnits{};
		for (TechnoClass* unit : this->SelectedUnits)
		{
			if (!unit)
			{
				continue;
			}
			TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
			SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
			if (status && status->HasAnySkill())
			{
				panelUnits.push_back(unit);
			}
		}
		this->Subject = panelUnits.empty()
			? (this->SelectedUnits.empty() ? nullptr : this->SelectedUnits.front())
			: panelUnits.front();
		this->LocalCandidates.clear();
		this->CollectCandidates(panelUnits, false, this->LocalCandidates);
		for (const std::string& id : this->ActiveOverrides)
		{
			CommandSetData* set = CommandSetRegistry::GetOrRegister(id);
			if (set && !set->IsGlobal)
			{
				this->AddCandidate(this->LocalCandidates, set, panelUnits, false);
			}
		}
	}

	std::vector<PanelCandidate> candidates = this->LocalCandidates;
	for (const PanelCandidate& candidate : this->GlobalCandidates)
	{
		candidates.push_back(candidate);
	}
	this->ApplyCandidates(candidates, localRefresh || localApply, globalRefresh);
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
	if (overrideUnits)
	{
		this->SelectedUnits = button->Units;
	}
	struct UnitRestore
	{
		SkillUIManager* Manager;
		bool Active;
		std::vector<TechnoClass*> Selected;
		~UnitRestore()
		{
			if (Active)
			{
				Manager->SelectedUnits = Selected;
				}
		}
	} restore{ this, overrideUnits, savedSelected };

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
			this->SelectedUnits;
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
			if (skill->ProductionMode == SkillProductionMode::Building)
			{
				this->BeginPlacement(button->Button->SkillId);
				return;
			}
			if (nextSkill)
			{
				const SkillTypeData* next = SkillTypeRegistry::Get(nextSkill);
				if (next)
				{
					const std::vector<TechnoClass*> savedSelected = this->SelectedUnits;
					this->SelectedUnits = prodUnits;
					this->BeginTargeting(nextSkill, next->AllowGround ? 3 : 2, true);
					this->SelectedUnits = savedSelected;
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
		this->SelectedUnits;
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
	if (overrideUnits)
	{
		this->SelectedUnits = button->Units;
	}
	struct UnitRestore
	{
		SkillUIManager* Manager;
		bool Active;
		std::vector<TechnoClass*> Selected;
		~UnitRestore()
		{
			if (Active)
			{
				Manager->SelectedUnits = Selected;
				}
		}
	} restore{ this, overrideUnits, savedSelected };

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
			this->SelectedUnits;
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
		this->SelectedUnits;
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
	this->LocalRefreshRequested = true;
}

void SkillUIManager::Cancel()
{
	this->CancelPendingForUnits();
	this->ActiveOverrides.clear();
	this->LocalRefreshRequested = true;
}

void SkillUIManager::BeginTargeting(uint64_t skillId, uint8_t targetKind, bool singleCaster)
{
	const SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data || data->Type == SkillType::Self)
	{
		return;
	}

	this->TargetingPool.clear();
	const std::vector<TechnoClass*>& candidates = this->SelectedUnits;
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
		this->CancelTargeting();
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
	const std::vector<TechnoClass*> previousPool = this->TargetingPool;
	const bool previousPoolMatches = exclude && this->TargetingSkill == skillId
		&& !previousPool.empty();
	this->TargetingPool.clear();
	std::vector<TechnoClass*> candidates{};
	if (previousPoolMatches)
	{
		candidates = previousPool;
	}
	else
	{
		candidates = this->SelectedUnits;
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
		this->CancelTargeting();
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

void SkillUIManager::EndPlacement(bool cancelPending)
{
	if (cancelPending)
	{
		this->CancelPendingForUnits();
	}
	this->PlacementMode = false;
	this->PlacementSkill = 0;
	this->EndTargeting();
}
void SkillUIManager::CancelTargeting()
{
	Debug::Log("[SkillTarget] CancelTargeting skill=%llu pool=%d\n",
		static_cast<unsigned long long>(this->TargetingSkill),
		static_cast<int>(this->TargetingPool.size()));
	this->ResetTargetingState();
}

void SkillUIManager::EndTargeting()
{
	Debug::Log("[SkillTarget] EndTargeting skill=%llu pool=%d\n",
		static_cast<unsigned long long>(this->TargetingSkill),
		static_cast<int>(this->TargetingPool.size()));
	this->ResetTargetingState();
}

void SkillUIManager::CancelTargetingAndPending()
{
	this->CancelPendingForUnits();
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
		if (escDown)
		{
			rightWasDown = rmbDown;
			this->EndPlacement();
			return;
		}
		if (rmbDown && !rightWasDown)
		{
			rightWasDown = true;
			this->EndPlacement(false);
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
				bool anyPlaced = false;
				bool anyImmobile = false;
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
						if (!abstract_cast<FootClass*>(unit))
						{
							anyImmobile = true;
						}
						anyPlaced = status->RequestPlaceProduction(this->PlacementSkill, cell) || anyPlaced;
					}
				}
				if (!anyPlaced && anyImmobile)
				{
					this->TargetingWaitRelease = true;
					this->SuppressNextClick = true;
					leftWasDown = lmbDown;
					return;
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
			TechnoClass* objectTechno = abstract_cast<TechnoClass*>(object);
			if (object && !objectTechno)
			{
				// Trees and other non-Techno cell content are valid ground
				// targets when the skill allows ground placement.
				if (data && data->AllowGround)
				{
					kind = 1;
					target = TargetClass(object);
				}
				else
				{
					Debug::Log("[SkillUI] non-techno target not allowed on ground\n");
					leftWasDown = leftDown;
					return;
				}
			}
			else if (object)
			{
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
		bool anyUsableCaster = false;
		for (TechnoClass* unit : casters)
		{
			TechnoExt::ExtData* ext = unit ? TechnoExt::ExtMap.Find(unit) : nullptr;
			SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
			if (!status)
			{
				continue;
			}
			if (!data || data->Range <= 0 || status->IsInRange(cell, data->Range, data->MinRange)
				|| abstract_cast<FootClass*>(unit))
			{
				anyUsableCaster = true;
				break;
			}
		}
		if (!anyUsableCaster)
		{
			PlaySkillFailSound(data);
			this->TargetingWaitRelease = true;
			this->SuppressNextClick = true;
			leftWasDown = leftDown;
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
				: (target.As_Object()
					? static_cast<AbstractClass*>(target.As_Object())
					: static_cast<AbstractClass*>(pCell));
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
		Debug::Log("[SkillTarget] after raise raised=%d skill=%llu pool=%d targeting=%d\n",
			raised ? 1 : 0,
			static_cast<unsigned long long>(this->TargetingSkill),
			static_cast<int>(this->TargetingPool.size()),
			this->Targeting ? 1 : 0);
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
		this->LocalRefreshRequested = true;
		return;
	}
	Debug::Log("[SkillSet] back overrides=%d\n",
		static_cast<int>(this->ActiveOverrides.size()));
	this->ActiveOverrides.pop_back();
	this->LocalRefreshRequested = true;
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

	for (const SkillPanel* active : this->ActivePanels)
	{
		if (!active)
		{
			continue;
		}
		const SkillPanel& panel = *active;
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
			this->SelectedUnits;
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
}

void SkillUIManager::CancelPendingForUnits()
{
	auto cancel = [&](TechnoClass* unit)
	{
		if (!unit)
		{
			return;
		}
		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (status)
		{
			status->CancelPendingCast();
		}
	};
	for (TechnoClass* unit : this->TargetingPool)
	{
		cancel(unit);
	}
	for (TechnoClass* unit : this->SelectedUnits)
	{
		cancel(unit);
	}
	cancel(this->Subject);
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
