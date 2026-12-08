#include <GameClasses.h>
#include "SkillCastEvent.h"

#include <Ext/Skill/SkillStatus.h>

#include <Extension/TechnoExt.h>
#include <Utilities/Debug.h>

namespace SkillCastEvent
{
	void Raise(TechnoClass* caster, uint64_t skillId, TargetKind kind,
		CellStruct cell, AbstractClass* target)
	{
		if (!caster)
		{
			return;
		}
		std::vector<TechnoClass*> one{ caster };
		EnqueueBatch(one, skillId, kind, cell, target);
	}

	bool EnqueueBatch(const std::vector<TechnoClass*>& casters, uint64_t skillId,
		TargetKind kind, CellStruct cell, AbstractClass* target)
	{
		if (skillId == 0 || casters.empty())
		{
			return false;
		}
		bool anyQueued = false;
		size_t index = 0;
		while (index < casters.size())
		{
			EventData data{};
			data.SkillId = skillId;
			data.Kind = static_cast<uint8_t>(kind);
			data.Cell = cell;
			if (target)
			{
				data.Target = TargetClass(target);
			}

			while (index < casters.size() && data.Count < MaxCasters)
			{
				TechnoClass* caster = casters[index++];
				if (!caster)
				{
					continue;
				}
				data.Casters[data.Count++] = TargetClass(caster);
			}
			if (data.Count == 0)
			{
				break;
			}
			HouseClass* house = nullptr;
			for (uint8_t i = 0; i < data.Count && !house; ++i)
			{
				TechnoClass* candidate = data.Casters[i].As_Techno();
				if (candidate && candidate->Owner)
				{
					house = candidate->Owner;
				}
			}
			if (!house)
			{
				continue;
			}
			anyQueued = SyncEventManager::Raise(Id, house, data) || anyQueued;
		}
		return anyQueued;
	}

	void Respond(SyncEventManager::Event* pEvent)
	{
		if (!pEvent)
		{
			return;
		}
		EventData* data = SyncEventManager::GetPayload<EventData>(pEvent);
		const uint8_t count = data->Count > MaxCasters ? MaxCasters : data->Count;
		for (uint8_t i = 0; i < count; ++i)
		{
			TechnoClass* caster = data->Casters[i].As_Techno();
			if (!caster || !caster->IsAlive || caster->InLimbo)
			{
				continue;
			}
			TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(caster);
			if (!ext)
			{
				continue;
			}
			SkillStatus* status = ext->GetScript<SkillStatus>();
			if (!status)
			{
				Debug::Log("[Skill] cast event: caster [%s] has no SkillStatus\n",
					caster->GetTechnoType()->ID);
				continue;
			}
			status->RequestCast(data->SkillId, data->Kind, data->Cell, data->Target);
		}
	}
}

namespace SkillCommandEvent
{
	namespace
	{
		void ApplyCommand(SkillStatus* status, const EventData* data)
		{
			if (!status || !data)
			{
				return;
			}

			switch (static_cast<Command>(data->CommandKind))
			{
			case Command::AutoCastToggle:
				status->SetAutoCastEnabled(data->SkillId, data->Enabled != 0);
				break;
			case Command::ProductionAdd:
				status->AddProductionOrder(data->SkillId, false);
				break;
			case Command::ProductionSuspend:
				status->SuspendProduction(data->SkillId, true);
				break;
			case Command::ProductionResume:
				status->ResumeProduction(data->SkillId);
				break;
			case Command::ProductionCancelQueue:
				status->CancelQueuedProduction(data->SkillId);
				break;
			case Command::ProductionCancelOrder:
				status->CancelProductionOrder(data->SkillId);
				break;
			case Command::ProductionCancelReady:
				status->CancelProductionReady(data->SkillId);
				break;
			case Command::PlaceProduction:
				status->RequestPlaceProduction(data->SkillId, data->Cell);
				break;
			case Command::ProductionReadySelect:
				status->SetPendingReadyProduction(data->SkillId);
				break;
			case Command::CancelPending:
				status->CancelPendingCast();
				break;
			default:
				break;
			}
		}
	}

	bool Raise(TechnoClass* caster, uint64_t skillId, Command command,
		CellStruct cell, bool enabled)
	{
		if (!caster)
		{
			return false;
		}
		std::vector<TechnoClass*> one{ caster };
		return EnqueueBatch(one, skillId, command, cell, enabled);
	}

	bool EnqueueBatch(const std::vector<TechnoClass*>& casters, uint64_t skillId,
		Command command, CellStruct cell, bool enabled)
	{
		if (skillId == 0 && command != Command::CancelPending)
		{
			return false;
		}
		bool anyQueued = false;
		size_t index = 0;
		while (index < casters.size())
		{
			EventData data{};
			data.SkillId = skillId;
			data.CommandKind = static_cast<uint8_t>(command);
			data.Enabled = enabled ? 1 : 0;
			data.Cell = cell;

			while (index < casters.size() && data.Count < MaxCasters)
			{
				TechnoClass* caster = casters[index++];
				if (!caster)
				{
					continue;
				}
				data.Casters[data.Count++] = TargetClass(caster);
			}
			if (data.Count == 0)
			{
				break;
			}
			HouseClass* house = nullptr;
			for (uint8_t i = 0; i < data.Count && !house; ++i)
			{
				TechnoClass* candidate = data.Casters[i].As_Techno();
				if (candidate && candidate->Owner)
				{
					house = candidate->Owner;
				}
			}
			if (!house)
			{
				continue;
			}
			anyQueued = SyncEventManager::Raise(Id, house, data) || anyQueued;
		}
		return anyQueued;
	}

	void Respond(SyncEventManager::Event* pEvent)
	{
		if (!pEvent)
		{
			return;
		}
		EventData* data = SyncEventManager::GetPayload<EventData>(pEvent);
		const uint8_t count = data->Count > MaxCasters ? MaxCasters : data->Count;
		for (uint8_t i = 0; i < count; ++i)
		{
			TechnoClass* caster = data->Casters[i].As_Techno();
			if (!caster || !caster->IsAlive || caster->InLimbo)
			{
				continue;
			}
			TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(caster);
			if (!ext)
			{
				continue;
			}
			ApplyCommand(ext->GetScript<SkillStatus>(), data);
		}
	}
}

namespace
{
	const SyncEventManager::Registrar _skillCastReg(SkillCastEvent::Id, sizeof(SkillCastEvent::EventData), &SkillCastEvent::Respond);
	const SyncEventManager::Registrar _skillCommandReg(SkillCommandEvent::Id, sizeof(SkillCommandEvent::EventData), &SkillCommandEvent::Respond);
}
