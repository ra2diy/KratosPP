#include <cstdint>
#include <chrono>
namespace SkillPerf
{
	uint64_t UIRenderTicks = 0;
	uint64_t SelectionScanUnits = 0;
	uint64_t StatusUpdateCalls = 0;
	uint64_t StatusUpdateTicks = 0;
	uint64_t PanelBuilds = 0;
	uint64_t StatusUpdateUs = 0;
	uint64_t UIUpdateUs = 0;
	uint64_t DrawUs = 0;
}
#include <GameClasses.h>
#include "SkillStatus.h"
#include <Ext/Skill/SkillUI.h>
#include <Ext/Skill/CommandUI.h>
#include <Ext/Common/PlacementManager.h>
#include <Ext/Common/CommonStatus.h>
#include <Utilities/GeneralUtils.h>
#include <Ext/Helper/Status.h>

#include <algorithm>
#include <cstring>
#include <cmath>
#include <iterator>
#include <unordered_set>
#include <unordered_map>
#include <climits>
namespace SkillUiReport
{
	std::unordered_set<DWORD> MoneyWatchers;
	std::unordered_set<DWORD> LimboTimerWatchers;
}

#include <Helpers/Enumerators.h>

#include <HouseClass.h>
#include <BuildingClass.h>
#include <BuildingTypeClass.h>
#include <AnimTypeClass.h>
#include <FileSystem.h>
#include <Surface.h>
#include <ConvertClass.h>
#include <Ext/Helper/CastEx.h>

#include <Extension/TechnoExt.h>
#include <Extension/TechnoTypeExt.h>
#include <Extension/HouseExt.h>

#include <Ext/EffectType/Effect/CounterData.h>
#include <Ext/EffectType/Effect/CounterEffect.h>
#include <Ext/EffectType/Effect/VectorEffect.h>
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
	this->InvalidateWorkCache();
	static bool counterSubscribed = false;
	if (!counterSubscribed)
	{
		counterSubscribed = true;
		CounterChange::Subscribe(&SkillStatus::OnCounterChanged);
	}
	this->EnsureAmmoInitialized();
	this->LastLimbo = this->pTechno ? this->pTechno->InLimbo : false;
	SkillUIManager::RegisterGlobalUnit(this->pTechno);
	if (this->pTechno && this->pTechno->Owner)
	{
		SkillUIManager::NotifyHouseInventoryChanged(this->pTechno->Owner);
	}

	RebuildRuntimes();
}

void SkillStatus::ProcessRuntimeRemaining()
{
	for (auto& [skillId, runtime] : this->Runtimes)
	{
		SkillTypeData* data = runtime.Data ? runtime.Data : SkillTypeRegistry::Get(skillId);
		if (!data)
		{
			continue;
		}

		if (runtime.Cooldown > 0)
		{
			--runtime.Cooldown;
			if (runtime.Cooldown == 0)
			{
				this->ReportUiChange(skillId, SkillUiChangeKind::CooldownExpire,
					1, 0, "remaining");
			}
		}

		if (data->MaxCharges > 0)
		{
			if (runtime.ChargeCount >= data->MaxCharges)
			{
				runtime.RechargeTimer = 0;
			}
			else if (data->ChargeTime > 0)
			{
				if (runtime.RechargeTimer > 0)
				{
					--runtime.RechargeTimer;
				}
				if (runtime.RechargeTimer <= 0)
				{
					const int oldValue = runtime.ChargeCount;
					++runtime.ChargeCount;
					runtime.RechargeTimer = runtime.ChargeCount < data->MaxCharges
						? data->ChargeTime : 0;
					this->ReportUiChange(skillId, SkillUiChangeKind::ChargeGain,
						oldValue, runtime.ChargeCount, "remaining");
				}
			}
			else
			{
				runtime.RechargeTimer = 0;
			}
		}
	}
}

void SkillStatus::RefreshLimboTimerWatcher()
{
	if (!this->pTechno)
	{
		return;
	}
	bool hasTimer = false;
	for (const auto& [skillId, runtime] : this->Runtimes)
	{
		(void)skillId;
		if (runtime.Cooldown > 0 || runtime.RechargeTimer > 0)
		{
			hasTimer = true;
			break;
		}
	}
	if (hasTimer)
	{
		SkillUiReport::LimboTimerWatchers.insert(this->pTechno->UniqueID);
	}
	else
	{
		SkillUiReport::LimboTimerWatchers.erase(this->pTechno->UniqueID);
	}
}

bool SkillStatus::HasPendingWork() const
{
	if (this->WorkCacheValid)
	{
		return this->WorkCache;
	}
	this->WorkCache = this->ScanPendingWork();
	this->WorkCacheValid = true;
	return this->WorkCache;
}

void SkillStatus::InvalidateWorkCache() const
{
	this->WorkCacheValid = false;
}

bool SkillStatus::ScanPendingWork() const
{
	if (this->ActionActive || this->ActionOneShot
		|| this->Pending.Active
		|| !this->CastQueue.empty() || this->AutoCastEnabledCount > 0)
	{
		return true;
	}
	for (const auto& [skillId, runtime] : this->Runtimes)
	{
		const SkillTypeData* data = runtime.Data
			? runtime.Data : SkillTypeRegistry::Get(skillId);
		if (runtime.Cooldown > 0
			|| runtime.RechargeTimer > 0
			|| (data && data->MaxCharges > 0 && data->ChargeTime > 0
				&& runtime.ChargeCount < data->MaxCharges))
		{
			return true;
		}
	}
	for (const auto& [skillId, prod] : this->Productions)
	{
		if (prod.ProducingActive
			|| prod.State == SkillProductionState::OnHoldNoFunds
			|| prod.PendingPlace)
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

void SkillStatus::OnUnInit()
{
	// Object removal is owned by SkillUIManager::OnObjectUnInit, the single
	// object-lifecycle entry. RemoveUnit is idempotent for late notifications.
	TechnoScript::OnUnInit();
}

void SkillStatus::OnUpdate()
{
#ifdef _DEBUG
	++SkillPerf::StatusUpdateCalls;
#endif

	// Units without any granted skill have no cooldown, charge, production,
	// pending cast, or UI report to tick. Skip the entire frame body.
	if (!this->HasAnySkill())
	{
		return;
	}

	if (this->pTechno)
	{
		const bool limbo = this->pTechno->InLimbo;
		if (limbo != this->LastLimbo)
		{
			const bool oldLimbo = this->LastLimbo;
			this->LastLimbo = limbo;
			SkillUIManager::EnqueueSkillUiEvent(
				SkillUiEventType::UnitLimboChanged, this->pTechno,
				nullptr, nullptr, oldLimbo ? 1 : 0, limbo ? 1 : 0);
			SkillUIManager::NotifySelectionChanged();
		}
	}
	if (this->pTechno && this->Reported)
	{
		const int ammo = this->pTechno->Ammo;
		if (this->LastKnownAmmo == -2)
		{
			this->LastKnownAmmo = ammo;
		}
		else if (this->LastKnownAmmo != ammo)
		{
			const int oldAmmo = this->LastKnownAmmo;
			this->LastKnownAmmo = ammo;
			SkillStatus::OnAmmoChanged(this->pTechno, oldAmmo, ammo);
		}
	}
#ifdef _DEBUG
	const auto perfStart = std::chrono::steady_clock::now();
	auto perfFinish = [&]()
	{
		SkillPerf::StatusUpdateUs += static_cast<uint64_t>(
			std::chrono::duration_cast<std::chrono::microseconds>(
				std::chrono::steady_clock::now() - perfStart).count());
	};
#else
	auto perfFinish = []() {};
#endif
	if (this->pTechno && this->pTechno->InLimbo)
	{
		this->RefreshLimboTimerWatcher();
		perfFinish();
		return;
	}
	this->UpdateFactoryRuntime();

	if (!this->HasPendingWork())
	{
		this->RefreshLimboTimerWatcher();
		perfFinish();
		return;
	}
	this->InvalidateWorkCache();
	this->HoldInfantryFacing();
	this->ProcessRuntimeRemaining();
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
			&& (data->MaxCharges <= 0 || data->ChargeTime <= 0
				|| runtime.ChargeCount >= data->MaxCharges))
		{
			continue;
		}

#ifdef _DEBUG
		++SkillPerf::StatusUpdateTicks;
#endif
		if (runtime.AutoCastEnabled && runtime.AutoCastTimer > 0)
		{
			--runtime.AutoCastTimer;
		}
	}

	ProcessNext();
	UpdateProductions();
	ProcessPendingCast();
	ProcessAutoCast();
	this->RefreshLimboTimerWatcher();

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
	runtime.AutoCastEnabled = data->AutoCast && data->AutoCastDefaultEnabled;
	if (data->MaxCharges > 0)
	{
		runtime.ChargeCount = std::clamp(data->InitialCharges, 0, data->MaxCharges);
		runtime.RechargeTimer = runtime.ChargeCount < data->MaxCharges
			? data->ChargeTime : 0;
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

int SkillStatus::ReservedCharges(uint64_t skillId) const
{
	int count = 0;
	for (const QueuedCast& queued : this->CastQueue)
	{
		if (queued.SkillId == skillId)
		{
			count += std::max(1, queued.Remaining);
		}
	}
	return count;
}

int SkillStatus::GetQueuedCastCount(uint64_t skillId) const
{
	int count = 0;
	for (const QueuedCast& queued : this->CastQueue)
	{
		if (skillId == 0 || queued.SkillId == skillId)
		{
			count += std::max(1, queued.Remaining);
		}
	}
	return count;
}

int SkillStatus::GetQueueCapacity(const SkillTypeData* data) const
{
	if (!data)
	{
		return 0;
	}
	return std::max(0, General::Data()->QueueLimit);
}

bool SkillStatus::CanEnqueueCast(const SkillTypeData* data)
{
	if (!data || !data->Queueable || !this->pTechno
		|| !this->pTechno->IsAlive || this->pTechno->InLimbo
		|| IsProductionSkill(data) || !this->HasSkill(data->Id))
	{
		return false;
	}
	const int capacity = this->GetQueueCapacity(data);
	if (capacity <= 0)
	{
		return false;
	}
	this->EnsureRuntime(data);
	if (!this->CanCast(data->Id))
	{
		return false;
	}
	const bool hasSpace = this->GetQueuedCastCount() < capacity;
	const bool canReplace = std::any_of(this->CastQueue.begin(), this->CastQueue.end(),
		[&](const QueuedCast& queued) { return queued.SkillId == data->Id; });
	return hasSpace || canReplace;
}

bool SkillStatus::EnqueueCast(uint64_t skillId, uint8_t kind, CellStruct cell,
	TargetClass target, bool autoCast, CastQueueSource source)
{
	const SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data || !data->Queueable || !this->pTechno)
	{
		return false;
	}
	if (!this->CanEnqueueCast(data))
	{
		return false;
	}
	const int capacity = this->GetQueueCapacity(data);
	if (capacity <= 0)
	{
		return false;
	}
	this->EnsureRuntime(data);
	QueuedCast queued{};
	queued.SkillId = skillId;
	queued.Kind = kind;
	queued.Cell = cell;
	queued.Target = target;
	queued.AutoCast = autoCast;
	queued.Source = source;
	queued.TargetMode = data->NextTarget;
	queued.Delay = 0;
	queued.Remaining = 1;

	const bool hasSpace = this->GetQueuedCastCount() < capacity;
	if (hasSpace)
	{
		this->CastQueue.push_back(queued);
		this->CastQueueCursors[data->Id] = 0;
		this->InvalidateWorkCache();
		return true;
	}

	std::vector<size_t> matching{};
	for (size_t i = 0; i < this->CastQueue.size(); ++i)
	{
		if (this->CastQueue[i].SkillId == data->Id)
		{
			matching.push_back(i);
		}
	}
	if (matching.empty())
	{
		return false;
	}

	int& cursor = this->CastQueueCursors[data->Id];
	const size_t slot = matching[static_cast<size_t>(cursor) % matching.size()];
	this->CastQueue[slot] = queued;
	cursor = static_cast<int>((static_cast<size_t>(cursor) + 1) % matching.size());
	this->InvalidateWorkCache();
	return true;
}

void SkillStatus::QueueNext(const SkillTypeData* data, uint8_t targetKind,
	CellStruct cell, TargetClass target)
{
	if (!data || data->NextSkill.empty() || !this->pTechno)
	{
		return;
	}

	const uint64_t nextId = SkillTypeRegistry::GetId(data->NextSkill);
	SkillTypeData* next = SkillTypeRegistry::Get(nextId);
	if (!next)
	{
		return;
	}

	const int limit = General::Data()->QueueLimit;
	const int available = limit - this->GetQueuedCastCount();
	if (available <= 0)
	{
		return;
	}

	QueuedCast queued{};
	queued.SkillId = nextId;
	queued.Kind = targetKind;
	queued.Cell = cell;
	queued.Target = target;
	queued.AutoCast = true;
	queued.Source = CastQueueSource::Next;
	queued.TargetMode = data->NextTarget;
	queued.Delay = std::max(0, data->NextDelay);
	queued.Remaining = std::min(std::max(1, data->NextCount), available);
	this->CastQueue.push_back(queued);
	this->InvalidateWorkCache();
}

void SkillStatus::ProcessNext()
{
	if (this->CastQueue.empty() || this->Pending.Active)
	{
		return;
	}
	if (SkillUIManager::Instance.PlacementMode)
	{
		return;
	}

	QueuedCast& front = this->CastQueue.front();
	if (front.Delay > 0)
	{
		--front.Delay;
		return;
	}

	SkillTypeData* next = SkillTypeRegistry::Get(front.SkillId);
	if (!next || !this->pTechno)
	{
		this->CastQueue.pop_front();
		return;
	}

	if (front.Kind == 2)
	{
		ObjectClass* target = front.Target.As_Object();
		if (!target || !target->IsAlive || target->InLimbo)
		{
			this->ClearEngineTarget(true);
			this->CastQueue.pop_front();
			return;
		}
	}

	this->EnsureRuntime(next);

	if (IsProductionSkill(next))
	{
		const uint64_t skillId = front.SkillId;
		this->CastQueue.pop_front();
		if (!this->HasProductionOrder(skillId) && this->GetProductionReadyCount(skillId) == 0)
		{
			this->StartProduction(skillId);
		}
		return;
	}

	if (!this->CanCast(front.SkillId))
	{
		if (next->MaxCharges > 0)
		{
			auto runtime = this->Runtimes.find(front.SkillId);
			if (runtime != this->Runtimes.end() && runtime->second.ChargeCount <= 0)
			{
				this->CastQueue.clear();
				this->InvalidateWorkCache();
			}
		}
		return;
	}

	QueuedCast queued = front;
	const uint64_t admissionBefore = this->CastAdmissionSerial;
	bool admitted = false;

	if (next->Type == SkillType::Self)
	{
		this->RequestCast(queued.SkillId, 0,
			CellClass::Coord2Cell(this->pTechno->GetCoords()),
			TargetClass(this->pTechno), queued.AutoCast);
	}

	else if (next->Type == SkillType::Target)
	{
		if (queued.TargetMode == SkillNextTarget::Self)
		{
			this->RequestCast(queued.SkillId, 2,
				CellClass::Coord2Cell(this->pTechno->GetCoords()),
				TargetClass(this->pTechno), queued.AutoCast);
		}
		else if (queued.TargetMode == SkillNextTarget::Retarget && queued.Source == CastQueueSource::Next)
		{
			SkillRuntime* nextRuntime = this->GetRuntime(queued.SkillId);
			if (nextRuntime && nextRuntime->AutoCastEnabled)
			{
				admitted = true;
			}
			else
			{
				std::vector<TechnoClass*> casters{ this->pTechno };
				SkillUIManager::RequestPlayerTargeting(
					queued.SkillId, next->AllowGround ? 3 : 2, casters);
				admitted = SkillUIManager::Instance.Targeting;
			}
		}
		else if (queued.Kind != 0)
		{
			this->RequestCast(queued.SkillId, queued.Kind, queued.Cell, queued.Target, queued.AutoCast);
		}
	}

	if (this->CastAdmissionSerial != admissionBefore || this->Pending.Active)
	{
		admitted = true;
	}
	if (admitted)
	{
		this->CastQueue.erase(this->CastQueue.begin());
		if (queued.Remaining > 1)
		{
			QueuedCast remaining = queued;
			--remaining.Remaining;
			this->CastQueue.push_front(remaining);
		}
	}
	else
	{
		this->CastQueue.clear();
		this->InvalidateWorkCache();
	}
}

void SkillStatus::ProcessAutoCast()
{
	if (!this->pTechno || this->Pending.Active || this->AutoCastEnabledCount <= 0)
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

		if (IsProductionSkill(data))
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
		if (data->Type == SkillType::Target && !this->IsValidTarget(skillId, target))
		{
			return;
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
void SkillStatus::OnPut(CoordStruct* pCoords, DirType faceDir)
{
	if (this->pTechno)
	{
		this->LastLimbo = false;
		SkillUIManager::RegisterGlobalUnit(this->pTechno);
		SkillUIManager::EnqueueSkillUiEvent(
			SkillUiEventType::UnitLimboChanged, this->pTechno,
			nullptr, nullptr, 0, 0);
	}
	TechnoScript::OnPut(pCoords, faceDir);
}

void SkillStatus::OnRemove()
{
	SkillUiReport::MoneyWatchers.erase(this->pTechno->UniqueID);
	if (this->pTechno)
	{
		this->LastLimbo = true;
		SkillUIManager::EnqueueSkillUiEvent(
			SkillUiEventType::UnitLimboChanged, this->pTechno,
			nullptr, nullptr, 0, 1);
	}
	TechnoScript::OnRemove();
}

namespace
{
	bool IsLiveAnim(AnimClass* pAnim)
	{
		if (!pAnim || !AnimClass::Array)
		{
			return false;
		}
		for (int i = 0; i < AnimClass::Array->Count; ++i)
		{
			if (AnimClass::Array->Items[i] == pAnim)
			{
				return true;
			}
		}
		return false;
	}

	CellClass* ResolveFactoryRallyCell(BuildingClass* factory)
	{
		if (!factory)
		{
			return nullptr;
		}
		AbstractClass* focus = factory->Focus;
		CellClass* rallyCell = abstract_cast<CellClass*>(focus);
		if (!rallyCell && focus)
		{
			rallyCell = MapClass::Instance->TryGetCellAt(focus->GetCoords());
		}
		return rallyCell;
	}

	void ApplyFactoryAnimOwner(AnimClass* pAnim, BuildingClass* factory, CellClass* pCell)
	{
		if (!pAnim || !factory)
		{
			return;
		}
		pAnim->SetOwnerObject(factory);
		if (factory->Owner)
		{
			const int colorIndex = std::clamp(factory->Owner->ColorSchemeIndex, 0, 15);
			ColorScheme* scheme = ColorScheme::Array->Items[colorIndex];
			if (scheme && scheme->LightConvert)
			{
				pAnim->LightConvert = scheme->LightConvert;
				pAnim->LightConvertIndex = colorIndex;
			}
		}
		if (pCell)
		{
			pAnim->TintColor = std::clamp(
				static_cast<int>(pCell->Intensity_Normal), 0, 2000);
		}
	}

	void CreateCellAnim(BuildingClass* factory, CellClass* pCell,
		const std::string& animName)
	{
		if (!pCell || animName.empty())
		{
			return;
		}
		AnimTypeClass* animType = AnimTypeClass::Find(animName.c_str());
		if (!animType)
		{
			return;
		}
		AnimClass* pAnim = GameCreate<AnimClass>(animType,
			pCell->GetCoordsWithBridge(), 0, 1, 0x600, 0);
		ApplyFactoryAnimOwner(pAnim, factory, pCell);
	}

	void CreateRallyPointAnim(BuildingClass* factory, CellClass* rallyCell,
		const std::string& animName)
	{
		CreateCellAnim(factory, rallyCell, animName);
	}

	AnimClass* CreateFactoryDoorAnim(BuildingClass* factory, const FactoryAnimData& animData)
	{
		if (!factory || !animData.IsValid())
		{
			return nullptr;
		}
		const std::string& animName = (!factory->IsGreenHP() && !animData.AnimDamaged.empty())
			? animData.AnimDamaged : animData.Anim;
		AnimTypeClass* animType = AnimTypeClass::Find(animName.c_str());
		if (!animType)
		{
			return nullptr;
		}
		AnimClass* pAnim = GameCreate<AnimClass>(animType,
			factory->GetRenderCoords(), 0, 1, 0x600, animData.ZAdjust);
		if (pAnim)
		{
			pAnim->IsBuildingAnim = true;
			pAnim->ZAdjust = animData.ZAdjust;
			pAnim->YSortAdjust = animData.YSort;
			ApplyFactoryAnimOwner(pAnim, factory, factory->GetCell());
		}
		return pAnim;
	}

	void StopFactoryDoorAnims(SkillStatus::FactoryDoorRuntime& runtime)
	{
		if (IsLiveAnim(runtime.UnderAnim))
		{
			runtime.UnderAnim->UnInit();
		}
		runtime.UnderAnim = nullptr;
		if (IsLiveAnim(runtime.OverAnim))
		{
			runtime.OverAnim->UnInit();
		}
		runtime.OverAnim = nullptr;
	}


	TechnoClass* FindTechnoById(DWORD id)
	{
		if (!TechnoClass::Array)
		{
			return nullptr;
		}
		for (int i = 0; i < TechnoClass::Array->Count; ++i)
		{
			TechnoClass* pTechno = TechnoClass::Array->Items[i];
			if (pTechno && pTechno->UniqueID == id)
			{
				return pTechno;
			}
		}
		return nullptr;
	}

	BuildingClass* FindBuildingById(DWORD id)
	{
		if (!BuildingClass::Array)
		{
			return nullptr;
		}
		for (int i = 0; i < BuildingClass::Array->Count; ++i)
		{
			BuildingClass* pBuilding = BuildingClass::Array->Items[i];
			if (pBuilding && pBuilding->UniqueID == id)
			{
				return pBuilding;
			}
		}
		return nullptr;
	}

	void MarkFactoryDirty(BuildingClass* factory)
	{
		if (!factory || !factory->Type || !TacticalClass::Instance)
		{
			return;
		}
		RectangleStruct bounds{ -64, -96, 128, 128 };
		if (SHPStruct* image = factory->Type->GetImage())
		{
			bounds = image->GetFrameBounds(0);
		}
		const Point2D pos = TacticalClass::Instance->CoordsToClient(factory->GetRenderCoords());
		const RectangleStruct area{ pos.X + bounds.X, pos.Y + bounds.Y,
			bounds.Width, bounds.Height };
		TacticalClass::Instance->RegisterDirtyArea(area, false);
	}
}

void SkillStatus::Clean()
{
	// Clean runs from ComponentPool::Acquire before _extData is attached.
	// pTechno is a property that dereferences _extData, so it must be guarded.
	if (this->_extData)
	{
		SkillUiReport::LimboTimerWatchers.erase(this->pTechno->UniqueID);
	}
	this->InvalidateWorkCache();
	TechnoScript::Clean();
	this->CancelPendingCast(false);

	this->Runtimes.clear();
	this->RuntimesInitialized = false;
	this->GrantedCommandSets.clear();
	this->SkillEffectStacks.clear();
	this->CommandSetEffectStacks.clear();
	this->NextEffectStackSequence = 1;
	for (auto& [factoryId, runtime] : this->FactoryDoors)
	{
		if (BuildingClass* pFactory = FindBuildingById(factoryId))
		{
			if (AnimClass* pIdle = pFactory->GetAnim(BuildingAnimSlot::Idle))
			{
				pIdle->Invisible = false;
			}
		}
		StopFactoryDoorAnims(runtime);
	}
	this->FactoryDoors.clear();
	this->FactoryRuntimes.clear();
	this->FactoryPendingSpawns.clear();
	this->Productions.clear();
	this->ProductionQueues.clear();
	this->Pending = {};
	this->PendingReadyProduction = 0;

	this->CastQueue.clear();
	this->CastQueueCursors.clear();

	this->ActionElapsed = 0;
	this->ActionStartFrame = 0;
	this->ActionFramesPerFacing = 0;
	this->ActionFacings = 0;
	this->ActionCountFrames = 0;
	this->ActionFacingMultiplier = 0;
	this->ActionFrameRate = 1;
	this->ActionActive = false;
	this->ActionSHP = false;
	this->ActionLoop = false;
	this->ActionOneShot = false;
	this->ActionOneShotTimer = 0;
	this->ActionLoopTimer = 0;
	this->ActionLoopInterval = 0;

	this->LastKnownAmmo = -2;
	this->Reported = false;
	this->AutoCastEnabledCount = 0;
	this->LastLimbo = false;
}

void SkillStatus::RebuildRuntimes()
{
	this->InvalidateWorkCache();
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
	this->RefreshLimboTimerWatcher();
}

void SkillStatus::RebindAfterLoad()
{
	this->InvalidateWorkCache();
	this->RuntimesInitialized = !this->Runtimes.empty();
	this->AutoCastEnabledCount = 0;
	for (auto& [skillId, runtime] : this->Runtimes)
	{
		runtime.Data = SkillTypeRegistry::Get(skillId);
		if (runtime.AutoCastEnabled)
		{
			++this->AutoCastEnabledCount;
		}
	}
	this->UpdateCostWatchers();
	this->RefreshLimboTimerWatcher();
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
int SkillStatus::GetProductionQueueRemainingTime(const std::string& queueName) const
{
	int remaining = 0;
	for (const auto& [skillId, prod] : this->Productions)
	{
		const SkillTypeData* data = SkillTypeRegistry::Get(skillId);
		if (!data || data->QueueName != queueName || !prod.ProducingActive)
		{
			continue;
		}
		const int duration = prod.TotalSteps > 0
			? prod.TotalSteps : this->GetProductionDuration(skillId);
		remaining += std::max(0, duration - prod.Progress);
	}
	auto it = this->ProductionQueues.find(queueName);
	if (it == this->ProductionQueues.end())
	{
		return remaining;
	}
	for (uint64_t queued : it->second)
	{
		remaining += std::max(0, this->GetProductionDuration(queued));
	}
	return remaining;
}

static int ComputeProductionTotalSteps(const SkillTypeData* data, HouseClass* owner);

bool SkillStatus::HasPausedProduction(const std::string& queueName) const
{
	for (const auto& [skillId, prod] : this->Productions)
	{
		const SkillTypeData* data = SkillTypeRegistry::Get(skillId);
		if (data && data->QueueName == queueName
			&& (prod.State == SkillProductionState::OnHoldManual
				|| prod.State == SkillProductionState::OnHoldNoFunds))
		{
			return true;
		}
	}
	return false;
}

int SkillStatus::GetProductionProgress(uint64_t skillId) const
{
	auto it = this->Productions.find(skillId);
	return it == this->Productions.end() ? 0 : it->second.Progress;
}

int SkillStatus::GetProductionDuration(uint64_t skillId) const
{
	auto it = this->Productions.find(skillId);
	if (it != this->Productions.end() && it->second.TotalSteps > 0
		&& it->second.State != SkillProductionState::Idle)
	{
		return it->second.TotalSteps;
	}
	const SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	return ComputeProductionTotalSteps(data, nullptr);
}

void SkillStatus::PlayFailFeedback(const SkillTypeData* data)
{
	if (!data)
	{
		return;
	}
	if (!data->FailEva.empty())
	{
		VoxClass::Play(data->FailEva.c_str());
		return;
	}
	if (data->FailSound.empty())
	{
		return;
	}
	const int index = VocClass::FindIndex(data->FailSound.c_str());
	if (index >= 0)
	{
		VocClass::PlayGlobal(index, 0x2000, 1.0f);
	}
}

void SkillStatus::PlayEVA(const char* name)
{
	if (this->pTechno && this->pTechno->Owner
		&& this->pTechno->IsOwnedByCurrentPlayer)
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


	return std::max(1, frames);
}

static int ComputeProductionTotalSteps(const SkillTypeData* data, HouseClass* owner)
{
	if (!data)
	{
		return 0;
	}
	int totalSteps = data->ProductionDuration;
	if (data->ProductionDurationGlobal)
	{
		BuildingTypeClass* outputType = nullptr;
		const std::string& directType = ResolveProductionBuildingType(data);
		if (!directType.empty())
		{
			outputType = BuildingTypeClass::Find(directType.c_str());
		}
		if (!outputType && !data->NextSkill.empty())
		{
			const SkillTypeData* next = SkillTypeRegistry::Get(
				SkillTypeRegistry::GetId(data->NextSkill));
			const std::string& nextType = ResolveProductionBuildingType(next);
			if (!nextType.empty())
			{
				outputType = BuildingTypeClass::Find(nextType.c_str());
			}
		}
		totalSteps = GetGlobalBuildingBuildTime(outputType, owner);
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
	return std::max(1, totalSteps);
}

void SkillStatus::StartProduction(uint64_t skillId)
{
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data || !IsProductionSkill(data) || !this->pTechno)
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
	prod.TotalSteps = ComputeProductionTotalSteps(data, this->pTechno->Owner);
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
		0, 1, "start-production", false);

}

void SkillStatus::AddProductionOrder(uint64_t skillId, bool announce)
{
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data)
	{
		return;
	}

	const bool firstOrder = this->GetProductionOrderCount(skillId) == 0
		&& !this->IsProductionActive(skillId)
		&& this->GetProductionReadyCount(skillId) == 0;

	if (this->EvaluateAvailability(data) != SkillAvailability::Available)
	{
		if (announce)
		{
		}
		return;
	}

	if (data->MaxCharges > 0)
	{
		SkillRuntime* runtime = this->GetRuntime(skillId);
		const int outstanding = this->GetProductionReadyCount(skillId)
			+ this->GetProductionOrderCount(skillId)
			+ (this->IsProductionActive(skillId) ? 1 : 0);

		if (!runtime || runtime->ChargeCount <= 0
			|| outstanding >= runtime->ChargeCount)
		{
			if (announce)
			{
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

		return;
	}
auto it = this->Productions.find(skillId);
	if (it == this->Productions.end())
	{
		this->StartProduction(skillId);
		if (firstOrder && this->IsProductionActive(skillId))
		{
			this->PlayEVA("EVA_Building");
		}
		return;
	}

	if (it->second.State == SkillProductionState::Idle
		|| (it->second.State == SkillProductionState::Ready && !it->second.ProducingActive))
	{
		this->StartProduction(skillId);
		if (firstOrder && this->IsProductionActive(skillId))
		{
			this->PlayEVA("EVA_Building");
		}
		return;
	}

	this->ProductionQueues[data->QueueName].push_back(skillId);
	this->ReportUiChange(skillId, SkillUiChangeKind::QueueChange,
		0, 1, "queue");

}
void SkillStatus::SuspendProduction(uint64_t skillId, bool manual)
{
	auto it = this->Productions.find(skillId);
	if (it == this->Productions.end())
	{
		return;
	}
	auto& prod = it->second;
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
}
bool SkillStatus::RequestPlaceProduction(uint64_t skillId, const CellStruct& cell)
{
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	auto it = this->Productions.find(skillId);
	if (!data || it == this->Productions.end()
		|| it->second.ReadyCount <= 0)
	{
		return false;
	}
	if (!this->CanCastByDesignators(skillId, cell, true))
	{
		return false;
	}

	if (data->Range <= 0
		|| this->IsInRangeForSkill(data, cell, data->Range, data->MinRange))
	{
		it->second.PendingPlace = false;
		return this->PlaceProductionAt(skillId, cell);
	}

	if (!abstract_cast<FootClass*>(this->pTechno))
	{
		it->second.PendingPlace = false;
		it->second.PendingPlaceCell = {};

		return false;
	}
	it->second.PendingPlaceCell = cell;
	it->second.PendingPlace = true;
	this->MoveToRange(cell, data->Range);

	return false;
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
	const uint64_t owner = this->PendingReadyProduction;
	this->PendingReadyProduction = 0;
	if (nextSkillId == 0)
	{
		return;
	}

	auto consume = [&](uint64_t productionId, ProductionRuntime& prod)
	{
		--prod.ReadyCount;
		this->ReportUiChange(productionId, SkillUiChangeKind::ProductionPlace,
			prod.ReadyCount + 1, prod.ReadyCount, "consume-ready");
		if (SkillTypeData* productionData = SkillTypeRegistry::Get(productionId))
		{
			this->ConsumeCharge(productionData, "consume-ready");
		}
		if (prod.ReadyCount <= 0 && !prod.ProducingActive)
		{
			prod.State = SkillProductionState::Idle;
		}
	};

	if (owner != 0)
	{
		auto it = this->Productions.find(owner);
		if (it == this->Productions.end() || it->second.ReadyCount <= 0
			|| it->second.ReadyNextSkill != nextSkillId)
		{
			Debug::Log("[Skill] ReadyNext mismatch owner=%llu next=%llu\n",
				static_cast<unsigned long long>(owner),
				static_cast<unsigned long long>(nextSkillId));
			return;
		}
		consume(owner, it->second);
		return;
	}

	for (auto& [productionId, prod] : this->Productions)
	{
		if (prod.ReadyCount > 0 && prod.ReadyNextSkill == nextSkillId)
		{
			consume(productionId, prod);
			return;
		}
	}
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
	if (!this->CanCastByDesignators(skillId, cell, true))
	{
		return false;
	}
	const std::string& buildingType = ResolveProductionBuildingType(data);
	if (buildingType.empty())
	{
		return false;
	}

	BuildingTypeClass* type = BuildingTypeClass::Find(buildingType.c_str());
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

		return false;
	}


	const bool killOccupying = data->Cast.KillOccupying;
	FoundationPreview preview{};
	if (!PlacementManager::PreviewFoundation(
		type, pCell->GetCoordsWithBridge(), nullptr, preview,
		data->Cast.SpawnOnTerrains))
	{

		return false;
	}
	if (!preview.TerrainOrOverlayCells.empty()
		|| (!killOccupying && !preview.BuildingCells.empty()))
	{

		return false;
	}
	for (const CellStruct& footprintCell : preview.Cells)
	{
		if (!IsLandAllowed(data, footprintCell))
		{
			return false;
		}
	}

	// Actual placement is GiftBox PutBuilding; units are moved by ClearFoundation.
	CellStruct previewAnchor = pCell->MapCoords;
	bool deferred = false;
	TechnoClass* created = CreateAndPutTechno(
		type, this->pTechno->Owner, pCell->GetCoordsWithBridge(), pCell,
		false, killOccupying, nullptr, &deferred, &previewAnchor,
		false, data->Cast.PlacementWaitFrames);

	BuildingClass* building = abstract_cast<BuildingClass*>(created);
	if (!building)
	{
		return false;
	}

	if (!data->ProductionAttachEffects.empty())
	{
		if (AttachEffect* ae = GetAEManager<TechnoExt>(building))
		{
			ae->Attach(data->ProductionAttachEffects, {}, false,
				this->pTechno, this->pTechno->Owner, CoordStruct::Empty, -1, false, data->Id);
		}
	}

	if (deferred)
	{
		const bool callbackReady = PlacementManager::SetCallbacks(building,
			[this, skillId](BuildingClass*)
			{
				this->FinalizePlacedProduction(skillId);
			},
			[skillId](BuildingClass* failed)
			{
				if (failed && failed->InLimbo)
				{
					failed->UnInit();
				}
			}, this->pTechno);
		if (!callbackReady)
		{
			return false;
		}
		return true;
	}

	this->FinalizePlacedProduction(skillId);
	return true;
}

bool SkillStatus::StartFactoryProduction(uint64_t skillId, const SkillTypeData* data, ProductionRuntime& prod)
{
	auto fail = [&]() -> bool
	{
		prod.ProducingActive = false;
		prod.State = SkillProductionState::Idle;
		this->ReportUiChange(skillId, SkillUiChangeKind::QueueChange, 1, 0, "factory-failed");
		this->StartNextInQueue(data->QueueName);
		return false;
	};

	if (!data || !this->pTechno || !this->pTechno->Owner)
	{
		return fail();
	}
	BuildingClass* factory = abstract_cast<BuildingClass*>(this->pTechno);
	if (!factory || data->Factory.UnitType.empty())
	{
		return fail();
	}
	TechnoTypeClass* type = TechnoTypeClass::Find(data->Factory.UnitType.c_str());
	if (!type || type->WhatAmI() == AbstractType::BuildingType)
	{
		return fail();
	}

	const CellStruct spawn = factory->GetMapCoords() + data->Factory.SpawnCell;
	CellClass* spawnCell = MapClass::Instance->TryGetCellAt(spawn);
	if (!spawnCell)
	{
		return fail();
	}

	CreateCellAnim(factory, spawnCell, data->Factory.CreatePointAnim);

	if (data->Factory.SpawnInitialDelay > 0)
	{
		FactoryPendingSpawn pending{};
		pending.SkillId = skillId;
		pending.FactoryId = factory->UniqueID;
		pending.SpawnCell = spawn;
		pending.Delay = data->Factory.SpawnInitialDelay;
		this->FactoryPendingSpawns.push_back(pending);
		prod.ProducingActive = false;
		prod.State = SkillProductionState::Idle;
		this->StartNextInQueue(data->QueueName);
		return true;
	}

	if (!this->SpawnFactoryUnit(skillId, data, factory, spawnCell))
	{
		return fail();
	}

	prod.ProducingActive = false;
	prod.State = SkillProductionState::Idle;
	this->StartNextInQueue(data->QueueName);
	return true;
}

bool SkillStatus::SpawnFactoryUnit(uint64_t skillId, const SkillTypeData* data,
	BuildingClass* factory, CellClass* spawnCell)
{
	if (!data || !factory || !spawnCell)
	{
		return false;
	}
	TechnoTypeClass* type = TechnoTypeClass::Find(data->Factory.UnitType.c_str());
	if (!type || type->WhatAmI() == AbstractType::BuildingType)
	{
		return false;
	}

	CellClass* rallyCell = ResolveFactoryRallyCell(factory);
	const bool createAtRally = data->Factory.CreateAtRally && rallyCell;
	CellClass* placementCell = createAtRally ? rallyCell : spawnCell;

	TechnoClass* created = CreateAndPutTechno(type, factory->Owner,
		placementCell->GetCoordsWithBridge(), placementCell,
		true, false, nullptr, nullptr, nullptr, true, 0);
	FootClass* unit = abstract_cast<FootClass*>(created);
	if (!unit)
	{
		if (created)
		{
			created->UnInit();
		}
		return false;
	}

	if (data->Factory.SpawnFacing >= 0)
	{
		const DirStruct facing(static_cast<DirType>(
			static_cast<unsigned char>(data->Factory.SpawnFacing)));
		unit->PrimaryFacing.SetCurrent(facing);
		if (unit->HasTurret())
		{
			unit->SecondaryFacing.SetCurrent(facing);
		}
	}

	if (!data->Factory.AttachEffects.empty())
	{
		if (AttachEffect* ae = GetAEManager<TechnoExt>(unit))
		{
			ae->Attach(data->Factory.AttachEffects, {}, false,
				factory, factory->Owner, CoordStruct::Empty, -1, false, data->Id);
		}
	}

	if (createAtRally)
	{
		unit->SetFocus(factory->Focus);

		this->TriggerFactoryDoor(factory, skillId, data);
		CreateRallyPointAnim(factory, rallyCell, data->Factory.RallyPointAnim);
		this->InvalidateWorkCache();
		this->PlayEVA("EVA_UnitReady");
		Debug::Log("[FactoryProduction] spawn-at-rally this=%p skill=%llu unit=%s factory=%s\n",
			this, static_cast<unsigned long long>(skillId), type->ID, factory->Type->ID);
		return true;
	}

	CoordStruct exitCoords = unit->GetCoords() + data->Factory.ExitFLH;
	const bool onBridge = unit->OnBridge;
	unit->UpdatePlacement(PlacementType::Remove);
	unit->OnBridge = onBridge;
	unit->SetDestination(nullptr, false);
	unit->StopMoving();

	SkillFactoryDoor door = data->Factory.Door;
	if (door == SkillFactoryDoor::Auto)
	{
		door = type->JumpJet ? SkillFactoryDoor::Air : SkillFactoryDoor::Ground;
	}

	FactoryRuntime runtime{};
	runtime.SkillId = skillId;
	runtime.UnitId = unit->UniqueID;
	runtime.FactoryId = factory->UniqueID;
	runtime.Elapsed = 0;
	runtime.MoveTime = std::max(0, data->Factory.MoveTime);
	runtime.MoveToExit = data->Factory.MoveToExit;
	runtime.StartCoords = unit->GetCoords();
	runtime.TargetCoords = exitCoords;
	runtime.ArcHeight = data->Factory.ArcHeight;
	runtime.ArcPeakPercent = data->Factory.ArcPeakPercent / 100.0;
	if (runtime.ArcPeakPercent <= 0.0 || runtime.ArcPeakPercent >= 1.0)
	{
		runtime.ArcPeakPercent = 0.5;
	}
	runtime.Active = true;
	this->FactoryRuntimes[runtime.UnitId] = runtime;

	this->TriggerFactoryDoor(factory, skillId, data);
	this->InvalidateWorkCache();
	this->PlayEVA("EVA_UnitReady");
	Debug::Log("[FactoryProduction] spawn this=%p skill=%llu unit=%s factory=%s move=%d door=%d\n",
		this,
		static_cast<unsigned long long>(skillId), type->ID, factory->Type->ID,
		std::max(0, data->Factory.MoveTime), static_cast<int>(door));
	return true;
}

void SkillStatus::UpdateFactoryPendingSpawns()
{
	for (auto it = this->FactoryPendingSpawns.begin(); it != this->FactoryPendingSpawns.end();)
	{
		FactoryPendingSpawn& pending = *it;
		++pending.Elapsed;
		if (pending.Elapsed < pending.Delay)
		{
			++it;
			continue;
		}

		const SkillTypeData* data = SkillTypeRegistry::Get(pending.SkillId);
		BuildingClass* factory = FindBuildingById(pending.FactoryId);
		if (data && factory && factory->IsAlive && !factory->InLimbo)
		{
			CellClass* spawnCell = MapClass::Instance->TryGetCellAt(pending.SpawnCell);
			if (spawnCell)
			{
				this->SpawnFactoryUnit(pending.SkillId, data, factory, spawnCell);
			}
		}
		it = this->FactoryPendingSpawns.erase(it);
		this->InvalidateWorkCache();
	}
}

void SkillStatus::UpdateFactoryUnitRuntimes()
{
	for (auto it = this->FactoryRuntimes.begin(); it != this->FactoryRuntimes.end();)
	{
		FactoryRuntime& runtime = it->second;
		FootClass* unit = abstract_cast<FootClass*>(
			FindTechnoById(runtime.UnitId));
		BuildingClass* factory = FindBuildingById(runtime.FactoryId);
		if (!unit || !factory || !unit->IsAlive || unit->InLimbo
			|| !factory->IsAlive || factory->InLimbo)
		{
			if (factory)
			{
				factory->MarkForRedraw();
				MarkFactoryDirty(factory);
			}
			it = this->FactoryRuntimes.erase(it);
			this->InvalidateWorkCache();
			continue;
		}

		++runtime.Elapsed;
		const int duration = std::max(1, runtime.MoveTime);
		const int step = std::min(runtime.Elapsed, duration);
		const double t = static_cast<double>(step) / duration;
		const bool onBridge = unit->OnBridge;

		if (runtime.MoveToExit)
		{
			CoordStruct pos = runtime.StartCoords;
			pos.X += static_cast<int>((runtime.TargetCoords.X - runtime.StartCoords.X) * t);
			pos.Y += static_cast<int>((runtime.TargetCoords.Y - runtime.StartCoords.Y) * t);
			pos.Z += static_cast<int>((runtime.TargetCoords.Z - runtime.StartCoords.Z) * t);
			pos.Z += static_cast<int>(VectorEffect::CalcArcOffsetAt(
				runtime.ArcHeight, runtime.ArcPeakPercent, t));
			unit->SetLocation(pos);
			unit->OnBridge = onBridge;

			if (step < duration)
			{
				++it;
				continue;
			}

			unit->SetLocation(runtime.TargetCoords);
			unit->OnBridge = onBridge;
		}
		else if (step < duration)
		{
			++it;
			continue;
		}

		unit->UpdatePlacement(PlacementType::Put);

		AbstractClass* focus = factory->Focus;
		CellClass* rallyCell = abstract_cast<CellClass*>(focus);
		if (!rallyCell && focus)
		{
			rallyCell = MapClass::Instance->TryGetCellAt(focus->GetCoords());
		}
		if (rallyCell)
		{
			unit->SetFocus(focus);
			unit->SetDestination(rallyCell, true);
			unit->QueueMission(Mission::Move, true);
		}
		if (const SkillTypeData* skillData = SkillTypeRegistry::Get(runtime.SkillId))
		{
			CreateRallyPointAnim(factory, rallyCell, skillData->Factory.RallyPointAnim);
		}

		factory->MarkForRedraw();
		MarkFactoryDirty(factory);
		it = this->FactoryRuntimes.erase(it);
		this->InvalidateWorkCache();
	}
}

void SkillStatus::StopFactoryProduction(uint64_t skillId)
{
	bool changed = false;
	for (auto it = this->FactoryRuntimes.begin(); it != this->FactoryRuntimes.end();)
	{
		if (it->second.SkillId != skillId)
		{
			++it;
			continue;
		}
		if (BuildingClass* factory = FindBuildingById(it->second.FactoryId))
		{
			factory->MarkForRedraw();
			MarkFactoryDirty(factory);
		}
		it = this->FactoryRuntimes.erase(it);
		changed = true;
	}
	if (changed)
	{
		this->InvalidateWorkCache();
	}
}

void SkillStatus::TriggerFactoryDoor(BuildingClass* factory, uint64_t skillId,
	const SkillTypeData* data)
{
	if (!factory || !data)
	{
		return;
	}

	FactoryDoorRuntime oldRuntime{};
	bool hadExisting = false;
	const DWORD factoryId = factory->UniqueID;
	auto existing = this->FactoryDoors.find(factoryId);
	if (existing != this->FactoryDoors.end())
	{
		oldRuntime = existing->second;
		hadExisting = true;
	}

	FactoryDoorRuntime runtime{};
	runtime.FactoryId = factoryId;
	runtime.SkillId = skillId;
	runtime.Elapsed = 0;
	runtime.Duration = std::max(1, data->Factory.DoorTime);
	runtime.Active = true;
	const SkillFactoryDoor door = data->Factory.Door == SkillFactoryDoor::Air
		? SkillFactoryDoor::Air : SkillFactoryDoor::Ground;
	if (door == SkillFactoryDoor::Air)
	{
		runtime.UnderAnim = CreateFactoryDoorAnim(factory, data->Factory.AirUnder);
		runtime.OverAnim = CreateFactoryDoorAnim(factory, data->Factory.AirOver);
	}
	else
	{
		runtime.UnderAnim = CreateFactoryDoorAnim(factory, data->Factory.GroundUnder);
		runtime.OverAnim = CreateFactoryDoorAnim(factory, data->Factory.GroundOver);
	}
	this->FactoryDoors[factoryId] = runtime;
	this->InvalidateWorkCache();
	if (hadExisting)
	{
		StopFactoryDoorAnims(oldRuntime);
	}
	if (data->Factory.HideIdleAnim)
	{
		if (AnimClass* pIdle = factory->GetAnim(BuildingAnimSlot::Idle))
		{
			pIdle->Invisible = true;
		}
	}
	MarkFactoryDirty(factory);
	Debug::Log("[FactoryDoor] trigger skill=%llu factory=%p time=%d\n",
		static_cast<unsigned long long>(skillId), factory, runtime.Duration);
}

void SkillStatus::UpdateFactoryDoors()
{
	for (auto it = this->FactoryDoors.begin(); it != this->FactoryDoors.end();)
	{
		FactoryDoorRuntime& runtime = it->second;
		BuildingClass* factory = FindBuildingById(runtime.FactoryId);
		if (!factory || !factory->IsAlive || factory->InLimbo || !runtime.Active)
		{
			StopFactoryDoorAnims(runtime);
			it = this->FactoryDoors.erase(it);
			this->InvalidateWorkCache();
			continue;
		}

		++runtime.Elapsed;
		if (runtime.Elapsed >= runtime.Duration)
		{
			StopFactoryDoorAnims(runtime);
			if (AnimClass* pIdle = factory->GetAnim(BuildingAnimSlot::Idle))
			{
				pIdle->Invisible = false;
			}
			factory->MarkForRedraw();
			MarkFactoryDirty(factory);
			it = this->FactoryDoors.erase(it);
			this->InvalidateWorkCache();
			continue;
		}
		MarkFactoryDirty(factory);
		++it;
	}
}

bool SkillStatus::ShouldHideFactoryPart(TechnoClass* building, bool bib) const
{
	if (!building)
	{
		return false;
	}
	auto it = this->FactoryDoors.find(building->UniqueID);
	if (it == this->FactoryDoors.end() || !it->second.Active)
	{
		return false;
	}
	const SkillTypeData* data = SkillTypeRegistry::Get(it->second.SkillId);
	if (data && (bib ? data->Factory.HideBib : data->Factory.HideBody))
	{
		return true;
	}
	return false;
}

void SkillStatus::FinalizePlacedProduction(uint64_t skillId)
{
	auto it = this->Productions.find(skillId);
	if (it == this->Productions.end() || it->second.ReadyCount <= 0)
	{
		return;
	}
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data)
	{
		return;
	}
	--it->second.ReadyCount;
	if (data->MaxCharges > 0)
	{
		this->ConsumeCharge(data, "place-production");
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
	this->ReportUiChange(skillId, SkillUiChangeKind::ProductionPlace,
		it->second.ReadyCount + 1, it->second.ReadyCount, "place");
}

void SkillStatus::UpdateFactoryRuntime()
{
	this->UpdateFactoryDoors();
	this->UpdateFactoryPendingSpawns();
	this->UpdateFactoryUnitRuntimes();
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
			if (this->IsInRangeForSkill(data, prod.PendingPlaceCell, data->Range, data->MinRange))
			{
				prod.PendingPlace = false;
				this->PlaceProductionAt(skillId, prod.PendingPlaceCell);
			}
			continue;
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
				this->ReportUiChange(skillId, SkillUiChangeKind::ProductionResume,
					0, 1, "auto-resume");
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
					prod.ProducingActive = false;
					prod.State = SkillProductionState::OnHoldNoFunds;
					this->ReportUiChange(skillId, SkillUiChangeKind::ProductionSuspend,
						1, 0, "no-funds");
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

		if (data->Type == SkillType::Factory)
		{
			prod.ProducingActive = false;
			prod.State = SkillProductionState::Idle;
			prod.Progress = 0;
			prod.Paid = 0;
			prod.Balance = prod.TotalCost;
			this->StartFactoryProduction(skillId, data, prod);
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
							this->PlayEVA("EVA_ConstructionComplete");

								this->StartNextInQueue(data->QueueName);
				continue;
			}

			prod.ProducingActive = false;
			prod.State = SkillProductionState::Idle;
			this->PlayEVA("EVA_ConstructionComplete");
			// Production is only a gate; it must not lend its own auto-cast
			// state to the following skill. The next skill's own runtime
			// decides its targeting mode in ProcessNext.
			this->QueueNext(data, 0,
				CellClass::Coord2Cell(this->pTechno->GetCoords()),
				TargetClass(this->pTechno));

						this->StartNextInQueue(data->QueueName);
			continue;
		}
		if (prod.Mode == SkillProductionMode::Building)
		{
			prod.ProducingActive = false;
			prod.State = SkillProductionState::Ready;
			const int oldReady = prod.ReadyCount;
			++prod.ReadyCount;
			this->ReportUiChange(skillId, SkillUiChangeKind::ProductionReady,
				oldReady, prod.ReadyCount, "building-ready");
			this->PlayEVA("EVA_ConstructionComplete");
			this->StartNextInQueue(data->QueueName);
		}
		else
		{
			prod.ProducingActive = false;
			prod.State = SkillProductionState::Idle;
			this->ReportUiChange(skillId, SkillUiChangeKind::QueueChange,
				1, 0, "effect-complete");
			this->PlayEVA("EVA_ConstructionComplete");
			this->StartCast(data, 0, this->Pending.Cell,
				TargetClass(this->pTechno), false);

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
	this->InvalidateWorkCache();
	const bool subscribed =
		SkillUIManager::ShouldReport(this->pTechno, skillId);
	const bool selected =
		std::find(SkillUIManager::Instance.SelectedUnits.begin(),
			SkillUIManager::Instance.SelectedUnits.end(), UnitKey(this->pTechno))
			!= SkillUIManager::Instance.SelectedUnits.end();
	if (!subscribed && !selected)
	{
		// No local panel and no global subscription: nothing to report.
		// Structural events may still need to rebuild the global carrier index.
		if (structural)
		{
			SkillUIManager::Instance.RefreshGlobalForUnit(this->pTechno);
		}
		return;
	}
	if (structural)
	{
		SkillUIManager::Instance.RefreshGlobalForUnit(this->pTechno);
	}
	SkillUIManager::EnqueueReport(this->pTechno, skillId,
		oldValue, newValue, structural, source, kind);
}

void SkillStatus::RefreshCostAffordability(bool checkMoney, bool checkCounter,
	bool checkHealth, bool checkAmmo, const std::string& mark,
	int availableMoney, const char* source)
{
	if (!this->pTechno
		|| !SkillUIManager::IsUnitReported(this->pTechno))
	{
		return;
	}
	if (availableMoney < 0 && this->pTechno->Owner)
	{
		availableMoney = this->pTechno->Owner->Available_Money();
	}
	for (auto& [skillId, runtime] : this->Runtimes)
	{
		if (!SkillUIManager::ShouldReport(this->pTechno, skillId))
		{
			continue;
		}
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

void SkillStatus::OnLogicUpdate(EventSystem* sender, Event e, void* args)
{
	(void)sender;
	(void)e;
	if (args != EventArgsLate)
	{
		return;
	}
	const std::vector<DWORD> watchers{
		SkillUiReport::LimboTimerWatchers.begin(), SkillUiReport::LimboTimerWatchers.end() };
	for (DWORD unitId : watchers)
	{
		TechnoClass* unit = FindTechnoById(unitId);
		if (!unit || !unit->InLimbo)
		{
			continue;
		}
		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(unit);
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (status)
		{
			status->ProcessRuntimeRemaining();
			status->RefreshLimboTimerWatcher();
		}
	}
}

void SkillStatus::ClearReportCaches()
{
	SkillUiReport::MoneyWatchers.clear();
	SkillUiReport::LimboTimerWatchers.clear();
}

void SkillStatus::OnObjectRemoved(TechnoClass* unit)
{
	if (!unit)
	{
		return;
	}
	if (unit->Owner)
	{
		SkillUIManager::NotifyHouseInventoryChanged(unit->Owner);
	}
	SkillUiReport::MoneyWatchers.erase(unit->UniqueID);
	SkillUiReport::LimboTimerWatchers.erase(unit->UniqueID);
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
		status->LastKnownAmmo = newValue;
		status->RefreshCostAffordability(true, false, false, true, std::string(), -1, "ammo");
	}
}

void SkillStatus::OnMoneyChanged(HouseClass* house, int oldValue, int newValue)
{
	if (!house || oldValue == newValue)
	{
		return;
	}
	for (DWORD unitId : SkillUiReport::MoneyWatchers)
	{
		TechnoClass* unit = FindTechnoById(unitId);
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
	this->Reported = SkillUIManager::IsUnitReported(this->pTechno);
	if (this->Reported)
	{
		for (const auto& [skillId, runtime] : this->Runtimes)
		{
			if (!SkillUIManager::ShouldReport(this->pTechno, skillId))
			{
				continue;
			}
			const SkillTypeData* data = runtime.Data
				? runtime.Data : SkillTypeRegistry::Get(skillId);
			if (data && data->CostMoney > 0)
			{
				needsMoney = true;
				break;
			}
		}
	}
	if (needsMoney)
	{
		SkillUiReport::MoneyWatchers.insert(this->pTechno->UniqueID);
	}
	else
	{
		SkillUiReport::MoneyWatchers.erase(this->pTechno->UniqueID);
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
	this->RefreshLimboTimerWatcher();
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
		SkillUIManager::NotifyUnitAvailabilityChanged(this->pTechno,
			SkillAvailabilityChangeReason::CommandSet);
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
	SkillUIManager::NotifyUnitAvailabilityChanged(this->pTechno,
		SkillAvailabilityChangeReason::CommandSet);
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
	this->RefreshLimboTimerWatcher();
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
	this->RefreshLimboTimerWatcher();
	return true;
}

bool SkillStatus::HasBaseSkill(uint64_t skillId)
{
	if (!this->pTechno || !this->pTechno->GetTechnoType())
	{
		return false;
	}
	TechnoTypeExt::TypeData* typeData = GetTypeData<TechnoTypeExt, TechnoTypeExt::TypeData>(this->pTechno->GetTechnoType());
	if (!typeData)
	{
		return false;
	}
	for (const std::string& id : typeData->Skills)
	{
		if (SkillTypeRegistry::GetId(id) == skillId)
		{
			return true;
		}
	}
	return false;
}

bool SkillStatus::HasBaseCommandSet(const std::string& commandSet)
{
	if (!this->pTechno || !this->pTechno->GetTechnoType())
	{
		return false;
	}
	TechnoTypeExt::TypeData* typeData = GetTypeData<TechnoTypeExt, TechnoTypeExt::TypeData>(this->pTechno->GetTechnoType());
	if (!typeData)
	{
		return false;
	}
	for (const std::string& id : typeData->CommandSets)
	{
		if (uppercase(id) == uppercase(commandSet))
		{
			return true;
		}
	}
	return false;
}

void SkillStatus::RecomputeSkillEffectStack(uint64_t skillId)
{
	bool expected = this->HasBaseSkill(skillId);
	const auto stack = this->SkillEffectStacks.find(skillId);
	if (stack != this->SkillEffectStacks.end() && !stack->second.empty())
	{
		expected = stack->second.back().Operation == SkillEffectStackOperation::Grant;
	}
	const bool current = this->GetRuntime(skillId) != nullptr;
	if (expected == current)
	{
		return;
	}
	if (expected)
	{
		if (SkillTypeData* data = SkillTypeRegistry::Get(skillId))
		{
			this->GrantSkill(data->ID);
		}
	}
	else
	{
		this->RevokeSkill(skillId);
	}
}

void SkillStatus::RecomputeCommandSetEffectStack(const std::string& commandSet)
{
	const std::string key = uppercase(commandSet);
	const auto stack = this->CommandSetEffectStacks.find(key);
	const bool hasTemporaryGrant = stack != this->CommandSetEffectStacks.end()
		&& !stack->second.empty();
	const bool expectedDynamic = hasTemporaryGrant && !this->HasBaseCommandSet(commandSet);
	const bool currentDynamic = std::find(this->GrantedCommandSets.begin(),
		this->GrantedCommandSets.end(), commandSet) != this->GrantedCommandSets.end();
	if (expectedDynamic == currentDynamic)
	{
		return;
	}
	if (expectedDynamic)
	{
		this->GrantCommandSet(commandSet);
	}
	else
	{
		this->RevokeCommandSet(commandSet);
	}
}

void SkillStatus::PushSkillEffectGrant(const std::string& ownerInstanceId, uint64_t skillId, bool remove)
{
	if (ownerInstanceId.empty() || skillId == 0)
	{
		return;
	}
	SkillEffectStackEntry entry{};
	entry.OwnerInstanceId = ownerInstanceId;
	entry.Sequence = this->NextEffectStackSequence++;
	entry.SkillId = skillId;
	entry.Operation = remove ? SkillEffectStackOperation::Remove : SkillEffectStackOperation::Grant;
	this->SkillEffectStacks[skillId].push_back(std::move(entry));
	this->RecomputeSkillEffectStack(skillId);
}

void SkillStatus::PushCommandSetEffectGrant(const std::string& ownerInstanceId, const std::string& commandSet)
{
	if (ownerInstanceId.empty() || commandSet.empty())
	{
		return;
	}
	// The stack key is case-insensitive, but the command set ID passed to
	// Grant/Revoke must keep the INI section's original spelling.
	CommandSetData* data = CommandSetRegistry::GetOrRegister(commandSet);
	const std::string actual = data ? data->ID : commandSet;
	const std::string key = uppercase(actual);
	CommandSetEffectStackEntry entry{};
	entry.OwnerInstanceId = ownerInstanceId;
	entry.Sequence = this->NextEffectStackSequence++;
	entry.CommandSet = actual;
	this->CommandSetEffectStacks[key].push_back(std::move(entry));
	this->RecomputeCommandSetEffectStack(actual);
}

void SkillStatus::RemoveSkillEffectOperations(const std::string& ownerInstanceId)
{
	if (ownerInstanceId.empty())
	{
		return;
	}
	std::vector<uint64_t> affectedSkills{};
	for (auto it = this->SkillEffectStacks.begin(); it != this->SkillEffectStacks.end();)
	{
		auto& entries = it->second;
		const size_t oldSize = entries.size();
		entries.erase(std::remove_if(entries.begin(), entries.end(),
			[&](const SkillEffectStackEntry& entry)
			{
				return entry.OwnerInstanceId == ownerInstanceId;
			}), entries.end());
		if (entries.size() != oldSize)
		{
			affectedSkills.push_back(it->first);
		}
		it = entries.empty() ? this->SkillEffectStacks.erase(it) : std::next(it);
	}
	std::set<std::string> affectedCommandSets{};
	for (auto it = this->CommandSetEffectStacks.begin(); it != this->CommandSetEffectStacks.end();)
	{
		auto& entries = it->second;
		for (const CommandSetEffectStackEntry& entry : entries)
		{
			if (entry.OwnerInstanceId == ownerInstanceId && !entry.CommandSet.empty())
			{
				affectedCommandSets.insert(entry.CommandSet);
			}
		}
		entries.erase(std::remove_if(entries.begin(), entries.end(),
			[&](const CommandSetEffectStackEntry& entry)
			{
				return entry.OwnerInstanceId == ownerInstanceId;
			}), entries.end());
		it = entries.empty() ? this->CommandSetEffectStacks.erase(it) : std::next(it);
	}
	for (uint64_t skillId : affectedSkills)
	{
		this->RecomputeSkillEffectStack(skillId);
	}
	for (const std::string& commandSet : affectedCommandSets)
	{
		this->RecomputeCommandSetEffectStack(commandSet);
	}
}

void SkillStatus::SetSkillCooldown(uint64_t skillId, int cooldown)
{
	SkillRuntime* runtime = this->GetRuntime(skillId);
	if (runtime)
	{
		const int oldValue = runtime->Cooldown;
		const int newValue = std::max(0, cooldown);
		runtime->Cooldown = newValue;
		if (oldValue != newValue)
		{
			const SkillUiChangeKind kind = newValue <= 0
				? SkillUiChangeKind::CooldownExpire
				: (oldValue <= 0 ? SkillUiChangeKind::CooldownStart
					: SkillUiChangeKind::CooldownChange);
			this->ReportUiChange(skillId, kind, oldValue, newValue, "set-cooldown");
		}
	}
	this->RefreshLimboTimerWatcher();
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
			}
		}
		else
		{
			runtime->RechargeTimer = 0;
		}
		if (oldValue != newValue)
		{
			this->ReportUiChange(skillId,
				newValue > oldValue ? SkillUiChangeKind::ChargeGain
					: SkillUiChangeKind::ChargeSpend,
				oldValue, newValue, "set-charges");
		}
	}
	this->RefreshLimboTimerWatcher();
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

const std::map<uint64_t, SkillRuntime>& SkillStatus::GetRuntimes() const
{
	return this->Runtimes;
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

bool SkillStatus::CheckPrerequisites(
	const std::vector<std::vector<std::string>>& lists,
	const std::vector<std::string>& overrides,
	const std::vector<std::string>& negatives)
{
	if (!this->pTechno || !this->pTechno->Owner)
	{
		return false;
	}
	HouseClass* house = this->pTechno->Owner;
	if (lists.empty() && overrides.empty() && negatives.empty())
	{
		return true;
	}
	RulesClass* rules = RulesClass::Instance;
	if (!rules)
	{
		return false;
	}
	auto ownsSpecific = [&](BuildingTypeClass* type) -> bool
	{
		if (!type || !house)
		{
			return false;
		}
		if (type->PowersUpBuilding[0])
		{
			BuildingTypeClass* core = BuildingTypeClass::Find(type->PowersUpBuilding);
			if (!core || house->CountOwnedNow(core) <= 0)
			{
				return false;
			}
			for (BuildingClass* building : house->Buildings)
			{
				if (!building || building->Type != core)
				{
					continue;
				}
				for (BuildingTypeClass* upgrade : building->Upgrades)
				{
					if (upgrade == type)
					{
						return true;
					}
				}
			}
			return false;
		}
		return house->CountOwnedNow(type) > 0;
	};
	auto ownsGeneric = [&](int generic) -> bool
	{
		const TypeList<int>* types = nullptr;
		switch (generic)
		{
		case -1: types = &rules->PrerequisitePower; break;
		case -2: types = &rules->PrerequisiteFactory; break;
		case -3: types = &rules->PrerequisiteBarracks; break;
		case -4: types = &rules->PrerequisiteRadar; break;
		case -5: types = &rules->PrerequisiteTech; break;
		case -6: types = &rules->PrerequisiteProc; break;
		default: return false;
		}
		if (types)
		{
			for (int index : *types)
			{
				if (index >= 0 && index < BuildingTypeClass::Array->Count
					&& ownsSpecific(BuildingTypeClass::Array->Items[index]))
				{
					return true;
				}
			}
		}
		if (generic == -6 && rules->PrerequisiteProcAlternate
			&& house->CountOwnedNow(rules->PrerequisiteProcAlternate) > 0)
		{
			return true;
		}
		return false;
	};
	auto ownsName = [&](const std::string& name) -> bool
	{
		const std::string key = uppercase(name);
		if (BuildingTypeClass* type = BuildingTypeClass::Find(key.c_str()))
		{
			return ownsSpecific(type);
		}
		static const std::map<std::string, int> generics{
			{"POWER", -1}, {"FACTORY", -2}, {"BARRACKS", -3},
			{"RADAR", -4}, {"TECH", -5}, {"PROC", -6}};
		auto it = generics.find(key);
		return it != generics.end() && ownsGeneric(it->second);
	};
	auto ownsAny = [&](const std::vector<std::string>& items) -> bool
	{
		for (const std::string& item : items)
		{
			if (ownsName(item))
			{
				return true;
			}
		}
		return false;
	};

	// Same order as Ares: Negative forbids first, Override bypasses the lists.
	if (ownsAny(negatives))
	{
		return false;
	}
	if (ownsAny(overrides))
	{
		return true;
	}
	if (lists.empty())
	{
		return true;
	}
	for (const auto& list : lists)
	{
		bool all = true;
		for (const std::string& item : list)
		{
			if (!ownsName(item))
			{
				all = false;
				break;
			}
		}
		if (all)
		{
			return true;
		}
	}
	return false;
}
int ResolveSkillMoneyCost(const SkillTypeData* data, HouseClass* owner)
{
	if (!data)
	{
		return 0;
	}
	if (!data->CostDynamic)
	{
		return data->CostMoney;
	}

	const SkillTypeData* output = data;
	std::string typeName = ResolveProductionBuildingType(output);
	if (typeName.empty() && !data->NextSkill.empty())
	{
		if (const SkillTypeData* next = SkillTypeRegistry::Get(SkillTypeRegistry::GetId(data->NextSkill)))
		{
			output = next;
			typeName = ResolveProductionBuildingType(output);
		}
	}
	if (typeName.empty())
	{
		return data->CostMoney;
	}

	TechnoTypeClass* type = TechnoTypeClass::Find(typeName.c_str());
	if (!type)
	{
		return data->CostMoney;
	}

	int cost = std::max(0, type->GetCost());
	if (owner)
	{
		switch (type->WhatAmI())
		{
		case AbstractType::Infantry:
			cost = static_cast<int>(std::lround(cost * owner->CostInfantryMult));
			break;
		case AbstractType::Unit:
			cost = static_cast<int>(std::lround(cost * owner->CostUnitsMult));
			break;
		case AbstractType::Aircraft:
			cost = static_cast<int>(std::lround(cost * owner->CostAircraftMult));
			break;
		case AbstractType::Building:
			cost = static_cast<int>(std::lround(cost * owner->CostBuildingsMult));
			break;
		default:
			break;
		}
	}
	return std::max(0, cost);
}

int SkillStatus::ResolveMoneyCost(const SkillTypeData* data)
{
	return ResolveSkillMoneyCost(data, this->pTechno ? this->pTechno->Owner : nullptr);
}

bool SkillStatus::CanPay(const SkillTypeData* data, bool includeMoney, int availableMoney)
{
	if (!data || !this->pTechno)
	{
		return false;
	}

	const int moneyCost = this->ResolveMoneyCost(data);
	if (includeMoney && moneyCost > 0)
	{
		if (availableMoney >= 0)
		{
			if (availableMoney < moneyCost)
			{
				return false;
			}
		}
		else
		{
			HouseClass* owner = this->pTechno->Owner;
			if (!owner || !owner->CanTransactMoney(-moneyCost))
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

bool SkillStatus::ConsumeCharge(const SkillTypeData* data, const char* source)
{
	if (!data || data->MaxCharges <= 0)
	{
		return false;
	}
	SkillRuntime* runtime = this->GetRuntime(data->Id);
	if (!runtime || runtime->ChargeCount <= 0)
	{
		return false;
	}
	const int oldValue = runtime->ChargeCount;
	--runtime->ChargeCount;
	if (runtime->ChargeCount >= data->MaxCharges)
	{
		runtime->RechargeTimer = 0;
	}
	else if (runtime->RechargeTimer <= 0)
	{
		runtime->RechargeTimer = data->ChargeTime;
	}
	this->ReportUiChange(data->Id, SkillUiChangeKind::ChargeSpend,
		oldValue, runtime->ChargeCount, source ? source : "consume-charge");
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

	const int moneyCost = this->ResolveMoneyCost(data);
	if (includeMoney && moneyCost != 0)
	{
		HouseClass* owner = this->pTechno->Owner;
		if (!owner)
		{
			return false;
		}
		if (moneyCost > 0 && !owner->CanTransactMoney(-moneyCost))
		{
			return false;
		}
		owner->TransactMoney(-moneyCost);
		if (moneyCost < 0)
		{
			this->ReportUiChange(data->Id, SkillUiChangeKind::CostGrant,
				0, -moneyCost, "cost-grant-money");
		}
	}

	if (data->CostHealth != 0)
	{
		const int oldHealth = this->pTechno->Health;
		int newHealth = oldHealth - data->CostHealth;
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
		if (oldHealth != newHealth)
		{
			SkillStatus::OnHealthChanged(this->pTechno, oldHealth, newHealth);
		}
		if (data->CostHealth < 0)
		{
			this->ReportUiChange(data->Id, SkillUiChangeKind::CostGrant,
				0, -data->CostHealth, "cost-grant-health");
		}
	}

	if (data->CostAmmo > 0)
	{
		const int oldAmmo = this->pTechno->Ammo;
		for (int i = 0; i < data->CostAmmo; ++i)
		{
			this->pTechno->DecreaseAmmo();
		}
		this->pTechno->StartReloading();
		SkillStatus::OnAmmoChanged(this->pTechno, oldAmmo, this->pTechno->Ammo);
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

	if (data->MaxCharges > 0 && !IsProductionSkill(data))
	{
		if (runtime->ChargeCount <= 0)
		{
			return false;
		}
		this->ConsumeCharge(data, "pay-charge");
	}

	runtime->Cooldown = std::max(0, data->Cooldown);
	if (runtime->Cooldown > 0)
	{
		this->ReportUiChange(data->Id, SkillUiChangeKind::CooldownStart,
			0, runtime->Cooldown, "pay-cooldown");
	}
	if (data->CostHealth != 0 || data->CostAmmo > 0
		|| this->ResolveMoneyCost(data) != 0 || !counterMarks.empty())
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
	if (!this->CheckPrerequisites(data->PrerequisiteLists,
		data->PrerequisiteOverrides, data->PrerequisiteNegatives))
	{
		return SkillAvailability::Hide;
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
		if (cond.BelowVeteran && rank >= 0 && rank < static_cast<int>(Rank::Veteran)) result = true;
		if (cond.BelowElite && rank >= 0 && rank < static_cast<int>(Rank::Elite)) result = true;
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
	return this->EvaluateAvailabilityRaw(data);
}

bool SkillStatus::CanCastByDesignators(uint64_t skillId, const CellStruct& cell, bool force)
{
	const SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data || !this->pTechno || !this->pTechno->Owner)
	{
		return false;
	}

	const bool needDesignator = data->HasDesignatorRange && data->DesignatorRange >= 0;
	const bool needInhibitor = data->HasInhibitorRange && data->InhibitorRange >= 0;
	const bool needAdjacent = data->HasAdjacentRange && data->AdjacentRange >= 0;
	if (!needDesignator && !needInhibitor && !needAdjacent)
	{
		return true;
	}

	const unsigned int designatorRange = needDesignator
		? static_cast<unsigned int>(data->DesignatorRange) : 0u;
	const unsigned int inhibitorRange = needInhibitor
		? static_cast<unsigned int>(data->InhibitorRange) : 0u;
	const int frame = static_cast<int>(Unsorted::CurrentFrame.get());
	if (!force && this->LastDesignatorSkill == skillId
		&& this->LastDesignatorCell == cell
		&& frame - this->LastDesignatorFrame < 15)
	{
		return this->LastDesignatorAllowed;
	}

	auto matchesType = [](const std::vector<std::string>& types, TechnoClass* unit)
	{
		if (!unit || !unit->GetTechnoType())
		{
			return false;
		}
		const std::string id = unit->GetTechnoType()->ID;
		for (const std::string& type : types)
		{
			if (id == type)
			{
				return true;
			}
		}
		return false;
	};

	auto validBase = [](TechnoClass* unit)
	{
		return unit && unit->IsAlive && unit->Health > 0
			&& !unit->InLimbo && !unit->Deactivated;
	};

	auto houseMatches = [&](TechnoClass* unit,
		const std::vector<SkillHouseFilter>& filters)
	{
		if (!unit || !unit->Owner)
		{
			return false;
		}
		HouseClass* owner = this->pTechno->Owner;
		HouseClass* target = unit->Owner;
		for (SkillHouseFilter filter : filters)
		{
			switch (filter)
			{
			case SkillHouseFilter::Owner:
				if (target == owner) return true;
				break;
			case SkillHouseFilter::Allies:
				if (owner->IsAlliedWith(target)) return true;
				break;
			case SkillHouseFilter::Team:
				if (target != owner && owner->IsAlliedWith(target)) return true;
				break;
			case SkillHouseFilter::Enemy:
				if (!owner->IsAlliedWith(target) && !target->IsNeutral()) return true;
				break;
			case SkillHouseFilter::Neutral:
				if (target->IsNeutral()) return true;
				break;
			}
		}
		return false;
	};

	auto cellHas = [&](int range, bool inhibitor)
	{
		for (const CellStruct& offset : GeneralUtils::AdjacentCellsInRange(range))
		{
			const CellStruct search = cell + offset;
			CellClass* pCell = MapClass::Instance->TryGetCellAt(search);
			if (!pCell)
			{
				continue;
			}
			for (NextObject object(pCell->GetContent()); object; ++object)
			{
				TechnoClass* unit = abstract_cast<TechnoClass*>(*object);
				if (!validBase(unit))
				{
					continue;
				}
				if (!inhibitor)
				{
					if (!houseMatches(unit, data->DesignatorHouses))
					{
						continue;
					}
					if (!data->AnyDesignator && !matchesType(data->Designators, unit))
					{
						continue;
					}
					return true;
				}
				if (!houseMatches(unit, data->InhibitorHouses))
				{
					continue;
				}
				if (BuildingClass* building = abstract_cast<BuildingClass*>(unit))
				{
					if (!building->IsPowerOnline())
					{
						continue;
					}
				}
				if (!data->AnyInhibitor && !matchesType(data->Inhibitors, unit))
				{
					continue;
				}
				return true;
			}
		}
		return false;
	};

	auto hasBaseNormal = [&]()
	{
		const int range = data->AdjacentRange;
		const int houseIndex = this->pTechno->Owner->ArrayIndex;
		const int minX = cell.X - range;
		const int maxX = cell.X + range;
		const int minY = cell.Y - range;
		const int maxY = cell.Y + range;
		for (const auto& [unit, eligible] : TechnoExt::BaseUnitArray)
		{
			if (CanBeBase(unit, eligible, houseIndex, minX, maxX, minY, maxY))
			{
				return true;
			}
		}
		if (CombatDamage::Data()->AllowStandAsBaseNormal)
		{
			for (const auto& [unit, eligible] : TechnoExt::BaseStandArray)
			{
				if (CanBeBase(unit, eligible, houseIndex, minX, maxX, minY, maxY))
				{
					return true;
				}
			}
		}
		return false;
	};

	bool allowed = true;
	if (needDesignator)
	{
		if (!data->AnyDesignator && data->Designators.empty())
		{
			allowed = false;
		}
		else
		{
			allowed = cellHas(static_cast<int>(designatorRange), false);
		}
	}
	if (allowed && needInhibitor)
	{
		if (!data->AnyInhibitor && data->Inhibitors.empty())
		{
			allowed = false;
		}
		else
		{
			allowed = !cellHas(static_cast<int>(inhibitorRange), true);
		}
	}
	if (allowed && needAdjacent)
	{
		allowed = hasBaseNormal();
	}

	this->LastDesignatorSkill = skillId;
	this->LastDesignatorCell = cell;
	this->LastDesignatorFrame = frame;
	this->LastDesignatorAllowed = allowed;
	return allowed;
}

bool SkillStatus::PollDesignators(uint64_t skillId, const CellStruct& cell)
{
	return this->CanCastByDesignators(skillId, cell, false);
}

bool SkillStatus::CanCast(uint64_t skillId)
{
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data)
	{
		return false;
	}
	return this->CanCast(skillId, this->EvaluateAvailabilityRaw(data));
}

bool SkillStatus::CanCast(uint64_t skillId, SkillAvailability availability)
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

	if (IsProductionSkill(data) && this->GetProductionReadyCount(skillId) > 0)
	{
		return true;
	}
	if (availability != SkillAvailability::Available)
	{
		return false;
	}

	if (IsProductionSkill(data))
	{
		return this->CheckPreconditions(data) && this->CanPay(data);
	}

	auto it = this->Runtimes.find(skillId);
	if (it == this->Runtimes.end())
	{
		return false;
	}

	const SkillRuntime& runtime = it->second;
	if (runtime.Cooldown > 0)
	{
		return false;
	}
	if (data->MaxCharges > 0 && !IsProductionSkill(data)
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
	if (TechnoClass* targetTechno = abstract_cast<TechnoClass*>(pTarget);
		targetTechno && targetTechno != this->pTechno
		&& data->Type == SkillType::Target
		&& !this->IsValidTarget(data->Id, targetTechno))
	{
		return;
	}

	if (AttachFire* fire = FindOrAttachScript<TechnoExt, AttachFire>(this->pTechno))
	{
		AbstractClass* pFireTarget = pTarget;
		FireBulletToTarget callback = nullptr;
		bool canFire = true;
		CoordStruct sourcePos{};
		bool hasRecordedSource = false;
		CoordStruct fireBase{};

		if (data->UseRecordedPoint && this->ActiveRecordedPoint.Valid)
		{
			if (this->ActiveRecordedPoint.IsObject)
			{
				ObjectClass* sourceObject = abstract_cast<ObjectClass*>(
					this->ActiveRecordedPoint.Target.As_Object());
				if (!sourceObject || !sourceObject->IsAlive || sourceObject->InLimbo)
				{
					return;
				}
				fireBase = sourceObject->GetCoords();
			}
			else
			{
				CellClass* sourceCell = MapClass::Instance->TryGetCellAt(
					this->ActiveRecordedPoint.Cell);
				if (!sourceCell)
				{
					return;
				}
				fireBase = sourceCell->GetCoordsWithBridge();
			}
			hasRecordedSource = true;
			CoordStruct fireFLH = cfg.Weapon.FireFLH;
			if (!fireFLH.IsEmpty())
			{
				const DirStruct dir = Point2Dir(fireBase, pTarget->GetCoords());
				sourcePos = GetFLHAbsoluteCoords(fireBase, fireFLH, dir);
			}
			else
			{
				sourcePos = fireBase;
			}
		}

		if (cfg.Weapon.TargetType == SkillEffectTargetType::Self)
		{
			pFireTarget = this->pTechno;
		}
		else if (cfg.Weapon.FireToTarget)
		{
			pFireTarget = this->pTechno->Target;
			if (!pFireTarget)
			{

				canFire = false;
			}
		}
		else if (CoordStruct targetFLH = cfg.Weapon.TargetFLH; !targetFLH.IsEmpty())
		{
			const CoordStruct base = pTarget->GetCoords();
			const DirStruct dir = Point2Dir(
				hasRecordedSource ? fireBase : this->pTechno->GetCoords(), base);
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
				!cfg.Weapon.IsOnTurret, false, callback, sourcePos);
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

	CellStruct placementCell = cell;
	CellClass* pCell = nullptr;
	if (type->WhatAmI() == AbstractType::BuildingType)
	{
		BuildingTypeClass* buildingType = static_cast<BuildingTypeClass*>(type);
		placementCell = PlacementManager::GetBuildingAnchor(buildingType, cell);
		pCell = MapClass::Instance->TryGetCellAt(placementCell);
		if (!pCell)
		{
			return false;
		}
		FoundationPreview preview{};
		if (!PlacementManager::PreviewFoundation(buildingType,
			pCell->GetCoordsWithBridge(), nullptr, preview,
			data->Cast.SpawnOnTerrains))
		{
			return false;
		}
		for (const CellStruct& footprintCell : preview.Cells)
		{
			if (!IsLandAllowed(data, footprintCell))
			{
				return false;
			}
		}
		if (!preview.TerrainOrOverlayCells.empty()
			|| (!data->Cast.KillOccupying && !preview.BuildingCells.empty()))
		{
			return false;
		}
		return true;
	}

	return MapClass::Instance->TryGetCellAt(cell) != nullptr;
}
void SkillStatus::ApplySpawnType(const SkillTypeData* data, const std::string& spawnType,
	const std::vector<std::string>& attachEffects, CellStruct cell, bool consumeReady,
	Mission forceMission, bool killOccupying, FoundationTerrainMode terrainMode)
{

	if (!data || spawnType.empty() || !this->pTechno || !this->pTechno->Owner)
	{
		return;
	}

	if (this->IsReadyNextBlocked(data->Id))
	{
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
	}

	CellClass* pCell = MapClass::Instance->TryGetCellAt(placementCell);
	if (!pCell)
	{
		return;
	}

	if (type->WhatAmI() == AbstractType::BuildingType)
	{
		FoundationPreview preview{};
		if (!PlacementManager::PreviewFoundation(
			static_cast<BuildingTypeClass*>(type),
			pCell->GetCoordsWithBridge(), nullptr, preview, terrainMode))
		{
			return;
		}
		for (const CellStruct& footprintCell : preview.Cells)
		{
			if (!IsLandAllowed(data, footprintCell))
			{
				return;
			}
		}
		if (!preview.TerrainOrOverlayCells.empty()
			|| (!killOccupying && !preview.BuildingCells.empty()))
		{

			return;
		}
	}

	bool deferred = false;
	TechnoClass* spawned = CreateAndPutTechno(
		type, this->pTechno->Owner, pCell->GetCoordsWithBridge(), pCell,
		false, killOccupying, nullptr, &deferred, &placementCell,
		false, data->Cast.PlacementWaitFrames);
	if (!spawned)
	{

		return;
	}

	if (forceMission != Mission::None
		&& !abstract_cast<BuildingClass*>(spawned))
	{
		spawned->QueueMission(forceMission, false);
	}

	if (!attachEffects.empty())
	{
		if (AttachEffect* ae = GetAEManager<TechnoExt>(spawned))
		{
			ae->Attach(attachEffects, {}, false,
				this->pTechno, this->pTechno->Owner, CoordStruct::Empty, -1, false, data->Id);
		}
	}

	if (deferred)
	{
		// Building delivery is queued; Ready ownership transfers only after
		// PlacementManager confirms the building was actually placed.
		if (consumeReady)
		{
			const uint64_t nextSkillId = data->Id;
			if (!PlacementManager::SetCallbacks(
				static_cast<BuildingClass*>(spawned),
				[this, nextSkillId](BuildingClass*)
				{
					this->MarkReadyNextConsumed(nextSkillId);
				},
				[](BuildingClass* failed)
				{
					if (failed && failed->InLimbo)
					{
						failed->UnInit();
					}
				}, this->pTechno))
			{
				// No queue entry: do not consume Ready without a placement.
			}
		}
		return;
	}

	if (consumeReady)
	{
		this->MarkReadyNextConsumed(data->Id);
	}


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
	std::vector<int>& timers, CellStruct cell, bool consumeReady, bool killOccupying,
	FoundationTerrainMode terrainMode)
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
			this->ApplySpawnType(data, spawns[i].Type, spawns[i].AttachEffects,
				cell, consumeReady, spawns[i].ForceMission, killOccupying, terrainMode);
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

bool SkillStatus::GrantTech(const std::string& tech)
{
	if (!this->pTechno || !this->pTechno->Owner || tech.empty())
	{
		return false;
	}
	HouseTech* houseTech = HouseTech::Get(this->pTechno->Owner);
	if (!houseTech || houseTech->HasTech(tech))
	{
		return false;
	}
	houseTech->Grant(tech);
	return true;
}

bool SkillStatus::RevokeTech(const std::string& tech)
{
	if (!this->pTechno || !this->pTechno->Owner || tech.empty())
	{
		return false;
	}
	HouseTech* houseTech = HouseTech::Get(this->pTechno->Owner);
	if (!houseTech || !houseTech->HasTech(tech))
	{
		return false;
	}
	houseTech->Revoke(tech);
	return true;
}

void SkillStatus::ApplyGrantTechs(const SkillStageData& stage)
{
	for (const std::string& id : stage.GrantTechs)
	{
		this->GrantTech(id);
	}
}
void SkillStatus::ApplySpawnEnd(const SkillTypeData* data, const std::vector<SkillSpawnData>& spawns,
	CellStruct cell, bool consumeReady, bool killOccupying,
	FoundationTerrainMode terrainMode)
{
	for (const SkillSpawnData& spawn : spawns)
	{
		if (spawn.Interval <= 0)
		{
			this->ApplySpawnType(data, spawn.Type, spawn.AttachEffects,
				cell, consumeReady, spawn.ForceMission, killOccupying, terrainMode);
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



	BuildingClass* building = abstract_cast<BuildingClass*>(target.As_Object());
	if (!building)
	{
		if (CellClass* pCell = MapClass::Instance->TryGetCellAt(cell))
		{
			building = abstract_cast<BuildingClass*>(pCell->GetContent());
		}
	}
	if (!building || !building->Type || !building->Owner
		|| !this->IsValidTarget(data->Id, building))
	{

		return;
	}

	HouseClass* casterOwner = this->pTechno->Owner;

	switch (stage.BuildingEffect)
	{
	case SkillBuildingEffect::EngineerCapture:
		this->ApplyEngineerBuildingEffect(building, casterOwner);
		break;

	case SkillBuildingEffect::SpyInfiltrate:
		if (!building->Type->Spyable)
		{

			return;
		}
	{
		using InfiltratedByFn = void(__thiscall*)(BuildingClass*, HouseClass*);
		static const auto infiltratedBy =
			reinterpret_cast<InfiltratedByFn>(0x4571E0);
		infiltratedBy(building, casterOwner);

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

		return;
	}

	const bool neutral = building->Owner->IsNeutral();
	const bool friendly = !neutral
		&& (building->Owner == newOwner
			|| building->Owner->IsAlliedWith(newOwner));


	auto repairBuilding = [&]()
	{
		// Original engineer repair path: same BuildingClass vtable slot used
		// for friendly repair.
		using RepairFn = void(__thiscall*)(BuildingClass*);
		void** vtable = *reinterpret_cast<void***>(building);
		RepairFn repair = reinterpret_cast<RepairFn>(vtable[0x40C / sizeof(void*)]);
		if (!repair)
		{
			return;
		}

		repair(building);
		building->ToggleDamagedAnims(building->Health < building->Type->Strength);
		if (building->Health >= building->Type->Strength)
		{
			for (AnimClass*& fire : building->DamageFireAnims)
			{
				if (fire)
				{
					fire->TimeToDie = true;
				}
			}
			building->RequiresDamageFires = false;

			if (AnimClass* activeTwo = building->GetAnim(BuildingAnimSlot::ActiveTwo))
			{
				activeTwo->TimeToDie = true;
			}

			auto stopParticle = [](ParticleSystemClass*& system)
			{
				if (system)
				{
					system->TimeToDie = true;
				}
			};
			stopParticle(building->DamageParticleSystem);
			stopParticle(building->FireParticleSystem);
			stopParticle(building->SparkParticleSystem);

			if (RulesClass::Instance)
			{
				const CoordStruct& center = building->Location;
				for (AnimClass* anim : *AnimClass::Array)
				{
					if (!anim || !anim->Type)
					{
						continue;
					}
					const auto& types = RulesClass::Instance->DamageFireTypes;
					if (std::find(types.begin(), types.end(), anim->Type) == types.end())
					{
						continue;
					}
					const CoordStruct& pos = anim->Location;
					const int dx = pos.X - center.X;
					const int dy = pos.Y - center.Y;
					if (anim->OwnerObject != building && dx * dx + dy * dy > 1024 * 1024)
					{
						continue;
					}
					anim->TimeToDie = true;
				}
			}
		}

	};

	// Friendly and neutral non-capturable buildings are repair targets.
	// Neutral civilian houses are not Capturable, but original engineers
	// still repair them to full health.
	if (friendly || (neutral && !building->Type->Capturable))
	{
		repairBuilding();
		return;
	}

	if (!building->Type->Capturable)
	{
		return;
	}

	building->SetOwningHouse(newOwner, false);
}

void SkillStatus::ApplyOwnershipTransfer(TechnoClass* subject, HouseClass* newOwner)
{
	if (!subject || !subject->Owner || !newOwner || subject->Owner == newOwner)
	{
		return;
	}

	// Buildings keep the engineer semantics: repair friendly, capture enemy.
	if (BuildingClass* building = abstract_cast<BuildingClass*>(subject))
	{

		this->ApplyEngineerBuildingEffect(building, newOwner);
		return;
	}

	// Unit/infantry/aircraft: engine ownership transfer, then clear old orders
	// so the new owner does not inherit a stale attack/move command.
	subject->SetOwningHouse(newOwner, true);
	subject->SetTarget(nullptr);
	subject->SetDestination(nullptr, false);
}

void SkillStatus::ApplyOwnerTransfer(const SkillTypeData* data, const SkillStageData& stage,
	TargetClass target, CellStruct cell)
{
	if (!data || stage.OwnerTransfer == SkillOwnerTransfer::None
		|| !this->pTechno || !this->pTechno->Owner)
	{
		return;
	}



	AbstractClass* targetObject = target.As_Object();
	if (!targetObject)
	{
		if (CellClass* pCell = MapClass::Instance->TryGetCellAt(cell))
		{
			targetObject = pCell->GetContent();
		}
	}
	TechnoClass* targetTechno = abstract_cast<TechnoClass*>(targetObject);
	if (!targetTechno || !targetTechno->Owner || targetTechno == this->pTechno
		|| !this->IsValidTarget(data->Id, targetTechno))
	{

		return;
	}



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
	this->TickSpawnTimers(data, stage.Spawns, runtime.SpawnTimers,
		cell, consumeReady, stage.KillOccupying, stage.SpawnOnTerrains);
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

		}
	}

	if (aeTarget && aeTarget != this->pTechno && data->Type == SkillType::Target
		&& !this->IsValidTarget(data->Id, aeTarget))
	{
		return;
	}
	if (aeTarget)
	{
		if (AttachEffect* ae = GetAEManager<TechnoExt>(aeTarget))
		{
			ae->Attach(effects, {}, false, this->pTechno, this->pTechno->Owner,
				CoordStruct::Empty, -1, false, data->Id);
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
void SkillStatus::ClearEngineTarget(bool guard)
{
	if (!this->pTechno)
	{
		return;
	}
	this->pTechno->SetTarget(nullptr);
	if (guard)
	{
		this->pTechno->Guard();
	}
}

void SkillStatus::ClearRecordedClickPoint()
{
	this->RecordedPoint = {};
	this->ActiveRecordedPoint = {};
}

void SkillStatus::ApplyStageTarget(const SkillTypeData* data, const SkillStageData& stage,
	uint8_t targetKind, TargetClass target, CellStruct cell)
{
	if (!data || !this->pTechno)
	{
		return;
	}
	if (targetKind == 0)
	{
		// Self/Production keep their existing attack target untouched.
		return;
	}
	int mode = stage.SetTarget;
	if (mode < 0)
	{
		mode = data->SetTarget ? 1 : 0;
	}
	if (mode != 1)
	{
		return;
	}
	AbstractClass* attackTarget = target.As_Object();
	if (!attackTarget)
	{
		attackTarget = MapClass::Instance->GetCellAt(cell);
	}
	if (attackTarget)
	{
		this->pTechno->SetTarget(attackTarget);
		this->pTechno->QueueMission(Mission::Attack, false);
	}
}

void SkillStatus::ExecuteCast(uint64_t skillId, uint8_t targetKind, CellStruct cell, TargetClass target, bool autoCast)
{


	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data)
	{
		return;
	}
	if (!this->CanCastByDesignators(skillId, cell, true))
	{
		SkillStatus::PlayFailFeedback(data);
		return;
	}
	if (data->HasBuildingEffect()
		&& (targetKind != 2
			|| !abstract_cast<BuildingClass*>(target.As_Object())))
	{
		SkillStatus::PlayFailFeedback(SkillTypeRegistry::Get(skillId));
		return;
	}
	if (data->HasOwnerTransfer() && targetKind != 2)
	{
		SkillStatus::PlayFailFeedback(SkillTypeRegistry::Get(skillId));
		return;
	}
	const bool kindOk =
		((data->Type == SkillType::Self || IsProductionSkill(data)) && targetKind == 0)
		|| (data->Type == SkillType::Target
			&& (targetKind == 2
				|| (data->AllowGround && targetKind == 1)
				|| (data->UseOnSelf && targetKind == 0)));
	if (!kindOk)
	{
		SkillStatus::PlayFailFeedback(SkillTypeRegistry::Get(skillId));
		return;
	}
	if (data->Type == SkillType::Target && targetKind != 0
		&& !this->IsCellAllowed(skillId, cell))
	{
		SkillStatus::PlayFailFeedback(SkillTypeRegistry::Get(skillId));
		return;
	}
	if (data->Type == SkillType::Self && this->pTechno
		&& !IsLandAllowed(data, CellClass::Coord2Cell(this->pTechno->GetCoords())))
	{
		SkillStatus::PlayFailFeedback(SkillTypeRegistry::Get(skillId));
		return;
	}

	if (data->Type == SkillType::Target && targetKind == 2 && !this->IsValidTarget(skillId, target.As_Object()))
	{
		SkillStatus::PlayFailFeedback(SkillTypeRegistry::Get(skillId));
		return;
	}

	if (data->RecordClickPoint)
	{
		RecordedClickPoint recorded{};
		if (targetKind == 2)
		{
			if (ObjectClass* obj = abstract_cast<ObjectClass*>(target.As_Object()))
			{
				recorded.Valid = true;
				recorded.IsObject = true;
				recorded.Target = target;
			}
		}
		else if (targetKind == 1)
		{
			recorded.Valid = true;
			recorded.Cell = cell;
		}
		if (recorded.Valid)
		{
			this->RecordedPoint = recorded;
			this->ActiveRecordedPoint = {};
		}
	}

	if (data->UseRecordedPoint && this->RecordedPoint.Valid)
	{
		this->ActiveRecordedPoint = this->RecordedPoint;
		this->RecordedPoint = {};
	}

	if (!this->IsAimingReady(data, targetKind, cell, target))
	{
		if (!this->CanCast(skillId))
		{
			return;
		}

		if (!this->Pending.Aiming)
		{
			if (this->Pending.Active)
			{
				this->CancelPendingCast();
			}
			this->ReportUiChange(skillId, SkillUiChangeKind::PendingStart,
				0, 1, "execute-aim");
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

		return;
	}

	if (this->Pending.Active && this->Pending.SkillId != skillId)
	{
		this->CancelPendingCast();
	}
	const bool announcePending = !this->Pending.Active;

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
		if (announcePending)
		{
			this->ReportUiChange(skillId, SkillUiChangeKind::PendingStart,
				0, 1, "execute-cast");
		}
		return;
	}

	if (!this->CanSpawnAt(data, cell))
	{
		SkillStatus::PlayFailFeedback(SkillTypeRegistry::Get(skillId));
		return;
	}

	if (data->Type == SkillType::Target && !data->SpawnType.empty()
		&& this->IsReadyNextBlocked(data->Id))
	{
		SkillStatus::PlayFailFeedback(SkillTypeRegistry::Get(skillId));
		return;
	}


	if (!this->Pay(data))
	{
		SkillStatus::PlayFailFeedback(SkillTypeRegistry::Get(skillId));
		return;
	}

	if (announcePending)
	{
		this->ReportUiChange(skillId, SkillUiChangeKind::PendingStart,
			0, 1, "execute-cast");
	}
	++this->CastAdmissionSerial;
	this->StartChannel(data, targetKind, cell, target, autoCast);
}

void SkillStatus::RequestCast(uint64_t skillId, uint8_t targetKind, CellStruct cell, TargetClass target, bool autoCast)
{


	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	const bool canCast = data && this->pTechno && this->CanCast(skillId);
	if (data && data->CostHealth > 0)
	{

	}
	if (!data || !this->pTechno || !canCast)
	{
		return;
	}
	if (!this->CanCastByDesignators(skillId, cell, true))
	{
		SkillStatus::PlayFailFeedback(data);
		return;
	}

	if (data->HasBuildingEffect()
		&& (targetKind != 2
			|| !abstract_cast<BuildingClass*>(target.As_Object())))
	{
		SkillStatus::PlayFailFeedback(SkillTypeRegistry::Get(skillId));
		return;
	}
	if (data->HasOwnerTransfer() && targetKind != 2)
	{
		SkillStatus::PlayFailFeedback(SkillTypeRegistry::Get(skillId));
		return;
	}

	if (!autoCast && this->Pending.Active && this->Pending.AutoCast)
	{
		this->CancelPendingCast();
	}

	const bool kindOk =
		((data->Type == SkillType::Self || IsProductionSkill(data)) && targetKind == 0)
		|| (data->Type == SkillType::Target
			&& (targetKind == 2
				|| (data->AllowGround && targetKind == 1)
				|| (data->UseOnSelf && targetKind == 0)));
	if (!kindOk)
	{
		SkillStatus::PlayFailFeedback(SkillTypeRegistry::Get(skillId));
		return;
	}

	if (data->Type == SkillType::Target && targetKind == 2 && !this->IsValidTarget(skillId, target.As_Object()))
	{
		SkillStatus::PlayFailFeedback(SkillTypeRegistry::Get(skillId));
		return;
	}

	if (data->Type == SkillType::Self)
	{
		this->ExecuteCast(skillId, targetKind, cell, target, autoCast);
		return;
	}

	if (data->Range > 0 && !this->IsInRangeForSkill(data, cell, data->Range, data->MinRange))
	{
		if (data->UseRecordedPointForRange
			|| !abstract_cast<FootClass*>(this->pTechno))
		{
			SkillStatus::PlayFailFeedback(data);

			return;
		}
		if (this->Pending.Active)
		{
			this->CancelPendingCast();
		}
		this->ReportUiChange(skillId, SkillUiChangeKind::PendingStart,
			0, 1, "request-approach");
		this->Pending = {};
		this->Pending.Active = true;
		this->Pending.SkillId = skillId;
		this->Pending.Kind = targetKind;
		this->Pending.Cell = cell;
		this->Pending.Target = target;
		this->Pending.AutoCast = autoCast;

		// MinRange takes priority over any approach mode: back off first.
		if (this->IsTooCloseForSkill(data, cell, data->MinRange))
		{
			if (data->UseRecordedPointForRange)
			{
				SkillStatus::PlayFailFeedback(data);
				return;
			}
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
	if (!this->IsCellAllowed(skillId, CellClass::Coord2Cell(techno->GetCoords())))
	{
		return false;
	}

	if (data->HasBuildingEffect())
	{
		// BuildingEffect is architecture-level: only BuildingClass is legal.
		// Ownership is still controlled by the normal Affects* switches.
		BuildingClass* building = abstract_cast<BuildingClass*>(target);
		if (!building || !building->Owner || !this->pTechno || !this->pTechno->Owner)
		{
			return false;
		}
		if (!data->TargetFilter.CanAffectHouse(
			this->pTechno->Owner, building->Owner)
			|| !data->TargetFilter.CanAffectType(building))
		{
			return false;
		}
		if (data->TargetFilter.HasMarks())
		{
			std::vector<std::string> marks{};
			if (AttachEffect* targetAE = GetAEManager<TechnoExt>(building))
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
bool SkillStatus::IsLandAllowed(const SkillTypeData* data, const CellStruct& cell)
{
	if (!data || data->NotAffectLands.empty())
	{
		return true;
	}
	CellClass* pCell = MapClass::Instance->TryGetCellAt(cell);
	if (!pCell)
	{
		return false;
	}
	LandType land = pCell->LandType;
	if (land == LandType::Water && (pCell->Flags & CellFlags::Bridge))
	{
		land = LandType::Road;
	}
	return !data->IsLandBlocked(land);
}

bool SkillStatus::IsCellAllowed(uint64_t skillId, const CellStruct& cell)
{
	const SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data || !this->pTechno || !this->pTechno->Owner)
	{
		return false;
	}
	if (!IsLandAllowed(data, cell))
	{
		return false;
	}
	if (!data->SubjectToCliffs && !data->SubjectToWalls)
	{
		return true;
	}
	CellClass* target = MapClass::Instance->TryGetCellAt(cell);
	CellClass* source = MapClass::Instance->TryGetCellAt(this->pTechno->GetCoords());
	if (!source || !target)
	{
		return false;
	}
	const CellStruct start = CellClass::Coord2Cell(this->pTechno->GetCoords());
	int x0 = static_cast<int>(start.X);
	int y0 = static_cast<int>(start.Y);
	const int x1 = static_cast<int>(cell.X);
	const int y1 = static_cast<int>(cell.Y);
	const int dx = std::abs(x1 - x0);
	const int sx = x0 < x1 ? 1 : -1;
	const int dy = -std::abs(y1 - y0);
	const int sy = y0 < y1 ? 1 : -1;
	int err = dx + dy;
	CellClass* previous = source;
	while (x0 != x1 || y0 != y1)
	{
		const int e2 = 2 * err;
		if (e2 >= dy)
		{
			err += dy;
			x0 += sx;
		}
		if (e2 <= dx)
		{
			err += dx;
			y0 += sy;
		}
		CellClass* current = MapClass::Instance->TryGetCellAt(
			CellStruct{ static_cast<short>(x0), static_cast<short>(y0) });
		if (!current)
		{
			continue;
		}
		if (data->SubjectToCliffs && previous
			&& current != source
			&& TrajectoryHelper::IsCliffHit(source, previous, current))
		{
			return false;
		}
		if (data->SubjectToWalls
			&& TrajectoryHelper::IsWallHit(source, current, target, this->pTechno->Owner))
		{
			return false;
		}
		previous = current;
	}
	return true;
}

bool SkillStatus::ForceCast(uint64_t skillId, uint8_t targetKind,
	CellStruct cell, TargetClass target)
{
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data || !this->pTechno || !this->pTechno->IsAlive || this->pTechno->InLimbo)
	{
		return false;
	}
	if (!this->CanCastByDesignators(skillId, cell, true))
	{
		return false;
	}
	if (IsProductionSkill(data))
	{
		return false;
	}
	const bool kindOk =
		((data->Type == SkillType::Self || IsProductionSkill(data)) && targetKind == 0)
		|| (data->Type == SkillType::Target
			&& (targetKind == 2
				|| (data->AllowGround && targetKind == 1)
				|| (data->UseOnSelf && targetKind == 0)));
	if (!kindOk)
	{
		return false;
	}
	if (data->HasBuildingEffect()
		&& (targetKind != 2 || !abstract_cast<BuildingClass*>(target.As_Object())))
	{
		return false;
	}
	if (data->HasOwnerTransfer() && targetKind != 2)
	{
		return false;
	}
	if (data->Type == SkillType::Target && targetKind == 2
		&& !this->IsValidTarget(skillId, target.As_Object()))
	{
		return false;
	}
	if (data->Type == SkillType::Target && targetKind != 0
		&& !this->IsCellAllowed(skillId, cell))
	{
		return false;
	}
	if (data->Type == SkillType::Self
		&& !IsLandAllowed(data, CellClass::Coord2Cell(this->pTechno->GetCoords())))
	{
		return false;
	}

	// Forced cast: no cost, cooldown, charge, range, aiming or UI event.
	// It reuses the skill's stage effects and target validation only.
	this->ApplyTeleport(data, data->Cast, cell);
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
	return true;
}

bool SkillStatus::ForceCastAttackTarget(uint64_t sourceSkillId)
{
	if (!this->pTechno || !this->pTechno->IsAlive || this->pTechno->InLimbo
		|| sourceSkillId == 0)
	{
		return false;
	}
	SkillTypeData* data = SkillTypeRegistry::Get(sourceSkillId);
	if (!data || data->Type != SkillType::Target)
	{
		return false;
	}
	AbstractClass* attackTarget = this->pTechno->Target;
	if (!attackTarget)
	{
		return false;
	}
	if (data->HasBuildingEffect()
		&& !abstract_cast<BuildingClass*>(attackTarget))
	{
		return false;
	}
	if (!this->IsValidTarget(sourceSkillId, attackTarget))
	{
		return false;
	}
	const CellStruct cell = CellClass::Coord2Cell(attackTarget->GetCoords());
	if (!this->IsCellAllowed(sourceSkillId, cell))
	{
		return false;
	}
	TargetClass target(attackTarget);
	// External skill: no ownership/pending check. Build a fresh pending and
	// aim it at the engine attack target of the AE victim.
	this->Pending = {};
	this->Pending.Active = true;
	this->Pending.SkillId = sourceSkillId;
	this->Pending.Kind = 2;
	this->Pending.Cell = cell;
	this->Pending.Target = target;
	this->Pending.AutoCast = true;
	this->StartCast(data, 2, cell, target, true);
	return true;
}
bool SkillStatus::IsAutoCastEnabled(uint64_t skillId)
{
	SkillRuntime* runtime = this->GetRuntime(skillId);
	return runtime && runtime->AutoCastEnabled;
}

bool SkillStatus::HasPendingCast() const
{
	return this->Pending.Active;
}

void SkillStatus::CancelPendingCast(bool report)
{
	if (this->Pending.Active)
	{

	}
	this->StopActionAnim();
	const uint64_t pendingSkill = this->Pending.SkillId;
	const bool pendingActive = this->Pending.Active;
	this->Pending = {};
	this->PendingReadyProduction = 0;
	this->ClearInfantryFacingLock();
	for (auto& [skillId, prod] : this->Productions)
	{
		prod.PendingPlace = false;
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


	this->CancelPendingCast();
	return true;
}

void SkillStatus::OnNewOrder()
{
	if (this->Pending.Active && !this->Pending.IssuingCommand)
	{

		this->CancelPendingCast();
	}
	for (auto& [skillId, prod] : this->Productions)
	{
		if (prod.PendingPlace)
		{
			prod.PendingPlace = false;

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
	const DirStruct desired = this->InfantryFacingLocked
		? DirStruct(this->InfantryLockedFacingRaw)
		: Point2Dir(this->pTechno->GetCoords(), targetPos);
	this->pTechno->PrimaryFacing.SetCurrent(desired);
}

bool SkillStatus::ResolveRecordedPointCoords(CoordStruct& out) const
{
	const RecordedClickPoint* point = nullptr;
	if (this->RecordedPoint.Valid)
	{
		point = &this->RecordedPoint;
	}
	else if (this->ActiveRecordedPoint.Valid)
	{
		point = &this->ActiveRecordedPoint;
	}
	if (!point)
	{
		return false;
	}
	if (point->IsObject)
	{
		TargetClass recordedTarget = point->Target;
		ObjectClass* object = abstract_cast<ObjectClass*>(recordedTarget.As_Object());
		if (!object || !object->IsAlive || object->InLimbo)
		{
			return false;
		}
		out = object->GetCoords();
		return true;
	}
	CellClass* cell = MapClass::Instance->TryGetCellAt(point->Cell);
	if (!cell)
	{
		return false;
	}
	out = cell->GetCoordsWithBridge();
	return true;
}

bool SkillStatus::IsInRangeFrom(const CellStruct& targetCell, int range, int minRange,
	const CoordStruct& origin)
{
	if (range <= 0)
	{
		return true;
	}
	const CoordStruct targetPos = CellClass::Cell2Coord(targetCell);
	const long long dx = static_cast<long long>(targetPos.X) - origin.X;
	const long long dy = static_cast<long long>(targetPos.Y) - origin.Y;
	const long long distanceSq = dx * dx + dy * dy;
	const long long minDistance = static_cast<long long>(minRange) * 256;
	const long long maxDistance = static_cast<long long>(range) * 256;
	if (minRange > 0 && distanceSq < minDistance * minDistance)
	{
		return false;
	}
	return distanceSq <= maxDistance * maxDistance;
}

bool SkillStatus::IsTooCloseFrom(const CellStruct& targetCell, int minRange,
	const CoordStruct& origin)
{
	if (minRange <= 0)
	{
		return false;
	}
	const CoordStruct targetPos = CellClass::Cell2Coord(targetCell);
	const long long dx = static_cast<long long>(targetPos.X) - origin.X;
	const long long dy = static_cast<long long>(targetPos.Y) - origin.Y;
	const long long minDistance = static_cast<long long>(minRange) * 256;
	return dx * dx + dy * dy < minDistance * minDistance;
}

bool SkillStatus::IsInRange(const CellStruct& targetCell, int range, int minRange)
{
	return this->pTechno
		&& this->IsInRangeFrom(targetCell, range, minRange, this->pTechno->GetCoords());
}

bool SkillStatus::IsTooClose(const CellStruct& targetCell, int minRange)
{
	return this->pTechno
		&& this->IsTooCloseFrom(targetCell, minRange, this->pTechno->GetCoords());
}

bool SkillStatus::GetRecordedPointCoords(CoordStruct& out) const
{
	return this->ResolveRecordedPointCoords(out);
}

bool SkillStatus::IsInRangeForSkill(const SkillTypeData* data, const CellStruct& targetCell,
	int range, int minRange)
{
	if (!this->pTechno)
	{
		return false;
	}
	CoordStruct origin = this->pTechno->GetCoords();
	if (data && data->UseRecordedPointForRange)
	{
		this->ResolveRecordedPointCoords(origin);
	}
	return this->IsInRangeFrom(targetCell, range, minRange, origin);
}

bool SkillStatus::IsTooCloseForSkill(const SkillTypeData* data, const CellStruct& targetCell,
	int minRange)
{
	if (!this->pTechno)
	{
		return false;
	}
	CoordStruct origin = this->pTechno->GetCoords();
	if (data && data->UseRecordedPointForRange)
	{
		this->ResolveRecordedPointCoords(origin);
	}
	return this->IsTooCloseFrom(targetCell, minRange, origin);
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
		this->pTechno->ClickedMission(Mission::Move, nullptr, pTargetCell, nullptr);
		this->Pending.IssuingCommand = false;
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

		return;
	}

	CoordStruct landingPos{};
	if (!TryGetLandingPoint(this->pTechno, CellClass::Cell2Coord(dest), landingPos, false, true))
	{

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

}

void SkillStatus::LockInfantryFacing(uint8_t targetKind, TargetClass target, CellStruct cell)
{
	InfantryClass* infantry = abstract_cast<InfantryClass*>(this->pTechno);
	if (!infantry)
	{
		return;
	}
	DirStruct desired = infantry->PrimaryFacing.Current();
	if (targetKind != 0)
	{
		CoordStruct targetPos = CellClass::Cell2Coord(cell);
		if (ObjectClass* object = target.As_Object())
		{
			targetPos = object->GetCoords();
		}
		desired = Point2Dir(infantry->GetCoords(), targetPos);
	}
	infantry->PrimaryFacing.SetCurrent(desired);
	this->InfantryLockedFacingRaw = desired.Raw;
	this->InfantryFacingLocked = true;
}

void SkillStatus::HoldInfantryFacing()
{
	if (!this->InfantryFacingLocked)
	{
		return;
	}
	if (InfantryClass* infantry = abstract_cast<InfantryClass*>(this->pTechno))
	{
		infantry->PrimaryFacing.SetCurrent(
			DirStruct(this->InfantryLockedFacingRaw));
	}
}

void SkillStatus::ClearInfantryFacingLock()
{
	this->InfantryFacingLocked = false;
	this->InfantryLockedFacingRaw = 0;
}

void SkillStatus::BeginStage(const SkillTypeData* data, const SkillStageData& stage,
	SkillStageRuntime& runtime, uint8_t targetKind, CellStruct cell,
	TargetClass target, bool autoCast, bool hooksBeforePending)
{
	if (!data || !this->pTechno)
	{
		return;
	}
	this->LockInfantryFacing(targetKind, target, cell);
	this->ApplyStageTarget(data, stage, targetKind, target, cell);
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
	this->ApplySpawnEnd(data, stage.Spawns, cell, spawnConsume,
		stage.KillOccupying, stage.SpawnOnTerrains);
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
	this->ApplyStageTarget(data, data->Cast, targetKind, target, cell);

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

	if (!data || !this->pTechno)
	{
		return;
	}
	this->ApplyStageTarget(data, data->Channel, targetKind, target, cell);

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
			this->ClearEngineTarget(true);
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
			this->QueueNext(data, this->Pending.Kind, this->Pending.Cell,
				this->Pending.Target);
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

		return;
	}

	if (this->Pending.RangeApproach)
	{
		if (!this->IsInRangeForSkill(data, this->Pending.Cell, data->Range, data->MinRange))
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
		if (this->IsTooCloseForSkill(data, this->Pending.Cell, data->MinRange))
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
		if (!this->IsInRangeForSkill(data, this->Pending.Cell, data->Range, data->MinRange))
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

	if (this->Pending.Retreating && !this->IsTooCloseForSkill(data, this->Pending.Cell, data->MinRange))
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
		if (this->IsTooCloseForSkill(data, this->Pending.Cell, data->MinRange))
		{
			this->Pending.Aiming = false;
			FootClass* foot = abstract_cast<FootClass*>(this->pTechno);
			if (!this->Pending.Retreating || !foot || (foot->CurrentMission != Mission::Move && !foot->Destination))
			{
				this->MoveAwayFromTarget(this->Pending.Cell, data->MinRange + 1);
			}
			return;
		}

		if (!this->IsInRangeForSkill(data, this->Pending.Cell, data->Range, data->MinRange))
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

	if (this->IsTooCloseForSkill(data, this->Pending.Cell, data->MinRange))
	{
		FootClass* foot = abstract_cast<FootClass*>(this->pTechno);
		if (!this->Pending.Retreating || !foot || (foot->CurrentMission != Mission::Move && !foot->Destination))
		{
			this->MoveAwayFromTarget(this->Pending.Cell, data->MinRange + 1);
		}
		return;
	}

	if (this->IsInRangeForSkill(data, this->Pending.Cell, data->Range, data->MinRange))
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
