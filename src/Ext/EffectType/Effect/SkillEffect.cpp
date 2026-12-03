#include "SkillEffect.h"

#include <Ext/Helper/Scripts.h>
#include <Ext/Skill/SkillStatus.h>
#include <Ext/Skill/SkillTypeData.h>
#include <Extension/TechnoExt.h>
#include <Extension/HouseExt.h>

namespace
{
	SkillStatus* GetStatus(ObjectClass* object)
	{
		TechnoClass* techno = abstract_cast<TechnoClass*, true>(object);
		if (!techno)
		{
			return nullptr;
		}
		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(techno);
		return ext ? ext->GetScript<SkillStatus>() : nullptr;
	}

	SkillTypeData* ResolveSkill(const std::string& name)
	{
		return name.empty() ? nullptr : SkillTypeRegistry::GetOrRegister(name);
	}

	int ApplyValue(SkillOpMode mode, int current, int value)
	{
		switch (mode)
		{
		case SkillOpMode::ADD:
			return current + value;
		case SkillOpMode::SUB:
			return current - value;
		default:
			return value;
		}
	}
}

void SkillEffect::OnStart()
{
	CooldownSnapshots.clear();
	ChargeSnapshots.clear();
	GrantSnapshots.clear();
	RemoveSnapshots.clear();
	AddedCommandSets.clear();
	AddedTechs.clear();
	RemovedTechs.clear();

	SkillStatus* status = GetStatus(pObject);
	Debug::Log("[SkillAE] start object=%p status=%p grants=%d sets=%d removes=%d\n",
		pObject, status, static_cast<int>(Data->Grants.size()),
		static_cast<int>(Data->CommandSetGrants.size()), static_cast<int>(Data->Removes.size()));
	if (!status)
	{
		return;
	}

	for (const SkillValueOp& op : Data->Cooldowns)
	{
		SkillTypeData* data = ResolveSkill(op.Skill);
		if (!data)
		{
			continue;
		}
		SkillRuntime* runtime = status->GetRuntime(data->Id);
		ValueSnapshot snapshot{};
		snapshot.SkillId = data->Id;
		snapshot.Existed = runtime != nullptr;
		if (runtime)
		{
			snapshot.Runtime = *runtime;
		}
		CooldownSnapshots.push_back(snapshot);

		const int current = runtime ? runtime->Cooldown : 0;
		status->SetSkillCooldown(data->Id, ApplyValue(op.Mode, current, op.Value));
	}

	for (const SkillValueOp& op : Data->Charges)
	{
		SkillTypeData* data = ResolveSkill(op.Skill);
		if (!data)
		{
			continue;
		}
		SkillRuntime* runtime = status->GetRuntime(data->Id);
		ValueSnapshot snapshot{};
		snapshot.SkillId = data->Id;
		snapshot.Existed = runtime != nullptr;
		if (runtime)
		{
			snapshot.Runtime = *runtime;
		}
		ChargeSnapshots.push_back(snapshot);

		const int current = runtime ? runtime->ChargeCount : 0;
		status->SetSkillCharges(data->Id, ApplyValue(op.Mode, current, op.Value));
	}

	for (const std::string& skill : Data->Grants)
	{
		SkillTypeData* data = ResolveSkill(skill);
		if (!data)
		{
			continue;
		}
		SkillRuntime* runtime = status->GetRuntime(data->Id);
		GrantSnapshot snapshot{};
		snapshot.SkillId = data->Id;
		snapshot.Existed = runtime != nullptr;
		if (runtime)
		{
			snapshot.Runtime = *runtime;
		}
		GrantSnapshots.push_back(snapshot);
		Debug::Log("[SkillAE] grant skill=%s existed=%d\n", skill.c_str(), snapshot.Existed ? 1 : 0);
		status->GrantSkill(skill);
	}
	for (const std::string& commandSet : Data->CommandSetGrants)
	{
		const std::vector<std::string> before = status->GetGrantedCommandSets();
		if (std::find(before.begin(), before.end(), commandSet) == before.end())
		{
			Debug::Log("[SkillAE] grant set=%s\n", commandSet.c_str());
			status->GrantCommandSet(commandSet);
			AddedCommandSets.push_back(commandSet);
		}
	}

	if (Data->KillAll || !Data->KillAffectTypes.empty() || !Data->KillNotAffectTypes.empty()
		|| !Data->KillAffectMarks.empty() || !Data->KillNotAffectMarks.empty()
		|| !Data->KillChannelingSkills.empty() || !Data->KillChannelingMarks.empty())
	{
		SkillChannelingFilter filter{};
		filter.KillAll = Data->KillAll;
		filter.AffectTypes = Data->KillAffectTypes;
		filter.NotAffectTypes = Data->KillNotAffectTypes;
		filter.AffectMarks = Data->KillAffectMarks;
		filter.NotAffectMarks = Data->KillNotAffectMarks;
		if (!Data->KillChannelingSkills.empty() && filter.AffectTypes.empty())
		{
			filter.AffectTypes = Data->KillChannelingSkills;
		}
		if (!Data->KillChannelingMarks.empty() && filter.AffectMarks.empty())
		{
			filter.AffectMarks = Data->KillChannelingMarks;
		}
		status->KillChanneling(filter);
	}

	for (const std::string& name : Data->Removes)
	{
		SkillTypeData* data = ResolveSkill(name);
		if (!data)
		{
			continue;
		}
		SkillRuntime* runtime = status->GetRuntime(data->Id);
		GrantSnapshot snapshot{};
		snapshot.SkillId = data->Id;
		snapshot.Existed = runtime != nullptr;
		if (runtime)
		{
			snapshot.Runtime = *runtime;
		}
		RemoveSnapshots.push_back(snapshot);

		Debug::Log("[SkillAE] remove skill=%s existed=%d\n", name.c_str(), snapshot.Existed ? 1 : 0);
		status->RevokeSkill(data->Id);
	}
}

void SkillEffect::Revert()
{
	SkillStatus* status = GetStatus(pObject);
	if (!status)
	{
		return;
	}

	for (const ValueSnapshot& snapshot : CooldownSnapshots)
	{
		if (snapshot.Existed)
		{
			status->RestoreSkill(snapshot.SkillId, snapshot.Runtime);
		}
	}
	for (const ValueSnapshot& snapshot : ChargeSnapshots)
	{
		if (snapshot.Existed)
		{
			status->RestoreSkill(snapshot.SkillId, snapshot.Runtime);
		}
	}
	for (const GrantSnapshot& snapshot : GrantSnapshots)
	{
		if (snapshot.Existed)
		{
			status->RestoreSkill(snapshot.SkillId, snapshot.Runtime);
		}
		else
		{
			status->RevokeSkill(snapshot.SkillId);
		}
	}
	for (const std::string& commandSet : AddedCommandSets)
	{
		status->RevokeCommandSet(commandSet);
	}
	TechnoClass* techno = abstract_cast<TechnoClass*, true>(pObject);
	HouseTech* houseTech = techno && techno->Owner ? HouseTech::Get(techno->Owner) : nullptr;
	if (houseTech)
	{
		for (const std::string& tech : AddedTechs) houseTech->Revoke(tech);
		for (const std::string& tech : RemovedTechs) houseTech->Grant(tech);
	}
	for (const GrantSnapshot& snapshot : RemoveSnapshots)
	{
		if (snapshot.Existed)
		{
			status->RestoreSkill(snapshot.SkillId, snapshot.Runtime);
		}
	}
}

void SkillEffect::Clean()
{
	Debug::Log("[SkillAE] clean started=%d grants=%d sets=%d removes=%d\n",
		_started ? 1 : 0, static_cast<int>(GrantSnapshots.size()),
		static_cast<int>(AddedCommandSets.size()), static_cast<int>(RemoveSnapshots.size()));
	if (_started)
	{
		Revert();
	}
	GrantSnapshots.clear();
	AddedCommandSets.clear();
	RemoveSnapshots.clear();
	CooldownSnapshots.clear();
	ChargeSnapshots.clear();
	EffectScript::Clean();
}
