#include <GameClasses.h>
#include "SkillStatus.h"

#include <algorithm>
#include <cstring>

#include <HouseClass.h>

#include <Extension/TechnoExt.h>
#include <Extension/TechnoTypeExt.h>

#include <Ext/EffectType/Effect/CounterData.h>
#include <Ext/EffectType/Effect/CounterEffect.h>
#include <Ext/Helper/Scripts.h>
#include <Ext/Helper/Weapon.h>
#include <Ext/ObjectType/AttachEffect.h>

#include <Utilities/Debug.h>

namespace
{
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
}

void SkillStatus::Awake()
{
	RebuildRuntimes();
}

void SkillStatus::OnUpdate()
{
	for (auto& [skillId, runtime] : this->Runtimes)
	{
		SkillTypeData* data = SkillTypeRegistry::Get(skillId);
		if (!data)
		{
			continue;
		}

		if (runtime.Cooldown > 0)
		{
			--runtime.Cooldown;
		}

		if (data->MaxCharges > 0 && data->ChargeTime > 0 && runtime.ChargeCount < data->MaxCharges)
		{
			if (runtime.RechargeTimer > 0)
			{
				--runtime.RechargeTimer;
			}
			if (runtime.RechargeTimer <= 0)
			{
				++runtime.ChargeCount;
				runtime.RechargeTimer = data->ChargeTime;
			}
		}
	}
}

void SkillStatus::Clean()
{
	TechnoScript::Clean();
	this->Runtimes.clear();
}

void SkillStatus::RebuildRuntimes()
{
	if (this->Runtimes.size() > 0)
	{
		return;
	}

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

		SkillRuntime runtime{};
		runtime.SkillId = data->Id;
		runtime.Order = order++;
		runtime.Cooldown = std::max(0, data->InitialCooldown);
		if (data->MaxCharges > 0)
		{
			runtime.ChargeCount = std::clamp(data->InitialCharges, 0, data->MaxCharges);
			runtime.RechargeTimer = data->ChargeTime;
		}
		this->Runtimes[data->Id] = runtime;
	}
}

bool SkillStatus::HasSkill(uint64_t skillId) const
{
	return this->Runtimes.find(skillId) != this->Runtimes.end();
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
		for (const auto& required : requireAE)
		{
			if (!ContainsName(names, required))
			{
				return false;
			}
		}
	}

	if (!requireMark.empty())
	{
		std::vector<std::string> marks{};
		ae->GetMarks(marks);
		for (const auto& required : requireMark)
		{
			if (!ContainsName(marks, required))
			{
				return false;
			}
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

bool SkillStatus::CanPay(const SkillTypeData* data)
{
	if (!data || !this->pTechno)
	{
		return false;
	}

	if (data->CostMoney > 0)
	{
		HouseClass* owner = this->pTechno->Owner;
		if (!owner || !owner->CanTransactMoney(-data->CostMoney))
		{
			return false;
		}
	}

	if (!data->CostCounter.empty())
	{
		AttachEffect* ae = this->GetAE();
		if (!ae)
		{
			return false;
		}
		auto it = ae->Counters.find(data->CostCounter);
		if (it == ae->Counters.end() || !it->second)
		{
			return false;
		}
		if (it->second->CountNum < data->CostCounterAmount)
		{
			return false;
		}
	}

	return true;
}

bool SkillStatus::Pay(const SkillTypeData* data)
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

	if (data->CostMoney > 0)
	{
		HouseClass* owner = this->pTechno->Owner;
		if (!owner || !owner->CanTransactMoney(-data->CostMoney))
		{
			return false;
		}
		owner->TransactMoney(-data->CostMoney);
	}

	if (!data->CostCounter.empty())
	{
		AttachEffect* ae = this->GetAE();
		if (!ae)
		{
			return false;
		}
		auto it = ae->Counters.find(data->CostCounter);
		if (it == ae->Counters.end() || !it->second)
		{
			return false;
		}
		if (it->second->CountNum < data->CostCounterAmount)
		{
			return false;
		}
		it->second->ModifyCount(CounterAction::SUB, data->CostCounterAmount);
	}

	if (data->MaxCharges > 0)
	{
		if (runtime->ChargeCount <= 0)
		{
			return false;
		}
		--runtime->ChargeCount;
		if (runtime->ChargeCount < data->MaxCharges && runtime->RechargeTimer <= 0)
		{
			runtime->RechargeTimer = data->ChargeTime;
		}
	}

	runtime->Cooldown = std::max(0, data->Cooldown);
	return true;
}

bool SkillStatus::CanCast(uint64_t skillId)
{
	if (!this->pTechno || !this->pTechno->IsAlive || this->pTechno->InLimbo)
	{
		return false;
	}

	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data || data->TargetType != SkillTargetType::Self)
	{
		return false;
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
	if (data->MaxCharges > 0 && runtime.ChargeCount <= 0)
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

void SkillStatus::ApplyEffects(const SkillTypeData* data, TargetClass target, CellStruct cell)
{
	if (!data)
	{
		return;
	}

	if (data->EffectWeapon)
	{
		FireWeaponTo(this->pTechno, this->pTechno, this->pTechno, this->pTechno->Owner,
			data->EffectWeapon, CoordStruct::Empty, true);
	}

	if (!data->EffectAE.empty())
	{
		AttachEffect* ae = this->GetAE();
		if (ae)
		{
			ae->Attach(data->EffectAE, false, this->pTechno, this->pTechno->Owner);
		}
	}
}

void SkillStatus::ExecuteCast(uint64_t skillId, uint8_t targetKind, CellStruct cell, TargetClass target)
{
	SkillTypeData* data = SkillTypeRegistry::Get(skillId);
	if (!data)
	{
		return;
	}

	// v1: only Self target; Ground/Object aiming is the next slice.
	if (targetKind != 0 || data->TargetType != SkillTargetType::Self)
	{
		Debug::Log("[Skill] [%s] cast ignored: target kind %d is not implemented yet\n",
			data->ID.c_str(), static_cast<int>(targetKind));
		return;
	}

	if (!this->CanCast(skillId))
	{
		return;
	}

	if (!this->Pay(data))
	{
		return;
	}

	this->ApplyEffects(data, target, cell);

	Debug::Log("[Skill] [%s] cast by [%s]\n", data->ID.c_str(), this->pTechno->GetTechnoType()->ID);
}
