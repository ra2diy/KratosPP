#include <cstdint>
#include <chrono>
namespace SkillPerf
{
	uint64_t Frames = 0;
	uint64_t SelectionScanUnits = 0;
	uint64_t StatusUpdateCalls = 0;
	uint64_t StatusUpdateTicks = 0;
	uint64_t PanelBuilds = 0;
	uint64_t AnyCanCastCalls = 0;
	uint64_t AnyCanCastUnits = 0;
	uint64_t GlobalRebuilds = 0;
	uint64_t GlobalUnitsScanned = 0;
	uint64_t StatusUpdateUs = 0;
	uint64_t UIUpdateUs = 0;
	uint64_t DrawUs = 0;
}
#include <GameClasses.h>
#include "SkillStatus.h"
#include <Ext/Skill/SkillUI.h>
#include <Ext/Skill/CommandUI.h>
#include <Ext/Common/PlacementManager.h>

#include <algorithm>
#include <cstring>
#include <cmath>
#include <unordered_set>
#include <unordered_map>
#include <climits>
namespace SkillUiReport
{
	uint64_t Emitted = 0;
	uint64_t Unique = 0;

	struct Key
	{
		TechnoClass* Unit;
		uint64_t SkillId;
		bool operator==(const Key& other) const
		{
			return Unit == other.Unit && SkillId == other.SkillId;
		}
	};

	struct KeyHash
	{
		size_t operator()(const Key& key) const
		{
			return std::hash<uintptr_t>{}(reinterpret_cast<uintptr_t>(key.Unit))
				^ (std::hash<uint64_t>{}(key.SkillId) << 1);
		}
	};

	std::unordered_map<Key, SkillUiChangeReport, KeyHash> Pending;
	std::unordered_set<TechnoClass*> RemovedUnits;
	std::unordered_set<TechnoClass*> MoneyWatchers;

	void Emit(TechnoClass* unit, uint64_t skillId, SkillUiChangeKind kind,
		int oldValue, int newValue, int oldExpire, int newExpire,
		bool structural, const char* source)
	{
		if (!unit)
		{
			return;
		}
		++Emitted;
		SkillUiChangeReport report{};
		report.Unit = unit;
		report.SkillId = skillId;
		report.Kind = kind;
		report.OldValue = oldValue;
		report.NewValue = newValue;
		report.OldExpire = oldExpire;
		report.NewExpire = newExpire;
		report.Structural = structural;
		report.Source = source ? source : "";
		if (kind == SkillUiChangeKind::UnitLifecycle)
		{
			if (!RemovedUnits.insert(unit).second)
			{
				return;
			}
		}
		Pending[Key{ unit, skillId }] = report;
	}

	void LogStats()
	{
		Unique += Pending.size();
		Debug::Log("[SkillReport] emitted=%llu unique=%llu pending=%d\n",
			static_cast<unsigned long long>(Emitted),
			static_cast<unsigned long long>(Unique),
			static_cast<int>(Pending.size()));
		Pending.clear();
		Emitted = 0;
		Unique = 0;
	}
}

#include <Helpers/Enumerators.h>

#include <HouseClass.h>
#include <BuildingClass.h>
#include <BuildingTypeClass.h>

#include <Extension/TechnoExt.h>
#include <Extension/TechnoTypeExt.h>
#include <Extension/HouseExt.h>

#include <Ext/EffectType/Effect/CounterData.h>
#include <Ext/EffectType/Effect/CounterEffect.h>
#include <Ext/Helper/FLH.h>
#include <Ext/Helper/Gift.h>
#include <Ext/Helper/Physics.h>
#include <Ext/Helper/Scripts.h>
#include <Ext/Helper/Weapon.h>
#include <Ext/ObjectType/AttachEffect.h>
#include <Ext/ObjectType/AttachFire.h>
#include <Ext/BulletType/BulletStatus.h>
#include <Extension/BulletExt.h>

#include <Utilities/Debug.h>

namespace
{
	std::unordered_set<BuildingClass*> ProductionBuildings{};
	bool IsFacingAligned(const DirStruct& current, const DirStruct& desired, int tolerance = 0x100)
	{
		int diff = static_cast<short>(current.Raw - desired.Raw);
		if (diff < 0)
		{
			diff = -diff;
		}
		if (diff > 0x8000)
		{
			diff = 0x10000 - diff;
		}
		return diff <= tolerance;
	}
	bool ContainsName(const std::vector<std::string>& names, const std::string& value)
	{
		for (const auto& name : names)
		{
			if (_stricmp(name.c_str(), value.c_str()) == 0)
			{
				return true;
			}
		}
		return false;
	}

	constexpr int64_t FixedScale = 1000;
	int64_t Quantize(double value)
	{
		return static_cast<int64_t>(std::llround(value * static_cast<double>(FixedScale)));
	}

	uint64_t IntegerSqrt(uint64_t value)
	{
		if (value < 2)
		{
			return value;
		}
		uint64_t x = value;
		uint64_t y = (x + 1) / 2;
		while (y < x)
		{
			x = y;
			y = (x + value / x) / 2;
		}
		return x;
	}

	bool HasAny(const std::vector<std::string>& required, const std::vector<std::string>& owned)
	{
		for (const auto& name : required)
		{
			if (ContainsName(owned, name))
			{
				return true;
			}
		}
		return false;
	}

	bool AllPresent(const std::vector<std::string>& required, const std::vector<std::string>& owned)
	{
		for (const auto& name : required)
		{
			if (!ContainsName(owned, name))
			{
				return false;
			}
		}
		return true;
	}

	bool NonePresent(const std::vector<std::string>& required, const std::vector<std::string>& owned)
	{
		for (const auto& name : required)
		{
			if (ContainsName(owned, name))
			{
				return false;
			}
		}
		return true;
	}

	void SetupSkillFakeTarget(int index, int burst, BulletClass*& pBullet, AbstractClass*& pTarget)
	{
		(void)index;
		(void)burst;
		if (ObjectClass* pObj = abstract_cast<ObjectClass*>(pTarget))
		{
			if (BulletStatus* status = GetStatus<BulletExt, BulletStatus>(pBullet))
			{
				status->SetFakeTarget(pObj);
			}
		}
	}

	ObjectClass* MakeSkillFakeTarget(CoordStruct location, HouseClass* pOwner)
	{
		OverlayTypeClass* pOverlayType = OverlayTypeClass::Array.get()->GetItem(0);
		if (!pOverlayType)
		{
			return nullptr;
		}

		ObjectClass* pFakeTarget = pOverlayType->CreateObject(pOwner);
		if (!pFakeTarget)
		{
			return nullptr;
		}

		pFakeTarget->SetLocation(location);
		pFakeTarget->InLimbo = false;
		pFakeTarget->IsVisible = false;
		return pFakeTarget;
	}
}

void SkillStatus::EnsureAmmoInitialized()
{
	if (!this->pTechno)
	{
		return;
	}
	TechnoTypeClass* type = this->pTechno->GetTechnoType();
	if (!type || type->Ammo <= 0 || this->pTechno->Ammo >= 0)
	{
		return;
	}
	int initial = type->InitialAmmo;
	if (initial < 0)
	{
		initial = type->Ammo;
	}
	this->pTechno->Ammo = initial;
}

void SkillStatus::Awake()
{
	static bool counterSubscribed = false;
	if (!counterSubscribed)
	{
		counterSubscribed = true;
		CounterChange::Subscribe(&SkillStatus::OnCounterChanged);
	}
	this->EnsureAmmoInitialized();
	this->LastOwner = this->pTechno ? this->pTechno->Owner : nullptr;
	this->LastLimbo = this->pTechno ? this->pTechno->InLimbo : false;
	SkillUIManager::RegisterGlobalUnit(this->pTechno);
	SkillUIManager::RequestGlobalRebuild();

	Debug::Log("[SkillUnit] type=%s unique=%d health=%d ammo=%d\n",
		this->pTechno && this->pTechno->GetTechnoType()
			? this->pTechno->GetTechnoType()->ID : "none",
		this->pTechno ? this->pTechno->UniqueID : -1,
		this->pTechno ? this->pTechno->Health : -1,
		this->pTechno ? this->pTechno->Ammo : -1);
	RebuildRuntimes();
}

void SkillStatus::ProcessRuntimeExpiries()
{
	const int now = static_cast<int>(SkillPerf::Frames);
	while (!this->ExpiryHeap.empty() && this->ExpiryHeap.top().At <= now)
	{
		const ExpiryEntry entry = this->ExpiryHeap.top();
		this->ExpiryHeap.pop();
		auto it = this->Runtimes.find(entry.SkillId);
		if (it == this->Runtimes.end())
		{
			continue;
		}
		SkillRuntime& runtime = it->second;
		SkillTypeData* data = runtime.Data
			? runtime.Data : SkillTypeRegistry::Get(entry.SkillId);
		if (!data)
		{
			continue;
		}
		if (entry.Kind == 0)
		{
			if (runtime.Cooldown <= 0 || runtime.CooldownExpire != entry.At)
			{
				continue;
			}
			const int oldValue = runtime.Cooldown;
			runtime.Cooldown = 0;
			runtime.CooldownScheduled = false;
			runtime.CooldownExpire = 0;
			runtime.CooldownScheduled = false;
			this->ReportUiChange(entry.SkillId, SkillUiChangeKind::CooldownExpire,
				oldValue, 0, "expiry");
			continue;
		}
		if (runtime.RechargeTimer <= 0 || runtime.ChargeExpire != entry.At
			|| data->MaxCharges <= 0 || runtime.ChargeCount >= data->MaxCharges)
		{
			continue;
		}
		const int oldValue = runtime.ChargeCount;
		++runtime.ChargeCount;
		runtime.ChargeScheduled = false;
		if (runtime.ChargeCount < data->MaxCharges && data->ChargeTime > 0)
		{
			runtime.RechargeTimer = data->ChargeTime;
			runtime.ChargeScheduled = false;
			runtime.ChargeExpire = now + runtime.RechargeTimer;
		}
		else
		{
			runtime.RechargeTimer = 0;
			runtime.ChargeScheduled = false;
			runtime.ChargeExpire = 0;
		}
		this->ReportUiChange(entry.SkillId, SkillUiChangeKind::ChargeGain,
			oldValue, runtime.ChargeCount, "expiry");
	}
}

bool SkillStatus::HasPendingWork() const
{
	if (!this->ExpiryHeap.empty()
		|| this->ActionActive || this->ActionOneShot
		|| this->Pending.Active || this->PendingSpawnClear
		|| this->ChainNextSkill != 0 || this->AutoCastEnabledCount > 0)
	{
		return true;
	}
	for (const auto& [skillId, runtime] : this->Runtimes)
	{
		const SkillTypeData* data = runtime.Data
			? runtime.Data : SkillTypeRegistry::Get(skillId);
		if (runtime.Cooldown > 0 || runtime.CooldownExpire > 0
			|| runtime.RechargeTimer > 0 || runtime.ChargeExpire > 0
			|| (data && data->MaxCharges > 0
				&& runtime.ChargeCount < data->MaxCharges))
		{
			return true;
		}
	}
	for (const auto& [skillId, prod] : this->Productions)
	{
		if (prod.ProducingActive || prod.ReadyCount > 0
			|| prod.State != SkillProductionState::Idle
			|| prod.PendingPlace || prod.ClearingPlace)
		{
			return true;
		}
	}
	for (const auto& [queueName, queue] : this->ProductionQueues)
	{
		if (!queue.empty())
		{
			return true;
		}
	}
	return false;
}

void SkillStatus::OnUpdate()
{
	++SkillPerf::StatusUpdateCalls;
	if (this->pTechno)
	{
		HouseClass* owner = this->pTechno->Owner;
		const bool limbo = this->pTechno->InLimbo;
		if (owner != this->LastOwner || limbo != this->LastLimbo)
		{
			this->LastOwner = owner;
			this->LastLimbo = limbo;
			SkillUIManager::NotifySelectionChanged();
			SkillUIManager::Instance.RefreshGlobalCandidatesForUnit(this->pTechno);
		}
	}
	const auto perfStart = std::chrono::steady_clock::now();
	auto perfFinish = [&]()
	{
		SkillPerf::StatusUpdateUs += static_cast<uint64_t>(
			std::chrono::duration_cast<std::chrono::microseconds>(
				std::chrono::steady_clock::now() - perfStart).count());
	};
	if (!this->HasPendingWork())
	{
		perfFinish();
		return;
	}
	this->UpdateSpawnClear();
	this->ProcessRuntimeExpiries();
	if (this->ActionActive)
	{
		++this->ActionElapsed;
	}

	if (this->Pending.Active && this->Pending.Channel.Timer > 0)
	{
		this->LockChannel();
	}

	if (this->ActionOneShot)
	{
		if (--this->ActionOneShotTimer <= 0)
		{
			this->StopActionAnim();
		}
	}

	for (auto& [skillId, runtime] : this->Runtimes)
	{
		SkillTypeData* data = runtime.Data
			? runtime.Data : SkillTypeRegistry::Get(skillId);
		if (!data)
		{
			continue;
		}
		if (runtime.Cooldown <= 0 && !runtime.AutoCastEnabled
			&& (data->MaxCharges <= 0 || runtime.ChargeCount >= data->MaxCharges))
		{
			continue;
		}

		++SkillPerf::StatusUpdateTicks;
		if (runtime.CooldownExpire > 0 && !runtime.CooldownScheduled)
		{
			this->ExpiryHeap.push(ExpiryEntry{ runtime.CooldownExpire, skillId, 0 });
			runtime.CooldownScheduled = true;
		}
		if (runtime.ChargeExpire > 0 && !runtime.ChargeScheduled
			&& data->MaxCharges > 0 && data->ChargeTime > 0
			&& runtime.ChargeCount < data->MaxCharges)
		{
			this->ExpiryHeap.push(ExpiryEntry{ runtime.ChargeExpire, skillId, 1 });
			runtime.ChargeScheduled = true;
		}

		if (runtime.AutoCastEnabled && runtime.AutoCastTimer > 0)
		{
			--runtime.AutoCastTimer;
		}
	}

	ProcessNext();
	UpdateProductions();
	ProcessPendingCast();
	ProcessAutoCast();

	perfFinish();
}

SkillRuntime SkillStatus::MakeRuntime(const SkillTypeData* data, int order) const
{
	SkillRuntime runtime{};
	if (!data)
	{
		return runtime;
	}
	runtime.SkillId = data->Id;
	runtime.Order = order;
	runtime.Cooldown = std::max(0, data->InitialCooldown);
	runtime.CooldownScheduled = false;
	runtime.CooldownExpire = runtime.Cooldown > 0
		? static_cast<int>(SkillPerf::Frames) + runtime.Cooldown : 0;
	runtime.AutoCastEnabled = data->AutoCast && data->AutoCastDefaultEnabled;
	if (data->MaxCharges > 0)
	{
		runtime.ChargeCount = std::clamp(data->InitialCharges, 0, data->MaxCharges);
		runtime.RechargeTimer = data->ChargeTime;
		runtime.ChargeScheduled = false;
		runtime.ChargeExpire = static_cast<int>(SkillPerf::Frames) + runtime.RechargeTimer;
	}
	return runtime;
}

SkillRuntime* SkillStatus::EnsureRuntime(const SkillTypeData* data)
{
	if (!data)
	{
		return nullptr;
	}
	auto it = this->Runtimes.find(data->Id);
	if (it != this->Runtimes.end())
	{
		return &it->second;
	}
	auto inserted = this->Runtimes.emplace(
		data->Id, this->MakeRuntime(data, static_cast<int>(this->Runtimes.size())));
	return &inserted.first->second;
}

void SkillStatus::QueueNext(const SkillTypeData* data, uint8_t targetKind,
	CellStruct cell, TargetClass target)
{
	if (!data || data->NextSkill.empty())
	{
		return;
	}

	const uint64_t nextId = SkillTypeRegistry::GetId(data->NextSkill);
	SkillTypeData* next = SkillTypeRegistry::Get(nextId);
	if (!next)
	{
		return;
	}

	int remaining = data->NextCount - 1;
	if (this->ChainActive && this->ChainNextSkill == nextId && data->Id == nextId)
	{
		remaining = --this->ChainRemaining;
	}
	else
	{
		this->ChainActive = true;
	}

	if (nextId == data->Id && remaining <= 0)
	{
		this->ChainActive = false;
		return;
	}

	this->ChainNextSkill = nextId;
	this->ChainRemaining = remaining;
	this->ChainDelay = std::max(0, data->NextDelay);
	this->ChainNextTargetMode = data->NextTarget;
	this->ChainKind = targetKind;
	this->ChainCell = cell;
	this->ChainTarget = target;

	Debug::Log("[SkillNext] [%s] -> [%s] remaining=%d delay=%d\n",
		data->ID.c_str(), next->ID.c_str(), remaining, this->ChainDelay);
}

void SkillStatus::ProcessNext()
{
	if (!this->ChainNextSkill)
	{
		return;
	}
	if (this->ChainDelay > 0)
	{
		--this->ChainDelay;
		return;
	}

	const uint64_t nextId = this->ChainNextSkill;
	SkillTypeData* next = SkillTypeRegistry::Get(nextId);
	const uint8_t targetKind = this->ChainKind;
	const CellStruct cell = this->ChainCell;
	const TargetClass target = this->ChainTarget;
	const SkillNextTarget nextTargetMode = this->ChainNextTargetMode;
	this->ChainNextSkill = 0;

	if (!next || !this->pTechno)
	{
		return;
	}

	this->EnsureRuntime(next);

	if (next->Type == SkillType::Production)
	{
		if (!this->HasProductionOrder(nextId) && this->GetProductionReadyCount(nextId) == 0)
		{
			this->StartProduction(nextId);
		}
		return;
	}

	if (next->Type == SkillType::Self)
	{
		this->RequestCast(nextId, 0,
			CellClass::Coord2Cell(this->pTechno->GetCoords()),
			TargetClass(this->pTechno), true);
		return;
	}

	if (next->Type == SkillType::Target)
	{
		if (nextTargetMode == SkillNextTarget::Self)
		{
			this->RequestCast(nextId, 2,
				CellClass::Coord2Cell(this->pTechno->GetCoords()),
				TargetClass(this->pTechno), true);
			return;
		}
		if (nextTargetMode == SkillNextTarget::Retarget)
		{
			SkillUIManager::Instance.BeginTargeting(
				nextId, next->AllowGround ? 3 : 2);
			return;
		}
		if (targetKind == 0)
		{
			return;
		}
		auto rtIt = this->Runtimes.find(nextId);
		const int cooldown = rtIt != this->Runtimes.end() ? rtIt->second.Cooldown : -1;
		const int charges = rtIt != this->Runtimes.end() ? rtIt->second.ChargeCount : -1;
		Debug::Log("[SkillNext] execute [%s] kind=%d canCast=%d runtime=%d cooldown=%d charges=%d pre=%d pay=%d target=%p cell=%d,%d\n",
			next->ID.c_str(), static_cast<int>(targetKind),
			this->CanCast(nextId) ? 1 : 0, rtIt != this->Runtimes.end() ? 1 : 0,
			cooldown, charges,
			this->CheckPreconditions(next) ? 1 : 0,
			this->CanPay(next) ? 1 : 0,
			const_cast<TargetClass&>(target).As_Object(), cell.X, cell.Y);
		this->RequestCast(nextId, targetKind, cell, target, true);
		Debug::Log("[SkillNext] after [%s] pending=%d mission=%d\n",
			next->ID.c_str(), this->Pending.Active ? 1 : 0,
			static_cast<int>(this->pTechno->CurrentMission));
	}
}
void SkillStatus::ProcessAutoCast()
{
	if (!this->pTechno || this->Pending.Active)
	{
		return;
	}

	const CellStruct myCell = CellClass::Coord2Cell(this->pTechno->GetCoords());
	const CoordStruct myPos = this->pTechno->GetCoords();

	for (auto& [skillId, runtime] : this->Runtimes)
	{
		SkillTypeData* data = SkillTypeRegistry::Get(skillId);
		if (!data || !runtime.AutoCastEnabled)
		{
			continue;
		}

		if (data->Type == SkillType::Production)
		{
			if (runtime.AutoCastTimer <= 0)
			{
				runtime.AutoCastTimer = std::max(1, data->AutoCastInterval);
				this->AddProductionOrder(skillId, false);
			}
			continue;
		}

		if (runtime.AutoCastTimer > 0)
		{
			continue;
		}

		runtime.AutoCastTimer = std::max(1, data->AutoCastInterval);
		if (!this->CanCast(skillId))
		{
			continue;
		}

		if (data->Type == SkillType::Self)
		{
			this->RequestCast(skillId, 0, myCell, TargetClass(), true);
			if (this->Pending.Active)
			{
				return;
			}
			continue;
		}

		if (!data->HasBuildingEffect() && !data->AllowAir && !data->AllowGroundTarget)
		{
			continue;
		}

		if (data->GlobalRange)
		{
			continue;
		}

		const int range = data->AutoCastRange != 0 ? data->AutoCastRange : data->Range;
		if (range == 0)
		{
			continue;
		}

		TechnoClass* bestTarget = nullptr;
		long long bestDistance = 0;
		const bool unlimitedRange = range < 0;
		const long long maxRange = static_cast<long long>(range) * 256;
		const long long minRange = static_cast<long long>(data->MinRange) * 256;
		auto considerTarget = [&](TechnoClass* target)
		{
			if (!target || target == this->pTechno || !target->IsAlive || target->InLimbo)
			{
				return;
			}

			if (data->HasBuildingEffect())
			{
				if (!abstract_cast<BuildingClass*>(target))
				{
					return;
				}
			}
			else
			{
				const bool airborne = target->IsInAir();
				if ((airborne && !data->AllowAir) || (!airborne && !data->AllowGroundTarget))
				{
					return;
				}

				if (!data->AutoCastTargetFilter.CanAffectHouse(this->pTechno->Owner, target->Owner)
					|| !data->AutoCastTargetFilter.CanAffectType(target))
				{
					return;
				}

				if (data->AutoCastTargetFilter.HasMarks())
				{
					std::vector<std::string> marks{};
					if (AttachEffect* targetAE = GetAEManager<TechnoExt>(target))
					{
						targetAE->GetMarks(marks);
					}
					if (!data->AutoCastTargetFilter.OnMark(marks))
					{
						return;
					}
				}

				if (!data->TargetFilter.CanAffectHouse(this->pTechno->Owner, target->Owner)
					|| !data->TargetFilter.CanAffectType(target))
				{
					return;
				}

				if (data->TargetFilter.HasMarks())
				{
					std::vector<std::string> marks{};
					if (AttachEffect* targetAE = GetAEManager<TechnoExt>(target))
					{
						targetAE->GetMarks(marks);
					}
					if (!data->TargetFilter.OnMark(marks))
					{
						return;
					}
				}
			}

			const CoordStruct targetPos = target->GetCoords();
			const long long dx = static_cast<long long>(targetPos.X) - myPos.X;
			const long long dy = static_cast<long long>(targetPos.Y) - myPos.Y;
			const long long distance = dx * dx + dy * dy;
			if (!unlimitedRange && distance > maxRange * maxRange)
			{
				return;
			}
			if (data->MinRange > 0 && distance < minRange * minRange)
			{
				return;
			}

			if (!bestTarget || distance < bestDistance)
			{
				bestTarget = target;
				bestDistance = distance;
			}
		};

		if (unlimitedRange)
		{
			auto scanArray = [&](auto* array)
			{
				if (!array)
				{
					return;
				}
				for (int i = 0; i < array->Count; ++i)
				{
					considerTarget(array->GetItem(i));
				}
			};
			scanArray(TechnoClass::Array.get());
			scanArray(InfantryClass::Array.get());
			scanArray(UnitClass::Array.get());
			scanArray(BuildingClass::Array.get());
			scanArray(AircraftClass::Array.get());
		}
		else
		{
			for (CellSpreadEnumerator it(static_cast<size_t>(range)); it; ++it)
			{
				CellStruct cell = myCell;
				cell.X = static_cast<short>(myCell.X + (*it).X);
				cell.Y = static_cast<short>(myCell.Y + (*it).Y);
				CellClass* pCell = MapClass::Instance->TryGetCellAt(cell);
				if (!pCell)
				{
					continue;
				}

				for (ObjectClass* object = pCell->FirstObject; object; object = object->NextObject)
				{
					considerTarget(abstract_cast<TechnoClass*>(object));
				}
			}
		}

		if (bestTarget)
		{
			const CellStruct targetCell = CellClass::Coord2Cell(bestTarget->GetCoords());
			this->RequestCast(skillId, 2, targetCell, TargetClass(bestTarget), true);
			if (this->Pending.Active)
			{
				return;
			}
			continue;
		}
	}
}
void SkillStatus::OnRemove()
{
	SkillUiReport::MoneyWatchers.erase(this->pTechno);
	if (!this->Runtimes.empty())
	{
		SkillUIManager::EnqueueLifecycle(this->pTechno, "remove");
	}
	SkillUIManager::UnregisterGlobalUnit(this->pTechno);
	SkillUIManager::Instance.RemoveUnit(this->pTechno);
	SkillUIManager::NotifySelectionChanged();
	TechnoScript::OnRemove();
}

void SkillStatus::Clean()
{
	TechnoScript::Clean();
	this->CancelPendingCast(false);
	this->Runtimes.clear();
	this->ExpiryHeap = {};
	// Unregister only on real removal; Clean() also runs during pool construction.
	this->AutoCastEnabledCount = 0;
}

void SkillStatus::RebuildRuntimes()
{
	if (this->RuntimesInitialized)
	{
		return;
	}
	this->RuntimesInitialized = true;

	if (!this->pTechno || !this->pTechno->GetTechnoType())
	{
		return;
	}

	TechnoTypeExt::TypeData* typeData = GetTypeData<TechnoTypeExt, TechnoTypeExt::TypeData>(this->pTechno->GetTechnoType());
	if (!typeData)
	{
		return;
	}

	int order = 0;
	for (const auto& id : typeData->Skills)
	{
		// Auto-registration: the first reference to a section loads and caches it.
		SkillTypeData* data = SkillTypeRegistry::GetOrRegister(id);
		if (!data)
		{
			Debug::Log("[Skill] unit type [%s] references unknown skill [%s]\n",
				this->pTechno->GetTechnoType()->ID, id.c_str());
			continue;
		}

		this->Runtimes[data->Id] = this->MakeRuntime(data, order++);
	}
	this->AutoCastEnabledCount = 0;
	for (const auto& [skillId, runtime] : this->Runtimes)
	{
		if (runtime.AutoCastEnabled)
		{
			++this->AutoCastEnabledCount;
		}
	}
	this->UpdateCostWatchers();
}

bool SkillStatus::IsProducing(uint64_t skillId) const
{
	auto it = this->Productions.find(skillId);
	return it != this->Productions.end()
		&& (it->second.State == SkillProductionState::Producing
			|| it->second.State == SkillProductionState::OnHoldManual
			|| it->second.State == SkillProductionState::OnHoldNoFunds);
}

SkillProductionState SkillStatus::GetProductionState(uint64_t skillId) const
{
	auto it = this->Productions.find(skillId);
	if (it == this->Productions.end())
	{
		return SkillProductionState::Idle;
	}
	if (it->second.ReadyCount > 0)
	{
		return SkillProductionState::Ready;
	}
	if (it->second.State == SkillProductionState::OnHoldManual
		|| it->second.State == SkillProductionState::OnHoldNoFunds)
	{
		return it->second.State;
	}
	return it->second.ProducingActive
		? SkillProductionState::Producing : SkillProductionState::Idle;
}

int SkillStatus::GetProductionReadyCount(uint64_t skillId) const
{
	auto it = this->Productions.find(skillId);
	return it == this->Productions.end() ? 0 : it->second.ReadyCount;
}

bool SkillStatus::CanExecuteReadyNext(uint64_t nextSkillId) const
{
	bool linked = false;
	for (const auto& [productionId, prod] : this->Productions)
	{
		if (prod.ReadyNextSkill == nextSkillId)
		{
			linked = true;
			if (prod.ReadyCount > 0)
			{
				return true;
			}
		}
	}
	return !linked;
}

int SkillStatus::GetReadyNextCount(uint64_t nextSkillId) const
{
	int count = 0;
	for (const auto& [productionId, prod] : this->Productions)
	{
		if (prod.ReadyNextSkill == nextSkillId)
		{
			count += prod.ReadyCount;
		}
	}
	return count;
}
bool SkillStatus::HasReadyNext(uint64_t nextSkillId) const
{
	for (const auto& [productionId, prod] : this->Productions)
	{
		if (prod.ReadyNextSkill == nextSkillId && prod.ReadyCount > 0)
		{
			return true;
		}
	}
	return false;
}
bool SkillStatus::IsReadyNextBlocked(uint64_t nextSkillId) const
{
	bool referenced = false;
	for (const auto& [productionId, prod] : this->Productions)
	{
		if (prod.ReadyNextSkill != nextSkillId)
		{
			continue;
		}
		referenced = true;
		if (prod.ReadyCount > 0)
		{
			return false;
		}
	}
	return referenced;
}
bool SkillStatus::IsProductionNoFunds(uint64_t skillId) const
{
	auto it = this->Productions.find(skillId);
	return it != this->Productions.end()
		&& it->second.State == SkillProductionState::OnHoldNoFunds;
}

bool SkillStatus::HasProductionOrder(uint64_t skillId) const
{
	auto it = this->Productions.find(skillId);
	if (it == this->Productions.end())
	{
		return false;
	}
	return it->second.ProducingActive
		|| it->second.State == SkillProductionState::Producing
		|| it->second.State == SkillProductionState::OnHoldManual
		|| it->second.State == SkillProductionState::OnHoldNoFunds;
}
bool SkillStatus::IsProductionHeld(uint64_t skillId) const
{
	auto it = this->Productions.find(skillId);
	return it != this->Productions.end()
		&& it->second.State == SkillProductionState::OnHoldManual;
}
bool SkillStatus::IsProductionActive(uint64_t skillId) const
{
	auto it = this->Productions.find(skillId);
	return it != this->Productions.end() && it->second.ProducingActive;
}
bool SkillStatus::IsProductionQueueBusy(const std::string& queueName) const
{
	for (const auto& [skillId, prod] : this->Productions)
	{
		if (!prod.ProducingActive)
		{
			continue;
		}
		SkillTypeData* data = SkillTypeRegistry::Get(skillId);
		if (data && data->QueueName == queueName)
		{
			return true;
		}
	}
	return false;
}
bool SkillStatus::IsProductionQueueHeld(const std::string& queueName) const
{
	for (const auto& [skillId, prod] : this->Productions)
	{
		SkillTypeData* data = SkillTypeRegistry::Get(skillId);
		if (data && data->QueueName == queueName
			&& prod.State == SkillProductionState::OnHoldManual)
		{
			return true;
		}
	}
	return false;
}
void SkillStatus::StartNextInQueue(const std::string& queueName)
{
	if (this->IsProductionQueueHeld(queueName))
	{
		return;
	}

	auto it = this->ProductionQueues.find(queueName);
	if (it == this->ProductionQueues.end() || it->second.empty())
	{
		return;
	}
	const uint64_t nextProduction = it->second.front();
	it->second.pop_front();
	Debug::Log("[SkillProduction] queue [%s] start next=%llu remaining=%d\n",
		queueName.c_str(), static_cast<unsigned long long>(nextProduction),
		static_cast<int>(it->second.size()));
	this->StartProduction(nextProduction);
}
int SkillStatus::GetProductionOrderCount(uint64_t skillId) const
{
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data)
	{
		return 0;
	}
	auto it = this->ProductionQueues.find(data->QueueName);
	if (it == this->ProductionQueues.end())
	{
		return 0;
	}
	int count = 0;
	for (uint64_t queued : it->second)
	{
		if (queued == skillId)
		{
			++count;
		}
	}
	return count;
}
int SkillStatus::GetProductionProgress(uint64_t skillId) const
{
	auto it = this->Productions.find(skillId);
	return it == this->Productions.end() ? 0 : it->second.Progress;
}

void SkillStatus::PlayEVA(const char* name)
{
	if (this->pTechno && this->pTechno->Owner
		&& this->pTechno->Owner->IsControlledByCurrentPlayer())
	{
		VoxClass::Play(name);
	}
}
static int GetGlobalBuildingBuildTime(BuildingTypeClass* type, HouseClass* owner)
{
	(void)owner;
	if (!type)
	{
		return 0;
	}

	// Do not call into HouseClass::CalcProductionSpeed here; that method walks
	// live virtual production state and crashed when called outside the normal
	// factory update. Use the global build-time/speed rules instead.
	const double buildTime = RulesClass::Instance->Normal.BuildTime;
	const double buildSpeed = RulesClass::Instance->BuildSpeed;
	// Quantize both config doubles before any multiply/compare. BuildSpeed is
	// game minutes per 1000 credits; the result is a frame count.
	const int64_t buildTimeFixed = Quantize(buildTime);
	const int64_t buildSpeedFixed = Quantize(buildSpeed);
	const int64_t numerator = static_cast<int64_t>(type->Cost)
		* buildTimeFixed * buildSpeedFixed * 900;
	const int64_t denominator = 1000LL
		* static_cast<int64_t>(FixedScale) * static_cast<int64_t>(FixedScale);
	const int frames = static_cast<int>((numerator + denominator / 2) / denominator);
	Debug::Log("[SkillProduction] global build time type=%s cost=%d buildTime=%.3f buildSpeed=%.3f frames=%d\n",
		type->ID, type->Cost, buildTime, buildSpeed, frames);

	return std::max(1, frames);
}
void SkillStatus::StartProduction(uint64_t skillId)
{
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data || data->Type != SkillType::Production || !this->pTechno)
	{
		return;
	}

	auto& prod = this->Productions[skillId];
	if (prod.State != SkillProductionState::Idle
		&& prod.State != SkillProductionState::Ready)
	{
		return;
	}

	if (!this->CheckPreconditions(data))
	{
		return;
	}

	prod.Mode = data->ProductionMode;
	prod.Payment = data->ProductionPayment;
	int totalSteps = data->ProductionDuration;
	if (data->ProductionDurationGlobal)
	{
		BuildingTypeClass* outputType = nullptr;
		if (!data->ProductionBuildingType.empty())
		{
			outputType = BuildingTypeClass::Find(
				data->ProductionBuildingType.c_str());
		}
		if (!outputType && !data->NextSkill.empty())
		{
			SkillTypeData* next = SkillTypeRegistry::Get(
				SkillTypeRegistry::GetId(data->NextSkill));
			if (next && !next->SpawnType.empty())
			{
				outputType = BuildingTypeClass::Find(
					next->SpawnType.c_str());
			}
		}
		totalSteps = GetGlobalBuildingBuildTime(outputType, this->pTechno->Owner);
	}
	if (data->ProductionBuildTimeMultiplier > 0.0f)
	{
		const int64_t multiplierFixed = Quantize(
			static_cast<double>(data->ProductionBuildTimeMultiplier));
		if (multiplierFixed > 0)
		{
			totalSteps = static_cast<int>(
				(static_cast<int64_t>(totalSteps) * multiplierFixed
					+ FixedScale / 2) / FixedScale);
		}
	}
	prod.TotalSteps = std::max(1, totalSteps);
	// Keep the UI clock in sync with the resolved global duration.
	data->ProductionDuration = prod.TotalSteps;
	prod.TotalCost = std::max(0, data->CostMoney);
	prod.Progress = 0;
	prod.Paid = 0;
	prod.Balance = prod.TotalCost;
	prod.NonMoneyPaid = false;

	if (prod.Payment == SkillProductionPayment::Upfront)
	{
		if (!this->CanPay(data, true) || !this->Pay(data, true))
		{
			return;
		}
		prod.Paid = prod.TotalCost;
		prod.Balance = 0;
		prod.NonMoneyPaid = true;
	}
	else
	{
		if (!this->CanPay(data, false) || !this->Pay(data, false))
		{
			return;
		}
		prod.NonMoneyPaid = true;
	}

	prod.State = SkillProductionState::Producing;
	prod.ProducingActive = true;
	this->ReportUiChange(skillId, SkillUiChangeKind::ProductionStart,
		0, 1, "start-production", true);
	this->PlayEVA("EVA_Building");
	Debug::Log("[SkillProduction] [%s] start duration=%d totalSteps=%d global=%d mult=%.2f cost=%d\n",
		data->ID.c_str(), data->ProductionDuration, prod.TotalSteps,
		data->ProductionDurationGlobal ? 1 : 0,
		data->ProductionBuildTimeMultiplier, data->CostMoney);
}

void SkillStatus::AddProductionOrder(uint64_t skillId, bool announce)
{
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data)
	{
		return;
	}

	if (this->EvaluateAvailability(data) != SkillAvailability::Available)
	{
		if (announce)
		{
			this->PlayEVA("EVA_UnableToComply");
		}
		return;
	}

	if (data->MaxCharges > 0)
	{
		SkillRuntime* runtime = this->GetRuntime(skillId);
		const int outstanding = this->GetProductionReadyCount(skillId)
			+ this->GetProductionOrderCount(skillId)
			+ (this->IsProductionActive(skillId) ? 1 : 0);
		Debug::Log("[SkillProduction] cap charge=%d outstanding=%d ready=%d queue=%d active=%d\\n",
			runtime ? runtime->ChargeCount : -1, outstanding,
			this->GetProductionReadyCount(skillId), this->GetProductionOrderCount(skillId),
			this->IsProductionActive(skillId) ? 1 : 0);
		if (!runtime || runtime->ChargeCount <= 0
			|| outstanding >= runtime->ChargeCount)
		{
			if (announce)
			{
				this->PlayEVA("EVA_UnableToComply");
			}
			return;
		}
	}

		auto& queue = this->ProductionQueues[data->QueueName];
	if (!queue.empty() || this->IsProductionQueueBusy(data->QueueName)
		|| this->IsProductionQueueHeld(data->QueueName))
	{
		queue.push_back(skillId);
		this->ReportUiChange(skillId, SkillUiChangeKind::QueueChange,
			0, 1, "queue-active");
		Debug::Log("[SkillProduction] [%s] queued behind active queue [%s] size=%d\n",
			data->ID.c_str(), data->QueueName.c_str(),
			static_cast<int>(queue.size()));
		return;
	}
auto it = this->Productions.find(skillId);
	if (it == this->Productions.end())
	{
		this->StartProduction(skillId);
		return;
	}

	if (it->second.State == SkillProductionState::Idle
		|| (it->second.State == SkillProductionState::Ready && !it->second.ProducingActive))
	{
		this->StartProduction(skillId);
		return;
	}

	this->ProductionQueues[data->QueueName].push_back(skillId);
	this->ReportUiChange(skillId, SkillUiChangeKind::QueueChange,
		0, 1, "queue");
	Debug::Log("[SkillProduction] [%s] queued in [%s] size=%d\n",
		data->ID.c_str(), data->QueueName.c_str(),
		static_cast<int>(this->ProductionQueues[data->QueueName].size()));
}
void SkillStatus::LogProductionState(const char* tag, uint64_t skillId)
{
	auto it = this->Productions.find(skillId);
	if (it == this->Productions.end())
	{
		return;
	}
	const auto& prod = it->second;
	Debug::Log("[SkillProdState] [%s] %s state=%d ready=%d next=%llu active=%d pending=%d progress=%d\n",
		this->pTechno && this->pTechno->GetTechnoType() ? this->pTechno->GetTechnoType()->ID : "none",
		tag, static_cast<int>(prod.State), prod.ReadyCount,
		static_cast<unsigned long long>(prod.ReadyNextSkill),
		prod.ProducingActive ? 1 : 0, this->HasPendingCast() ? 1 : 0, prod.Progress);
}

void SkillStatus::SuspendProduction(uint64_t skillId, bool manual)
{
	auto it = this->Productions.find(skillId);
	if (it == this->Productions.end())
	{
		return;
	}
	auto& prod = it->second;
	this->LogProductionState("suspend", skillId);
	if (prod.State == SkillProductionState::Producing || prod.ProducingActive)
	{
		prod.ProducingActive = false;
		prod.State = manual ? SkillProductionState::OnHoldManual
			: SkillProductionState::OnHoldNoFunds;
		this->ReportUiChange(skillId, SkillUiChangeKind::ProductionSuspend,
			1, 0, "suspend-production");
		if (manual)
		{
			this->PlayEVA("EVA_OnHold");
		}
	}
	else if (manual && prod.State == SkillProductionState::OnHoldNoFunds)
	{
		prod.State = SkillProductionState::OnHoldManual;
	}
}

void SkillStatus::ResumeProduction(uint64_t skillId)
{
	auto it = this->Productions.find(skillId);
	if (it == this->Productions.end())
	{
		return;
	}
	this->LogProductionState("resume", skillId);
	if (it->second.State == SkillProductionState::OnHoldManual
		|| it->second.State == SkillProductionState::OnHoldNoFunds)
	{
		it->second.State = SkillProductionState::Producing;
		it->second.ProducingActive = true;
		this->ReportUiChange(skillId, SkillUiChangeKind::ProductionResume,
			0, 1, "resume-production");
	}
}

void SkillStatus::CancelQueuedProduction(uint64_t skillId)
{
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data)
	{
		return;
	}
	auto queueIt = this->ProductionQueues.find(data->QueueName);
	if (queueIt == this->ProductionQueues.end())
	{
		return;
	}
	auto queued = std::find(queueIt->second.rbegin(), queueIt->second.rend(), skillId);
	if (queued == queueIt->second.rend())
	{
		return;
	}
	queueIt->second.erase(std::next(queued).base());
	Debug::Log("[SkillProduction] [%s] cancel queued in [%s] remaining=%d\n",
		data->ID.c_str(), data->QueueName.c_str(),
		static_cast<int>(queueIt->second.size()));
	this->PlayEVA("EVA_Canceled");
	this->ReportUiChange(skillId, SkillUiChangeKind::QueueChange,
		1, 0, "cancel-queued");
	if (!this->IsProductionQueueBusy(data->QueueName))
	{
		this->StartNextInQueue(data->QueueName);
	}
}

void SkillStatus::CancelProductionOrder(uint64_t skillId)
{
	auto it = this->Productions.find(skillId);
	if (it == this->Productions.end() || !this->HasProductionOrder(skillId))
	{
		return;
	}
	auto& prod = it->second;
	this->LogProductionState("cancel-order", skillId);
	if (prod.Paid > 0 && this->pTechno && this->pTechno->Owner)
	{
		this->pTechno->Owner->GiveMoney(prod.Paid);
	}
	prod.State = prod.ReadyCount > 0
		? SkillProductionState::Ready : SkillProductionState::Idle;
	prod.Progress = 0;
	prod.Paid = 0;
	prod.Balance = prod.TotalCost;
	prod.ProducingActive = false;
	this->PlayEVA("EVA_Canceled");
	this->ReportUiChange(skillId, SkillUiChangeKind::ProductionCancel,
		1, 0, "cancel-order");
}

void SkillStatus::CancelProductionReady(uint64_t skillId)
{
	this->LogProductionState("cancel-ready-enter", skillId);
	auto it = this->Productions.find(skillId);
	if (it == this->Productions.end() || it->second.ReadyCount <= 0)
	{
		return;
	}
	auto& prod = it->second;
	const int oldReady = prod.ReadyCount;
	--prod.ReadyCount;
	this->ReportUiChange(skillId, SkillUiChangeKind::ProductionCancel,
		oldReady, prod.ReadyCount, "cancel-ready");
	if (prod.TotalCost > 0 && this->pTechno && this->pTechno->Owner)
	{
		this->pTechno->Owner->GiveMoney(prod.TotalCost);
	}
	if (prod.ReadyCount <= 0)
	{
		if (prod.State == SkillProductionState::Ready)
		{
			prod.State = SkillProductionState::Idle;
		}
	}
	this->PlayEVA("EVA_Canceled");
	this->LogProductionState("cancel-ready-after", skillId);
}
bool SkillStatus::RequestPlaceProduction(uint64_t skillId, const CellStruct& cell)
{
	this->LogProductionState("request-place", skillId);
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	auto it = this->Productions.find(skillId);
	if (!data || it == this->Productions.end()
		|| it->second.ReadyCount <= 0)
	{
		return false;
	}

	if (data->Range <= 0
		|| this->IsInRange(cell, data->Range, data->MinRange))
	{
		it->second.PendingPlace = false;
		return this->PlaceProductionAt(skillId, cell);
	}

	if (!abstract_cast<FootClass*>(this->pTechno))
	{
		it->second.PendingPlace = false;
		it->second.PendingPlaceCell = {};
		Debug::Log("[SkillProduction] [%s] placement out of range and caster cannot move\n",
			data->ID.c_str());
		return false;
	}
	it->second.PendingPlaceCell = cell;
	it->second.PendingPlace = true;
	this->MoveToRange(cell, data->Range);
	Debug::Log("[SkillProduction] [%s] approach placement %d,%d (range %d)\n",
		data->ID.c_str(), cell.X, cell.Y, data->Range);
	return false;
}
bool SkillStatus::IsProductionConstruction(const BuildingClass* building)
{
	return building && ProductionBuildings.find(const_cast<BuildingClass*>(building)) != ProductionBuildings.end();
}

static bool IsProductionFootprintFree(
	BuildingTypeClass* type, const CellStruct& topLeft, HouseClass* owner)
{
	if (!type || !owner)
	{
		return false;
	}
	const CellStruct anchor = PlacementManager::GetBuildingAnchor(type, topLeft);
	return SkillStatus::AnalyzeFootprint(type, anchor, owner).CanCreate;
}

uint64_t SkillStatus::TakeReadyNextSkill(uint64_t productionSkillId)
{
	auto it = this->Productions.find(productionSkillId);
	if (it == this->Productions.end()
		|| it->second.ReadyCount <= 0
		|| it->second.ReadyNextSkill == 0)
	{
		return 0;
	}

	return it->second.ReadyNextSkill;
}

void SkillStatus::SetPendingReadyProduction(uint64_t productionSkillId)
{
	this->PendingReadyProduction = productionSkillId;
}

void SkillStatus::MarkReadyNextConsumed(uint64_t nextSkillId)
{
	Debug::Log("[SkillCharge] consume next=%llu owner=%llu\\n", static_cast<unsigned long long>(nextSkillId), static_cast<unsigned long long>(this->PendingReadyProduction));

	const uint64_t owner = this->PendingReadyProduction;
	bool consumed = false;
	for (int pass = 0; pass < 2 && !consumed; ++pass)
	{
		if (pass == 0 && owner == 0)
		{
			pass = 1;
		}
		for (auto& [productionId, prod] : this->Productions)
		{
			if (pass == 0 && owner != 0 && productionId != owner)
			{
				continue;
			}
			if (prod.ReadyCount <= 0)
			{
				continue;
			}
			if (prod.ReadyNextSkill != nextSkillId
				&& !(prod.ReadyNextSkill == 0 && nextSkillId != 0))
			{
				continue;
			}
			--prod.ReadyCount;
			this->ReportUiChange(productionId, SkillUiChangeKind::ProductionPlace,
				prod.ReadyCount + 1, prod.ReadyCount, "consume-ready");
			SkillTypeData* productionData = SkillTypeRegistry::Get(productionId);
			if (productionData && productionData->MaxCharges > 0)
			{
				SkillRuntime* runtime = this->GetRuntime(productionId);
				if (runtime && runtime->ChargeCount > 0)
				{
					--runtime->ChargeCount;
					Debug::Log("[SkillCharge] production=%llu charge=%d\\n", static_cast<unsigned long long>(productionId), runtime->ChargeCount);
				}
			}
			if (prod.ReadyCount <= 0 && !prod.ProducingActive)
			{
				prod.State = SkillProductionState::Idle;
			}
			this->LogProductionState("consume-ready", productionId);
			consumed = true;
			break;
		}
		if (owner == 0)
		{
			break;
		}
	}
	this->PendingReadyProduction = 0;
}
std::vector<CellStruct> SkillStatus::GetFootprintCells(BuildingTypeClass* type, const CellStruct& origin)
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

SkillFootprintInfo SkillStatus::AnalyzeFootprint(BuildingTypeClass* type,
	const CellStruct& origin, HouseClass* owner)
{
	SkillFootprintInfo info{};
	if (!type || !owner)
	{
		return info;
	}
	info.Cells = GetFootprintCells(type, origin);
	CellClass* base = MapClass::Instance->TryGetCellAt(origin);
	const int baseHeight = base ? static_cast<int>(base->Height) : -1;
	const int baseLevel = base ? static_cast<int>(base->Level) : -1;
	for (const CellStruct& cell : info.Cells)
	{
		CellClass* pCell = MapClass::Instance->TryGetCellAt(cell);
		bool blocked = !pCell;
		if (!blocked && !type->PlaceAnywhere)
		{
			if (pCell->LandType == LandType::Water || pCell->LandType == LandType::Rock
				|| pCell->LandType == LandType::Wall)
			{
				blocked = true;
			}
			else if (baseHeight >= 0
				&& (pCell->Height != baseHeight || pCell->Level != baseLevel))
			{
				blocked = true;
			}
			else if (pCell->OverlayTypeIndex >= 0)
			{
				OverlayTypeClass* overlay = OverlayTypeClass::Array->GetItemOrDefault(
					pCell->OverlayTypeIndex);
				if (overlay && (overlay->Wall || overlay->Tiberium || overlay->Crate
					|| overlay->IsVeins || overlay->IsVeinholeMonster))
				{
					blocked = true;
				}
			}
			if (!blocked)
			{
				if (TerrainClass* terrain = pCell->GetTerrain(false))
				{
					if (!(terrain->Type && terrain->Type->IsFlammable))
					{
						blocked = true;
					}
				}
			}
			if (!blocked)
			{
				for (ObjectClass* object = pCell->FirstObject; object; object = object->NextObject)
				{
					TechnoClass* techno = abstract_cast<TechnoClass*>(object);
					if (techno && techno->IsAlive && !techno->InLimbo)
					{
						blocked = true;
						break;
					}
				}
			}
		}
		info.Hard.push_back(blocked);
		info.AnyHard = info.AnyHard || blocked;
		if (!blocked && pCell)
		{
			if (pCell->GetTerrain(false))
			{
				info.AnySoft = true;
			}
			for (ObjectClass* object = pCell->FirstObject; object; object = object->NextObject)
			{
				if (abstract_cast<TechnoClass*>(object))
				{
					info.AnySoft = true;
				}
			}
		}
	}
	info.CanCreate = type->CanCreateHere(origin, owner);
	if (!type->PlaceAnywhere && !info.CanCreate && !info.AnyHard && !info.AnySoft)
	{
		std::fill(info.Hard.begin(), info.Hard.end(), true);
		info.AnyHard = true;
	}
	return info;
}

static bool FootprintContains(const std::vector<CellStruct>& cells, const CellStruct& cell)
{
	for (const CellStruct& c : cells)
	{
		if (c.X == cell.X && c.Y == cell.Y)
		{
			return true;
		}
	}
	return false;
}

bool SkillStatus::TryStartClearingFootprint(uint64_t skillId, const CellStruct& requestedCell)
{
	if (!this->pTechno || !this->pTechno->Owner)
	{
		return false;
	}
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	auto it = this->Productions.find(skillId);
		if (!data)
	{
		return false;
	}

if (it != this->Productions.end() && it->second.ClearingPlace)
	{
		return true;
	}
	const std::string buildingId = !data->ProductionBuildingType.empty()
		? data->ProductionBuildingType : data->SpawnType;
	if (buildingId.empty())
	{
		return false;
	}	BuildingTypeClass* type = BuildingTypeClass::Find(buildingId.c_str());
	if (!type)
	{
		return false;
	}

	const CellStruct cell = PlacementManager::GetBuildingAnchor(type, requestedCell);
		Debug::Log("[SkillClear] begin skill=%s cell=%d,%d type=%s owner=%p\\n", data->ID.c_str(), cell.X, cell.Y, type->ID, this->pTechno->Owner);
const std::vector<CellStruct> footprint = GetFootprintCells(type, cell);
	std::vector<FootClass*> blockers{};
	for (const CellStruct& c : footprint)
	{
		CellClass* pCell = MapClass::Instance->TryGetCellAt(c);
		if (!pCell)
		{
			Debug::Log("[SkillClear] missing cell %d,%d\\n", c.X, c.Y);
			return false;
		}
		Debug::Log("[SkillClear] cell=%d,%d land=%d terrain=%p first=%p\\n", c.X, c.Y, static_cast<int>(pCell->LandType), pCell->GetTerrain(false), pCell->FirstObject);

		if (pCell->LandType == LandType::Water || pCell->LandType == LandType::Rock
			|| pCell->LandType == LandType::Wall || pCell->GetTerrain(false))
		{
			return false;
		}
		for (ObjectClass* object = pCell->FirstObject; object; object = object->NextObject)
		{
			TechnoClass* techno = abstract_cast<TechnoClass*>(object);
			if (!techno || !techno->IsAlive || techno->InLimbo)
			{
				continue;
			}
						Debug::Log("[SkillClear] techno=%p type=%s owner=%p casterOwner=%p\\n", techno, techno->GetTechnoType() ? techno->GetTechnoType()->ID : "none", techno->Owner, this->pTechno->Owner);
if (techno->WhatAmI() == AbstractType::Building)
			{
				return false;
			}
			if (techno->Owner != this->pTechno->Owner
				&& !this->pTechno->Owner->IsAlliedWith(techno->Owner))
			{
				return false;
			}
			FootClass* foot = abstract_cast<FootClass*>(techno);
			if (foot
				&& std::find(blockers.begin(), blockers.end(), foot) == blockers.end()
				&& std::find(this->SpawnClearUnits.begin(), this->SpawnClearUnits.end(), foot) == this->SpawnClearUnits.end())
			{
				blockers.push_back(foot);
			}
		}
	}
		Debug::Log("[SkillClear] blockers=%d\\n", static_cast<int>(blockers.size()));
if (blockers.empty())
	{
		return false;
	}

	bool issued = false;
	const bool savedIssuing = this->IssuingClearOrder;
	this->IssuingClearOrder = true;
	for (FootClass* foot : blockers)
	{
		Debug::Log("[SkillClear] foot=%p caster=%d at %d,%d\\n", foot, foot == this->pTechno ? 1 : 0, CellClass::Coord2Cell(foot->GetCoords()).X, CellClass::Coord2Cell(foot->GetCoords()).Y);
		const CellStruct from = CellClass::Coord2Cell(foot->GetCoords());
		bool moved = false;
		for (size_t radius = 1; radius <= 12 && !moved; ++radius)
		{
			for (CellSpreadEnumerator e(radius); e; ++e)
			{
				CellStruct candidate = from;
				candidate.X = static_cast<short>(from.X + (*e).X);
				candidate.Y = static_cast<short>(from.Y + (*e).Y);
				if (FootprintContains(footprint, candidate))
				{
					continue;
				}
				CellClass* pCell = MapClass::Instance->TryGetCellAt(candidate);
				if (!pCell || pCell->FirstObject)
				{
					continue;
				}
				TechnoTypeClass* footType = foot->GetTechnoType();
				if (!footType || !pCell->IsClearToMove(footType->SpeedType, footType->MovementZone, false, false, -1))
				{
					continue;
				}
				foot->SetDestination(pCell, true);
				foot->QueueMission(Mission::Move, true);
				moved = true;
				break;
			}
		}
		if (moved)
		{
			this->SpawnClearUnits.push_back(foot);
			issued = true;
		}
	}
	this->IssuingClearOrder = savedIssuing;
		Debug::Log("[SkillClear] issued=%d blockers=%d\\n", issued ? 1 : 0, static_cast<int>(blockers.size()));
if (!issued)
	{
		return false;
	}

		if (it != this->Productions.end())
	{
		it->second.ClearingPlace = true;
		it->second.ClearTimer = 150;
		it->second.ClearCheckTimer = 15;
		it->second.PendingPlace = true;
		it->second.PendingPlaceCell = cell;
	}
Debug::Log("[SkillPlacement] [%s] clearing %d units in footprint at %d,%d\n",
		data->ID.c_str(), static_cast<int>(blockers.size()), cell.X, cell.Y);
	return true;
}
bool SkillStatus::PlaceProductionAt(uint64_t skillId, const CellStruct& cell)
{
	auto it = this->Productions.find(skillId);
	if (it == this->Productions.end()
		|| it->second.ReadyCount <= 0
		|| !this->pTechno || !this->pTechno->Owner)
	{
		return false;
	}

	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data || data->ProductionBuildingType.empty())
	{
		return false;
	}

	BuildingTypeClass* type = BuildingTypeClass::Find(data->ProductionBuildingType.c_str());
	if (!type)
	{
		return false;
	}

	const CellStruct placementCell = PlacementManager::GetBuildingAnchor(type, cell);

	// Use Kratos' own GiftBox building delivery path. TryPutTechno raises
	// Unsorted::ScenarioInit around Unlimbo and sets up the BuildingClass
	// construction mission exactly like a delivered building.
	CellClass* pCell = MapClass::Instance->TryGetCellAt(placementCell);
	if (!pCell)
	{
		CellStruct requested = placementCell;
		for (int radius = 0; radius <= 4 && !pCell; ++radius)
		{
			for (int dy = -radius; dy <= radius && !pCell; ++dy)
			{
				for (int dx = -radius; dx <= radius && !pCell; ++dx)
				{
					if (radius > 0 && std::abs(dx) != radius && std::abs(dy) != radius)
					{
						continue;
					}
					CellStruct candidate = placementCell + CellStruct{
						static_cast<short>(dx), static_cast<short>(dy) };
					pCell = MapClass::Instance->TryGetCellAt(candidate);
				}
			}
		}
	}
	if (!pCell)
	{
		this->PlayEVA("EVA_CannotDeployHere");
		Debug::Log("[SkillProduction] [%s] no cell at %d,%d\n",
			data->ID.c_str(), cell.X, cell.Y);
		return false;
	}

	Debug::Log("[SkillProduction] place type=%s click=%d,%d anchor=%d,%d pcell=%d,%d owner=%s\n",
		type->ID, cell.X, cell.Y, placementCell.X, placementCell.Y,
		pCell->MapCoords.X, pCell->MapCoords.Y,
		this->pTechno->Owner->get_ID());
	if (!IsProductionFootprintFree(type, cell, this->pTechno->Owner))
	{
						Debug::Log("[SkillClear] footprint blocked, try clearing skill=%llu cell=%d,%d\\n", static_cast<unsigned long long>(skillId), cell.X, cell.Y);
if (this->TryStartClearingFootprint(skillId, cell))
		{
			return false;
		}
		this->PlayEVA("EVA_CannotDeployHere");
		Debug::Log("[SkillPlacement] cannot deploy [%s] at click=%d,%d anchor=%d,%d owner=%s canCreate=%d\n",
			data->ID.c_str(), cell.X, cell.Y, placementCell.X, placementCell.Y,
			this->pTechno->Owner->get_ID(),
			type->CanCreateHere(placementCell, this->pTechno->Owner) ? 1 : 0);
		return false;
	}
	CellStruct previewAnchor = placementCell;
	Debug::Log("[PlacementTrace] call-anchor click=%d,%d anchor=%d,%d pcell=%d,%d\n",
		cell.X, cell.Y, previewAnchor.X, previewAnchor.Y,
		pCell->MapCoords.X, pCell->MapCoords.Y);
	TechnoClass* created = CreateAndPutTechno(
		type, this->pTechno->Owner, pCell->GetCoordsWithBridge(), pCell,
		false, true, nullptr, nullptr, &previewAnchor);
	Debug::Log("[PlacementTrace] create-return created=%p building=%p\n",
		created, abstract_cast<BuildingClass*>(created));
	BuildingClass* building = abstract_cast<BuildingClass*>(created);
	if (building)
	{
		Debug::Log("[PlacementTrace] skill-created type=%s requested=%d,%d map=%d,%d coords=%d,%d\n",
			building->Type->ID, cell.X, cell.Y,
			building->GetMapCoords().X, building->GetMapCoords().Y,
			building->Location.X, building->Location.Y);
	}
	if (!building)
	{
		this->PlayEVA("EVA_CannotDeployHere");
		Debug::Log("[SkillProduction] [%s] TryPutTechno failed at %d,%d\n",
			data->ID.c_str(), pCell->MapCoords.X, pCell->MapCoords.Y);
		return false;
	}

	{
		auto timer = reinterpret_cast<TransitionTimer*>(
			reinterpret_cast<BYTE*>(building) + 0x350);
		Debug::Log("[SkillProduction] placed type=%s ready=%d bstate=%d mission=%d timer=%d%d hasBuildUp=%d\n",
			building->Type->ID, building->IsReadyToCommence ? 1 : 0,
			static_cast<int>(building->BState),
			static_cast<int>(building->CurrentMission),
			timer->State1 ? 1 : 0, timer->State2 ? 1 : 0,
			building->HasBuildUp ? 1 : 0);
	}

	{
		auto timer = reinterpret_cast<TransitionTimer*>(
			reinterpret_cast<BYTE*>(building) + 0x350);
		Debug::Log("[SkillProduction] forced type=%s ready=%d bstate=%d qbstate=%d mission=%d timer=%d%d\n",
			building->Type->ID, building->IsReadyToCommence ? 1 : 0,
			static_cast<int>(building->BState), static_cast<int>(building->QueueBState),
			static_cast<int>(building->CurrentMission),
			timer->State1 ? 1 : 0, timer->State2 ? 1 : 0);
	}
	it->second.PlacedBuilding = building;
	ProductionBuildings.insert(building);
	if (!data->ProductionAttachEffects.empty())
	{
		if (AttachEffect* ae = GetAEManager<TechnoExt>(building))
		{
			ae->Attach(data->ProductionAttachEffects, {}, false,
				this->pTechno, this->pTechno->Owner);
		}
	}
	if (it->second.ReadyCount > 0)
	{
		--it->second.ReadyCount;
	}
	if (data->MaxCharges > 0)
	{
		SkillRuntime* runtime = this->GetRuntime(skillId);
		if (runtime && runtime->ChargeCount > 0)
		{
			--runtime->ChargeCount;
		}
	}
	if (it->second.ReadyCount > 0)
	{
		it->second.State = SkillProductionState::Ready;
	}
	else
	{
		it->second.ReadyNextSkill = 0;
		it->second.State = SkillProductionState::Idle;
	}
	it->second.Progress = 0;
	it->second.Paid = 0;
	it->second.Balance = it->second.TotalCost;
	this->LogProductionState("placed", skillId);
	this->ReportUiChange(skillId, SkillUiChangeKind::ProductionPlace,
		1, 0, "place");
	Debug::Log("[SkillProduction] [%s] gift-placed at %d,%d\n",
		data->ID.c_str(), pCell->MapCoords.X, pCell->MapCoords.Y);
	return true;
}
void SkillStatus::UpdateSpawnClear()
{
	if (!this->PendingSpawnClear)
	{
		return;
	}
	SkillTypeData* data = SkillTypeRegistry::Get(this->SpawnClearSkill);
	if (!data || !this->pTechno)
	{
			this->SpawnClearUnits.clear();
this->PendingSpawnClear = false;
		return;
	}
	if (--this->SpawnClearTimer <= 0)
	{
			this->SpawnClearUnits.clear();
this->PendingSpawnClear = false;
		this->PlayEVA("EVA_CannotDeployHere");
		Debug::Log("[SkillClear] spawn clear timeout skill=%llu cell=%d,%d\n",
			static_cast<unsigned long long>(this->SpawnClearSkill), this->SpawnClearCell.X, this->SpawnClearCell.Y);
		return;
	}
	if (--this->SpawnClearCheck > 0)
	{
		return;
	}
	this->SpawnClearCheck = 15;
		Debug::Log("[SkillClear] rescan cell=%d,%d\n", this->SpawnClearCell.X, this->SpawnClearCell.Y);
	this->TryStartClearingFootprint(this->SpawnClearSkill, this->SpawnClearCell);
if (!this->CanSpawnAt(data, this->SpawnClearCell))
	{
			return;
	}

	const uint64_t skillId = this->SpawnClearSkill;
	const uint8_t targetKind = this->SpawnClearKind;
	const CellStruct cell = this->SpawnClearCell;
	const TargetClass target = this->SpawnClearTarget;
	const bool autoCast = this->SpawnClearAuto;
		this->SpawnClearUnits.clear();
this->PendingSpawnClear = false;
	Debug::Log("[SkillClear] spawn clear done, recast skill=%llu cell=%d,%d\n",
		static_cast<unsigned long long>(skillId), cell.X, cell.Y);
	this->ExecuteCast(skillId, targetKind, cell, target, autoCast);
}
void SkillStatus::UpdateProductions()
{
	if (!this->pTechno)
	{
		return;
	}

	for (auto& [skillId, prod] : this->Productions)
	{
		SkillTypeData* data = SkillTypeRegistry::Get(skillId);
		if (!data)
		{
			continue;
		}

		if (prod.PendingPlace)
		{
			if (prod.ClearingPlace)
			{
				if (--prod.ClearTimer <= 0)
				{
					prod.ClearingPlace = false;
					prod.PendingPlace = false;
					this->PlayEVA("EVA_CannotDeployHere");
					Debug::Log("[SkillPlacement] [%s] clearing timeout at %d,%d\n",
						data->ID.c_str(), prod.PendingPlaceCell.X, prod.PendingPlaceCell.Y);
					continue;
				}
				if (--prod.ClearCheckTimer <= 0)
				{
					prod.ClearCheckTimer = 15;
					BuildingTypeClass* buildingType = BuildingTypeClass::Find(data->ProductionBuildingType.c_str());
					if (buildingType && buildingType->CanCreateHere(prod.PendingPlaceCell, this->pTechno->Owner))
					{
						prod.ClearingPlace = false;
						prod.PendingPlace = false;
						this->PlaceProductionAt(skillId, prod.PendingPlaceCell);
					}
				}
				continue;
			}
			if (this->IsInRange(prod.PendingPlaceCell, data->Range, data->MinRange))
			{
				prod.PendingPlace = false;
				this->PlaceProductionAt(skillId, prod.PendingPlaceCell);
			}
			continue;
		}


		if (prod.PlacedBuilding && !prod.PlacedBuilding->IsReadyToCommence)
		{
			static std::unordered_map<BuildingClass*, int> seen{};
			int& count = seen[prod.PlacedBuilding];
			if (count < 5)
			{
				auto timer = reinterpret_cast<TransitionTimer*>(
					reinterpret_cast<BYTE*>(prod.PlacedBuilding) + 0x350);
				Debug::Log("[SkillProduction] tick%d type=%s ready=%d bstate=%d qbstate=%d mission=%d timer=%d%d\n",
					count, prod.PlacedBuilding->Type->ID,
					prod.PlacedBuilding->IsReadyToCommence ? 1 : 0,
					static_cast<int>(prod.PlacedBuilding->BState),
					static_cast<int>(prod.PlacedBuilding->QueueBState),
					static_cast<int>(prod.PlacedBuilding->CurrentMission),
					timer->State1 ? 1 : 0, timer->State2 ? 1 : 0);
				++count;
			}
		}
		if (prod.PlacedBuilding)
		{
			if (!prod.PlacedBuilding->IsAlive || prod.PlacedBuilding->InLimbo
				|| prod.PlacedBuilding->IsReadyToCommence)
			{
				if (prod.PlacedBuilding->IsAlive)
				{
					prod.PlacedBuilding->EnableStuff();
				}
				ProductionBuildings.erase(prod.PlacedBuilding);
				prod.PlacedBuilding = nullptr;
			}
		}
		if (prod.State == SkillProductionState::OnHoldNoFunds
			&& prod.Payment == SkillProductionPayment::PerStep
			&& prod.TotalSteps > 0)
		{
			const int base = prod.TotalCost / prod.TotalSteps;
			const int rem = prod.TotalCost % prod.TotalSteps;
			const int step = base + (prod.Progress < rem ? 1 : 0);
			if (step <= 0 || (this->pTechno->Owner && this->pTechno->Owner->CanTransactMoney(-step)))
			{
				prod.State = SkillProductionState::Producing;
				prod.ProducingActive = true;
			}
			continue;
		}

		if (!prod.ProducingActive)
		{
			continue;
		}

		if (prod.Payment == SkillProductionPayment::PerStep && prod.TotalSteps > 0)
		{
			const int base = prod.TotalCost / prod.TotalSteps;
			const int rem = prod.TotalCost % prod.TotalSteps;
			const int step = base + (prod.Progress < rem ? 1 : 0);
			if (step > 0)
			{
				if (!this->pTechno->Owner
					|| !this->pTechno->Owner->CanTransactMoney(-step))
				{
					prod.State = SkillProductionState::OnHoldNoFunds;
					continue;
				}
				this->pTechno->Owner->TransactMoney(-step);
				prod.Paid += step;
				prod.Balance -= step;
			}
		}

		++prod.Progress;
		if (prod.Progress < prod.TotalSteps)
		{
			continue;
		}

		if (!data->NextSkill.empty())
		{
			const uint64_t nextId = SkillTypeRegistry::GetId(data->NextSkill);
			SkillTypeData* next = SkillTypeRegistry::Get(nextId);
			if (next && data->NextMode == SkillNextMode::Ready)
			{
				this->EnsureRuntime(next);
				prod.ProducingActive = false;
				prod.State = SkillProductionState::Ready;
				prod.ReadyNextSkill = nextId;
				const int oldReady = prod.ReadyCount;
				++prod.ReadyCount;
				this->ReportUiChange(skillId, SkillUiChangeKind::ProductionReady,
					oldReady, prod.ReadyCount, "ready");
				this->LogProductionState("ready", skillId);
				this->PlayEVA("EVA_ConstructionComplete");
				Debug::Log("[SkillProduction] [%s] ready next [%s] count=%d\n",
					data->ID.c_str(), next->ID.c_str(), prod.ReadyCount);
								this->StartNextInQueue(data->QueueName);
				continue;
			}

			prod.ProducingActive = false;
			prod.State = SkillProductionState::Idle;
			this->PlayEVA("EVA_ConstructionComplete");
			this->QueueNext(data, 0,
				CellClass::Coord2Cell(this->pTechno->GetCoords()),
				TargetClass(this->pTechno));
			Debug::Log("[SkillProduction] [%s] completed -> next\n", data->ID.c_str());
						this->StartNextInQueue(data->QueueName);
			continue;
		}
		if (prod.Mode == SkillProductionMode::Building)
		{
			prod.ProducingActive = false;
			prod.State = SkillProductionState::Ready;
			this->PlayEVA("EVA_ConstructionComplete");
			Debug::Log("[SkillProduction] [%s] ready to place\n", data->ID.c_str());
					this->StartNextInQueue(data->QueueName);
		}
		else
		{
			prod.ProducingActive = false;
			prod.State = SkillProductionState::Idle;
			this->PlayEVA("EVA_ConstructionComplete");
			this->StartCast(data, 0, this->Pending.Cell,
				TargetClass(this->pTechno), false);
			Debug::Log("[SkillProduction] [%s] completed\n", data->ID.c_str());
			this->StartNextInQueue(data->QueueName);
		}
	}
}
bool SkillStatus::HasSkill(uint64_t skillId) const
{
	return this->Runtimes.find(skillId) != this->Runtimes.end();
}

bool SkillStatus::HasAnySkill() const
{
	return !this->Runtimes.empty();
}

void SkillStatus::ReportUiChange(uint64_t skillId, SkillUiChangeKind kind,
	int oldValue, int newValue, const char* source, bool structural)
{
	if (structural)
	{
		SkillUIManager::Instance.RefreshGlobalCandidatesForUnit(this->pTechno);
	}
	SkillUIManager::EnqueueReport(this->pTechno, skillId,
		static_cast<uint8_t>(kind), oldValue, newValue, structural, source);
}

void SkillStatus::RefreshCostAffordability(bool checkMoney, bool checkCounter,
	bool checkHealth, bool checkAmmo, const std::string& mark,
	int availableMoney, const char* source)
{
	if (!this->pTechno)
	{
		return;
	}
	if (availableMoney < 0 && this->pTechno->Owner)
	{
		availableMoney = this->pTechno->Owner->Available_Money();
	}
	for (auto& [skillId, runtime] : this->Runtimes)
	{
		SkillTypeData* data = runtime.Data
			? runtime.Data : SkillTypeRegistry::Get(skillId);
		if (!data)
		{
			continue;
		}
		bool relevant = false;
		if (checkMoney && data->CostMoney > 0)
		{
			relevant = true;
		}
		if (checkHealth && data->CostHealth > 0)
		{
			relevant = true;
		}
		if (checkAmmo && data->CostAmmo > 0)
		{
			relevant = true;
		}
		if (checkCounter)
		{
			bool usesMark = data->CostCounter == mark;
			for (const std::string& candidate : data->CostCounterMarks)
			{
				usesMark = usesMark || candidate == mark;
			}
			relevant = relevant || usesMark;
		}
		if (!relevant)
		{
			continue;
		}
		const int affordable = this->CanPay(data, true, availableMoney) ? 1 : 0;
		if (runtime.LastCostAffordable < 0)
		{
			runtime.LastCostAffordable = affordable;
			continue;
		}
		if (runtime.LastCostAffordable != affordable)
		{
			this->ReportUiChange(skillId, SkillUiChangeKind::CostChange,
				runtime.LastCostAffordable, affordable, source);
			runtime.LastCostAffordable = affordable;
		}
	}
}

void SkillStatus::CheckCostReports(int availableMoney)
{
	this->RefreshCostAffordability(true, false, true, true, std::string(),
		availableMoney, "cost");
}

void SkillStatus::OnCounterChanged(TechnoClass* unit, const std::string& mark,
	double oldValue, double newValue)
{
	Debug::Log("[CounterHandler] unit=%p mark=%s old=%.2f new=%.2f\n",
		unit, mark.c_str(), oldValue, newValue);
	if (!unit || mark.empty())
	{
		return;
	}
	TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
	SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
	if (status)
	{
		status->RefreshCostAffordability(true, true, false, false, mark, -1, "counter");
	}
}

void SkillStatus::OnHealthChanged(TechnoClass* unit, int oldValue, int newValue)
{
	if (!unit || oldValue == newValue)
	{
		return;
	}
	TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
	SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
	if (status)
	{
		status->RefreshCostAffordability(true, false, true, false, std::string(), -1, "health");
	}
}

void SkillStatus::OnAmmoChanged(TechnoClass* unit, int oldValue, int newValue)
{
	if (!unit || oldValue == newValue)
	{
		return;
	}
	TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
	SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
	if (status)
	{
		status->RefreshCostAffordability(true, false, false, true, std::string(), -1, "ammo");
	}
}

void SkillStatus::OnMoneyChanged(HouseClass* house, int oldValue, int newValue)
{
	if (!house || oldValue == newValue)
	{
		return;
	}
	for (TechnoClass* unit : SkillUiReport::MoneyWatchers)
	{
		if (!unit || unit->Owner != house)
		{
			continue;
		}
		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (status)
		{
			status->CheckCostReports(newValue);
		}
	}
}

void SkillStatus::UpdateCostWatchers()
{
	bool needsMoney = false;
	for (const auto& [skillId, runtime] : this->Runtimes)
	{
		const SkillTypeData* data = runtime.Data
			? runtime.Data : SkillTypeRegistry::Get(skillId);
		if (data && data->CostMoney > 0)
		{
			needsMoney = true;
			break;
		}
	}
	if (needsMoney)
	{
		SkillUiReport::MoneyWatchers.insert(this->pTechno);
	}
	else
	{
		SkillUiReport::MoneyWatchers.erase(this->pTechno);
	}
}

bool SkillStatus::GrantSkill(const std::string& skill)
{
	SkillTypeData* data = SkillTypeRegistry::GetOrRegister(skill);
	if (!data)
	{
		return false;
	}
	if (this->Runtimes.find(data->Id) == this->Runtimes.end())
	{
		SkillRuntime runtime = this->MakeRuntime(
			data, static_cast<int>(this->Runtimes.size()));
		this->Runtimes[data->Id] = runtime;
		if (runtime.AutoCastEnabled)
		{
			++this->AutoCastEnabledCount;
		}
		this->ReportUiChange(data->Id, SkillUiChangeKind::SkillGrant,
			0, 1, "grant-skill", true);
	}
	this->UpdateCostWatchers();
	return true;
}

bool SkillStatus::GrantCommandSet(const std::string& commandSet)
{
	if (commandSet.empty())
	{
		return false;
	}
	CommandSetRegistry::GetOrRegister(commandSet);
	if (std::find(this->GrantedCommandSets.begin(), this->GrantedCommandSets.end(), commandSet)
		== this->GrantedCommandSets.end())
	{
		this->GrantedCommandSets.push_back(commandSet);
		this->ReportUiChange(0, SkillUiChangeKind::RequirementChange,
			0, 1, "grant-command-set", true);
	}
	return true;
}

bool SkillStatus::RevokeCommandSet(const std::string& commandSet)
{
	const auto it = std::find(this->GrantedCommandSets.begin(), this->GrantedCommandSets.end(), commandSet);
	if (it == this->GrantedCommandSets.end())
	{
		return false;
	}
	this->GrantedCommandSets.erase(it);
	this->ReportUiChange(0, SkillUiChangeKind::RequirementChange,
		1, 0, "revoke-command-set", true);
	return true;
}

bool SkillStatus::RevokeSkill(uint64_t skillId)
{
	auto runtimeIt = this->Runtimes.find(skillId);
	const bool existed = runtimeIt != this->Runtimes.end();
	if (existed && runtimeIt->second.AutoCastEnabled
		&& this->AutoCastEnabledCount > 0)
	{
		--this->AutoCastEnabledCount;
	}
	if (existed)
	{
		this->Runtimes.erase(runtimeIt);
	}
	this->Productions.erase(skillId);
	for (auto it = this->ProductionQueues.begin(); it != this->ProductionQueues.end();)
	{
		auto& queue = it->second;
		queue.erase(std::remove(queue.begin(), queue.end(), skillId), queue.end());
		it = queue.empty() ? this->ProductionQueues.erase(it) : std::next(it);
	}
	if (this->Pending.Active && this->Pending.SkillId == skillId)
	{
		this->CancelPendingCast();
	}
	if (existed)
	{
		this->ReportUiChange(skillId, SkillUiChangeKind::SkillRevoke,
			1, 0, "revoke-skill", true);
	}
	this->UpdateCostWatchers();
	return existed;
}

bool SkillStatus::RestoreSkill(uint64_t skillId, const SkillRuntime& runtime)
{
	auto old = this->Runtimes.find(skillId);
	if (old != this->Runtimes.end() && old->second.AutoCastEnabled
		&& this->AutoCastEnabledCount > 0)
	{
		--this->AutoCastEnabledCount;
	}
	this->Runtimes[skillId] = runtime;
	if (runtime.AutoCastEnabled)
	{
		++this->AutoCastEnabledCount;
	}
	this->ReportUiChange(skillId, SkillUiChangeKind::SkillGrant,
		0, 1, "restore-skill", true);
	this->UpdateCostWatchers();
	return true;
}

void SkillStatus::SetSkillCooldown(uint64_t skillId, int cooldown)
{
	SkillRuntime* runtime = this->GetRuntime(skillId);
	if (runtime)
	{
		const int oldValue = runtime->Cooldown;
		const int newValue = std::max(0, cooldown);
		runtime->Cooldown = newValue;
		runtime->CooldownScheduled = false;
		runtime->CooldownExpire = newValue > 0
			? static_cast<int>(SkillPerf::Frames) + newValue : 0;
		if (oldValue != newValue)
		{
			const SkillUiChangeKind kind = newValue <= 0
				? SkillUiChangeKind::CooldownExpire
				: (oldValue <= 0 ? SkillUiChangeKind::CooldownStart
					: SkillUiChangeKind::CooldownChange);
			this->ReportUiChange(skillId, kind, oldValue, newValue, "set-cooldown");
		}
	}
}

void SkillStatus::SetSkillCharges(uint64_t skillId, int charges)
{
	SkillRuntime* runtime = this->GetRuntime(skillId);
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (runtime && data)
	{
		const int maxCharges = std::max(0, data->MaxCharges);
		const int oldValue = runtime->ChargeCount;
		const int newValue = std::clamp(charges, 0, maxCharges);
		runtime->ChargeCount = newValue;
		if (newValue < maxCharges)
		{
			if (runtime->RechargeTimer <= 0)
			{
				runtime->RechargeTimer = data->ChargeTime;
				runtime->ChargeScheduled = false;
			}
			runtime->ChargeExpire = runtime->RechargeTimer > 0
				? static_cast<int>(SkillPerf::Frames) + runtime->RechargeTimer : 0;
			runtime->ChargeScheduled = false;
		}
		else
		{
			runtime->ChargeExpire = 0;
		}
		if (oldValue != newValue)
		{
			this->ReportUiChange(skillId,
				newValue > oldValue ? SkillUiChangeKind::ChargeGain
					: SkillUiChangeKind::ChargeSpend,
				oldValue, newValue, "set-charges");
		}
	}
}

std::vector<std::string> SkillStatus::GetGrantedCommandSets() const
{
	return this->GrantedCommandSets;
}

SkillRuntime* SkillStatus::GetRuntime(uint64_t skillId)
{
	auto it = this->Runtimes.find(skillId);
	return it == this->Runtimes.end() ? nullptr : &it->second;
}

AttachEffect* SkillStatus::GetAE()
{
	return GetAEManager<TechnoExt>(this->pTechno);
}

bool SkillStatus::CheckRequirements(const std::vector<std::string>& requireAE, const std::vector<std::string>& requireMark, SkillRequireMode mode)
{
	if (requireAE.empty() && requireMark.empty())
	{
		return true;
	}

	AttachEffect* ae = this->GetAE();
	if (!ae)
	{
		return false;
	}

	if (mode == SkillRequireMode::Any)
	{
		std::vector<std::string> names{};
		std::vector<std::string> marks{};
		ae->GetAENames(names);
		ae->GetMarks(marks);
		return HasAny(requireAE, names) || HasAny(requireMark, marks);
	}

	if (!requireAE.empty())
	{
		std::vector<std::string> names{};
		ae->GetAENames(names);
		if (!AllPresent(requireAE, names))
		{
			return false;
		}
	}

	if (!requireMark.empty())
	{
		std::vector<std::string> marks{};
		ae->GetMarks(marks);
		if (!AllPresent(requireMark, marks))
		{
			return false;
		}
	}

	return true;
}

bool SkillStatus::CheckPreconditions(const SkillTypeData* data)
{
	if (!data)
	{
		return false;
	}

	return this->CheckRequirements(data->RequireAE, data->RequireMark, data->RequireMode);
}

bool SkillStatus::CanPay(const SkillTypeData* data, bool includeMoney, int availableMoney)
{
	if (!data || !this->pTechno)
	{
		return false;
	}

	if (includeMoney && data->CostMoney > 0)
	{
		if (availableMoney >= 0)
		{
			if (availableMoney < data->CostMoney)
			{
				return false;
			}
		}
		else
		{
			HouseClass* owner = this->pTechno->Owner;
			if (!owner || !owner->CanTransactMoney(-data->CostMoney))
			{
				return false;
			}
		}
	}

	if (data->CostHealth > 0 && this->pTechno->Health <= data->CostHealth)
	{
		return false;
	}

	if (data->CostAmmo > 0)
	{
		TechnoTypeClass* type = this->pTechno->GetTechnoType();
		if (!type || type->Ammo <= 0)
		{
			return false;
		}

		if (this->pTechno->Ammo < data->CostAmmo)
		{
			return false;
		}
	}

	std::vector<std::string> counterMarks = data->CostCounterMarks;
	if (counterMarks.empty() && !data->CostCounter.empty())
	{
		counterMarks.push_back(data->CostCounter);
	}

	if (!counterMarks.empty())
	{
		AttachEffect* ae = this->GetAE();
		if (!ae)
		{
			return false;
		}

		bool any = false;
		bool all = true;
		for (size_t i = 0; i < counterMarks.size(); ++i)
		{
			const std::string& mark = counterMarks[i];
			const int need = i < data->CostCounterAmounts.size()
				? data->CostCounterAmounts[i]
				: data->CostCounterAmounts.front();
			auto it = ae->Counters.find(mark);
			const double actual = it != ae->Counters.end() && it->second
				? it->second->CountNum : -1.0;
			const bool ok = Quantize(actual) >= static_cast<int64_t>(need) * FixedScale;
			Debug::Log("[SkillCost] skill=%s mark=%s need=%d actual=%.2f ok=%d gate=%d\n",
				data->ID.c_str(), mark.c_str(), need, actual, ok ? 1 : 0,
				data->CostCounterOr ? 1 : 0);
			any = any || ok;
			all = all && ok;
		}

		if (data->CostCounterOr ? !any : !all)
		{
			return false;
		}
	}

	return true;
}

bool SkillStatus::Pay(const SkillTypeData* data, bool includeMoney)
{
	if (!data || !this->pTechno)
	{
		return false;
	}

	SkillRuntime* runtime = this->GetRuntime(data->Id);
	if (!runtime)
	{
		return false;
	}

	if (!this->CanPay(data, includeMoney))
	{
		return false;
	}

	if (data->MaxCharges > 0 && runtime->ChargeCount <= 0)
	{
		return false;
	}

	if (includeMoney && data->CostMoney != 0)
	{
		HouseClass* owner = this->pTechno->Owner;
		if (!owner)
		{
			return false;
		}
		if (data->CostMoney > 0 && !owner->CanTransactMoney(-data->CostMoney))
		{
			return false;
		}
		owner->TransactMoney(-data->CostMoney);
		if (data->CostMoney < 0)
		{
			this->ReportUiChange(data->Id, SkillUiChangeKind::CostGrant,
				0, -data->CostMoney, "cost-grant-money");
		}
	}

	if (data->CostHealth != 0)
	{
		int newHealth = this->pTechno->Health - data->CostHealth;
		TechnoTypeClass* type = this->pTechno->GetTechnoType();
		if (data->CostHealth < 0 && type && newHealth > type->Strength)
		{
			newHealth = type->Strength;
		}
		if (newHealth < 0)
		{
			newHealth = 0;
		}
		this->pTechno->Health = newHealth;
		if (data->CostHealth < 0)
		{
			this->ReportUiChange(data->Id, SkillUiChangeKind::CostGrant,
				0, -data->CostHealth, "cost-grant-health");
		}
	}

	if (data->CostAmmo > 0)
	{
		for (int i = 0; i < data->CostAmmo; ++i)
		{
			this->pTechno->DecreaseAmmo();
		}
		this->pTechno->StartReloading();
	}

	std::vector<std::string> counterMarks = data->CostCounterMarks;
	if (counterMarks.empty() && !data->CostCounter.empty())
	{
		counterMarks.push_back(data->CostCounter);
	}

	if (!counterMarks.empty())
	{
		AttachEffect* ae = this->GetAE();
		if (!ae)
		{
			return false;
		}

		bool paid = false;
		for (size_t i = 0; i < counterMarks.size(); ++i)
		{
			const std::string& mark = counterMarks[i];
			const int need = i < data->CostCounterAmounts.size()
				? data->CostCounterAmounts[i]
				: data->CostCounterAmounts.front();
			auto it = ae->Counters.find(mark);
			if (it == ae->Counters.end() || !it->second
				|| Quantize(it->second->CountNum)
					< static_cast<int64_t>(need) * FixedScale)
			{
				if (data->CostCounterOr)
				{
					continue;
				}
				return false;
			}

			it->second->ModifyCount(CounterAction::SUB, need);
			paid = true;
			if (data->CostCounterOr)
			{
				break;
			}
		}

		if (!paid)
		{
			return false;
		}
	}

	if (data->MaxCharges > 0 && data->Type != SkillType::Production)
	{
		if (runtime->ChargeCount <= 0)
		{
			return false;
		}
		const int oldCharges = runtime->ChargeCount;
		--runtime->ChargeCount;
		if (runtime->ChargeCount < data->MaxCharges && runtime->RechargeTimer <= 0)
		{
			runtime->RechargeTimer = data->ChargeTime;
			runtime->ChargeScheduled = false;
		}
		if (runtime->ChargeCount < data->MaxCharges)
		{
			runtime->ChargeExpire = runtime->RechargeTimer > 0
				? static_cast<int>(SkillPerf::Frames) + runtime->RechargeTimer : 0;
			runtime->ChargeScheduled = false;
		}
		this->ReportUiChange(data->Id, SkillUiChangeKind::ChargeSpend,
			oldCharges, runtime->ChargeCount, "pay-charge");
	}

	runtime->Cooldown = std::max(0, data->Cooldown);
	runtime->CooldownScheduled = false;
	runtime->CooldownExpire = runtime->Cooldown > 0
		? static_cast<int>(SkillPerf::Frames) + runtime->Cooldown : 0;
	if (runtime->Cooldown > 0)
	{
		this->ReportUiChange(data->Id, SkillUiChangeKind::CooldownStart,
			0, runtime->Cooldown, "pay-cooldown");
	}
	if (data->CostHealth != 0 || data->CostAmmo > 0
		|| data->CostMoney != 0 || !counterMarks.empty())
	{
		this->ReportUiChange(data->Id, SkillUiChangeKind::CostChange,
			0, 0, "pay-cost");
	}
	return true;
}

SkillAvailability SkillStatus::EvaluateAvailabilityRaw(const SkillTypeData* data)
{
	if (!data || !this->pTechno || !this->pTechno->Owner)
	{
		return data ? data->DefaultAvailability : SkillAvailability::Available;
	}

	HouseClass* house = this->pTechno->Owner;
	std::vector<std::string> names{};
	std::vector<std::string> marks{};
	AttachEffect* ae = this->GetAE();
	if (ae)
	{
		ae->GetAENames(names);
		ae->GetMarks(marks);
	}

	const int rank = static_cast<int>(this->pTechno->Veterancy.GetRemainingLevel());
	std::vector<std::string> techs{};
	if (HouseTech* tech = HouseTech::Get(house))
	{
		techs = tech->Techs;
	}

	auto countOwned = [&](TechnoTypeClass* type) -> int
	{
		if (!type)
		{
			return 0;
		}
		switch (type->WhatAmI())
		{
		case AbstractType::BuildingType:
			return house->CountOwnedAndPresent(static_cast<BuildingTypeClass*>(type));
		case AbstractType::UnitType:
			return house->CountOwnedAndPresent(static_cast<UnitTypeClass*>(type));
		case AbstractType::InfantryType:
			return house->CountOwnedAndPresent(static_cast<InfantryTypeClass*>(type));
		case AbstractType::AircraftType:
			return house->CountOwnedAndPresent(static_cast<AircraftTypeClass*>(type));
		default:
			return 0;
		}
	};
	auto prereq = [&](const std::vector<std::string>& ids, bool wantPresent) -> bool
	{
		for (const auto& id : ids)
		{
			TechnoTypeClass* type = TechnoTypeClass::Find(id.c_str());
			int count = 0;
			if (type)
			{
				switch (type->WhatAmI())
				{
				case AbstractType::BuildingType:
					count = house->CountOwnedNow(static_cast<BuildingTypeClass*>(type));
					break;
				case AbstractType::UnitType:
					count = house->CountOwnedNow(static_cast<UnitTypeClass*>(type));
					break;
				case AbstractType::InfantryType:
					count = house->CountOwnedNow(static_cast<InfantryTypeClass*>(type));
					break;
				case AbstractType::AircraftType:
					count = house->CountOwnedNow(static_cast<AircraftTypeClass*>(type));
					break;
				default:
					break;
				}
			}
			const bool owned = count > 0;
			if (wantPresent != owned)
			{
				return false;
			}
		}
		return true;
	};

	auto matches = [&](const SkillAvailabilityConditions& cond) -> bool
	{
		const bool any = !cond.WithTechs.empty() || !cond.WithoutTechs.empty()
			|| !cond.WithPrerequisites.empty() || !cond.WithoutPrerequisites.empty()
			|| !cond.WithAttachEffects.empty() || !cond.WithoutAttachEffects.empty()
			|| !cond.WithMarks.empty() || !cond.WithoutMarks.empty()
			|| cond.BelowVeteran || cond.BelowElite
			|| !cond.WithOwnedTypeCounts.empty() || !cond.WithoutOwnedTypeCounts.empty();
		if (!any)
		{
			return false;
		}
		bool result = false;
		if (!cond.WithTechs.empty()) result = result || AllPresent(cond.WithTechs, techs);
		if (!cond.WithoutTechs.empty()) result = result || NonePresent(cond.WithoutTechs, techs);
		if (!cond.WithPrerequisites.empty()) result = result || prereq(cond.WithPrerequisites, true);
		if (!cond.WithoutPrerequisites.empty()) result = result || prereq(cond.WithoutPrerequisites, false);
				if (!cond.WithOwnedTypeCounts.empty())
		{
			bool all = true;
			for (const SkillOwnedTypeCount& req : cond.WithOwnedTypeCounts)
			{
				all = all && countOwned(req.Resolved) >= req.Minimum;
			}
			result = result || all;
		}
		if (!cond.WithoutOwnedTypeCounts.empty())
		{
			bool all = true;
			for (const SkillOwnedTypeCount& req : cond.WithoutOwnedTypeCounts)
			{
				all = all && countOwned(req.Resolved) < req.Minimum;
			}
			result = result || all;
		}
		if (!cond.WithAttachEffects.empty()) result = result || AllPresent(cond.WithAttachEffects, names);
		if (!cond.WithoutAttachEffects.empty()) result = result || NonePresent(cond.WithoutAttachEffects, names);
		if (!cond.WithMarks.empty()) result = result || AllPresent(cond.WithMarks, marks);
		if (!cond.WithoutMarks.empty()) result = result || NonePresent(cond.WithoutMarks, marks);
		if (cond.BelowVeteran && rank >= 0 && rank > static_cast<int>(Rank::Veteran)) result = true;
		if (cond.BelowElite && rank >= 0 && rank > static_cast<int>(Rank::Elite)) result = true;
		return result;
	};

	const bool hideMatch = matches(data->HideConditions);
	const bool disableMatch = matches(data->DisableConditions);
	if (hideMatch)
	{
		return SkillAvailability::Hide;
	}
	if (disableMatch)
	{
		return SkillAvailability::Disable;
	}
	return data->DefaultAvailability;
}

SkillAvailability SkillStatus::EvaluateAvailability(const SkillTypeData* data)
{
	const SkillAvailability result = this->EvaluateAvailabilityRaw(data);
	if (data)
	{
		SkillRuntime* runtime = this->GetRuntime(data->Id);
		if (runtime)
		{
			const int oldValue = runtime->LastAvailability;
			const int newValue = static_cast<int>(result);
			if (oldValue != newValue)
			{
				runtime->LastAvailability = newValue;
				if (oldValue >= 0)
				{
					const bool structural = oldValue == static_cast<int>(SkillAvailability::Hide)
						|| newValue == static_cast<int>(SkillAvailability::Hide);
					this->ReportUiChange(data->Id, SkillUiChangeKind::RequirementChange,
						oldValue, newValue, "availability", structural);
				}
			}
		}
	}
	return result;
}

bool SkillStatus::CanCast(uint64_t skillId)
{
	if (!this->pTechno || !this->pTechno->IsAlive || this->pTechno->InLimbo)
	{
		return false;
	}

	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data)
	{
		return false;
	}

	if (data->Type == SkillType::Production && this->GetProductionReadyCount(skillId) > 0)
	{
		return true;
	}
	if (this->EvaluateAvailability(data) != SkillAvailability::Available)
	{
		return false;
	}

	if (data->Type == SkillType::Production)
	{
		return this->CheckPreconditions(data) && this->CanPay(data);
	}

	auto it = this->Runtimes.find(skillId);
	if (it == this->Runtimes.end())
	{
		return false;
	}

	const SkillRuntime& runtime = it->second;
	const int now = static_cast<int>(SkillPerf::Frames);
	const bool cooldownActive = runtime.CooldownExpire > 0
		? runtime.CooldownExpire > now
		: runtime.Cooldown > 0;
	if (cooldownActive)
	{
		return false;
	}
	if (data->MaxCharges > 0 && data->Type != SkillType::Production
		&& runtime.ChargeCount <= 0)
	{
		return false;
	}

	return this->CheckPreconditions(data) && this->CanPay(data);
}

bool SkillStatus::IsVisible(uint64_t skillId)
{
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data || this->Runtimes.find(skillId) == this->Runtimes.end())
	{
		return false;
	}
	if (!this->CheckPreconditions(data) && data->OnFail == SkillOnFail::Hide)
	{
		return false;
	}
	return true;
}

bool SkillStatus::IsDisabled(uint64_t skillId)
{
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data)
	{
		return true;
	}
	if (!this->CheckPreconditions(data) && data->OnFail == SkillOnFail::Disable)
	{
		return true;
	}
	return !this->CanCast(skillId);
}

AbstractClass* SkillStatus::ResolveEffectTarget(const SkillTypeData* data, TargetClass target, CellStruct cell)
{
	if (!data || !this->pTechno)
	{
		return nullptr;
	}

	if (data->Type == SkillType::Target)
	{
		AbstractClass* pTarget = target.As_Object();
		if (!pTarget && data->AllowGround)
		{
			pTarget = MapClass::Instance->GetCellAt(cell);
		}
		return pTarget;
	}

	return this->pTechno;
}

void SkillStatus::ApplyWeaponEffect(const SkillTypeData* data, WeaponTypeClass* weapon,
	TargetClass target, CellStruct cell, const SkillEffectSettings& settings)
{
	if (!data || !weapon || !this->pTechno)
	{
		return;
	}

	const SkillEffectSettings& cfg = settings;
	AbstractClass* pTarget = this->ResolveEffectTarget(data, target, cell);
	if (!pTarget)
	{
		return;
	}

	if (AttachFire* fire = FindOrAttachScript<TechnoExt, AttachFire>(this->pTechno))
	{
		AbstractClass* pFireTarget = pTarget;
		FireBulletToTarget callback = nullptr;
		bool canFire = true;

		if (cfg.Weapon.TargetType == SkillEffectTargetType::Self)
		{
			pFireTarget = this->pTechno;
		}
		else if (cfg.Weapon.FireToTarget)
		{
			pFireTarget = this->pTechno->Target;
			if (!pFireTarget)
			{
				Debug::Log("[Skill] [%s] FireToTarget but caster has no target\n", data->ID.c_str());
				canFire = false;
			}
		}
		else if (CoordStruct targetFLH = cfg.Weapon.TargetFLH; !targetFLH.IsEmpty())
		{
			const CoordStruct base = pTarget->GetCoords();
			const DirStruct dir = Point2Dir(this->pTechno->GetCoords(), base);
			const CoordStruct targetPos = GetFLHAbsoluteCoords(base, targetFLH, dir);
			pFireTarget = MakeSkillFakeTarget(targetPos, this->pTechno->Owner);
			if (!pFireTarget)
			{
				canFire = false;
			}
			else
			{
				callback = SetupSkillFakeTarget;
			}
		}

		if (canFire && pFireTarget)
		{
			WeaponTypeExt::TypeData weaponData = *GetTypeData<WeaponTypeExt, WeaponTypeExt::TypeData>(weapon);
			fire->FireCustomWeapon(this->pTechno, pFireTarget, this->pTechno->Owner,
				weapon, weaponData, cfg.Weapon.FireFLH,
				!cfg.Weapon.IsOnTurret, false, callback);
		}
	}
}


bool SkillStatus::CanSpawnAt(const SkillTypeData* data, const CellStruct& cell)
{
	if (!data || data->SpawnType.empty())
	{
		return true;
	}

	TechnoTypeClass* type = TechnoTypeClass::Find(data->SpawnType.c_str());
	if (!type)
	{
		return false;
	}

	if (type->WhatAmI() == AbstractType::BuildingType)
	{
		return this->pTechno && this->pTechno->Owner
			&& IsProductionFootprintFree(
				static_cast<BuildingTypeClass*>(type), cell, this->pTechno->Owner);
	}

	return MapClass::Instance->TryGetCellAt(cell) != nullptr;
}
void SkillStatus::ApplySpawnType(const SkillTypeData* data, const std::string& spawnType,
	const std::vector<std::string>& attachEffects, CellStruct cell, bool consumeReady,
	Mission forceMission)
{
	Debug::Log("[SkillSpawn] try type=%s cell=%d,%d consume=%d\\n", spawnType.c_str(), cell.X, cell.Y, consumeReady ? 1 : 0);
	if (!data || spawnType.empty() || !this->pTechno || !this->pTechno->Owner)
	{
		return;
	}

	if (this->IsReadyNextBlocked(data->Id))
	{
		this->PlayEVA("EVA_CannotDeployHere");
		return;
	}

	TechnoTypeClass* type = TechnoTypeClass::Find(spawnType.c_str());
	if (!type)
	{
		return;
	}

	CellStruct placementCell = cell;
	if (type->WhatAmI() == AbstractType::BuildingType)
	{
		placementCell = PlacementManager::GetBuildingAnchor(
			static_cast<BuildingTypeClass*>(type), cell);
		if (!IsProductionFootprintFree(
			static_cast<BuildingTypeClass*>(type), cell, this->pTechno->Owner))
		{
			this->PlayEVA("EVA_CannotDeployHere");
			Debug::Log("[SkillPlacement] cannot spawn [%s] at click=%d,%d anchor=%d,%d owner=%s canCreate=%d\n",
				data->ID.c_str(), cell.X, cell.Y, placementCell.X, placementCell.Y,
				this->pTechno->Owner->get_ID(),
				static_cast<BuildingTypeClass*>(type)->CanCreateHere(placementCell, this->pTechno->Owner) ? 1 : 0);
			return;
		}
	}

	CellClass* pCell = MapClass::Instance->TryGetCellAt(placementCell);
	if (!pCell)
	{
		return;
	}

	TechnoClass* spawned = CreateAndPutTechno(
		type, this->pTechno->Owner, pCell->GetCoordsWithBridge(), pCell,
		false, true, nullptr, nullptr, &placementCell);
	if (!spawned)
	{
		Debug::Log("[Skill] [%s] SpawnType %s failed at %d,%d\n",
			data->ID.c_str(), spawnType.c_str(), cell.X, cell.Y);
		return;
	}

	if (forceMission != Mission::None)
	{
		spawned->QueueMission(forceMission, false);
	}

	if (!attachEffects.empty())
	{
		if (AttachEffect* ae = GetAEManager<TechnoExt>(spawned))
		{
			ae->Attach(attachEffects, {}, false,
				this->pTechno, this->pTechno->Owner);
		}
	}

	if (consumeReady)
	{
		this->MarkReadyNextConsumed(data->Id);
	}

	Debug::Log("[Skill] [%s] spawned %s at %d,%d\n",
		data->ID.c_str(), spawnType.c_str(), cell.X, cell.Y);
}

void SkillStatus::InitSpawnTimers(const std::vector<SkillSpawnData>& spawns, std::vector<int>& timers)
{
	timers.resize(spawns.size());
	for (size_t i = 0; i < spawns.size(); ++i)
	{
		timers[i] = spawns[i].Interval;
	}
}

void SkillStatus::TickSpawnTimers(const SkillTypeData* data, const std::vector<SkillSpawnData>& spawns,
	std::vector<int>& timers, CellStruct cell, bool consumeReady)
{
	for (size_t i = 0; i < spawns.size() && i < timers.size(); ++i)
	{
		const int interval = spawns[i].Interval;
		if (interval <= 0)
		{
			continue;
		}
		if (--timers[i] <= 0)
		{
			this->ApplySpawnType(data, spawns[i].Type, spawns[i].AttachEffects, cell, consumeReady, spawns[i].ForceMission);
			timers[i] = interval;
		}
	}
}

void SkillStatus::ApplyRemoveEffect(const std::string& effect)
{
	if (effect.empty())
	{
		return;
	}
	if (AttachEffect* ae = this->GetAE())
	{
		ae->DetachByName({ effect }, false);
		Debug::Log("[Skill] removed AE [%s]\n", effect.c_str());
	}
}

void SkillStatus::ApplyRemoveEffectsEnd(const SkillStageData& stage)
{
	for (const SkillChannelAttachData& effect : stage.RemoveEffects)
	{
		if (effect.Interval <= 0)
		{
			this->ApplyRemoveEffect(effect.Effect);
		}
	}
}

void SkillStatus::ApplyGrantTechs(const SkillStageData& stage)
{
	if (!this->pTechno || !this->pTechno->Owner || stage.GrantTechs.empty())
	{
		return;
	}
	if (HouseTech* tech = HouseTech::Get(this->pTechno->Owner))
	{
		for (const std::string& id : stage.GrantTechs)
		{
			tech->Grant(id);
		}
	}
}
void SkillStatus::ApplySpawnEnd(const SkillTypeData* data, const std::vector<SkillSpawnData>& spawns,
	CellStruct cell, bool consumeReady)
{
	for (const SkillSpawnData& spawn : spawns)
	{
		if (spawn.Interval <= 0)
		{
			this->ApplySpawnType(data, spawn.Type, spawn.AttachEffects, cell, consumeReady, spawn.ForceMission);
		}
	}
}
void SkillStatus::ApplyBuildingEffect(const SkillTypeData* data, const SkillStageData& stage,
	TargetClass target, CellStruct cell)
{
	if (!data || stage.BuildingEffect == SkillBuildingEffect::None
		|| !this->pTechno || !this->pTechno->Owner)
	{
		return;
	}

	TechnoClass* incoming = abstract_cast<TechnoClass*>(target.As_Object());
	Debug::Log("[SkillBuildingEffect] enter skill=%s effect=%d caster=%s owner=%s targetObj=%p targetType=%s targetOwner=%s cell=%d,%d\n",
		data->ID.c_str(), static_cast<int>(stage.BuildingEffect),
		this->pTechno->GetTechnoType() ? this->pTechno->GetTechnoType()->ID : "none",
		this->pTechno->Owner->get_ID(),
		static_cast<void*>(target.As_Object()),
		incoming && incoming->GetTechnoType() ? incoming->GetTechnoType()->ID : "none",
		incoming && incoming->Owner ? incoming->Owner->get_ID() : "none",
		cell.X, cell.Y);

	BuildingClass* building = abstract_cast<BuildingClass*>(target.As_Object());
	if (!building)
	{
		if (CellClass* pCell = MapClass::Instance->TryGetCellAt(cell))
		{
			building = abstract_cast<BuildingClass*>(pCell->GetContent());
		}
	}
	if (!building || !building->Type || !building->Owner)
	{
		Debug::Log("[SkillBuildingEffect] no building target obj=%p cell=%d,%d\n",
			static_cast<void*>(target.As_Object()), cell.X, cell.Y);
		return;
	}

	HouseClass* casterOwner = this->pTechno->Owner;
	Debug::Log("[SkillBuildingEffect] building=%s owner=%s capturable=%d needsEngineer=%d spyable=%d casterOwner=%s\n",
		building->Type->ID, building->Owner->get_ID(),
		building->Type->Capturable ? 1 : 0,
		building->Type->NeedsEngineer ? 1 : 0,
		building->Type->Spyable ? 1 : 0,
		casterOwner->get_ID());
	switch (stage.BuildingEffect)
	{
	case SkillBuildingEffect::EngineerCapture:
		this->ApplyEngineerBuildingEffect(building, casterOwner);
		break;

	case SkillBuildingEffect::SpyInfiltrate:
		if (!building->Type->Spyable)
		{
			Debug::Log("[SkillBuildingEffect] spy infiltrate rejected type=%s owner=%s\n",
				building->Type->ID, building->Owner->get_ID());
			return;
		}
	{
		using InfiltratedByFn = void(__thiscall*)(BuildingClass*, HouseClass*);
		static const auto infiltratedBy =
			reinterpret_cast<InfiltratedByFn>(0x4571E0);
		infiltratedBy(building, casterOwner);
		Debug::Log("[SkillBuildingEffect] spy infiltrate type=%s newOwner=%s\n",
			building->Type->ID, casterOwner->get_ID());
	}
		break;

	default:
		break;
	}
}

void SkillStatus::ApplyEngineerBuildingEffect(BuildingClass* building, HouseClass* newOwner)
{
	if (!building || !building->Type || !building->Owner || !newOwner)
	{
		Debug::Log("[SkillEngineer] invalid building=%p type=%p owner=%p newOwner=%p\n",
			static_cast<void*>(building), building ? static_cast<void*>(building->Type) : nullptr,
			building ? static_cast<void*>(building->Owner) : nullptr,
			static_cast<void*>(newOwner));
		return;
	}

	const bool friendly = building->Owner == newOwner
		|| building->Owner->IsAlliedWith(newOwner);
	Debug::Log("[SkillEngineer] enter building=%s owner=%s newOwner=%s friendly=%d capturable=%d needsEngineer=%d\n",
		building->Type->ID, building->Owner->get_ID(), newOwner->get_ID(),
		friendly ? 1 : 0,
		building->Type->Capturable ? 1 : 0,
		building->Type->NeedsEngineer ? 1 : 0);
	if (friendly)
	{
		// The original engineer path repairs friendly buildings instead of
		// changing ownership. Use the same BuildingClass vtable slot.
		using RepairFn = void(__thiscall*)(BuildingClass*);
		void** vtable = *reinterpret_cast<void***>(building);
		RepairFn repair = reinterpret_cast<RepairFn>(vtable[0x40C / sizeof(void*)]);
		if (repair)
		{
			Debug::Log("[SkillEngineer] repair before type=%s owner=%s health=%d/%d\n",
				building->Type->ID, building->Owner->get_ID(),
				building->Health, building->Type->Strength);
			repair(building);
			Debug::Log("[SkillEngineer] repair after type=%s owner=%s health=%d/%d\n",
				building->Type->ID, building->Owner->get_ID(),
				building->Health, building->Type->Strength);
		}
		return;
	}

	if (!building->Type->Capturable)
	{
		Debug::Log("[SkillEngineer] capture rejected type=%s owner=%s reason=notCapturable needsEngineer=%d\n",
			building->Type->ID, building->Owner->get_ID(),
			building->Type->NeedsEngineer ? 1 : 0);
		return;
	}
	const bool captured = building->SetOwningHouse(newOwner, true);
	Debug::Log("[SkillEngineer] capture type=%s oldOwner=%s newOwner=%s result=%d capturedFlag=%d\n",
		building->Type->ID, building->Owner->get_ID(), newOwner->get_ID(),
		captured ? 1 : 0, building->HasBeenCaptured ? 1 : 0);
}

void SkillStatus::ApplyOwnershipTransfer(TechnoClass* subject, HouseClass* newOwner)
{
	if (!subject || !subject->Owner || !newOwner || subject->Owner == newOwner)
	{
		Debug::Log("[SkillOwnerTransfer] transfer skipped subject=%p owner=%p newOwner=%p sameOwner=%d\n",
			static_cast<void*>(subject),
			subject ? static_cast<void*>(subject->Owner) : nullptr,
			static_cast<void*>(newOwner),
			subject && newOwner && subject->Owner == newOwner ? 1 : 0);
		return;
	}

	Debug::Log("[SkillOwnerTransfer] transfer subject=%s subjectOwner=%s newOwner=%s isBuilding=%d\n",
		subject->GetTechnoType() ? subject->GetTechnoType()->ID : "none",
		subject->Owner->get_ID(), newOwner->get_ID(),
		abstract_cast<BuildingClass*>(subject) ? 1 : 0);

	// Buildings keep the engineer semantics: repair friendly, capture enemy.
	if (BuildingClass* building = abstract_cast<BuildingClass*>(subject))
	{
		Debug::Log("[SkillOwnerTransfer] building route -> ApplyEngineerBuildingEffect type=%s\n",
			building->Type ? building->Type->ID : "none");
		this->ApplyEngineerBuildingEffect(building, newOwner);
		return;
	}

	// Unit/infantry/aircraft: engine ownership transfer, then clear old orders
	// so the new owner does not inherit a stale attack/move command.
	HouseClass* oldOwner = subject->Owner;
	const bool result = subject->SetOwningHouse(newOwner, true);
	subject->SetTarget(nullptr);
	subject->SetDestination(nullptr, false);
	Debug::Log("[SkillOwnerTransfer] unit transfer subject=%s oldOwner=%s newOwner=%s result=%d\n",
		subject->GetTechnoType() ? subject->GetTechnoType()->ID : "none",
		oldOwner ? oldOwner->get_ID() : "none",
		newOwner->get_ID(), result ? 1 : 0);
}

void SkillStatus::ApplyOwnerTransfer(const SkillTypeData* data, const SkillStageData& stage,
	TargetClass target, CellStruct cell)
{
	if (!data || stage.OwnerTransfer == SkillOwnerTransfer::None
		|| !this->pTechno || !this->pTechno->Owner)
	{
		return;
	}

	TechnoClass* incoming = abstract_cast<TechnoClass*>(target.As_Object());
	Debug::Log("[SkillOwnerTransfer] enter skill=%s direction=%d caster=%s casterOwner=%s targetObj=%p targetType=%s targetOwner=%s cell=%d,%d\n",
		data->ID.c_str(), static_cast<int>(stage.OwnerTransfer),
		this->pTechno->GetTechnoType() ? this->pTechno->GetTechnoType()->ID : "none",
		this->pTechno->Owner->get_ID(),
		static_cast<void*>(target.As_Object()),
		incoming && incoming->GetTechnoType() ? incoming->GetTechnoType()->ID : "none",
		incoming && incoming->Owner ? incoming->Owner->get_ID() : "none",
		cell.X, cell.Y);

	AbstractClass* targetObject = target.As_Object();
	if (!targetObject)
	{
		if (CellClass* pCell = MapClass::Instance->TryGetCellAt(cell))
		{
			targetObject = pCell->GetContent();
		}
	}
	TechnoClass* targetTechno = abstract_cast<TechnoClass*>(targetObject);
	if (!targetTechno || !targetTechno->Owner || targetTechno == this->pTechno)
	{
		Debug::Log("[SkillOwnerTransfer] no target techno obj=%p cellContent=%p sameCaster=%d owner=%p\n",
			static_cast<void*>(targetObject), static_cast<void*>(targetObject),
			targetTechno == this->pTechno ? 1 : 0,
			targetTechno ? static_cast<void*>(targetTechno->Owner) : nullptr);
		return;
	}

	Debug::Log("[SkillOwnerTransfer] resolved target=%s targetOwner=%s casterOwner=%s direction=%d\n",
		targetTechno->GetTechnoType() ? targetTechno->GetTechnoType()->ID : "none",
		targetTechno->Owner->get_ID(),
		this->pTechno->Owner->get_ID(),
		static_cast<int>(stage.OwnerTransfer));

	if (stage.OwnerTransfer == SkillOwnerTransfer::ToCaster)
	{
		// Caster captures the target.
		this->ApplyOwnershipTransfer(targetTechno, this->pTechno->Owner);
	}
	else if (stage.OwnerTransfer == SkillOwnerTransfer::ToTarget)
	{
		// Target's House captures the caster.
		this->ApplyOwnershipTransfer(this->pTechno, targetTechno->Owner);
	}
}

void SkillStatus::InitStageRuntime(const SkillTypeData* data, const SkillStageData& stage, SkillStageRuntime& runtime,
	TargetClass target, CellStruct cell)
{
	runtime = {};
	runtime.Timer = std::max(1, stage.Duration);
	runtime.WeaponTimers.resize(stage.Weapons.size());
	for (size_t i = 0; i < stage.Weapons.size(); ++i)
	{
		runtime.WeaponTimers[i] = stage.Weapons[i].Interval;
		if (stage.Weapons[i].Interval <= 0)
		{
			this->ApplyWeaponEffect(data, stage.Weapons[i].Weapon, target, cell, stage.Settings);
		}
	}
	runtime.AttachTimers.resize(stage.AttachEffects.size());
	for (size_t i = 0; i < stage.AttachEffects.size(); ++i)
	{
		runtime.AttachTimers[i] = stage.AttachEffects[i].Interval;
		if (stage.AttachEffects[i].Interval <= 0)
		{
			this->ApplyAttachEffect(data, { stage.AttachEffects[i].Effect }, target, cell, stage.Settings);
		}
	}
	runtime.RemoveTimers.resize(stage.RemoveEffects.size());
	for (size_t i = 0; i < stage.RemoveEffects.size(); ++i)
	{
		runtime.RemoveTimers[i] = stage.RemoveEffects[i].Interval;
	}
	this->InitSpawnTimers(stage.Spawns, runtime.SpawnTimers);
}

void SkillStatus::TickStageRuntime(const SkillTypeData* data, const SkillStageData& stage,
	SkillStageRuntime& runtime, TargetClass target, CellStruct cell, bool consumeReady)
{
	for (size_t i = 0; i < stage.Weapons.size() && i < runtime.WeaponTimers.size(); ++i)
	{
		const int interval = stage.Weapons[i].Interval;
		if (interval <= 0)
		{
			continue;
		}
		if (--runtime.WeaponTimers[i] <= 0)
		{
			this->ApplyWeaponEffect(data, stage.Weapons[i].Weapon, target, cell, stage.Settings);
			runtime.WeaponTimers[i] = interval;
		}
	}
	for (size_t i = 0; i < stage.AttachEffects.size() && i < runtime.AttachTimers.size(); ++i)
	{
		const int interval = stage.AttachEffects[i].Interval;
		if (interval <= 0)
		{
			continue;
		}
		if (--runtime.AttachTimers[i] <= 0)
		{
			this->ApplyAttachEffect(data, { stage.AttachEffects[i].Effect }, target, cell, stage.Settings);
			runtime.AttachTimers[i] = interval;
		}
	}
	for (size_t i = 0; i < stage.RemoveEffects.size() && i < runtime.RemoveTimers.size(); ++i)
	{
		const int interval = stage.RemoveEffects[i].Interval;
		if (interval <= 0)
		{
			continue;
		}
		if (--runtime.RemoveTimers[i] <= 0)
		{
			this->ApplyRemoveEffect(stage.RemoveEffects[i].Effect);
			runtime.RemoveTimers[i] = interval;
		}
	}
	this->TickSpawnTimers(data, stage.Spawns, runtime.SpawnTimers, cell, consumeReady);
}

void SkillStatus::ApplyAttachEffect(const SkillTypeData* data, const std::vector<std::string>& effects,
	TargetClass target, CellStruct cell, const SkillEffectSettings& settings)
{
	if (!data || effects.empty() || !this->pTechno)
	{
		return;
	}

	const SkillEffectSettings& cfg = settings;
	AbstractClass* pTarget = this->ResolveEffectTarget(data, target, cell);
	if (!pTarget)
	{
		return;
	}

	TechnoClass* aeTarget = nullptr;
	if (cfg.AttachEffectTargetType == SkillEffectTargetType::Self)
	{
		aeTarget = this->pTechno;
	}
	else if (cfg.AttachEffectTargetType == SkillEffectTargetType::Target)
	{
		aeTarget = abstract_cast<TechnoClass*>(pTarget);
	}
	else if (data->Type == SkillType::Self)
	{
		aeTarget = this->pTechno;
	}
	else if (data->Type == SkillType::Target)
	{
		aeTarget = abstract_cast<TechnoClass*>(pTarget);
		if (!aeTarget)
		{
			Debug::Log("[Skill] [%s] AttachEffects is ignored for ground target\n", data->ID.c_str());
		}
	}

	if (aeTarget)
	{
		if (AttachEffect* ae = GetAEManager<TechnoExt>(aeTarget))
		{
			ae->Attach(effects, {}, false, this->pTechno, this->pTechno->Owner);
		}
	}
}

void SkillStatus::ApplyStageHooks(const SkillTypeData* data, const SkillStageHooks& hooks,
	bool start, TargetClass target, CellStruct cell, const SkillEffectSettings& settings)
{
	if (!data || !this->pTechno)
	{
		return;
	}

	const std::vector<WeaponTypeClass*>& weapons =
		start ? hooks.StartWeapons : hooks.EndWeapons;
	for (WeaponTypeClass* weapon : weapons)
	{
		this->ApplyWeaponEffect(data, weapon, target, cell, settings);
	}

	const std::vector<std::string>& effects =
		start ? hooks.StartAttachEffects : hooks.EndAttachEffects;
	if (!effects.empty())
	{
		this->ApplyAttachEffect(data, effects, target, cell, settings);
	}
}
void SkillStatus::ExecuteCast(uint64_t skillId, uint8_t targetKind, CellStruct cell, TargetClass target, bool autoCast)
{
	Debug::Log("[SkillCast] enter cell=%d,%d kind=%d pendingSpawn=%d\\n", cell.X, cell.Y, static_cast<int>(targetKind), this->PendingSpawnClear ? 1 : 0);

	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data)
	{
		return;
	}
	if (data->HasBuildingEffect()
		&& (targetKind != 2
			|| !abstract_cast<BuildingClass*>(target.As_Object())))
	{
		Debug::Log("[Skill] [%s] cast ignored: BuildingEffect requires a building target\n",
			data->ID.c_str());
		return;
	}
	if (data->HasOwnerTransfer() && targetKind != 2)
	{
		Debug::Log("[Skill] [%s] cast ignored: OwnerTransfer requires an object target\n",
			data->ID.c_str());
		return;
	}
	this->ReportUiChange(skillId, SkillUiChangeKind::PendingStart,
		0, 1, "execute-cast");

	const bool kindOk =
		((data->Type == SkillType::Self || data->Type == SkillType::Production) && targetKind == 0)
		|| (data->Type == SkillType::Target
			&& (targetKind == 2
				|| (data->AllowGround && targetKind == 1)
				|| (data->UseOnSelf && targetKind == 0)));
	if (!kindOk)
	{
		Debug::Log("[Skill] [%s] cast ignored: target kind %d does not match TargetType\n",
			data->ID.c_str(), static_cast<int>(targetKind));
		return;
	}

	if (data->Type == SkillType::Target && targetKind == 2 && !this->IsValidTarget(skillId, target.As_Object()))
	{
		Debug::Log("[Skill] [%s] cast ignored: target is not valid\n", data->ID.c_str());
		return;
	}

	if (!this->IsAimingReady(data, targetKind, cell, target))
	{
		Debug::Log("[SkillAim] pending skill=%s canCast=%d pending=%d kind=%d\n",
			data->ID.c_str(), this->CanCast(skillId) ? 1 : 0,
			this->HasPendingCast() ? 1 : 0, static_cast<int>(targetKind));
		if (!this->Pending.Aiming)
		{
			this->Pending = {};
			this->Pending.Active = true;
			this->Pending.Aiming = true;
			this->Pending.SkillId = skillId;
			this->Pending.Kind = targetKind;
			this->Pending.Cell = cell;
			this->Pending.Target = target;
			this->Pending.AutoCast = autoCast;
			if (!autoCast)
			{
				this->pTechno->Guard();
			}
		}
		this->UpdateAim(data, targetKind, cell, target);
		return;
	}

	if (!this->CanCast(skillId))
	{
		Debug::Log("[SkillAim] cancast false skill=%s pending=%d\n",
			data->ID.c_str(), this->HasPendingCast() ? 1 : 0);
		return;
	}

	if (data->Windup.Duration > 0)
	{
		this->ApplyTeleport(data, data->Windup, cell);
		this->BeginStage(data, data->Windup, this->Pending.Windup,
			targetKind, cell, target, autoCast, false);

		if (FootClass* foot = abstract_cast<FootClass*>(this->pTechno))
		{
			foot->StopMoving();
		}
		if (!autoCast)
		{
			this->pTechno->Guard();
		}
		this->StartStageAnim(data->Windup, true);
		return;
	}

	if (!this->CanSpawnAt(data, cell))
	{
		if (this->PendingSpawnClear)
		{
			return;
		}

				if (this->TryStartClearingFootprint(skillId, cell))
		{
						this->PendingSpawnClear = true;
			this->SpawnClearSkill = skillId;
			this->SpawnClearKind = targetKind;
			this->SpawnClearCell = cell;
			this->SpawnClearTarget = target;
			this->SpawnClearAuto = autoCast;
			this->SpawnClearTimer = 150;
			this->SpawnClearCheck = 15;
			return;
		}
		this->PlayEVA("EVA_CannotDeployHere");
		TechnoTypeClass* spawnType = TechnoTypeClass::Find(data->SpawnType.c_str());
		const bool canCreate = spawnType && this->pTechno && this->pTechno->Owner
			&& spawnType->WhatAmI() == AbstractType::BuildingType
			? static_cast<BuildingTypeClass*>(spawnType)->CanCreateHere(cell, this->pTechno->Owner) : false;
		Debug::Log("[SkillPlacement] cannot spawn [%s] at %d,%d owner=%s type=%s canCreate=%d\n",
			data->ID.c_str(), cell.X, cell.Y,
			this->pTechno && this->pTechno->Owner ? this->pTechno->Owner->get_ID() : "none",
			data->SpawnType.c_str(), canCreate ? 1 : 0);
		return;
	}

	if (data->Type == SkillType::Target && !data->SpawnType.empty()
		&& this->IsReadyNextBlocked(data->Id))
	{
		this->PlayEVA("EVA_CannotDeployHere");
		Debug::Log("[SkillPlacement] spawn blocked by ready link [%s] at %d,%d\n",
			data->ID.c_str(), cell.X, cell.Y);
		return;
	}

		Debug::Log("[SkillCast] before pay skill=%llu money=%d cost=%d\\n", static_cast<unsigned long long>(skillId), this->pTechno && this->pTechno->Owner ? this->pTechno->Owner->Balance : -1, data->CostMoney);
if (!this->Pay(data))
	{
		return;
	}

	this->StartChannel(data, targetKind, cell, target, autoCast);

	Debug::Log("[Skill] [%s] cast by [%s]\n", data->ID.c_str(), this->pTechno->GetTechnoType()->ID);
}

void SkillStatus::RequestCast(uint64_t skillId, uint8_t targetKind, CellStruct cell, TargetClass target, bool autoCast)
{
	Debug::Log("[SkillCast] RequestCast cell=%d,%d kind=%d\\n", cell.X, cell.Y, static_cast<int>(targetKind));

	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	const bool canCast = data && this->pTechno && this->CanCast(skillId);
	if (data && data->CostHealth > 0)
	{
		Debug::Log("[SkillCostDbg] RequestCast skill=%s id=%llu caster=%s unique=%d health=%d costHealth=%d canCast=%d\n",
			data->ID.c_str(), static_cast<unsigned long long>(skillId),
			this->pTechno && this->pTechno->GetTechnoType()
				? this->pTechno->GetTechnoType()->ID : "none",
			this->pTechno ? this->pTechno->UniqueID : -1,
			this->pTechno ? this->pTechno->Health : -1,
			data->CostHealth, canCast ? 1 : 0);
	}
	if (!data || !this->pTechno || !canCast)
	{
		return;
	}

	if (data->HasBuildingEffect()
		&& (targetKind != 2
			|| !abstract_cast<BuildingClass*>(target.As_Object())))
	{
		Debug::Log("[Skill] [%s] request ignored: BuildingEffect requires a building target\n",
			data->ID.c_str());
		return;
	}
	if (data->HasOwnerTransfer() && targetKind != 2)
	{
		Debug::Log("[Skill] [%s] request ignored: OwnerTransfer requires an object target\n",
			data->ID.c_str());
		return;
	}

	if (!autoCast && this->Pending.Active && this->Pending.AutoCast)
	{
		this->CancelPendingCast();
	}

	const bool kindOk =
		((data->Type == SkillType::Self || data->Type == SkillType::Production) && targetKind == 0)
		|| (data->Type == SkillType::Target
			&& (targetKind == 2
				|| (data->AllowGround && targetKind == 1)
				|| (data->UseOnSelf && targetKind == 0)));
	if (!kindOk)
	{
		return;
	}

	if (data->Type == SkillType::Target && targetKind == 2 && !this->IsValidTarget(skillId, target.As_Object()))
	{
		Debug::Log("[Skill] [%s] cast request ignored: target is not valid\n", data->ID.c_str());
		return;
	}

	if (data->Type == SkillType::Self)
	{
		this->ExecuteCast(skillId, targetKind, cell, target, autoCast);
		return;
	}

	if (data->Range > 0 && !this->IsInRange(cell, data->Range, data->MinRange))
	{
		if (!abstract_cast<FootClass*>(this->pTechno))
		{
			Debug::Log("[Skill] [%s] out of range and caster cannot move\n", data->ID.c_str());
			return;
		}
		this->Pending = {};
		this->Pending.Active = true;
		this->Pending.SkillId = skillId;
		this->Pending.Kind = targetKind;
		this->Pending.Cell = cell;
		this->Pending.Target = target;
		this->Pending.AutoCast = autoCast;

		// MinRange takes priority over any approach mode: back off first.
		if (this->IsTooClose(cell, data->MinRange))
		{
			this->Pending.Retreating = true;
			this->MoveAwayFromTarget(cell, data->MinRange + 1);
			return;
		}

		if (data->ApproachTarget && targetKind == 2)
		{
			AbstractClass* approachTarget = target.As_Object();
			if (!approachTarget || !this->StartEngineApproach(approachTarget))
			{
				this->CancelPendingCast();
				Debug::Log("[Skill] [%s] no engine ApproachTarget entry\n", data->ID.c_str());
			}
			return;
		}

		this->Pending.RangeApproach = true;
		bool issued = false;
		this->Pending.IssuingCommand = true;
		if (targetKind == 2)
		{
			ObjectClass* object = target.As_Object()
				? abstract_cast<ObjectClass*>(target.As_Object()) : nullptr;
			issued = object && this->pTechno->ClickedMission(
				Mission::Attack, object, nullptr, nullptr);
		}
		else
		{
			CellClass* targetCell = MapClass::Instance->GetCellAt(cell);
			ObjectClass* targetObject = target.As_Object()
				? abstract_cast<ObjectClass*>(target.As_Object()) : nullptr;
			issued = targetCell && this->pTechno->ClickedMission(
				Mission::Attack, targetObject, targetCell, nullptr);
		}
		this->Pending.IssuingCommand = false;
		if (!issued)
		{
			this->CancelPendingCast();
			Debug::Log("[Skill] [%s] no engine attack move\n", data->ID.c_str());
		}
		return;
	}

	this->ExecuteCast(skillId, targetKind, cell, target, autoCast);
}

void SkillStatus::SetAutoCastEnabled(uint64_t skillId, bool enabled)
{
	SkillRuntime* runtime = this->GetRuntime(skillId);
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!runtime || !data || !data->AutoCast)
	{
		return;
	}

	if (runtime->AutoCastEnabled != enabled)
	{
		this->ReportUiChange(skillId, SkillUiChangeKind::AutoCastToggle,
			runtime->AutoCastEnabled ? 1 : 0, enabled ? 1 : 0, "autocast");
		if (enabled)
		{
			++this->AutoCastEnabledCount;
		}
		else if (this->AutoCastEnabledCount > 0)
		{
			--this->AutoCastEnabledCount;
		}
	}
	runtime->AutoCastEnabled = enabled;
	runtime->AutoCastTimer = 0;
	if (!enabled && this->Pending.Active && this->Pending.AutoCast)
	{
		this->CancelPendingCast();
	}
}
bool SkillStatus::IsValidTarget(uint64_t skillId, AbstractClass* target)
{
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	TechnoClass* techno = abstract_cast<TechnoClass*>(target);
	if (!data || data->Type != SkillType::Target || !techno)
	{
		return false;
	}

	if (!techno->IsAlive || techno->InLimbo)
	{
		return false;
	}

	if (data->HasBuildingEffect())
	{
		// BuildingEffect is an architecture-level target constraint: only
		// BuildingClass is legal, regardless of Skill.Target.*.
		return abstract_cast<BuildingClass*>(target) != nullptr;
	}

	const bool airborne = techno->IsInAir();
	if ((airborne && !data->AllowAir) || (!airborne && !data->AllowGroundTarget))
	{
		return false;
	}

	if (!data->TargetFilter.CanAffectHouse(this->pTechno->Owner, techno->Owner)
		|| !data->TargetFilter.CanAffectType(techno))
	{
		return false;
	}

	const Armor armor = techno->GetTechnoType()->Armor;
	const int armorIndex = static_cast<int>(armor);
	if (armorIndex >= 0 && armorIndex < 11)
	{
		if (data->Versus[armorIndex] == 0)
		{
			return false;
		}
	}
	else
	{
		const std::string armorName = lowercase(WarheadTypeExt::TypeData::GetArmorName(armor));
		auto it = data->VersusCustom.find(armorName);
		if (it != data->VersusCustom.end() && it->second == 0)
		{
			return false;
		}
	}

	if (data->TargetFilter.HasMarks())
	{
		std::vector<std::string> marks{};
		if (AttachEffect* targetAE = GetAEManager<TechnoExt>(techno))
		{
			targetAE->GetMarks(marks);
		}
		if (!data->TargetFilter.OnMark(marks))
		{
			return false;
		}
	}

	return true;
}
bool SkillStatus::IsAutoCastEnabled(uint64_t skillId)
{
	SkillRuntime* runtime = this->GetRuntime(skillId);
	return runtime && runtime->AutoCastEnabled;
}

void SkillStatus::ToggleAutoCast(uint64_t skillId)
{
	SkillRuntime* runtime = this->GetRuntime(skillId);
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!runtime || !data || !data->AutoCast)
	{
		return;
	}

	runtime->AutoCastEnabled = !runtime->AutoCastEnabled;
	runtime->AutoCastTimer = 0;
}
bool SkillStatus::HasPendingCast() const
{
	return this->Pending.Active;
}

void SkillStatus::CancelPendingCast(bool report)
{
	if (this->Pending.Active)
	{
		Debug::Log("[SkillPending] cancel pending skill=%llu kind=%d issuing=%d\n",
			static_cast<unsigned long long>(this->Pending.SkillId),
			static_cast<int>(this->Pending.Kind), this->Pending.IssuingCommand ? 1 : 0);
	}
	this->StopActionAnim();
	const uint64_t pendingSkill = this->Pending.SkillId;
	const bool pendingActive = this->Pending.Active;
	this->Pending = {};
	this->PendingReadyProduction = 0;
	for (auto& [skillId, prod] : this->Productions)
	{
		prod.PendingPlace = false;
		prod.ClearingPlace = false;
		prod.ClearTimer = 0;
		prod.ClearCheckTimer = 0;
		prod.PendingPlaceCell = {};
	}
	if (report && pendingActive && pendingSkill != 0)
	{
		this->ReportUiChange(pendingSkill, SkillUiChangeKind::PendingEnd,
			1, 0, "cancel-pending");
	}
}

bool SkillStatus::IsChanneling(uint64_t skillId) const
{
	return this->Pending.Active && this->Pending.Channel.Timer > 0
		&& (skillId == 0 || this->Pending.SkillId == skillId);
}

bool SkillStatus::KillChanneling(const SkillChannelingFilter& filter)
{
	if (!this->Pending.Active || this->Pending.Channel.Timer <= 0)
	{
		return false;
	}
	if (filter.KillAll)
	{
		Debug::Log("[SkillAE] kill all channeling skill=%llu\n",
			static_cast<unsigned long long>(this->Pending.SkillId));
		this->CancelPendingCast();
		return true;
	}
	SkillTypeData* data = SkillTypeRegistry::Get(this->Pending.SkillId);
	if (!data)
	{
		return false;
	}

	auto typeMatches = [&](const std::string& name)
	{
		return uppercase(name) == uppercase(data->ID) || uppercase(name) == uppercase(data->Name);
	};
	bool typeOk = filter.AffectTypes.empty();
	for (const std::string& name : filter.AffectTypes)
	{
		if (typeMatches(name)) { typeOk = true; break; }
	}
	for (const std::string& name : filter.NotAffectTypes)
	{
		if (typeMatches(name)) { typeOk = false; break; }
	}
	if (!typeOk)
	{
		return false;
	}

	auto hasMark = [&](const std::string& mark)
	{
		for (const std::string& skillMark : data->Marks)
		{
			if (uppercase(mark) == uppercase(skillMark)) return true;
		}
		return false;
	};
	bool markOk = filter.AffectMarks.empty();
	for (const std::string& mark : filter.AffectMarks)
	{
		if (hasMark(mark)) { markOk = true; break; }
	}
	for (const std::string& mark : filter.NotAffectMarks)
	{
		if (hasMark(mark)) { markOk = false; break; }
	}
	if (!markOk)
	{
		return false;
	}

	Debug::Log("[SkillAE] kill channeling skill=%s\n", data->ID.c_str());
	this->CancelPendingCast();
	return true;
}

void SkillStatus::OnNewOrder()
{
		if (this->IssuingClearOrder)
	{
		return;
	}
		this->SpawnClearUnits.clear();
	this->SpawnClearUnits.clear();
this->PendingSpawnClear = false;
if (this->Pending.Active && !this->Pending.IssuingCommand)
	{
		Debug::Log("[SkillPending] player order cancels pending skill=%llu kind=%d\n",
			static_cast<unsigned long long>(this->Pending.SkillId),
			static_cast<int>(this->Pending.Kind));
		this->CancelPendingCast();
	}
	for (auto& [skillId, prod] : this->Productions)
	{
		if (prod.PendingPlace)
		{
			prod.PendingPlace = false;
			prod.ClearingPlace = false;
			Debug::Log("[SkillPending] player order cancels placement approach skill=%llu\n",
				static_cast<unsigned long long>(skillId));
		}
	}
}

void SkillStatus::LockChannel()
{
	if (!this->pTechno || this->Pending.Channel.Timer <= 0)
	{
		return;
	}

	if (FootClass* foot = abstract_cast<FootClass*>(this->pTechno))
	{
		foot->StopMoving();
	}

	this->Pending.IssuingCommand = true;
	this->pTechno->Guard();
	this->Pending.IssuingCommand = false;
	this->pTechno->SetTarget(nullptr);

	CoordStruct targetPos = CellClass::Cell2Coord(this->Pending.Cell);
	if (ObjectClass* obj = this->Pending.Target.As_Object())
	{
		targetPos = obj->GetCoords();
	}
	const DirStruct desired = Point2Dir(this->pTechno->GetCoords(), targetPos);
	this->pTechno->PrimaryFacing.SetCurrent(desired);
}

bool SkillStatus::IsInRange(const CellStruct& targetCell, int range, int minRange)
{
	if (!this->pTechno)
	{
		return false;
	}

	if (range <= 0)
	{
		return true;
	}

	const CoordStruct myPos = this->pTechno->GetCoords();
	const CoordStruct targetPos = CellClass::Cell2Coord(targetCell);
	const long long dx = static_cast<long long>(targetPos.X) - myPos.X;
	const long long dy = static_cast<long long>(targetPos.Y) - myPos.Y;
	const long long distanceSq = dx * dx + dy * dy;
	const long long minDistance = static_cast<long long>(minRange) * 256;
	const long long maxDistance = static_cast<long long>(range) * 256;
	if (minRange > 0 && distanceSq < minDistance * minDistance)
	{
		return false;
	}
	return distanceSq <= maxDistance * maxDistance;
}

bool SkillStatus::IsTooClose(const CellStruct& targetCell, int minRange)
{
	if (!this->pTechno || minRange <= 0)
	{
		return false;
	}

	const CoordStruct myPos = this->pTechno->GetCoords();
	const CoordStruct targetPos = CellClass::Cell2Coord(targetCell);
	const long long dx = static_cast<long long>(targetPos.X) - myPos.X;
	const long long dy = static_cast<long long>(targetPos.Y) - myPos.Y;
	const long long minDistance = static_cast<long long>(minRange) * 256;
	return dx * dx + dy * dy < minDistance * minDistance;
}

void SkillStatus::MoveToRange(const CellStruct& targetCell, int range)
{
	(void)range;
	if (!this->pTechno)
	{
		return;
	}

	CellClass* pTargetCell = MapClass::Instance->GetCellAt(targetCell);
	if (pTargetCell)
	{
		this->Pending.IssuingCommand = true;
		const bool ok = this->pTechno->ClickedMission(Mission::Move, nullptr, pTargetCell, nullptr);
		this->Pending.IssuingCommand = false;
		Debug::Log("[SkillMove] ClickedMission target=%d,%d result=%d mission=%d\n",
			targetCell.X, targetCell.Y, ok ? 1 : 0, static_cast<int>(this->pTechno->CurrentMission));
	}
}
bool SkillStatus::IsAimingReady(const SkillTypeData* data, uint8_t targetKind, const CellStruct& cell, TargetClass target)
{
	if (!data || data->GetAimSettings().Weapon.OmniFire || data->Type == SkillType::Self || !this->pTechno)
	{
		return true;
	}

	CoordStruct targetPos{};
	if (targetKind == 2)
	{
		ObjectClass* object = target.As_Object();
		if (!object)
		{
			return false;
		}
		targetPos = object->GetCoords();
	}
	else
	{
		targetPos = CellClass::Cell2Coord(cell);
	}

	const CoordStruct myPos = this->pTechno->GetCoords();
	if (targetPos.X == myPos.X && targetPos.Y == myPos.Y && targetPos.Z == myPos.Z)
	{
		return true;
	}

	FacingClass* facing = this->pTechno->HasTurret()
		? &this->pTechno->SecondaryFacing : &this->pTechno->PrimaryFacing;
	const DirStruct desired = Point2Dir(myPos, targetPos);
	return !facing->IsRotating() && IsFacingAligned(facing->Current(), desired);
}

void SkillStatus::UpdateAim(const SkillTypeData* data, uint8_t targetKind, const CellStruct& cell, TargetClass target)
{
	if (!data || data->GetAimSettings().Weapon.OmniFire || data->Type == SkillType::Self || !this->pTechno)
	{
		return;
	}

	CoordStruct targetPos{};
	if (targetKind == 2)
	{
		ObjectClass* object = target.As_Object();
		if (!object)
		{
			return;
		}
		targetPos = object->GetCoords();
	}
	else
	{
		targetPos = CellClass::Cell2Coord(cell);
	}

	const CoordStruct myPos = this->pTechno->GetCoords();
	if (targetPos.X == myPos.X && targetPos.Y == myPos.Y && targetPos.Z == myPos.Z)
	{
		return;
	}

	const DirStruct desired = Point2Dir(myPos, targetPos);
	if (this->pTechno->HasTurret())
	{
		this->pTechno->SecondaryFacing.SetDesired(desired);
	}
	else
	{
		this->pTechno->PrimaryFacing.SetDesired(desired);
	}
}
void SkillStatus::StartActionAnim(const SkillActionAnimData& action, bool shpOnly)
{
	if (!this->pTechno)
	{
		return;
	}

	if (shpOnly)
	{
		if (action.StartFrame <= 0 || action.FramesPerFacing <= 0)
		{
			return;
		}
		this->ActionSHP = true;
		this->ActionActive = true;
		this->ActionLoop = action.Loop;
		this->ActionElapsed = 0;
		this->ActionStartFrame = action.StartFrame;
		this->ActionFramesPerFacing = action.FramesPerFacing;
		this->ActionFacings = action.Facings;
		this->ActionFrameRate = std::max(1, action.FrameRate);
	}
	else
	{
		if (InfantryClass* infantry = abstract_cast<InfantryClass*>(this->pTechno))
		{
			int startFrame = action.SeqStartFrame;
			int countFrames = action.SeqCountFrames;
			int facingMultiplier = action.SeqFacingMultiplier;

			if (countFrames <= 0)
			{
				return;
			}

			this->ActionSHP = false;
			this->ActionActive = true;
			this->ActionOneShot = false;
			this->ActionLoop = action.Loop;
			this->ActionStartFrame = startFrame;
			this->ActionCountFrames = countFrames;
			this->ActionFacingMultiplier = facingMultiplier;
			this->ActionElapsed = 0;
			this->ActionFrameRate = std::max(1, action.FrameRate);
			this->ActionLoopInterval = action.LoopInterval > 0
				? action.LoopInterval
				: countFrames * this->ActionFrameRate;
			this->ActionLoopTimer = this->ActionLoopInterval;
		}
	}
}

void SkillStatus::ApplyTeleport(const SkillTypeData* data, const SkillStageData& stage, CellStruct cell)
{
	Debug::Log("[SkillTeleport] apply [%s] enabled=%d distance=%d from=%d,%d cell=%d,%d\n",
		data ? data->ID.c_str() : "none", stage.TeleportEnabled ? 1 : 0, stage.TeleportDistance,
		this->pTechno ? CellClass::Coord2Cell(this->pTechno->GetCoords()).X : -1,
		this->pTechno ? CellClass::Coord2Cell(this->pTechno->GetCoords()).Y : -1,
		cell.X, cell.Y);
	if (!data || !this->pTechno || !stage.TeleportEnabled
		|| stage.TeleportDistance < -1)
	{
		return;
	}
	const CellStruct from = CellClass::Coord2Cell(this->pTechno->GetCoords());
	CellStruct dest = cell;
	if (stage.TeleportDistance >= 0)
	{
		const long long dx = static_cast<long long>(cell.X) - from.X;
		const long long dy = static_cast<long long>(cell.Y) - from.Y;
		const long long distanceSq = dx * dx + dy * dy;
		const long long limit = stage.TeleportDistance;
		if (limit == 0)
		{
			dest = from;
		}
		else if (distanceSq > limit * limit)
		{
			const uint64_t length = IntegerSqrt(static_cast<uint64_t>(distanceSq));
			if (length == 0)
			{
				dest = from;
			}
			else
			{
				auto scaleComponent = [&](long long value) -> long long
				{
					const long long numerator = value * limit;
					const uint64_t absolute = static_cast<uint64_t>(
						numerator < 0 ? -numerator : numerator);
					const uint64_t rounded = (absolute + length / 2) / length;
					return numerator < 0
						? -static_cast<long long>(rounded)
						: static_cast<long long>(rounded);
				};
				dest.X = static_cast<short>(from.X + scaleComponent(dx));
				dest.Y = static_cast<short>(from.Y + scaleComponent(dy));
			}
		}
	}
	if (dest.X == from.X && dest.Y == from.Y)
	{
		return;
	}

	if (BuildingClass* building = abstract_cast<BuildingClass*>(this->pTechno))
	{
		const CoordStruct origin = building->GetCoords();
		building->BecomeUntargetable();
		building->BeingWarpedOut = true;
		if (building->Owner)
		{
			building->Owner->RecheckTechTree = true;
			building->Owner->RecheckPower = true;
		}
		building->DisableTemporal();
		building->UpdatePlacement(PlacementType::Redraw);
		building->Limbo();
		building->ActuallyPlacedOnMap = false;

		bool success = false;
		CellStruct landing = dest;
		for (size_t radius = 0; radius <= 12 && !success; ++radius)
		{
			for (CellSpreadEnumerator it(radius); it; ++it)
			{
				CellStruct candidate = dest;
				candidate.X = static_cast<short>(dest.X + (*it).X);
				candidate.Y = static_cast<short>(dest.Y + (*it).Y);
				if (!building->Type->CanCreateHere(candidate, building->Owner))
				{
					continue;
				}
				CellClass* pCell = MapClass::Instance->TryGetCellAt(candidate);
				if (!pCell)
				{
					continue;
				}
				++Unsorted::ScenarioInit;
				success = building->Unlimbo(pCell->GetCoordsWithBridge(), DirType::North);
				--Unsorted::ScenarioInit;
				if (success)
				{
					building->Place(false);
					landing = candidate;
					break;
				}
			}
		}

		if (!success)
		{
			++Unsorted::ScenarioInit;
			building->Unlimbo(origin, DirType::North);
			building->Place(false);
			--Unsorted::ScenarioInit;
			landing = from;
			Debug::Log("[SkillTeleport] [%s] building placement failed, restored to %d,%d\n",
				data->ID.c_str(), from.X, from.Y);
		}

		building->InLimbo = false;
		building->IsOnMap = true;
		building->ActuallyPlacedOnMap = true;
		building->NeedsRedraw = true;
		building->MarkForRedraw();
		building->BeingWarpedOut = false;
		building->EnableTemporal();
		building->UpdatePlacement(PlacementType::Redraw);
		if (building->Owner)
		{
			building->Owner->RecheckPower = true;
			building->Owner->RecheckTechTree = true;
		}
		Debug::Log("[SkillTeleport] [%s] building from=%d,%d to=%d,%d\n",
			data->ID.c_str(), from.X, from.Y, landing.X, landing.Y);
		return;
	}

	CoordStruct landingPos{};
	if (!TryGetLandingPoint(this->pTechno, CellClass::Cell2Coord(dest), landingPos, false, true))
	{
		Debug::Log("[SkillTeleport] [%s] no legal landing near %d,%d\n",
			data->ID.c_str(), dest.X, dest.Y);
		return;
	}

	const CoordStruct sourcePos = this->pTechno->GetCoords();
	this->pTechno->UnmarkAllOccupationBits(sourcePos);
	if (FootClass* foot = abstract_cast<FootClass*>(this->pTechno))
	{
		ForceStopMoving(foot);
	}
	this->pTechno->SetDestination(nullptr, true);
	if (!this->pTechno->InLimbo)
	{
		this->pTechno->Limbo();
	}
	if (!TryPutTechno(this->pTechno, landingPos))
	{
		Debug::Log("[SkillTeleport] [%s] put failed at %d,%d\n",
			data->ID.c_str(), dest.X, dest.Y);
		TryPutTechno(this->pTechno, sourcePos);
	}
	else
	{
		const DirStruct travelDir = Point2Dir(sourcePos, landingPos);
		this->pTechno->PrimaryFacing.SetCurrent(travelDir);
		if (this->pTechno->HasTurret())
		{
			this->pTechno->SecondaryFacing.SetCurrent(travelDir);
		}
	}
	Debug::Log("[SkillTeleport] [%s] from=%d,%d to=%d,%d\n",
		data->ID.c_str(), from.X, from.Y, dest.X, dest.Y);
}

void SkillStatus::BeginStage(const SkillTypeData* data, const SkillStageData& stage,
	SkillStageRuntime& runtime, uint8_t targetKind, CellStruct cell,
	TargetClass target, bool autoCast, bool hooksBeforePending)
{
	if (!data || !this->pTechno)
	{
		return;
	}
	if (hooksBeforePending)
	{
		this->ApplyStageHooks(data, stage.Hooks, true, target, cell, stage.Settings);
	}
	this->Pending = {};
	this->Pending.Active = true;
	this->Pending.SkillId = data->Id;
	this->Pending.Kind = targetKind;
	this->Pending.Cell = cell;
	this->Pending.Target = target;
	this->Pending.AutoCast = autoCast;
	if (!hooksBeforePending)
	{
		this->ApplyStageHooks(data, stage.Hooks, true, target, cell, stage.Settings);
	}
	this->InitStageRuntime(data, stage, runtime, target, cell);
}

void SkillStatus::StartStageAnim(const SkillStageData& stage, bool force)
{
	const bool hasAnim = !stage.Anim.Seq.empty() || stage.Anim.StartFrame > 0;
	if (!force && !hasAnim)
	{
		return;
	}
	const bool shpOnly = this->pTechno
		&& this->pTechno->WhatAmI() == AbstractType::Unit
		&& stage.Anim.StartFrame > 0;
	this->StartActionAnim(stage.Anim, shpOnly);
}

void SkillStatus::FinishStage(const SkillTypeData* data, const SkillStageData& stage,
	CellStruct cell, TargetClass target, bool spawnConsume, bool hooksBeforeEffects)
{
	if (!data)
	{
		return;
	}
	if (hooksBeforeEffects)
	{
		this->ApplyStageHooks(data, stage.Hooks, false, target, cell, stage.Settings);
	}
	this->ApplySpawnEnd(data, stage.Spawns, cell, spawnConsume);
	this->ApplyRemoveEffectsEnd(stage);
	this->ApplyGrantTechs(stage);
	this->ApplyBuildingEffect(data, stage, target, cell);
	this->ApplyOwnerTransfer(data, stage, target, cell);
	if (!hooksBeforeEffects)
	{
		this->ApplyStageHooks(data, stage.Hooks, false, target, cell, stage.Settings);
	}
}

void SkillStatus::StartCast(const SkillTypeData* data, uint8_t targetKind,
	CellStruct cell, TargetClass target, bool autoCast)
{
	if (!data || !this->pTechno)
	{
		return;
	}

	this->ApplyTeleport(data, data->Cast, cell);

	// Instant cast: apply every configured cast effect once.
	if (data->Cast.Duration <= 0)
	{
		this->ApplyStageHooks(data, data->Cast.Hooks, true, target, cell, data->Cast.Settings);
		for (const SkillChannelWeaponData& weapon : data->Cast.Weapons)
		{
			this->ApplyWeaponEffect(data, weapon.Weapon, target, cell, data->Cast.Settings);
		}
		for (const SkillChannelAttachData& effect : data->Cast.AttachEffects)
		{
			this->ApplyAttachEffect(data, { effect.Effect }, target, cell, data->Cast.Settings);
		}
		this->FinishStage(data, data->Cast, cell, target, true, true);
		this->QueueNext(data, targetKind, cell, target);
		return;
	}

	this->BeginStage(data, data->Cast, this->Pending.Cast,
		targetKind, cell, target, autoCast, true);
	this->StartStageAnim(data->Cast, false);
}
void SkillStatus::StartChannel(const SkillTypeData* data, uint8_t targetKind,
	CellStruct cell, TargetClass target, bool autoCast)
{
	Debug::Log("[SkillCast] StartChannel skill=%s cell=%d,%d\\n", data ? data->ID.c_str() : "none", cell.X, cell.Y);
	if (!data || !this->pTechno)
	{
		return;
	}

	this->ApplyTeleport(data, data->Channel, cell);

	if (data->Channel.Duration <= 0)
	{
		this->ApplyStageHooks(data, data->Channel.Hooks, true, target, cell, data->Channel.Settings);
		this->FinishStage(data, data->Channel, cell, target, false, false);
		this->StartCast(data, targetKind, cell, target, autoCast);
		return;
	}
	this->BeginStage(data, data->Channel, this->Pending.Channel,
		targetKind, cell, target, autoCast, true);
	this->StartStageAnim(data->Channel, false);
}
void SkillStatus::StopActionAnim()
{
	this->ActionLoop = false;
	this->ActionOneShot = false;
	this->ActionOneShotTimer = 0;
	this->ActionActive = false;
	this->ActionSHP = false;
}

int SkillStatus::GetSHPBodyFrame(TechnoClass* unit) const
{
	if (!this->ActionActive || !this->ActionSHP || !unit)
	{
		return -1;
	}

	UnitTypeClass* type = dynamic_cast<UnitTypeClass*>(unit->GetTechnoType());
	const int facings = this->ActionFacings > 0
		? this->ActionFacings
		: (type && type->Facings > 0 ? type->Facings : 8);

	// Vehicle SHP facing: north = 0, clockwise. No infantry DirTable offset.
	const int facing = std::clamp(
		static_cast<int>(unit->PrimaryFacing.Current().Raw) * facings / 65536,
		0, facings - 1);

	int frameOffset = this->ActionFrameRate > 0
		? this->ActionElapsed / this->ActionFrameRate
		: 0;
	if (this->ActionLoop)
	{
		frameOffset %= this->ActionFramesPerFacing;
	}
	else
	{
		frameOffset = std::clamp(frameOffset, 0, this->ActionFramesPerFacing - 1);
	}
	return this->ActionStartFrame + facing * this->ActionFramesPerFacing + frameOffset;
}
int SkillStatus::GetInfantryActionFrame(InfantryClass* infantry) const
{
	if (!this->ActionActive || this->ActionSHP || !infantry)
	{
		return -1;
	}

	if (this->ActionCountFrames <= 0)
	{
		return -1;
	}

	int frameOffset = this->ActionFrameRate > 0
		? this->ActionElapsed / this->ActionFrameRate
		: 0;
	if (this->ActionLoop)
	{
		frameOffset %= this->ActionCountFrames;
	}
	else
	{
		frameOffset = std::clamp(frameOffset, 0, this->ActionCountFrames - 1);
	}

	// Exactly the vanilla Sequence frame formula:
	// StartFrame + DirTable[dir] * FacingMultiplier + (Animation % CountFrames)
	const DirStruct facing = infantry->PrimaryFacing.Current();
	int dir = (((facing.Raw >> 10) + 1) >> 1) & 0x1F;
	static const int* directionTable = reinterpret_cast<const int*>(0x7EAEFC);
	const int directionValue = directionTable[dir];
	return this->ActionStartFrame + directionValue * this->ActionFacingMultiplier + frameOffset;
}
bool SkillStatus::StartEngineApproach(AbstractClass* target)
{
	if (!this->pTechno || !target)
	{
		return false;
	}

	FootClass* foot = abstract_cast<FootClass*>(this->pTechno);
	if (!foot)
	{
		return false;
	}

	// ApproachTarget is a virtual at FootClass vtable +0x53C.
	// UnitClass, InfantryClass and AircraftClass all provide an override.
	uintptr_t* vtable = *reinterpret_cast<uintptr_t**>(this->pTechno);
	if (!vtable)
	{
		return false;
	}

	using ApproachTargetFn = void(__thiscall*)(TechnoClass*, bool);
	ApproachTargetFn approachTarget = reinterpret_cast<ApproachTargetFn>(vtable[0x53C / 4]);
	if (!approachTarget)
	{
		return false;
	}

	AbstractClass* oldTarget = this->pTechno->Target;
	this->pTechno->Target = target;
	this->Pending.EngineApproach = true;
	this->Pending.IssuingCommand = true;
	// Normal attack call sites pass 0 to ApproachTarget.
	approachTarget(this->pTechno, false);
	this->Pending.IssuingCommand = false;
	// ApproachTarget needs unit->Target to choose the firing point, but the
	// skill must not turn this into the unit's own weapon target.
	this->pTechno->Target = oldTarget;
	Debug::Log("[SkillApproach] engine ApproachTarget called for [%s]\n",
		this->pTechno->GetTechnoType()->ID);
	return true;
}
void SkillStatus::MoveAwayFromTarget(const CellStruct& targetCell, int desiredRange)
{
	if (!this->pTechno || desiredRange <= 0)
	{
		return;
	}

	TechnoTypeClass* type = this->pTechno->GetTechnoType();
	if (!type || !abstract_cast<FootClass*>(this->pTechno))
	{
		this->CancelPendingCast();
		return;
	}

	const CellStruct myCell = CellClass::Coord2Cell(this->pTechno->GetCoords());
	const int radius = desiredRange;
	CellStruct bestCell{};
	bool found = false;
	long long bestDistance = 0;

	for (CellSpreadEnumerator it(static_cast<size_t>(radius)); it; ++it)
	{
		const CellStruct offset = *it;
		if (std::abs(offset.X) != radius && std::abs(offset.Y) != radius)
		{
			continue;
		}

		CellStruct candidate = targetCell;
		candidate.X = static_cast<short>(targetCell.X + offset.X);
		candidate.Y = static_cast<short>(targetCell.Y + offset.Y);
		CellClass* cell = MapClass::Instance->TryGetCellAt(candidate);
		if (!cell || !cell->IsClearToMove(type->SpeedType, type->MovementZone, false, false, -1))
		{
			continue;
		}

		const CoordStruct pos = CellClass::Cell2Coord(candidate);
		const CoordStruct myPos = this->pTechno->GetCoords();
		const long long dx = static_cast<long long>(pos.X) - myPos.X;
		const long long dy = static_cast<long long>(pos.Y) - myPos.Y;
		const long long distance = dx * dx + dy * dy;
		if (!found || distance < bestDistance)
		{
			bestCell = candidate;
			bestDistance = distance;
			found = true;
		}
	}

	if (!found)
	{
		Debug::Log("[SkillMove] no standable cell at minrange+1 (%d)\n", radius);
		this->CancelPendingCast();
		return;
	}

	this->Pending.MoveCell = bestCell;
	this->Pending.Retreating = true;
	CellClass* pTargetCell = MapClass::Instance->GetCellAt(bestCell);
	if (pTargetCell)
	{
		this->Pending.IssuingCommand = true;
		this->pTechno->ClickedMission(Mission::Move, nullptr, pTargetCell, nullptr);
		this->Pending.IssuingCommand = false;
	}
	Debug::Log("[SkillMove] retreat to %d,%d (radius %d, from %d,%d)\n",
		bestCell.X, bestCell.Y, radius, myCell.X, myCell.Y);
}
void SkillStatus::ProcessPendingCast()
{
	if (!this->Pending.Active || !this->pTechno)
	{
		return;
	}

	SkillTypeData* data = SkillTypeRegistry::Get(this->Pending.SkillId);
	if (!data)
	{
		this->CancelPendingCast();
		return;
	}

	if (this->Pending.Kind == 2 && data->SpawnType.empty())
	{
		ObjectClass* target = this->Pending.Target.As_Object();
		if (!target || !target->IsAlive || target->InLimbo)
		{
			this->CancelPendingCast();
			return;
		}
		this->Pending.Cell = CellClass::Coord2Cell(target->GetCoords());
	}

	if (this->Pending.Cast.Timer > 0)
	{
		--this->Pending.Cast.Timer;

		this->TickStageRuntime(data, data->Cast, this->Pending.Cast, this->Pending.Target, this->Pending.Cell, true);

		if (this->Pending.Cast.Timer <= 0)
		{
			this->FinishStage(data, data->Cast, this->Pending.Cell,
				this->Pending.Target, true, true);
			this->QueueNext(data, this->Pending.Kind, this->Pending.Cell, this->Pending.Target);
			this->CancelPendingCast();
		}
		return;
	}
	if (this->Pending.Channel.Timer > 0)
	{
		--this->Pending.Channel.Timer;

		this->TickStageRuntime(data, data->Channel, this->Pending.Channel, this->Pending.Target, this->Pending.Cell, false);

		if (this->Pending.Channel.Timer <= 0)
		{
			const PendingCastData pending = this->Pending;
			this->FinishStage(data, data->Channel, pending.Cell,
				pending.Target, false, false);
			this->CancelPendingCast();
			this->StartCast(data, pending.Kind, pending.Cell, pending.Target, pending.AutoCast);
		}
		return;
	}
	if (this->Pending.Windup.Timer > 0)
	{
		this->TickStageRuntime(data, data->Windup, this->Pending.Windup, this->Pending.Target, this->Pending.Cell, false);

		if (--this->Pending.Windup.Timer > 0)
		{
			return;
		}

		const PendingCastData pending = this->Pending;
		this->FinishStage(data, data->Windup, pending.Cell,
			pending.Target, false, true);
		this->CancelPendingCast();
		if (!this->CanCast(pending.SkillId) || !this->Pay(data))
		{
			return;
		}
		this->StartChannel(data, pending.Kind, pending.Cell, pending.Target, pending.AutoCast);
		Debug::Log("[Skill] [%s] windup finished\n", data->ID.c_str());
		return;
	}

	if (this->Pending.RangeApproach)
	{
		if (!this->IsInRange(this->Pending.Cell, data->Range, data->MinRange))
		{
			return;
		}

		FootClass* foot = abstract_cast<FootClass*>(this->pTechno);
		if (!data->OpportunityFire)
		{
			if (foot)
			{
				foot->StopMoving();
			}
			if (!this->Pending.AutoCast)
			{
				this->pTechno->Guard();
			}
		}

		const PendingCastData pending = this->Pending;
		this->CancelPendingCast();
		this->ExecuteCast(pending.SkillId, pending.Kind, pending.Cell, pending.Target, pending.AutoCast);
		return;
	}

	if (this->Pending.EngineApproach)
	{
		if (this->IsTooClose(this->Pending.Cell, data->MinRange))
		{
			AbstractClass* target = this->Pending.Target.As_Object();
			if (!target)
			{
				target = MapClass::Instance->GetCellAt(this->Pending.Cell);
			}
			this->StartEngineApproach(target);
			return;
		}

		FootClass* foot = abstract_cast<FootClass*>(this->pTechno);
		if (!this->IsInRange(this->Pending.Cell, data->Range, data->MinRange))
		{
			return;
		}

		if (data->OpportunityFire)
		{
			// Battle-Fortress style: fire while still approaching.
			const PendingCastData pending = this->Pending;
			this->CancelPendingCast();
			this->ExecuteCast(pending.SkillId, pending.Kind, pending.Cell, pending.Target, pending.AutoCast);
			return;
		}

		if (foot && foot->Destination)
		{
			return;
		}

		if (foot)
		{
			foot->StopMoving();
		}

		const PendingCastData pending = this->Pending;
		this->CancelPendingCast();
		if (!pending.AutoCast)
		{
			this->pTechno->Guard();
		}
		this->ExecuteCast(pending.SkillId, pending.Kind, pending.Cell, pending.Target, pending.AutoCast);
		return;
	}

	if (this->Pending.Retreating && !this->IsTooClose(this->Pending.Cell, data->MinRange))
	{
		FootClass* foot = abstract_cast<FootClass*>(this->pTechno);
		if (foot && (foot->CurrentMission == Mission::Move || foot->Destination))
		{
			return;
		}
		this->Pending.Retreating = false;
	}

	if (this->Pending.Aiming)
	{
		if (this->IsTooClose(this->Pending.Cell, data->MinRange))
		{
			this->Pending.Aiming = false;
			FootClass* foot = abstract_cast<FootClass*>(this->pTechno);
			if (!this->Pending.Retreating || !foot || (foot->CurrentMission != Mission::Move && !foot->Destination))
			{
				this->MoveAwayFromTarget(this->Pending.Cell, data->MinRange + 1);
			}
			return;
		}

		if (!this->IsInRange(this->Pending.Cell, data->Range, data->MinRange))
		{
			this->Pending.Aiming = false;
			this->MoveToRange(this->Pending.Cell, data->Range);
			return;
		}

		this->UpdateAim(data, this->Pending.Kind, this->Pending.Cell, this->Pending.Target);
		if (!this->IsAimingReady(data, this->Pending.Kind, this->Pending.Cell, this->Pending.Target))
		{
			return;
		}

		const PendingCastData pending = this->Pending;
		this->CancelPendingCast();
		this->ExecuteCast(pending.SkillId, pending.Kind, pending.Cell, pending.Target, pending.AutoCast);
		return;
	}

	if (this->IsTooClose(this->Pending.Cell, data->MinRange))
	{
		FootClass* foot = abstract_cast<FootClass*>(this->pTechno);
		if (!this->Pending.Retreating || !foot || (foot->CurrentMission != Mission::Move && !foot->Destination))
		{
			this->MoveAwayFromTarget(this->Pending.Cell, data->MinRange + 1);
		}
		return;
	}

	if (this->IsInRange(this->Pending.Cell, data->Range, data->MinRange))
	{
		const PendingCastData pending = this->Pending;
		if (!pending.AutoCast)
		{
			this->pTechno->Guard();
		}
		this->CancelPendingCast();
		this->ExecuteCast(pending.SkillId, pending.Kind, pending.Cell, pending.Target, pending.AutoCast);
		return;
	}

	FootClass* foot = abstract_cast<FootClass*>(this->pTechno);
	if (!foot)
	{
		this->Pending.Retreating = false;
		this->MoveToRange(this->Pending.Cell, data->Range);
		return;
	}

	if (foot->CurrentMission == Mission::Stop || foot->CurrentMission == Mission::Guard)
	{
		this->Pending.Retreating = false;
		this->MoveToRange(this->Pending.Cell, data->Range);
	}
}
