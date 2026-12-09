#include <GameClasses.h>
#include "SkillUI.h"

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <string>
#include <cwchar>
#include <cmath>
#include <chrono>
#include <limits>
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

static CellStruct ResolveClickCellFromMouse();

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
		if (anchor == "MIDDLELEFT" || anchor == "LEFTMIDDLE")
		{
			x = view.X + set->X;
			y = view.Y + (view.Height - height) / 2 + set->Y;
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
		SkillCommandEvent::Raise(status->pTechno, data->Id,
			SkillCommandEvent::Command::PlaceProduction, cell);
		return;
	}
	SkillCastEvent::Raise(status->pTechno, data->Id,
		static_cast<SkillCastEvent::TargetKind>(kind), cell, target.As_Object());
}
static bool IsEligibleCaster(SkillStatus* status, uint64_t skillId, bool placement = false)
{
	if (!status || !status->HasSkill(skillId))
	{
		return false;
	}
	if (placement)
	{
		return status->GetProductionReadyCount(skillId) > 0
			&& status->CanExecuteReadyNext(skillId)
			&& !status->HasPendingCast();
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
	long long nearestDistance = 0;
	for (TechnoClass* unit : units)
	{
		if (!unit)
		{
			continue;
		}
		const CoordStruct pos = unit->GetCoords();
		const long long dx = static_cast<long long>(pos.X) - target.X;
		const long long dy = static_cast<long long>(pos.Y) - target.Y;
		const long long distance = dx * dx + dy * dy;
		if (!nearest || distance < nearestDistance)
		{
			nearest = unit;
			nearestDistance = distance;
		}
	}
	return nearest;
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
		if (!unit)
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
	if (exclude && candidates.size() > 1)
	{
		candidates.erase(std::remove(candidates.begin(), candidates.end(), exclude), candidates.end());
	}
	if (candidates.empty())
	{
		return nullptr;
	}
	if (skill->SelectCaster == SkillSelectCaster::Nearest)
	{
		return PickNearestCaster(candidates, cell);
	}

	// SelectCaster::All callers that need every caster iterate the pool; this
	// single-pick helper must be deterministic and must not consume a process RNG.
	return candidates.front();
}

static void FilterCasterUnits(const SkillTypeData* skill,
	std::vector<TechnoClass*>& units, const CellStruct& cell)
{
	if (!skill || skill->SelectCaster != SkillSelectCaster::Nearest || units.size() < 2)
	{
		return;
	}
	TechnoClass* chosen = ChooseCasterFromPool(skill, units, cell, nullptr);
	units.clear();
	if (chosen)
	{
		units.push_back(chosen);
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
			const SkillTypeData* skill = SkillTypeRegistry::Get(button->SkillId);
			if (!skill || ownerStatus->EvaluateAvailabilityRaw(skill) == SkillAvailability::Hide)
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
				const SkillAvailability availability = status->EvaluateAvailabilityRaw(skill);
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

void SkillUIManager::RefreshCostWatchers(const std::vector<TechnoClass*>& units)
{
	for (TechnoClass* unit : units)
	{
		TechnoExt::ExtData* ext = unit ? TechnoExt::ExtMap.Find(unit) : nullptr;
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (status)
		{
			status->UpdateCostWatchers();
		}
	}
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
	this->RefreshCostWatchers(button->Units);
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
			refs.push_back(SubscriptionRef{ panelId, button });
		}
	}
	this->RefreshCostWatchers(button->Units);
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
	std::vector<TechnoClass*> units{};
	for (SkillButton* button : panel.Buttons)
	{
		if (!button)
		{
			continue;
		}
		for (TechnoClass* unit : button->Units)
		{
			if (std::find(units.begin(), units.end(), unit) == units.end())
			{
				units.push_back(unit);
			}
		}
	}
	this->RefreshCostWatchers(units);
}

bool SkillUIManager::IsUnitReported(TechnoClass* unit)
{
	if (!unit)
	{
		return false;
	}
	auto unitIt = SkillUIManager::Instance.Subscriptions.find(unit);
	return unitIt != SkillUIManager::Instance.Subscriptions.end()
		&& !unitIt->second.empty();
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
	for (SkillUiEvent& event : SkillUIManager::Instance.SkillUiEvents)
	{
		if (event.Type == SkillUiEventType::SkillReport
			&& event.Unit == unit && event.SkillId == skillId)
		{
			event.Kind = kind;
			event.NewValue = newValue;
			event.Structural = event.Structural || structural;
			event.Source = source;
			return;
		}
	}
	SkillUiEvent event{};
	event.Type = SkillUiEventType::SkillReport;
	event.Unit = unit;
	event.SkillId = skillId;
	event.Kind = kind;
	event.OldValue = oldValue;
	event.NewValue = newValue;
	event.Structural = structural;
	event.Source = source;
	SkillUIManager::Instance.SkillUiEvents.push_back(event);
}

static SkillContribution BuildContribution(TechnoClass* unit, SkillStatus* status,
	uint64_t skillId, SkillRuntime* runtime, const SkillTypeData* data)
{
	SkillContribution contribution{};
	contribution.Unit = unit;
	contribution.SkillId = skillId;
	contribution.Visible = status->IsVisible(skillId);
	contribution.CanCast = contribution.Visible && status->CanCast(skillId);
	contribution.AutoCast = status->IsAutoCastEnabled(skillId);
	contribution.Charges = runtime->ChargeCount;
	contribution.ChargeRemain = std::max(0, runtime->RechargeTimer);
	contribution.Production = data->Type == SkillType::Production;
	if (contribution.Production)
	{
		contribution.Orders = status->GetProductionOrderCount(skillId);
		contribution.Active = status->IsProductionActive(skillId) ? 1 : 0;
		contribution.Held = status->IsProductionHeld(skillId) ? 1 : 0;
		contribution.NoFunds = status->IsProductionNoFunds(skillId) ? 1 : 0;
		contribution.Ready = status->GetProductionReadyCount(skillId);
		contribution.Progress = status->GetProductionProgress(skillId);
		contribution.ProductionDuration = status->GetProductionDuration(skillId);
	}
	return contribution;
}

void SkillUIManager::OnSkillChanged(TechnoClass* unit, uint64_t skillId, bool structural,
	uint8_t kind)
{
	if (!unit)
	{
		return;
	}
	if (kind == static_cast<uint8_t>(SkillUiChangeKind::PendingStart)
		&& SkillUIManager::Instance.CastAttempt.Active
		&& skillId == SkillUIManager::Instance.CastAttempt.SkillId
		&& std::find(SkillUIManager::Instance.CastAttempt.Casters.begin(),
			SkillUIManager::Instance.CastAttempt.Casters.end(), unit)
			!= SkillUIManager::Instance.CastAttempt.Casters.end())
	{
		Debug::Log("[SkillTarget] attempt success via PendingStart skill=%llu unit=%p\n",
			static_cast<unsigned long long>(skillId), static_cast<void*>(unit));
		SkillUIManager::Instance.CastAttempt.Active = false;
		SkillUIManager::Instance.EndTargeting();
		return;
	}
	if (!skillId)
	{
		if (structural)
		{
			SkillUIManager::Instance.RefreshGlobalCandidatesForUnit(unit);
			SkillUIManager::RequestLocalRebuild();
			SkillUIManager::Instance.GlobalTargetedRefresh = true;
		}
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
		std::vector<SkillButton*> buttons = SkillUIManager::Instance.ButtonsForSkill(skillId);
		if (!buttons.empty())
		{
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
	SkillUIManager::Instance.SyncRuntimeContribution(unit, skillId, &contribution);

	const UnitKey unitKey = MakeUnitKey(unit);
	const int deadline = static_cast<int>(Unsorted::CurrentFrame.get())
		+ runtime->Cooldown;
	if (runtime->Cooldown > 0)
	{
		SkillUIManager::Instance.Cooldowns.Push(skillId, unitKey, deadline);
	}
	else
	{
		SkillUIManager::Instance.Cooldowns.Erase(skillId, unitKey);
	}
	for (auto& [groupId, group] : SkillUIManager::Instance.Groups)
	{
		(void)groupId;
		if (group.Members.find(unitKey) == group.Members.end())
		{
			continue;
		}
		if (runtime->Cooldown > 0)
		{
			group.Cooldowns.Push(skillId, unitKey, deadline);
		}
		else
		{
			group.Cooldowns.Erase(skillId, unitKey);
		}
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
		buttons = SkillUIManager::Instance.ButtonsForSkill(skillId);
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
		const bool containsUnit =
			std::find(button->Units.begin(), button->Units.end(), unit) != button->Units.end();
		if (!containsUnit && !structural)
		{
			continue;
		}
		button->ApplyContribution(unit, &contribution);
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
		if (contribution.Visible && contribution.Unit
			&& contribution.Unit->IsAlive && !contribution.Unit->InLimbo)
		{
			aggregate.TotalCharges += contribution.Charges;
		}
		const int inFlight = (contribution.Active > 0 || contribution.Held > 0
			|| contribution.NoFunds > 0) ? 1 : 0;
		aggregate.TotalOrders += contribution.Orders + inFlight;
		aggregate.TotalActive += contribution.Active;
		aggregate.TotalHeld += contribution.Held;
		aggregate.TotalNoFunds += contribution.NoFunds;
		aggregate.TotalReady += contribution.Ready;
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

static SkillAggregate BuildButtonAggregate(
	const ButtonRuntime& button, uint64_t skillId)
{
	std::vector<UnitContribution> selected{};
	selected.reserve(button.Contributions.size());
	for (const auto& [key, contribution] : button.Contributions)
	{
		(void)key;
		selected.push_back(contribution);
	}
	return BuildAggregateFromList(selected, skillId);
}

void SkillUIManager::SyncRuntimeContribution(TechnoClass* unit, uint64_t skillId,
	const UnitContribution* value, bool markDirty)
{
	if (!unit || !skillId)
	{
		return;
	}
	const UnitKey key = MakeUnitKey(unit);
	for (auto& [groupId, group] : this->Groups)
	{
		(void)groupId;
		auto member = group.Members.find(key);
		if (member == group.Members.end())
		{
			continue;
		}
		if (value)
		{
			member->second.Contributions[skillId] = *value;
		}
		else
		{
			member->second.Contributions.erase(skillId);
		}
		if (markDirty)
		{
			group.Dirty = true;
		}
	}
}

ButtonRuntime* SkillUIManager::EnsureButtonRuntime(const std::string& groupId,
	CommandButtonData* button)
{
	if (groupId.empty() || !button)
	{
		return nullptr;
	}
	auto group = this->Groups.find(groupId);
	if (group == this->Groups.end())
	{
		return nullptr;
	}
	for (ButtonRuntime& runtime : group->second.Buttons)
	{
		if (runtime.Button == button)
		{
			return &runtime;
		}
	}
	ButtonRuntime created{};
	created.SkillId = button->SkillId;
	created.Button = button;
	group->second.Buttons.push_back(std::move(created));
	return &group->second.Buttons.back();
}

const ButtonRuntime* SkillUIManager::FindButtonRuntime(
	const std::string& groupId, CommandButtonData* button) const
{
	if (groupId.empty() || !button)
	{
		return nullptr;
	}
	auto group = this->Groups.find(groupId);
	if (group == this->Groups.end())
	{
		return nullptr;
	}
	for (const ButtonRuntime& runtime : group->second.Buttons)
	{
		if (runtime.Button == button)
		{
			return &runtime;
		}
	}
	return nullptr;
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

void SkillButton::EnsureIcon()
{
	if (!this->Button)
	{
		return;
	}
	if (!this->Button->Icon.empty())
	{
		if (!this->Button->IconSHPLoaded)
		{
			this->Button->IconSHPLoaded = true;
			this->Button->IconSHP = FileSystem::LoadSHPFile(this->Button->Icon.c_str());
		}
	}
	else if (!this->Button->IconPCX.empty() && !this->Button->IconLoaded)
	{
		this->Button->IconLoaded = true;
		PCX::Instance->LoadFile(this->Button->IconPCX.c_str());
		this->Button->IconSurface = PCX::Instance->GetSurface(this->Button->IconPCX.c_str());
	}
}

bool SkillButton::HasOtherButtonContribution(TechnoClass* unit) const
{
	if (!unit || !this->Button || !this->Panel)
	{
		return false;
	}
	for (SkillButton* button : this->Panel->Buttons)
	{
		if (!button || button == this || !button->Button)
		{
			continue;
		}
		if (button->Button->SkillId == this->Button->SkillId
			&& std::find(button->Units.begin(), button->Units.end(), unit)
				!= button->Units.end())
		{
			return true;
		}
	}
	return false;
}

ButtonRuntime* SkillButton::Runtime()
{
	if (!this->Panel || !this->Button)
	{
		return nullptr;
	}
	return SkillUIManager::Instance.EnsureButtonRuntime(
		this->Panel->Group, this->Button);
}

void SkillButton::RefreshAvailability()
{
	this->EnsureIcon();
	ButtonRuntime* runtime = this->Runtime();
	if (!runtime)
	{
		this->CastDisabled = false;
		return;
	}

	std::vector<UnitKey> oldKeys{};
	oldKeys.reserve(runtime->Contributions.size());
	for (const auto& [key, contribution] : runtime->Contributions)
	{
		(void)contribution;
		oldKeys.push_back(key);
	}
	runtime->Contributions.clear();

	if (this->Button->Action == CommandAction::CastSkill
		&& this->Button->SkillId && !this->Units.empty())
	{
		const SkillTypeData* data = SkillTypeRegistry::Get(this->Button->SkillId);
		for (TechnoClass* unit : this->Units)
		{
			if (!unit || !data)
			{
				continue;
			}
			TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
			SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
			SkillRuntime* skillRuntime = status ? status->GetRuntime(this->Button->SkillId) : nullptr;
			if (skillRuntime)
			{
				runtime->Contributions[SkillUIManager::MakeUnitKey(unit)] = BuildContribution(
					unit, status, this->Button->SkillId, skillRuntime, data);
			}
		}
	}

	runtime->Aggregate = BuildButtonAggregate(*runtime, this->Button->SkillId);
	this->CastDisabled = !runtime->Aggregate.CanCast;

	for (const UnitKey& key : oldKeys)
	{
		if (runtime->Contributions.find(key) == runtime->Contributions.end()
			&& key.Ptr && !this->HasOtherButtonContribution(key.Ptr))
		{
			SkillUIManager::Instance.SyncRuntimeContribution(key.Ptr,
				this->Button->SkillId, nullptr, false);
		}
	}
	for (const auto& [key, contribution] : runtime->Contributions)
	{
		if (key.Ptr)
		{
			SkillUIManager::Instance.SyncRuntimeContribution(key.Ptr,
				this->Button->SkillId, &contribution, false);
		}
	}
}

SkillClockState SkillButton::ComputeClock(
	const SkillAggregate* aggregate, const SkillTypeData* skill) const
{
	SkillClockState clock{};
	if (!skill || !this->Button)
	{
		return clock;
	}

	static const std::map<UnitKey, UnitContribution> emptyContributions{};
	const ButtonRuntime* runtimeButton = this->Panel
		? SkillUIManager::Instance.FindButtonRuntime(this->Panel->Group,
			this->Button)
		: nullptr;
	const auto& contributions = runtimeButton
		? runtimeButton->Contributions : emptyContributions;

	const bool isProduction = skill->Type == SkillType::Production;
	const SkillProductionState prodState = aggregate
		? aggregate->ProdState : SkillProductionState::Idle;
	const bool productionBuilding = isProduction
		&& (prodState == SkillProductionState::Producing
			|| prodState == SkillProductionState::OnHoldManual
			|| prodState == SkillProductionState::OnHoldNoFunds);
	if (productionBuilding)
	{
		int liveRemain = -1;
		int liveDuration = 0;
		for (const auto& [unit, contribution] : contributions)
		{
			(void)unit;
			if (!contribution.Production
				|| (contribution.Active <= 0 && contribution.Held <= 0
					&& contribution.NoFunds <= 0 && contribution.Orders <= 0))
			{
				continue;
			}
			const int unitDuration = std::max(1, contribution.ProductionDuration);
			const int progress = std::clamp(
				contribution.Progress, 0, unitDuration);
			const int unitRemain = std::clamp(unitDuration - progress, 0, unitDuration);
			if (liveRemain < 0 || unitRemain < liveRemain)
			{
				liveRemain = unitRemain;
				liveDuration = unitDuration;
			}
		}
		if (liveRemain >= 0)
		{
			clock.Remain = liveRemain;
			clock.Duration = liveDuration;
			clock.Production = true;
		}
		return clock;
	}

	int maxCharge = -1;
	int maxCooldown = -1;
	if (this->Panel && !this->Panel->Group.empty())
	{
		auto group = SkillUIManager::Instance.Groups.find(this->Panel->Group);
		if (group != SkillUIManager::Instance.Groups.end())
		{
			const CooldownEntry* top =
				group->second.Cooldowns.TopForSkill(this->Button->SkillId);
			if (top)
			{
				maxCooldown = std::max(0,
					top->Deadline - static_cast<int>(Unsorted::CurrentFrame.get()));
			}
		}
	}
	for (const auto& [unit, contribution] : contributions)
	{
		(void)unit;
		if (skill->MaxCharges > 0 && skill->ChargeTime > 0
			&& contribution.Charges < skill->MaxCharges)
		{
			maxCharge = std::max(maxCharge, std::max(0, contribution.ChargeRemain));
		}
	}
	if (maxCharge > 0 && maxCooldown > 0)
	{
		if (maxCharge <= maxCooldown)
		{
			clock.Remain = maxCharge;
			clock.Duration = skill->ChargeTime;
		}
		else
		{
			clock.Remain = maxCooldown;
			clock.Duration = skill->Cooldown;
		}
	}
	else if (maxCharge > 0)
	{
		clock.Remain = maxCharge;
		clock.Duration = skill->ChargeTime;
	}
	else if (maxCooldown > 0)
	{
		clock.Remain = maxCooldown;
		clock.Duration = skill->Cooldown;
	}
	return clock;
}

void SkillButton::ApplyContribution(TechnoClass* unit,
	const SkillContribution* newValue)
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
	ButtonRuntime* runtime = this->Runtime();
	if (!runtime)
	{
		return;
	}
	const UnitKey key = SkillUIManager::MakeUnitKey(unit);
	if (newValue)
	{
		runtime->Contributions[key] = *newValue;
	}
	else
	{
		runtime->Contributions.erase(key);
	}
	runtime->Aggregate = BuildButtonAggregate(*runtime, this->Button->SkillId);
	this->CastDisabled = !runtime->Aggregate.CanCast;

	if (newValue)
	{
		SkillUIManager::Instance.SyncRuntimeContribution(unit,
			this->Button->SkillId, &runtime->Contributions[key]);
	}
	else if (!this->HasOtherButtonContribution(unit))
	{
		SkillUIManager::Instance.SyncRuntimeContribution(unit,
			this->Button->SkillId, nullptr);
	}
}

void SkillButton::RemoveContribution(TechnoClass* unit)
{
	if (!unit)
	{
		return;
	}
	ButtonRuntime* runtime = this->Runtime();
	if (!runtime)
	{
		return;
	}
	runtime->Contributions.erase(SkillUIManager::MakeUnitKey(unit));
	runtime->Aggregate = BuildButtonAggregate(*runtime,
		this->Button ? this->Button->SkillId : 0);
	this->CastDisabled = !runtime->Aggregate.CanCast;
	if (this->Button && !this->HasOtherButtonContribution(unit))
	{
		SkillUIManager::Instance.SyncRuntimeContribution(unit,
			this->Button->SkillId, nullptr);
	}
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
		&& !SkillUIManager::Instance.DisplayedGroup.empty()
		&& this->Panel->Group != SkillUIManager::Instance.DisplayedGroup)
	{
		return false;
	}
	if (!forced)
	{
		return false;
	}

	if ((!SkillUIManager::Instance.Visible && !this->GlobalPanel)
		|| !this->Button)
	{
		return false;
	}

	const bool cast = this->Button->Action == CommandAction::CastSkill;
	const uint64_t skillId = this->Button->SkillId;
	SkillTypeData* skill = nullptr;
	const ButtonRuntime* runtimeButton = nullptr;
	if (cast && this->Panel)
	{
		runtimeButton = SkillUIManager::Instance.FindButtonRuntime(
			this->Panel->Group, this->Button);
	}

	if (cast)
	{
		skill = SkillTypeRegistry::Get(skillId);
		if (!skill || !runtimeButton || runtimeButton->Contributions.empty()
			|| !runtimeButton->Aggregate.Visible)
		{
			return false;
		}
	}

	const SkillAggregate* aggregate = runtimeButton
		? &runtimeButton->Aggregate : nullptr;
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
	int totalReady = aggregate ? aggregate->TotalReady : 0;
	DSurface* surface = DSurface::Composite;
	if (!surface)
	{
		return false;
	}
	RectangleStruct rect{ this->X, this->Y, this->Width, this->Height };
	surface->FillRect(&rect, Drawing::RGB_To_Int(32, 32, 32));
	if (!this->Button->Icon.empty())
	{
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
	const SkillClockState clock = this->ComputeClock(aggregate, skill);

	if (clock.Remain > 0 || (clock.Production && clock.Remain >= 0))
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
			const int duration = std::max(1, clock.Duration);
			const int remain = std::clamp(clock.Remain < 0 ? 0 : clock.Remain, 0, duration);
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

	if (cast && clock.Remain > 0)
	{
		std::wstring cooldown = std::to_wstring(clock.Remain);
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
	bool autoCastOn = cast && skill && skill->AutoCast
		&& aggregate && aggregate->TotalAutoCast > 0;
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
		&& !SkillUIManager::Instance.DisplayedGroup.empty()
		&& this->Panel->Group != SkillUIManager::Instance.DisplayedGroup)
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
		&& !SkillUIManager::Instance.DisplayedGroup.empty()
		&& this->Panel->Group != SkillUIManager::Instance.DisplayedGroup)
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

	if (SkillPerf::UIRenderTicks % 60 == 0)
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

void SkillUIManager::BeginCastAttempt(uint64_t skillId, uint8_t kind, CellStruct cell,
	TargetClass target, const std::vector<TechnoClass*>& casters)
{
	this->CastAttempt = {};
	this->CastAttempt.Active = !casters.empty();
	this->CastAttempt.SkillId = skillId;
	this->CastAttempt.Kind = kind;
	this->CastAttempt.Cell = cell;
	this->CastAttempt.Target = target;
	this->CastAttempt.Casters = casters;
	this->CastAttempt.EnqueuedAt = static_cast<int>(Unsorted::CurrentFrame.get());
	this->TargetingWaitRelease = true;
	this->SuppressNextClick = true;
	Debug::Log("[SkillTarget] attempt begin skill=%llu casters=%d frame=%d\n",
		static_cast<unsigned long long>(skillId),
		static_cast<int>(casters.size()), this->CastAttempt.EnqueuedAt);
}

bool SkillUIManager::UpdateCastAttempt()
{
	if (!this->CastAttempt.Active)
	{
		return false;
	}
	bool anyPending = false;
	bool anyEligible = false;
	for (TechnoClass* caster : this->CastAttempt.Casters)
	{
		TechnoExt::ExtData* ext = caster ? TechnoExt::ExtMap.Find(caster) : nullptr;
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (!status || !caster->IsAlive || caster->InLimbo)
		{
			continue;
		}
		if (status->HasPendingCast())
		{
			anyPending = true;
			break;
		}
		if (IsEligibleCaster(status, this->CastAttempt.SkillId))
		{
			anyEligible = true;
		}
	}
	if (anyPending)
	{
		Debug::Log("[SkillTarget] attempt success skill=%llu casters=%d\n",
			static_cast<unsigned long long>(this->CastAttempt.SkillId),
			static_cast<int>(this->CastAttempt.Casters.size()));
		this->CastAttempt.Active = false;
		this->EndTargeting();
		return true;
	}
	const int frame = static_cast<int>(Unsorted::CurrentFrame.get());
	const int elapsed = frame - this->CastAttempt.EnqueuedAt;
	if (!anyEligible || elapsed > 180)
	{
		this->FailCastAttempt(!anyEligible ? "no-eligible-caster" : "timeout");
		return true;
	}
	return false;
}

void SkillUIManager::FailCastAttempt(const char* reason)
{
	Debug::Log("[SkillTarget] attempt failed skill=%llu reason=%s\n",
		static_cast<unsigned long long>(this->CastAttempt.SkillId),
		reason ? reason : "unknown");
	const SkillTypeData* data = SkillTypeRegistry::Get(this->CastAttempt.SkillId);
	PlaySkillFailSound(data);
	this->CastAttempt.Active = false;
	this->EndTargeting();
}

void SkillUIManager::BeginPlacementAttempt(uint64_t skillId,
	const std::vector<TechnoClass*>& casters, const std::vector<int>& readyBefore)
{
	this->PlacementAttempt = {};
	this->PlacementAttempt.Active = !casters.empty();
	this->PlacementAttempt.SkillId = skillId;
	this->PlacementAttempt.Casters = casters;
	this->PlacementAttempt.ReadyBefore = readyBefore;
	this->PlacementAttempt.EnqueuedAt = static_cast<int>(Unsorted::CurrentFrame.get());
	this->TargetingWaitRelease = true;
	this->SuppressNextClick = true;
	Debug::Log("[SkillPlacement] attempt begin skill=%llu casters=%d frame=%d\n",
		static_cast<unsigned long long>(skillId), static_cast<int>(casters.size()),
		this->PlacementAttempt.EnqueuedAt);
}

bool SkillUIManager::UpdatePlacementAttempt()
{
	if (!this->PlacementAttempt.Active)
	{
		return false;
	}
	bool anyPending = false;
	bool anyEligible = false;
	for (size_t i = 0; i < this->PlacementAttempt.Casters.size(); ++i)
	{
		TechnoClass* caster = this->PlacementAttempt.Casters[i];
		TechnoExt::ExtData* ext = caster ? TechnoExt::ExtMap.Find(caster) : nullptr;
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (!status || !caster->IsAlive || caster->InLimbo)
		{
			continue;
		}
		const int ready = status->GetProductionReadyCount(this->PlacementAttempt.SkillId);
		const int before = i < this->PlacementAttempt.ReadyBefore.size()
			? this->PlacementAttempt.ReadyBefore[i] : ready;
		if (ready < before)
		{
			anyPending = true;
			break;
		}
		if (status->CanCast(this->PlacementAttempt.SkillId)
			|| status->GetProductionReadyCount(this->PlacementAttempt.SkillId) > 0)
		{
			anyEligible = true;
		}
	}
	if (anyPending)
	{
		this->PlacementAttempt.Active = false;
		this->EndPlacement(false);
		return true;
	}
	const int elapsed = static_cast<int>(Unsorted::CurrentFrame.get())
		- this->PlacementAttempt.EnqueuedAt;
	if (!anyEligible || elapsed > 180)
	{
		PlaySkillFailSound(SkillTypeRegistry::Get(this->PlacementAttempt.SkillId));
		this->PlacementAttempt.Active = false;
		this->EndPlacement(false);
		return true;
	}
	return false;
}

void SkillUIManager::ResetTargetingState()
{
	this->CastAttempt = {};
	this->PlacementAttempt = {};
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

void SkillUIManager::DetachReferences()
{
	// Registries are about to be cleared. Tear down every panel/button/reference
	// first so no UI object can read a dead CommandSetData/SkillTypeData.
	this->InitClear();
}

void SkillUIManager::InitClear()
{
	this->ResetTargetingState();
	SkillStatus::ClearReportCaches();
	this->Cooldowns.Clear();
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
	this->Subscriptions.clear();

	this->SkillUiEvents.clear();
	this->GroupPresets.clear();
	this->Groups.clear();
	this->GroupCreationOrder.clear();
	this->UnitCreationOrder.clear();
	this->NextUnitCreationOrder = 0;
	this->GlobalCarrierIndex.clear();
	this->PlacedBuildingOwners.clear();
	this->GlobalIndexInitialized = false;
	this->GlobalTargetedRefresh = false;
	this->LocalRefreshRequested = false;
	this->LocalApplyRequested = false;
	this->GlobalSetsRegistered = false;
	this->DisplayedGroup.clear();
	this->DisplayCycleRequested = false;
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
	for (const auto& [unit, skills] : this->Subscriptions)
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
}

void SkillUIManager::RemoveUnit(TechnoClass* unit)
{
	if (!unit)
	{
		return;
	}
	const UnitKey removalKey = MakeUnitKey(unit);
	const bool tracked =
		this->Subscriptions.find(unit) != this->Subscriptions.end()
		|| std::find(this->SelectedUnits.begin(), this->SelectedUnits.end(), unit)
			!= this->SelectedUnits.end()
		|| std::find(this->TargetingPool.begin(), this->TargetingPool.end(), unit)
			!= this->TargetingPool.end()
		|| this->Subject == unit
		|| this->GlobalCarrierIndex.find(removalKey) != this->GlobalCarrierIndex.end()
		|| !this->ButtonsForUnit(unit).empty()
		|| this->PlacedBuildingOwners.find(unit) != this->PlacedBuildingOwners.end()
		|| std::any_of(this->Groups.begin(), this->Groups.end(),
			[&](const auto& entry)
			{
				return entry.second.Members.find(removalKey) != entry.second.Members.end();
			});
	if (!tracked)
	{
		return;
	}
	Debug::Log("[SkillRemove] begin unit=%p\n", unit);
	SkillStatus::OnObjectRemoved(unit);
	this->RemoveLocalUnit(unit);
	auto removeUnit = [&](std::vector<TechnoClass*>& units)
	{
		units.erase(std::remove(units.begin(), units.end(), unit), units.end());
	};
	std::vector<SkillPanel*> panels{};
	const std::vector<SkillButton*> buttons = this->ButtonsForUnit(unit);
	if (!buttons.empty())
	{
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
	}
	Debug::Log("[SkillRemove] panels done unit=%p\n", unit);
	this->Subscriptions.erase(unit);
	this->SkillUiEvents.erase(
		std::remove_if(this->SkillUiEvents.begin(), this->SkillUiEvents.end(),
			[&](const SkillUiEvent& event)
			{
				return event.Type == SkillUiEventType::SkillReport
					&& event.Unit == unit;
			}),
		this->SkillUiEvents.end());
	SkillUIManager::UnregisterGlobalUnit(unit);
	this->Cooldowns.EraseUnit(MakeUnitKey(unit));
	this->LocalApplyRequested = true;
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
	this->SkillUiEvents.erase(
		std::remove_if(this->SkillUiEvents.begin(), this->SkillUiEvents.end(),
			[](const SkillUiEvent& event)
			{
				return event.Type == SkillUiEventType::SkillReport;
			}),
		this->SkillUiEvents.end());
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


std::vector<SkillButton*> SkillUIManager::ButtonsForSkill(uint64_t skillId) const
{
	std::vector<SkillButton*> buttons{};
	for (const auto& [unit, skills] : this->Subscriptions)
	{
		auto it = skills.find(skillId);
		if (it == skills.end())
		{
			continue;
		}
		for (const SubscriptionRef& ref : it->second)
		{
			if (ref.Button
				&& std::find(buttons.begin(), buttons.end(), ref.Button) == buttons.end())
			{
				buttons.push_back(ref.Button);
			}
		}
	}
	return buttons;
}

std::vector<SkillButton*> SkillUIManager::ButtonsForUnit(TechnoClass* unit) const
{
	std::vector<SkillButton*> buttons{};
	if (!unit)
	{
		return buttons;
	}
	auto it = this->Subscriptions.find(unit);
	if (it == this->Subscriptions.end())
	{
		return buttons;
	}
	for (const auto& [skillId, refs] : it->second)
	{
		for (const SubscriptionRef& ref : refs)
		{
			if (ref.Button
				&& std::find(buttons.begin(), buttons.end(), ref.Button) == buttons.end())
			{
				buttons.push_back(ref.Button);
			}
		}
	}
	return buttons;
}

void SkillUIManager::RegisterButton(SkillButton* button)
{
	if (!button || !button->Panel)
	{
		return;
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
}

void SkillUIManager::ReindexButtonUnits(SkillButton* button)
{
	if (!button)
	{
		return;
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
	this->ReleasePanelButtons(panel);
	if (panel.Bar)
	{
		panel.Bar->Disabled = true;
	}
	panel.Set = nullptr;
	panel.Sets.clear();
	panel.Subject = nullptr;
	panel.Units.clear();
}

static bool IsPanelUnit(TechnoClass* unit)
{
	return unit && unit->IsAlive && !unit->InLimbo
		&& unit->IsOwnedByCurrentPlayer;
}

static bool SetHasVisibleContribution(TechnoClass* unit, CommandSetData* set)
{
	if (!unit || !set)
	{
		return false;
	}
	TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
	SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
	if (!status)
	{
		return false;
	}
	auto visible = [&](const std::string& buttonId)
	{
		CommandButtonData* button = CommandSetRegistry::GetButton(buttonId);
		if (!button || !button->SkillId)
		{
			return false;
		}
		return status->GetRuntime(button->SkillId)
			&& status->IsVisible(button->SkillId);
	};
	for (const std::string& id : set->Buttons)
	{
		if (visible(id))
		{
			return true;
		}
	}
	for (const auto& [slot, ids] : set->SlotButtons)
	{
		(void)slot;
		for (const std::string& id : ids)
		{
			if (visible(id))
			{
				return true;
			}
		}
	}
	return false;
}

static std::string NormalizeGroupId(const std::string& value)
{
	size_t begin = 0;
	while (begin < value.size() && (value[begin] == ' ' || value[begin] == '\t'))
	{
		++begin;
	}
	size_t end = value.size();
	while (end > begin && (value[end - 1] == ' ' || value[end - 1] == '\t'))
	{
		--end;
	}
	return begin == end ? std::string("default") : value.substr(begin, end - begin);
}

UnitKey SkillUIManager::MakeUnitKey(TechnoClass* unit)
{
	return UnitKey{ unit, unit ? unit->UniqueID : 0 };
}

GroupRuntime* SkillUIManager::FindOrCreateGroup(const std::string& groupId)
{
	const std::string normalized = NormalizeGroupId(groupId);
	auto runtime = this->Groups.find(normalized);
	if (runtime != this->Groups.end())
	{
		return &runtime->second;
	}

	auto preset = this->GroupPresets.find(normalized);
	if (preset == this->GroupPresets.end())
	{
		GroupPreset created{};
		created.GroupId = normalized;
		preset = this->GroupPresets.emplace(normalized, std::move(created)).first;
	}
	if (std::find(this->GroupCreationOrder.begin(), this->GroupCreationOrder.end(), normalized)
		== this->GroupCreationOrder.end())
	{
		this->GroupCreationOrder.push_back(normalized);
	}

	GroupRuntime created{};
	created.Preset = &preset->second;
	for (const ButtonPreset& button : preset->second.Buttons)
	{
		ButtonRuntime runtimeButton{};
		runtimeButton.SkillId = button.SkillId;
		runtimeButton.Button = button.Button;
		created.Buttons.push_back(std::move(runtimeButton));
	}
	auto inserted = this->Groups.emplace(normalized, std::move(created)).first;
	return &inserted->second;
}

void SkillUIManager::AddUnitToGroup(GroupRuntime& group, TechnoClass* unit)
{
	const UnitKey key = MakeUnitKey(unit);
	if (!key.IsValid())
	{
		return;
	}
	if (group.Members.find(key) == group.Members.end())
	{
		UnitRuntime runtime{};
		runtime.Unit = key;
		group.Members.emplace(key, std::move(runtime));
		if (std::find(group.MemberOrder.begin(), group.MemberOrder.end(), key)
			== group.MemberOrder.end())
		{
			group.MemberOrder.push_back(key);
		}
	}
	if (!group.Focus.IsValid())
	{
		group.Focus = key;
	}

	TechnoExt::ExtData* ext = unit ? TechnoExt::ExtMap.Find(unit) : nullptr;
	SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
	if (status)
	{
		for (const auto& [skillId, runtime] : status->GetRuntimes())
		{
			if (runtime.Cooldown > 0)
			{
				const int deadline =
					static_cast<int>(Unsorted::CurrentFrame.get()) + runtime.Cooldown;
				this->Cooldowns.Push(skillId, key, deadline);
				group.Cooldowns.Push(skillId, key, deadline);
			}
		}
	}
	group.Dirty = true;
}

void SkillUIManager::RemoveUnitFromGroup(GroupRuntime& group, const UnitKey& unit)
{
	group.Members.erase(unit);
	for (ButtonRuntime& button : group.Buttons)
	{
		button.Contributions.erase(unit);
		button.Aggregate = BuildButtonAggregate(button, button.SkillId);
	}
	group.Cooldowns.EraseUnit(unit);
	group.MemberOrder.erase(
		std::remove(group.MemberOrder.begin(), group.MemberOrder.end(), unit),
		group.MemberOrder.end());
	if (group.Focus == unit)
	{
		group.Focus = UnitKey{};
	}
	RecomputeGroupFocus(group);
	group.Dirty = true;

	if (group.Members.empty() && !this->GroupHasVisibleButton(group))
	{
		const std::string groupId = group.Preset ? group.Preset->GroupId : std::string{};
		if (!groupId.empty())
		{
			this->Groups.erase(groupId);
		}
	}
}

void SkillUIManager::RecomputeGroupFocus(GroupRuntime& group)
{
	if (group.Focus.IsValid() && group.Members.find(group.Focus) != group.Members.end())
	{
		return;
	}
	group.Focus = UnitKey{};
	for (const UnitKey& key : group.MemberOrder)
	{
		if (group.Members.find(key) != group.Members.end())
		{
			group.Focus = key;
			return;
		}
	}
	if (!group.Members.empty())
	{
		group.Focus = group.Members.begin()->first;
	}
}

void SkillUIManager::SortGroupSets(GroupRuntime& group)
{
	if (!group.Preset)
	{
		return;
	}
	std::vector<CommandSetData*> sorted{};
	sorted.reserve(group.Sets.size());
	auto append = [&](const CommandSetData* set)
	{
		if (!set)
		{
			return;
		}
		CommandSetData* mutableSet = const_cast<CommandSetData*>(set);
		if (std::find(group.Sets.begin(), group.Sets.end(), mutableSet)
			!= group.Sets.end()
			&& std::find(sorted.begin(), sorted.end(), mutableSet) == sorted.end())
		{
			sorted.push_back(mutableSet);
		}
	};
	append(group.Preset->BaseSet);
	for (const CommandSetData* set : group.Preset->AddSets)
	{
		append(set);
	}
	for (CommandSetData* set : group.Sets)
	{
		if (std::find(sorted.begin(), sorted.end(), set) == sorted.end())
		{
			sorted.push_back(set);
		}
	}
	group.Sets = std::move(sorted);
}

void SkillUIManager::RebuildGroupPresets()
{
	this->GroupPresets.clear();
	this->GroupCreationOrder.clear();
	this->Groups.clear();

	auto addButton = [&](GroupPreset& group, const CommandSetData* set,
		const std::string& buttonId, int slot)
	{
		CommandButtonData* button = CommandSetRegistry::GetButton(buttonId);
		if (!button)
		{
			return;
		}
		const bool exists = std::any_of(group.Buttons.begin(), group.Buttons.end(),
			[&](const ButtonPreset& entry) { return entry.Button == button; });
		if (!exists)
		{
			group.Buttons.push_back(ButtonPreset{
				button->SkillId, button, set, {}, slot });
		}
	};

	for (const auto& [id, setValue] : CommandSetRegistry::GetAllSets())
	{
		(void)id;
		const CommandSetData* set = &setValue;
		const std::string groupId = NormalizeGroupId(set->Group);
		auto [groupIt, inserted] = this->GroupPresets.try_emplace(groupId);
		GroupPreset& group = groupIt->second;
		if (inserted)
		{
			group.GroupId = groupId;
			group.BaseSet = set;
			this->GroupCreationOrder.push_back(groupId);
		}
		else if (set != group.BaseSet
			&& std::find(group.AddSets.begin(), group.AddSets.end(), set)
				== group.AddSets.end())
		{
			group.AddSets.push_back(set);
		}
		group.Priority = std::max(group.Priority, set->Priority);

		for (size_t index = 0; index < set->Buttons.size(); ++index)
		{
			addButton(group, set, set->Buttons[index], static_cast<int>(index));
		}
		for (const auto& [slot, ids] : set->SlotButtons)
		{
			if (ids.empty())
			{
				continue;
			}
			const bool exists = std::any_of(group.Buttons.begin(), group.Buttons.end(),
				[&](const ButtonPreset& entry)
				{
					return entry.Set == set && entry.Slot == slot
						&& !entry.ChoiceIds.empty();
				});
			if (!exists)
			{
				ButtonPreset preset{};
				preset.Set = set;
				preset.ChoiceIds = ids;
				preset.Slot = slot;
				group.Buttons.push_back(std::move(preset));
			}
		}
	}
}

bool SkillUIManager::BuildPanel(SkillPanel& panel,
	const std::vector<CommandSetData*>& sets,
	TechnoClass* subject, const std::vector<TechnoClass*>& units)
{
	if (sets.empty() || !sets.front() || units.empty())
	{
		return false;
	}
	const GroupPreset* preset = nullptr;
	auto presetIt = this->GroupPresets.find(panel.Group);
	if (presetIt != this->GroupPresets.end())
	{
		preset = &presetIt->second;
	}
	CommandSetData* base = sets.front();
	if (preset && preset->BaseSet)
	{
		base = const_cast<CommandSetData*>(preset->BaseSet);
	}
	const std::vector<TechnoClass*> carrierUnits =
		panel.Global ? this->GetGlobalCarrierUnits() : std::vector<TechnoClass*>{};
	const std::vector<TechnoClass*>& sourceUnits =
		panel.Global ? carrierUnits : units;
	std::vector<PanelSlotEntry> entries{};
	int slot = 0;
	std::vector<SkillStatus*> ownerStatuses{};
	for (TechnoClass* unit : sourceUnits)
	{
		if (!IsPanelUnit(unit))
		{
			continue;
		}
		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
		SkillStatus* unitStatus = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (unitStatus
			&& std::find(ownerStatuses.begin(), ownerStatuses.end(), unitStatus) == ownerStatuses.end())
		{
			ownerStatuses.push_back(unitStatus);
		}
	}
	auto add = [&](CommandSetData* set, CommandButtonData* button)
	{
		if (button && slot < this->MaxSlots)
		{
			entries.push_back(PanelSlotEntry{ button, set, slot++, nullptr });
		}
	};

	if (preset && !preset->Buttons.empty())
	{
		for (const ButtonPreset& entry : preset->Buttons)
		{
			CommandButtonData* button = entry.Button;
			if (!button && !entry.ChoiceIds.empty())
			{
				for (SkillStatus* ownerStatus : ownerStatuses)
				{
					button = PickSlotButton(entry.ChoiceIds, ownerStatus, true);
					if (button)
					{
						break;
					}
				}
			}
			if (!button)
			{
				continue;
			}
			bool visible = false;
			for (SkillStatus* ownerStatus : ownerStatuses)
			{
				if (IsCommandButtonVisible(button, ownerStatus, true))
				{
					visible = true;
					break;
				}
			}
			if (visible && slot < this->MaxSlots)
			{
				CommandSetData* set = const_cast<CommandSetData*>(
					entry.Set ? entry.Set : preset->BaseSet);
				entries.push_back(PanelSlotEntry{ button, set, entry.Slot, nullptr });
			}
		}
	}
	else
	{
		for (CommandSetData* set : sets)
		{
			if (!set)
			{
				continue;
			}
			if (!set->SlotButtons.empty())
			{
				for (const auto& [slotNumber, ids] : set->SlotButtons)
				{
					for (SkillStatus* ownerStatus : ownerStatuses)
					{
						CommandButtonData* button = PickSlotButton(ids, ownerStatus, true);
						if (button)
						{
							add(set, button);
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
							add(set, button);
							break;
						}
					}
				}
			}
		}
	}
	return BuildPanelEntries(panel, base, sets, entries, subject, units);
}

bool SkillUIManager::RefreshPanel(SkillPanel& panel,
	const std::vector<CommandSetData*>& sets,
	const std::vector<TechnoClass*>& units)
{
	if (sets.empty() || !sets.front() || units.empty())
	{
		ClearPanel(panel);
		return false;
	}
	CommandSetData* baseSet = sets.front();
	TechnoClass* subject = units.front();
	if (!BuildPanel(panel, sets, subject, units))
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

	if (baseSet->Anchor == CommandAnchor::Unit && subject && TacticalClass::Instance)
	{
		Point2D screen{};
		if (TacticalClass::Instance->CoordsToClient(subject->GetCoords(), &screen))
		{
			LayoutPanel(panel, screen.X + baseSet->X, screen.Y + baseSet->Y, count);
			return true;
		}
	}

	// Lay out relative to (0,0), measure the whole stack, then resolve the
	// base set's screen anchor against the union bounds.
	LayoutPanel(panel, 0, 0, count);
	bool haveBounds = false;
	int minX = 0;
	int minY = 0;
	int maxX = 0;
	int maxY = 0;
	for (SkillButton* button : panel.Buttons)
	{
		if (!button || !button->Button)
		{
			continue;
		}
		const int right = button->X + button->Width;
		const int bottom = button->Y + button->Height;
		if (!haveBounds)
		{
			haveBounds = true;
			minX = button->X;
			minY = button->Y;
			maxX = right;
			maxY = bottom;
		}
		else
		{
			minX = std::min(minX, button->X);
			minY = std::min(minY, button->Y);
			maxX = std::max(maxX, right);
			maxY = std::max(maxY, bottom);
		}
	}
	if (!haveBounds)
	{
		ClearPanel(panel);
		return false;
	}
	int targetX = 0;
	int targetY = 0;
	if (!TryResolveScreenPosition(baseSet, maxX - minX, maxY - minY,
		targetX, targetY))
	{
		ClearPanel(panel);
		return false;
	}
	LayoutPanel(panel, targetX - minX, targetY - minY, count);
	return true;
}

bool SkillUIManager::BuildPanelEntries(SkillPanel& panel, CommandSetData* baseSet,
	const std::vector<CommandSetData*>& sets,
	const std::vector<PanelSlotEntry>& entries, TechnoClass* subject,
	const std::vector<TechnoClass*>& units)
{
	++SkillPerf::PanelBuilds;

	if (!baseSet || sets.empty() || entries.empty() || units.empty())
	{
		ClearPanel(panel);
		return false;
	}

	const bool setChanged = panel.Set != baseSet || panel.Sets != sets;
	if (setChanged)
	{
		this->UnregisterPanelSubscriptions(panel);
		this->ReleasePanelButtons(panel);
	}

	std::vector<SkillButton*> oldButtons{};
	if (!setChanged)
	{
		oldButtons = std::move(panel.Buttons);
		panel.Buttons.clear();
	}

	panel.Set = baseSet;
	panel.Sets = sets;
	panel.Subject = units.front();
	const std::vector<TechnoClass*> carrierUnits =
		panel.Global ? this->GetGlobalCarrierUnits() : std::vector<TechnoClass*>{};
	const std::vector<TechnoClass*>& castUnits =
		panel.Global ? carrierUnits : units;
	if (panel.Global)
	{
		panel.Units.clear();
		for (TechnoClass* unit : castUnits)
		{
			if (IsPanelUnit(unit))
			{
				panel.Units.push_back(unit);
			}
		}
	}
	else
	{
		panel.Units = units;
	}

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

		this->EnsureButtonRuntime(panel.Group, entry.Data);
		button->Slot = entry.Slot;
		button->Set = entry.Set ? entry.Set : baseSet;
		button->Subject = nullptr;
		button->Units.clear();
		if (entry.Data->Action == CommandAction::CastSkill)
		{
			for (TechnoClass* unit : castUnits)
			{
				if (!IsPanelUnit(unit))
				{
					continue;
				}
				TechnoExt::ExtData* unitExt = TechnoExt::ExtMap.Find(unit);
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

	this->RegisterPanelSubscriptions(panel);
	return !panel.Buttons.empty();
}

void SkillUIManager::LayoutPanel(SkillPanel& panel, int x, int y, int countOverride)
{
	(void)countOverride;
	if (!panel.Bar)
	{
		return;
	}

	std::vector<CommandSetData*> sets = panel.Sets;
	if (sets.empty() && panel.Set)
	{
		sets.push_back(panel.Set);
	}
	if (sets.empty())
	{
		panel.Bar->Disabled = true;
		return;
	}

	bool haveButtons = false;
	int minX = 0;
	int minY = 0;
	int maxX = 0;
	int maxY = 0;
	int lastX = x;
	int lastY = y;

	for (CommandSetData* set : sets)
	{
		if (!set)
		{
			continue;
		}
		std::vector<SkillButton*> setButtons{};
		for (SkillButton* button : panel.Buttons)
		{
			if (!button || !button->Button)
			{
				continue;
			}
			if (button->Set == set || (!button->Set && set == panel.Set))
			{
				setButtons.push_back(button);
			}
		}
		if (setButtons.empty())
		{
			continue;
		}

		int originX = x;
		int originY = y;
		if (haveButtons)
		{
			originX = lastX + set->StackOffset.X;
			originY = lastY + set->StackOffset.Y;
		}

		const int buttonWidth = ClampInt(set->ButtonWidth, 16, 128);
		const int buttonHeight = ClampInt(set->ButtonHeight, 16, 128);
		const int spacing = ClampInt(set->Spacing, 0, 32);
		const int count = static_cast<int>(setButtons.size());
		int columns = set->Columns > 0 ? set->Columns : std::max(1, count);
		int rows = set->Rows > 0 ? set->Rows : (count + columns - 1) / columns;
		if (set->Layout == CommandLayout::Horizontal)
		{
			columns = count;
			rows = 1;
		}
		else if (set->Layout == CommandLayout::Vertical)
		{
			columns = 1;
			rows = count;
		}

		for (int i = 0; i < count; ++i)
		{
			SkillButton* button = setButtons[i];
			const int column = i % columns;
			const int row = i / columns;
			const int buttonX = originX + column * (buttonWidth + spacing);
			const int buttonY = originY + row * (buttonHeight + spacing);
			button->SetPosition(buttonX, buttonY);
			button->SetDimension(buttonWidth, buttonHeight);
			lastX = buttonX;
			lastY = buttonY;

			const int right = buttonX + buttonWidth;
			const int bottom = buttonY + buttonHeight;
			if (!haveButtons)
			{
				haveButtons = true;
				minX = buttonX;
				minY = buttonY;
				maxX = right;
				maxY = bottom;
			}
			else
			{
				minX = std::min(minX, buttonX);
				minY = std::min(minY, buttonY);
				maxX = std::max(maxX, right);
				maxY = std::max(maxY, bottom);
			}
		}
	}

	if (!haveButtons)
	{
		panel.Bar->Disabled = true;
		return;
	}
	panel.Bar->SetPosition(minX - 4, minY - 4);
	panel.Bar->SetDimension(maxX - minX + 8, maxY - minY + 8);
	panel.Bar->Disabled = false;
}

void SkillUIManager::RegisterGlobalUnit(TechnoClass* unit)
{
	if (!unit)
	{
		return;
	}
	const UnitKey key = MakeUnitKey(unit);
	if (SkillUIManager::Instance.UnitCreationOrder.find(key)
		== SkillUIManager::Instance.UnitCreationOrder.end())
	{
		SkillUIManager::Instance.UnitCreationOrder[key] =
			++SkillUIManager::Instance.NextUnitCreationOrder;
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
	const UnitKey key = MakeUnitKey(unit);
	if (SkillUIManager::Instance.GlobalIndexInitialized)
	{
		SkillUIManager::Instance.RefreshGlobalCandidatesForUnit(unit);
	}
	else
	{
		SkillUIManager::Instance.GlobalCarrierIndex.erase(key);
	}
	SkillUIManager::Instance.UnitCreationOrder.erase(key);
	SkillUIManager::Instance.GlobalTargetedRefresh = true;
}

void SkillUIManager::RegisterPlacedBuilding(TechnoClass* building, TechnoClass* owner)
{
	if (building && owner)
	{
		SkillUIManager::Instance.PlacedBuildingOwners[building] = owner;
	}
}

void SkillUIManager::UnregisterPlacedBuilding(TechnoClass* building)
{
	if (building)
	{
		SkillUIManager::Instance.PlacedBuildingOwners.erase(building);
	}
}

std::vector<TechnoClass*> SkillUIManager::GetGlobalCarrierUnits() const
{
	std::vector<UnitKey> keys{};
	keys.reserve(this->GlobalCarrierIndex.size());
	for (const auto& entry : this->GlobalCarrierIndex)
	{
		if (entry.first.Ptr)
		{
			keys.push_back(entry.first);
		}
	}
	std::sort(keys.begin(), keys.end(), [this](const UnitKey& a, const UnitKey& b)
	{
		const auto aOrder = this->UnitCreationOrder.find(a);
		const auto bOrder = this->UnitCreationOrder.find(b);
		if (aOrder != this->UnitCreationOrder.end()
			&& bOrder != this->UnitCreationOrder.end())
		{
			return aOrder->second < bOrder->second;
		}
		if (aOrder != this->UnitCreationOrder.end())
		{
			return true;
		}
		if (bOrder != this->UnitCreationOrder.end())
		{
			return false;
		}
		return a.UniqueID < b.UniqueID;
	});
	std::vector<TechnoClass*> units{};
	units.reserve(keys.size());
	for (const UnitKey& key : keys)
	{
		units.push_back(key.Ptr);
	}
	return units;
}

void SkillUIManager::RebuildGlobalIndexForUnit(const UnitKey& key)
{
	this->GlobalCarrierIndex.erase(key);
	std::vector<std::string> groups{};
	for (const auto& [groupId, group] : this->Groups)
	{
		if (group.Global && group.Members.find(key) != group.Members.end())
		{
			groups.push_back(groupId);
		}
	}
	if (!groups.empty())
	{
		this->GlobalCarrierIndex[key] = std::move(groups);
	}
}

void SkillUIManager::RebuildGlobalIndex()
{
	this->GlobalCarrierIndex.clear();
	for (const auto& [groupId, group] : this->Groups)
	{
		if (!group.Global)
		{
			continue;
		}
		for (const auto& [key, runtime] : group.Members)
		{
			(void)runtime;
			this->GlobalCarrierIndex[key].push_back(groupId);
		}
	}
}

void SkillUIManager::RefreshGlobalCandidatesForUnit(TechnoClass* unit)
{
	if (!unit || !this->GlobalIndexInitialized)
	{
		return;
	}
	const UnitKey key = MakeUnitKey(unit);
	const bool indexed = this->GlobalCarrierIndex.find(key)
		!= this->GlobalCarrierIndex.end();
	if (!indexed && !IsPanelUnit(unit))
	{
		return;
	}
	this->GlobalCarrierIndex.erase(key);

	this->RemoveUnitFromGroupScope(unit, true);

	if (IsPanelUnit(unit))
	{
		this->CollectGroupsForUnits({ unit }, true);
	}
	this->RebuildGlobalIndexForUnit(key);
	this->GlobalTargetedRefresh = true;
}

void SkillUIManager::EnsureGlobalCarrierIndex()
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
		}
		this->GlobalSetsRegistered = true;
		this->RebuildGroupPresets();
	}

	if (!this->GlobalIndexInitialized)
	{
		this->GlobalCarrierIndex.clear();
		for (auto it = this->Groups.begin(); it != this->Groups.end();)
		{
			if (it->second.Global)
			{
				it = this->Groups.erase(it);
			}
			else
			{
				++it;
			}
		}
		if (TechnoClass::Array)
		{
			for (int i = 0; i < TechnoClass::Array->Count; ++i)
			{
				TechnoClass* unit = TechnoClass::Array->GetItem(i);
				if (IsPanelUnit(unit))
				{
					this->CollectGroupsForUnits({ unit }, true);
				}
			}
		}
		this->RebuildGlobalIndex();
		this->GlobalIndexInitialized = true;
	}
	else
	{
		for (auto it = this->GlobalCarrierIndex.begin();
			it != this->GlobalCarrierIndex.end();)
		{
			if (!IsPanelUnit(it->first.Ptr))
			{
				it = this->GlobalCarrierIndex.erase(it);
			}
			else
			{
				++it;
			}
		}
	}
	this->GlobalTargetedRefresh = true;
}

static int PanelGroupPriority(const SkillPanel* panel)
{
	if (!panel)
	{
		return 0;
	}
	auto preset = SkillUIManager::Instance.GroupPresets.find(panel->Group);
	if (preset != SkillUIManager::Instance.GroupPresets.end())
	{
		return preset->second.Priority;
	}
	return panel->Set ? panel->Set->Priority : 0;
}

static int PanelGroupCreationOrder(const SkillPanel* panel)
{
	if (!panel)
	{
		return std::numeric_limits<int>::max();
	}
	const auto& order = SkillUIManager::Instance.GroupCreationOrder;
	auto it = std::find(order.begin(), order.end(), panel->Group);
	return it == order.end()
		? std::numeric_limits<int>::max()
		: static_cast<int>(std::distance(order.begin(), it));
}

static std::vector<SkillPanel*> DisplayablePanels()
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
			const int aPriority = PanelGroupPriority(a);
			const int bPriority = PanelGroupPriority(b);
			if (aPriority != bPriority)
			{
				return aPriority > bPriority;
			}
			const int aOrder = PanelGroupCreationOrder(a);
			const int bOrder = PanelGroupCreationOrder(b);
			if (aOrder != bOrder)
			{
				return aOrder < bOrder;
			}
			return a->Group < b->Group;
		});
	return active;
}

void SkillUIManager::RemoveUnitFromGroupScope(TechnoClass* unit, bool global)
{
	if (!unit)
	{
		return;
	}
	const UnitKey key = MakeUnitKey(unit);
	for (auto it = this->Groups.begin(); it != this->Groups.end();)
	{
		GroupRuntime& group = it->second;
		if (group.Global != global || group.Members.find(key) == group.Members.end())
		{
			++it;
			continue;
		}
		group.Members.erase(key);
		for (ButtonRuntime& button : group.Buttons)
		{
			button.Contributions.erase(key);
			button.Aggregate = BuildButtonAggregate(button, button.SkillId);
		}
		group.Cooldowns.EraseUnit(key);
		group.MemberOrder.erase(
			std::remove(group.MemberOrder.begin(), group.MemberOrder.end(), key),
			group.MemberOrder.end());
		if (group.Focus == key)
		{
			group.Focus = UnitKey{};
		}
		this->RecomputeGroupFocus(group);
		group.Dirty = true;
		if (group.Members.empty() && !this->GroupHasVisibleButton(group))
		{
			it = this->Groups.erase(it);
		}
		else
		{
			++it;
		}
	}
}

void SkillUIManager::AddLocalUnit(TechnoClass* unit)
{
	if (IsPanelUnit(unit))
	{
		this->CollectGroupsForUnits({ unit }, false);
	}
}

void SkillUIManager::RemoveLocalUnit(TechnoClass* unit)
{
	this->RemoveUnitFromGroupScope(unit, false);
}

void SkillUIManager::SortLocalGroups()
{
	for (auto& [groupId, group] : this->Groups)
	{
		(void)groupId;
		if (!group.Global)
		{
			this->SortGroupSets(group);
		}
	}
}

void SkillUIManager::ApplyLocalSelectionDelta(
	const std::vector<TechnoClass*>& previous,
	const std::vector<TechnoClass*>& current)
{
	auto contains = [](const std::vector<TechnoClass*>& list, TechnoClass* unit)
	{
		return std::find(list.begin(), list.end(), unit) != list.end();
	};
	for (TechnoClass* unit : previous)
	{
		if (!contains(current, unit))
		{
			this->RemoveLocalUnit(unit);
		}
	}
	for (TechnoClass* unit : current)
	{
		if (!contains(previous, unit))
		{
			this->AddLocalUnit(unit);
		}
	}
	this->SortLocalGroups();
	this->LocalApplyRequested = true;
}

void SkillUIManager::RefreshLocalCandidatesForUnit(TechnoClass* unit)
{
	if (!IsPanelUnit(unit)
		|| std::find(this->SelectedUnits.begin(), this->SelectedUnits.end(), unit)
			== this->SelectedUnits.end())
	{
		return;
	}
	this->RemoveLocalUnit(unit);
	this->AddLocalUnit(unit);
	this->SortLocalGroups();
	this->LocalApplyRequested = true;
}

bool SkillUIManager::CollectGroupsForUnits(
	const std::vector<TechnoClass*>& units, bool global)
{
	bool any = false;
	for (TechnoClass* unit : units)
	{
		if (!IsPanelUnit(unit))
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
				if (!set || set->IsGlobal != global)
				{
					continue;
				}
				if (global && !SetHasVisibleContribution(unit, set))
				{
					continue;
				}
				GroupRuntime* group = this->FindOrCreateGroup(set->Group);
				if (!group)
				{
					continue;
				}
				group->Global = global;
				if (std::find(group->Sets.begin(), group->Sets.end(), set)
					== group->Sets.end())
				{
					group->Sets.push_back(set);
				}
				this->AddUnitToGroup(*group, unit);
				any = true;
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
			if (!set || set->IsGlobal != global)
			{
				continue;
			}
			if (global && !SetHasVisibleContribution(unit, set))
			{
				continue;
			}
			GroupRuntime* group = this->FindOrCreateGroup(set->Group);
			if (!group)
			{
				continue;
			}
			group->Global = global;
			if (std::find(group->Sets.begin(), group->Sets.end(), set)
				== group->Sets.end())
			{
				group->Sets.push_back(set);
			}
			this->AddUnitToGroup(*group, unit);
			any = true;
		}
	}
	return any;
}

void SkillUIManager::RebuildGroupsForUnits(
	const std::vector<TechnoClass*>& units, bool global)
{
	std::map<std::string, UnitKey> previousFocus{};
	for (const auto& [groupId, group] : this->Groups)
	{
		if (group.Global == global && group.Focus.IsValid())
		{
			previousFocus[groupId] = group.Focus;
		}
	}

	for (auto it = this->Groups.begin(); it != this->Groups.end();)
	{
		if (it->second.Global == global)
		{
			it = this->Groups.erase(it);
		}
		else
		{
			++it;
		}
	}

	this->CollectGroupsForUnits(units, global);
	if (!global)
	{
		for (const std::string& id : this->ActiveOverrides)
		{
			CommandSetData* set = CommandSetRegistry::GetOrRegister(id);
			if (!set || set->IsGlobal)
			{
				continue;
			}
			GroupRuntime* group = this->FindOrCreateGroup(set->Group);
			if (!group)
			{
				continue;
			}
			group->Global = false;
			if (std::find(group->Sets.begin(), group->Sets.end(), set)
				== group->Sets.end())
			{
				group->Sets.push_back(set);
			}
			for (TechnoClass* unit : units)
			{
				this->AddUnitToGroup(*group, unit);
			}
		}
	}

	for (auto& [groupId, group] : this->Groups)
	{
		if (group.Global == global)
		{
			this->SortGroupSets(group);
		}
	}
	for (auto& [groupId, group] : this->Groups)
	{
		auto previous = previousFocus.find(groupId);
		if (previous != previousFocus.end()
			&& group.Members.find(previous->second) != group.Members.end())
		{
			group.Focus = previous->second;
		}
		else
		{
			this->RecomputeGroupFocus(group);
		}
	}
}

void SkillUIManager::ApplyGroups(bool localDirty, bool globalDirty)
{
	std::unordered_set<std::string> active{};
	for (auto& [groupId, group] : this->Groups)
	{
		if (group.Members.empty())
		{
			continue;
		}
		const bool dirty = (group.Global ? globalDirty : localDirty)
			|| group.Dirty;
		if (group.Dormant && !dirty)
		{
			continue;
		}
		SkillPanel* panel = nullptr;
		for (SkillPanel& existing : this->Panels)
		{
			if (existing.Group == groupId)
			{
				panel = &existing;
				break;
			}
		}
		if (!panel && dirty)
		{
			for (SkillPanel& existing : this->Panels)
			{
				if (!existing.Set && existing.Buttons.empty())
				{
					panel = &existing;
					break;
				}
			}
		}
		if (!panel && dirty)
		{
			const int usedPanels = static_cast<int>(std::count_if(
				this->Panels.begin(), this->Panels.end(),
				[](const SkillPanel& existing) { return existing.Set != nullptr; }));
			if (usedPanels < 32)
			{
				this->Panels.emplace_back();
				panel = &this->Panels.back();
			}
		}
		if (panel)
		{
			panel->Global = group.Global;
			if (panel->Bar)
			{
				panel->Bar->GlobalPanel = panel->Global;
			}
		}
		if (panel && panel->Group != groupId)
		{
			panel->Group = groupId;
			this->EnsureDynamicPanel(*panel);
		}
		if (!panel)
		{
			continue;
		}
		if (!dirty)
		{
			active.insert(groupId);
			continue;
		}
		if (group.Sets.empty())
		{
			group.Dormant = true;
			continue;
		}

		std::vector<TechnoClass*> units{};
		units.reserve(group.Members.size());
		if (group.Focus.IsValid())
		{
			auto focused = group.Members.find(group.Focus);
			if (focused != group.Members.end() && focused->second.Unit.Ptr)
			{
				units.push_back(focused->second.Unit.Ptr);
			}
		}
		for (const UnitKey& key : group.MemberOrder)
		{
			auto member = group.Members.find(key);
			if (member != group.Members.end() && member->second.Unit.Ptr
				&& std::find(units.begin(), units.end(), member->second.Unit.Ptr)
				== units.end())
			{
				units.push_back(member->second.Unit.Ptr);
			}
		}
		if (units.empty())
		{
			group.Dormant = true;
			continue;
		}

		if (this->RefreshPanel(*panel, group.Sets, units))
		{
			if (!this->PanelHasVisibleButton(*panel))
			{
				group.Dormant = true;
				this->ClearPanel(*panel);
				continue;
			}
			group.Dormant = false;
			group.Dirty = false;
			active.insert(groupId);
		}
		else
		{
			group.Dormant = true;
		}
	}

	for (SkillPanel& panel : this->Panels)
	{
		if (!panel.Group.empty() && active.find(panel.Group) == active.end())
		{
			this->ClearPanel(panel);
		}
	}
	if (!this->ValidateGroups())
	{
		++this->GroupInvariantFailures;
	}
	this->EnsureDisplayedGroup();
	this->RebuildActivePanels();
}

bool SkillUIManager::PanelHasVisibleButton(const SkillPanel& panel) const
{
	for (SkillButton* button : panel.Buttons)
	{
		if (!button || !button->Button)
		{
			continue;
		}
		if (button->Button->Action != CommandAction::CastSkill)
		{
			return true;
		}
		const ButtonRuntime* runtime = this->FindButtonRuntime(
			panel.Group, button->Button);
		if (runtime && runtime->Aggregate.Visible)
		{
			return true;
		}
	}
	return false;
}

bool SkillUIManager::GroupHasVisibleButton(const GroupRuntime& group) const
{
	for (const ButtonRuntime& button : group.Buttons)
	{
		if (button.Aggregate.Visible)
		{
			return true;
		}
	}
	return false;
}

bool SkillUIManager::ValidateGroups() const
{
	for (const auto& [groupId, group] : this->Groups)
	{
		if (!group.Preset || group.Preset->GroupId != groupId)
		{
			return false;
		}
		for (CommandSetData* set : group.Sets)
		{
			if (!set)
			{
				return false;
			}
		}
		std::set<UnitKey> ordered{};
		for (const UnitKey& key : group.MemberOrder)
		{
			if (!ordered.insert(key).second
				|| group.Members.find(key) == group.Members.end())
			{
				return false;
			}
		}
		if (group.Focus.IsValid()
			&& group.Members.find(group.Focus) == group.Members.end())
		{
			return false;
		}
		for (const auto& [key, runtime] : group.Members)
		{
			if (!key.Ptr || runtime.Unit != key)
			{
				return false;
			}
			for (const auto& [skillId, contribution] : runtime.Contributions)
			{
				if (contribution.Unit != key || contribution.SkillId != skillId)
				{
					return false;
				}
			}
		}
		for (const ButtonRuntime& button : group.Buttons)
		{
			for (const auto& [key, contribution] : button.Contributions)
			{
				(void)contribution;
				if (group.Members.find(key) == group.Members.end())
				{
					return false;
				}
			}
		}
		if (group.Global)
		{
			for (const auto& [key, runtime] : group.Members)
			{
				(void)runtime;
				auto index = this->GlobalCarrierIndex.find(key);
				if (index == this->GlobalCarrierIndex.end()
					|| std::find(index->second.begin(), index->second.end(), groupId)
						== index->second.end())
				{
					return false;
				}
			}
		}
	}
	return true;
}

void SkillUIManager::EnsureDisplayedGroup()
{
	const std::vector<SkillPanel*> active = DisplayablePanels();
	if (active.empty())
	{
		this->DisplayedGroup.clear();
		return;
	}
	for (SkillPanel* panel : active)
	{
		if (panel->Group == this->DisplayedGroup)
		{
			return;
		}
	}
	this->DisplayedGroup = active.front()->Group;
}

void SkillUIManager::CycleDisplayedGroup()
{
	const std::vector<SkillPanel*> active = DisplayablePanels();
	if (active.empty())
	{
		this->DisplayedGroup.clear();
		return;
	}
	size_t current = active.size();
	for (size_t i = 0; i < active.size(); ++i)
	{
		if (active[i]->Group == this->DisplayedGroup)
		{
			current = i;
			break;
		}
	}
	if (current == active.size())
	{
		this->EnsureDisplayedGroup();
		return;
	}
	const size_t next = (current + 1) % active.size();
	this->DisplayedGroup = active[next]->Group;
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
			|| (!this->DisplayedGroup.empty() && panel.Group == this->DisplayedGroup);
		if (!active || !panel.Set || !panel.Bar || panel.Buttons.empty())
		{
			deactivate(panel);
			continue;
		}
		activate(panel);
		this->ActivePanels.push_back(&panel);
	}
}

void SkillUIManager::NotifySelectionChanged()
{
	SkillUIManager::EnqueueSkillUiEvent(
		SkillUiEventType::SelectionChanged, nullptr);
}

void SkillUIManager::NotifyUnitRemoved(TechnoClass* unit)
{
	if (!unit)
	{
		return;
	}
	SkillUIManager::EnqueueSkillUiEvent(SkillUiEventType::UnitUnInit, unit);
	SkillUIManager::Instance.FlushSkillUiEvents();
}

void SkillUIManager::RequestLocalRebuild()
{
	SkillUIManager::Instance.LocalRefreshRequested = true;
}

void SkillUIManager::EnqueueSkillUiEvent(SkillUiEventType type, TechnoClass* unit)
{
	if (type != SkillUiEventType::SelectionChanged && !unit)
	{
		return;
	}
	SkillUIManager::Instance.SkillUiEvents.push_back(SkillUiEvent{ type, unit });
}

void SkillUIManager::NotifyHouseTechChanged(HouseClass* house)
{
	(void)house;
	SkillUiEvent event{};
	event.Type = SkillUiEventType::HouseTechChanged;
	SkillUIManager::Instance.SkillUiEvents.push_back(event);
}

void SkillUIManager::FlushSkillUiEvents()
{
	while (!this->SkillUiEvents.empty())
	{
		const SkillUiEvent event = this->SkillUiEvents.front();
		this->SkillUiEvents.pop_front();
		switch (event.Type)
		{
		case SkillUiEventType::SelectionChanged:
			this->ApplySelectionFromEngine();
			break;
		case SkillUiEventType::UnitUnInit:
			this->RemoveUnit(event.Unit);
			break;
		case SkillUiEventType::UnitOwnerChanged:
		case SkillUiEventType::UnitLimboChanged:
			if (!IsPanelUnit(event.Unit))
			{
				this->Cooldowns.EraseUnit(MakeUnitKey(event.Unit));
			}
			this->RefreshGlobalCandidatesForUnit(event.Unit);
			this->GlobalTargetedRefresh = true;
			this->LocalRefreshRequested = true;
			break;
		case SkillUiEventType::SkillReport:
			if (event.Structural || ShouldReport(event.Unit, event.SkillId))
			{
				OnSkillChanged(event.Unit, event.SkillId,
					event.Structural, event.Kind);
			}
			break;
		case SkillUiEventType::HouseTechChanged:
			this->LocalRefreshRequested = true;
			this->GlobalTargetedRefresh = true;
			break;
		}
	}
}

void SkillUIManager::ApplySelectionFromEngine()
{
	std::vector<TechnoClass*> currentUnits{};
	for (int i = 0; i < ObjectClass::CurrentObjects->Count; ++i)
	{
		TechnoClass* techno = abstract_cast<TechnoClass*>(
			ObjectClass::CurrentObjects->GetItem(i));
		if (!techno || !techno->IsAlive || techno->InLimbo)
		{
			continue;
		}
		currentUnits.push_back(techno);
		++SkillPerf::SelectionScanUnits;
	}

	const int selectedNow = static_cast<int>(currentUnits.size());
	if (currentUnits == this->SelectedUnits
		&& selectedNow == this->LastSelectedCount)
	{
		return;
	}

	TechnoClass* firstNow = currentUnits.empty() ? nullptr : currentUnits.front();
	this->LastSelectedCount = selectedNow;
	this->LastSelectedSubject = firstNow;
	auto contains = [](const std::vector<TechnoClass*>& list, TechnoClass* unit)
	{
		return std::find(list.begin(), list.end(), unit) != list.end();
	};
	bool onlyDeadRemoved = !this->SelectedUnits.empty() && !currentUnits.empty();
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

	const std::vector<TechnoClass*> previousSelected = this->SelectedUnits;
	this->SelectedUnits = currentUnits;
	const bool pruneDeadOnly = onlyDeadRemoved && firstNow;
	if (pruneDeadOnly)
	{
		this->Subject = firstNow;
		this->PruneDeadUnits();
	}
	else
	{
		this->DisplayedGroup.clear();
		this->ActiveOverrides.clear();
		if (this->Targeting || this->PlacementMode)
		{
			this->CancelTargetingAndPending();
		}
	}
	this->ApplyLocalSelectionDelta(previousSelected, currentUnits);
}

void SkillUIManager::Update()
{
	++SkillPerf::UIRenderTicks;
	this->FlushSkillUiEvents();
	if (this->CastAttempt.Active && this->UpdateCastAttempt())
	{
		return;
	}
	if (this->PlacementAttempt.Active && this->UpdatePlacementAttempt())
	{
		return;
	}
	const bool fullGlobalRefresh = !this->GlobalIndexInitialized;
	const bool targetedGlobalRefresh = this->GlobalTargetedRefresh;
	this->GlobalTargetedRefresh = false;
	if (fullGlobalRefresh)
	{
		this->EnsureGlobalCarrierIndex();
	}
	bool globalRefresh = fullGlobalRefresh || targetedGlobalRefresh;
	if (SkillPerf::UIRenderTicks % 100 == 0)
	{
		Debug::Log("[Perf] frame=%llu selScan=%llu statusCalls=%llu statusTicks=%llu panelBuilds=%llu statusUs=%llu uiUs=%llu drawUs=%llu\n",
			static_cast<unsigned long long>(SkillPerf::UIRenderTicks),
			static_cast<unsigned long long>(SkillPerf::SelectionScanUnits),
			static_cast<unsigned long long>(SkillPerf::StatusUpdateCalls),
			static_cast<unsigned long long>(SkillPerf::StatusUpdateTicks),
			static_cast<unsigned long long>(SkillPerf::PanelBuilds),
			static_cast<unsigned long long>(SkillPerf::StatusUpdateUs),
			static_cast<unsigned long long>(SkillPerf::UIUpdateUs),
			static_cast<unsigned long long>(SkillPerf::DrawUs));
		SkillPerf::SelectionScanUnits = 0;
		SkillPerf::StatusUpdateCalls = 0;
		SkillPerf::StatusUpdateTicks = 0;
		SkillPerf::PanelBuilds = 0;
		SkillPerf::StatusUpdateUs = 0;
		SkillPerf::UIUpdateUs = 0;
		SkillPerf::DrawUs = 0;
	}
	static bool lastShiftDown = false;
	const bool shiftDown = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
	if (shiftDown != lastShiftDown)
	{
		Debug::Log("[SkillPlacement] shift %s\n", shiftDown ? "down" : "up");
		lastShiftDown = shiftDown;
	}

	this->RefreshHoverButton();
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
			const std::string buildingType = ResolveProductionBuildingType(skill);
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
		this->DisplayCycleRequested = true;
	}
	focusWasDown = focusDown;

	const bool localRefresh = this->LocalRefreshRequested;
	this->LocalRefreshRequested = false;
	const bool localApply = this->LocalApplyRequested;
	this->LocalApplyRequested = false;
	if (!localRefresh && !localApply && !globalRefresh && !this->DisplayCycleRequested)
	{
		return;
	}
	if (this->DisplayCycleRequested && !localRefresh && !globalRefresh)
	{
		this->CycleDisplayedGroup();
		this->DisplayCycleRequested = false;
		this->RebuildActivePanels();
		for (const SkillPanel& panel : this->Panels)
		{
			if (panel.Group == this->DisplayedGroup && panel.Subject)
			{
				this->Subject = panel.Subject;
				break;
			}
		}
		return;
	}
	if (this->DisplayCycleRequested)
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
			if (!IsPanelUnit(unit))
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
		this->RebuildGroupsForUnits(panelUnits, false);
	}

	this->ApplyGroups(localRefresh || localApply, globalRefresh);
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
		std::vector<TechnoClass*> resumedCasters{};
		for (SkillStatus* status : statuses)
		{
			if (status->IsProductionHeld(button->Button->SkillId))
			{
				Debug::Log("[SkillHold] left resume skill=%llu\n",
					static_cast<unsigned long long>(button->Button->SkillId));
				resumedCasters.push_back(status->pTechno);
			}
		}
		if (!resumedCasters.empty())
		{
			SkillCommandEvent::EnqueueBatch(resumedCasters, button->Button->SkillId,
				SkillCommandEvent::Command::ProductionResume);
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
			SkillCommandEvent::Raise(status->pTechno, button->Button->SkillId,
				SkillCommandEvent::Command::ProductionReadySelect);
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
					const std::vector<TechnoClass*> prodSavedSelected = this->SelectedUnits;
					this->SelectedUnits = prodUnits;
					this->BeginTargeting(nextSkill, next->AllowGround ? 3 : 2, true);
					this->SelectedUnits = prodSavedSelected;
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
				if (CellClass* cell = MapClass::Instance->TryGetCellAt(ResolveClickCellFromMouse()))
				{
					anchor = cell->MapCoords;
					}
			}
			std::vector<TechnoClass*> eligible{};
			for (SkillStatus* status : statuses)
			{
				if (status && status->pTechno)
				{
					eligible.push_back(status->pTechno);
				}
			}
			TechnoClass* nearestUnit = ChooseCasterFromPool(
				skill, eligible, anchor, nullptr);
			if (nearestUnit)
			{
				for (SkillStatus* status : statuses)
				{
					if (status && status->pTechno == nearestUnit)
					{
						SkillCommandEvent::Raise(status->pTechno, button->Button->SkillId,
							SkillCommandEvent::Command::ProductionAdd);
						break;
					}
				}
			}
		}
		else
		{
			std::vector<TechnoClass*> addCasters{};
			for (SkillStatus* status : statuses)
			{
				if (status && status->CanCast(button->Button->SkillId))
				{
					addCasters.push_back(status->pTechno);
				}
			}
			SkillCommandEvent::EnqueueBatch(addCasters, button->Button->SkillId,
				SkillCommandEvent::Command::ProductionAdd);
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
	std::vector<TechnoClass*> selfCasters{};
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
		if (!IsEligibleCaster(status, button->Button->SkillId))
		{
			continue;
		}

		selfCasters.push_back(unit);
	}
	SkillCastEvent::EnqueueBatch(selfCasters, button->Button->SkillId,
		SkillCastEvent::TargetKind::Self, CellStruct{}, nullptr);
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
			std::vector<TechnoClass*> suspendCasters{};
			for (SkillStatus* status : statuses)
			{
				if (status->IsProductionActive(button->Button->SkillId)
					|| status->IsProductionNoFunds(button->Button->SkillId))
				{
					suspendCasters.push_back(status->pTechno);
				}
			}
			SkillCommandEvent::EnqueueBatch(suspendCasters, button->Button->SkillId,
				SkillCommandEvent::Command::ProductionSuspend);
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
				SkillCommandEvent::Raise(status->pTechno, button->Button->SkillId,
					SkillCommandEvent::Command::ProductionCancelQueue);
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
					SkillCommandEvent::Raise(status->pTechno, button->Button->SkillId,
						SkillCommandEvent::Command::ProductionCancelOrder);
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
					SkillCommandEvent::Raise(status->pTechno, button->Button->SkillId,
						SkillCommandEvent::Command::ProductionCancelReady);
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
	std::vector<TechnoClass*> autoCasters{};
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
				autoCasters.push_back(status->pTechno);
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
	SkillCommandEvent::EnqueueBatch(autoCasters, button->Button->SkillId,
		SkillCommandEvent::Command::AutoCastToggle, CellStruct{}, desired);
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

	if (data->HasBuildingEffect() || data->HasOwnerTransfer())
	{
		targetKind = 2;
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
		if (IsEligibleCaster(unitStatus, skillId, true))
		{
			this->TargetingPool.push_back(unit);
		}
	}
	if (this->TargetingPool.empty() && this->Subject)
	{
		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(this->Subject);
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (IsEligibleCaster(status, skillId, true))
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
		CellStruct anchor{};
		if (this->Subject)
		{
			anchor = CellClass::Coord2Cell(this->Subject->GetCoords());
		}
		if (WWMouseClass* mouse = WWMouseClass::Instance)
		{
			if (CellClass* cell = MapClass::Instance->TryGetCellAt(ResolveClickCellFromMouse()))
			{
				anchor = cell->MapCoords;
			}
		}
		TechnoClass* chosen = ChooseCasterFromPool(data, this->TargetingPool, anchor, exclude);
		if (!chosen)
		{
			return;
		}
		this->TargetingPool.clear();
		this->TargetingPool.push_back(chosen);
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
	if (this->CastAttempt.Active || this->PlacementAttempt.Active)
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
				if (CellClass* targetCell = MapClass::Instance->TryGetCellAt(ResolveClickCellFromMouse()))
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
				std::vector<int> readyBefore{};
				for (TechnoClass* unit : casters)
				{
					TechnoExt::ExtData* ext = unit ? TechnoExt::ExtMap.Find(unit) : nullptr;
					SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
					readyBefore.push_back(status
						? status->GetProductionReadyCount(this->PlacementSkill) : 0);
				}
				// EnqueueBatch only tells us the event entered the tunnel. The
				// placement result is observed from the production state below.
				if (casters.empty())
				{
					PlaySkillFailSound(placementSkill);
					this->EndPlacement();
					return;
				}
				SkillCommandEvent::EnqueueBatch(casters,
					this->PlacementSkill, SkillCommandEvent::Command::PlaceProduction, cell);
				this->BeginPlacementAttempt(this->PlacementSkill, casters, readyBefore);
				this->TargetingWaitRelease = true;
				this->SuppressNextClick = true;
				leftWasDown = lmbDown;
				return;
			}
			this->SuppressNextClick = true;
			this->EndPlacement();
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
			if (CellClass* targetCell = MapClass::Instance->TryGetCellAt(ResolveClickCellFromMouse()))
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
				if (clickedCaster && data && !data->HasBuildingEffect())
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
		std::vector<TechnoClass*> commonCasters{};
		AbstractClass* commonTarget = kind == 2
			? static_cast<AbstractClass*>(pCell->GetContent())
			: (target.As_Object()
				? static_cast<AbstractClass*>(target.As_Object())
				: static_cast<AbstractClass*>(pCell));
		for (TechnoClass* unit : casters)
		{
			TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
			SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
			if (!IsEligibleCaster(status, this->TargetingSkill))
			{
				continue;
			}

			if (selfCaster && unit == selfCaster)
			{
				SkillCastEvent::Raise(unit, this->TargetingSkill,
					SkillCastEvent::TargetKind::Self,
					CellClass::Coord2Cell(unit->GetCoords()), unit);
				raised = true;
				continue;
			}
			commonCasters.push_back(unit);
		}
		raised = SkillCastEvent::EnqueueBatch(commonCasters, this->TargetingSkill,
			static_cast<SkillCastEvent::TargetKind>(kind), cell, commonTarget) || raised;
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
		if (raised && !commonCasters.empty())
		{
			this->BeginCastAttempt(this->TargetingSkill, kind, cell,
				TargetClass(commonTarget), commonCasters);
		}
		const bool shiftHeld = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
		bool keepTargeting = shiftHeld || (data && data->Repeat) || this->CastAttempt.Active;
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
	void DrawFoundationBlockers(BuildingTypeClass* type, CellStruct origin,
		HouseClass* owner, TacticalClass* tactical, DSurface* surface, int previewZ,
		FoundationTerrainMode terrainMode)
	{
		(void)owner;
		if (!type || !tactical || !surface)
		{
			return;
		}

		FoundationPreview preview{};
		if (!PlacementManager::PreviewFoundation(
			type, CellClass::Cell2Coord(origin), nullptr, preview, terrainMode))
		{
			return;
		}

		const ColorStruct red{ 255, 0, 0 };
		const ColorStruct green{ 0, 255, 0 };
		const int cornerX[4] = { -128, 128, 128, -128 };
		const int cornerY[4] = { -128, -128, 128, 128 };

		for (const CellStruct& cell : preview.Cells)
		{
			CellClass* pCell = MapClass::Instance->TryGetCellAt(cell);
			if (!pCell)
			{
				continue;
			}
			const bool blocked = preview.BlockedCells.find(pCell) != preview.BlockedCells.end();
			ColorStruct color = blocked ? red : green;
			const CoordStruct base = CellClass::Cell2Coord(cell);

			Point2D pts[4];
			for (int k = 0; k < 4; ++k)
			{
				const CoordStruct corner{
					base.X + cornerX[k],
					base.Y + cornerY[k],
					previewZ };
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
					if ((pts[k].Y <= y && pts[n].Y > y)
						|| (pts[n].Y <= y && pts[k].Y > y))
					{
						const double t = static_cast<double>(y - pts[k].Y)
							/ static_cast<double>(pts[n].Y - pts[k].Y);
						crossings.push_back(static_cast<int>(
							pts[k].X + t * (pts[n].X - pts[k].X)));
					}
				}
				std::sort(crossings.begin(), crossings.end());
				for (size_t c = 0; c + 1 < crossings.size(); c += 2)
				{
					RectangleStruct row{
						crossings[c], y,
						std::max(1, crossings[c + 1] - crossings[c]), 1 };
					surface->FillRectTrans(&row, &color, 128);
				}
			}
		}
	}
}

struct ResolvedClick
{
	CellStruct Cell{};
	CoordStruct Location{};
	bool FromEngine = false;
};

static ResolvedClick ResolveClickFromMouse(TacticalClass* tactical, const Point2D& mouse)
{
	ResolvedClick result{};
	const RectangleStruct& view = DSurface::ViewBounds.get();
	Point2D src{ mouse.X - view.X, mouse.Y - view.Y };
	ObjectClass* target = nullptr;
	BYTE a5 = 0;
	BYTE a6 = 0;
	if (DisplayClass::Instance->ProcessClickCoords(
		&src, &result.Cell, &result.Location, &target, &a5, &a6))
	{
		result.FromEngine = true;
		return result;
	}

	result.Location = tactical->ClientToCoords(mouse);
	result.Cell = CellClass::Coord2Cell(result.Location);
	return result;
}

static CellStruct ResolveClickCellFromMouse()
{
	WWMouseClass* mouse = WWMouseClass::Instance;
	TacticalClass* tactical = TacticalClass::Instance;
	if (!mouse || !tactical)
	{
		return CellStruct{};
	}
	Point2D mousePoint{};
	if (!mouse->GetCoords(&mousePoint))
	{
		return CellStruct{};
	}
	const ResolvedClick click = ResolveClickFromMouse(tactical, mousePoint);
	CellStruct cell = DisplayClass::Display_ZoneCell.get()
		+ DisplayClass::Display_ZoneOffset.get();
	if (MapClass::Instance->TryGetCellAt(cell))
	{
		return cell;
	}
	return click.Cell;
}

void SkillUIManager::DrawPlacementPreview()
{	static uint64_t previewLogSkill = 0;
	const uint64_t previewSkillNow = this->PlacementMode ? this->PlacementSkill : this->TargetingSkill;
	if (previewSkillNow != previewLogSkill)
	{
		previewLogSkill = previewSkillNow;
		// Debug::Log("[SkillPreview] enter placement=%d targeting=%d skill=%llu\n",
		//	this->PlacementMode ? 1 : 0, this->Targeting ? 1 : 0,
		//	static_cast<unsigned long long>(previewSkillNow));
	}
	if (!this->PlacementMode && !this->Targeting)
	{
		return;
	}

	const uint64_t skillId = this->PlacementMode
		? this->PlacementSkill : this->TargetingSkill;
	const SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	std::string buildingType = ResolveProductionBuildingType(data);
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
	if (previewStage)
	{
		SHPStruct* previewImage = FileSystem::LoadSHPFile(
			previewStage->SpawnUnitPreviewSHP.c_str());
		if (!previewImage)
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
		const ResolvedClick click = ResolveClickFromMouse(tactical, mousePoint);
		CellStruct cell = DisplayClass::Display_ZoneCell.get()
			+ DisplayClass::Display_ZoneOffset.get();
		CellClass* pCell = MapClass::Instance->TryGetCellAt(cell);
		if (!pCell)
		{
			cell = click.Cell;
			pCell = MapClass::Instance->TryGetCellAt(cell);
		}
		if (!pCell)
		{
			return;
		}
		const CellStruct origin = PlacementManager::GetBuildingAnchor(type, cell);
		if (type)
		{
			// Same anchor as actual placement; custom preview owns its footprint.
			DrawFoundationBlockers(type, origin, owner, tactical,
				DSurface::Temp, pCell->GetCellCoords().Z,
				previewStage->SpawnOnTerrains);
		}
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
			DynamicVectorClass<ColorScheme*>* palettes = previewType
				? previewType->Palette : nullptr;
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
			CellClass::Cell2Coord(origin, pCell->GetCellCoords().Z));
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
		const ResolvedClick click = ResolveClickFromMouse(tactical, mousePoint);
		CellStruct cell = DisplayClass::Display_ZoneCell.get()
			+ DisplayClass::Display_ZoneOffset.get();
		CellClass* pCell = MapClass::Instance->TryGetCellAt(cell);
		if (!pCell)
		{
			cell = click.Cell;
			pCell = MapClass::Instance->TryGetCellAt(cell);
		}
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
			CellClass::Cell2Coord(cell, pCell->GetCellCoords().Z));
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

	const ResolvedClick click = ResolveClickFromMouse(tactical, mousePoint);
	CellStruct cell = DisplayClass::Display_ZoneCell.get()
		+ DisplayClass::Display_ZoneOffset.get();
	CellClass* pCell = MapClass::Instance->TryGetCellAt(cell);
	if (!pCell)
	{
		cell = click.Cell;
		pCell = MapClass::Instance->TryGetCellAt(cell);
	}
	if (!pCell)
	{
		return;
	}

		if (customDrawn)
		{
			return;
		}
		const CellStruct origin = PlacementManager::GetBuildingAnchor(type, cell);
		DrawFoundationBlockers(type, origin, owner, tactical,
			DSurface::Temp, pCell->GetCellCoords().Z,
			data ? data->Cast.SpawnOnTerrains : FoundationTerrainMode::Default);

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
		CellClass::Cell2Coord(origin, pCell->GetCellCoords().Z));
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
	std::vector<TechnoClass*> cancelUnits{};
	auto cancel = [&](TechnoClass* unit)
	{
		if (!unit)
		{
			return;
		}
		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (status
			&& std::find(cancelUnits.begin(), cancelUnits.end(), unit) == cancelUnits.end())
		{
			cancelUnits.push_back(unit);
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
	SkillCommandEvent::EnqueueBatch(cancelUnits, 0,
		SkillCommandEvent::Command::CancelPending);
}


void SkillUIManager::OnObjectUnInit(EventSystem* sender, Event e, void* args)
{
	(void)sender;
	(void)e;
	ObjectClass* object = static_cast<ObjectClass*>(args);
	TechnoClass* techno = abstract_cast<TechnoClass*>(object);
	if (techno)
	{
		SkillUIManager::NotifyUnitRemoved(techno);
	}
}

void SkillUIManager::OnLoadGame(EventSystem* sender, Event e, void* args)
{
	(void)sender;
	(void)e;
	LoadGameEventArgs* load = static_cast<LoadGameEventArgs*>(args);
	if (!load)
	{
		return;
	}
	if (load->IsStart())
	{
		SkillUIManager::Instance.InitClear();
	}
	else if (load->IsEnd())
	{
		SkillStatus::RebindAllPlacedBuildings();
	}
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
