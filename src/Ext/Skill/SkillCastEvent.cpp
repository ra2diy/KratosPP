#include <GameClasses.h>
#include "SkillCastEvent.h"

#include <Ext/Skill/SkillStatus.h>

#include <Extension/TechnoExt.h>
#include <Utilities/Debug.h>

namespace SkillCastEvent
{
	void Raise(TechnoClass* caster, uint64_t skillId, TargetKind kind, CellStruct cell, AbstractClass* target)
	{
		if (!caster || skillId == 0)
		{
			return;
		}

		HouseClass* house = caster->Owner;
		if (!house)
		{
			return;
		}

		EventData data{};
		data.Caster = TargetClass(caster);
		data.SkillId = skillId;
		data.Kind = static_cast<uint8_t>(kind);
		data.Cell = cell;
		if (target)
		{
			data.Target = TargetClass(target);
		}

		SyncEventManager::Raise(Id, house, data);
	}

	void Respond(SyncEventManager::Event* pEvent)
	{
		if (!pEvent)
		{
			return;
		}

		EventData* data = SyncEventManager::GetPayload<EventData>(pEvent);
		TechnoClass* caster = data->Caster.As_Techno();
		if (!caster || !caster->IsAlive || caster->InLimbo)
		{
			return;
		}

		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(caster);
		if (!ext)
		{
			return;
		}

		SkillStatus* status = ext->GetScript<SkillStatus>();
		if (!status)
		{
			Debug::Log("[Skill] cast event: caster [%s] has no SkillStatus\n", caster->GetTechnoType()->ID);
			return;
		}

		status->ExecuteCast(data->SkillId, data->Kind, data->Cell, data->Target);
	}
}

namespace
{
	const SyncEventManager::Registrar _skillCastReg(SkillCastEvent::Id, sizeof(SkillCastEvent::EventData), &SkillCastEvent::Respond);
}
