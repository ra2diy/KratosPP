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
	SkillStatus* status = GetStatus(pObject);
	if (!status)
	{
		return;
	}

	status->RemoveSkillEffectOperations(this->InstanceId);

	for (const SkillValueOp& op : Data->Cooldowns)
	{
		SkillTypeData* data = ResolveSkill(op.Skill);
		if (!data)
		{
			continue;
		}
		SkillRuntime* runtime = status->GetRuntime(data->Id);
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
		const int current = runtime ? runtime->ChargeCount : 0;
		status->SetSkillCharges(data->Id, ApplyValue(op.Mode, current, op.Value));
	}

	for (const std::string& skill : Data->Grants)
	{
		SkillTypeData* data = ResolveSkill(skill);
		if (data)
		{
			status->PushSkillEffectGrant(this->InstanceId, data->Id, false);
		}
	}
	for (const std::string& commandSet : Data->CommandSetGrants)
	{
		status->PushCommandSetEffectGrant(this->InstanceId, commandSet);
	}

	for (const std::string& tech : Data->GrantTechs)
	{
		status->GrantTech(tech);
	}
	for (const std::string& tech : Data->RemoveTechs)
	{
		status->RevokeTech(tech);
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
		if (data)
		{
			status->PushSkillEffectGrant(this->InstanceId, data->Id, true);
		}
	}

	TechnoClass* victim = abstract_cast<TechnoClass*, true>(pObject);
	TechnoClass* source = this->AE ? this->AE->pSource : nullptr;
	SkillStatus* victimStatus = victim ? GetStatus(victim) : nullptr;
	SkillStatus* sourceStatus = source ? GetStatus(source) : nullptr;
	auto forceCast = [&](SkillStatus* caster, TechnoClass* targetTechno, const std::string& skill)
	{
		if (!caster || !targetTechno || targetTechno->InLimbo)
		{
			return;
		}
		SkillTypeData* data = ResolveSkill(skill);
		if (!data)
		{
			return;
		}
		const CellStruct cell = CellClass::Coord2Cell(targetTechno->GetCoords());
		caster->ForceCast(data->Id, 2, cell, TargetClass(targetTechno));
	};

	// ForceCastToSource: the AE source casts at the attached object (victim).
	forceCast(sourceStatus, victim, Data->ForceCastToSource);
	// ForceCastToVictim: the attached object casts at the AE source.
	forceCast(victimStatus, source, Data->ForceCastToVictim);
	// ForceCastToTarget: the attached object casts its current aiming skill
	// at its current cell/unit target.
	if (Data->ForceCastToTarget && victimStatus && this->AE)
	{
		victimStatus->ForceCastAttackTarget(this->AE->SourceSkillId);
	}

	++this->_count;
	if (Data->TriggeredTimes > 0 && this->_count >= Data->TriggeredTimes)
	{
		this->Deactivate();
		AE->TimeToDie();
	}
}

void SkillEffect::Clean()
{
	if (_started)
	{
		if (SkillStatus* status = GetStatus(pObject))
		{
			status->RemoveSkillEffectOperations(this->InstanceId);
		}
	}
	this->_count = 0;
	EffectScript::Clean();
}
