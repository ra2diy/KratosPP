#pragma once

#include <cstdint>

#include <Utilities/Stream.h>

struct SkillTypeData;

// Runtime state for one unit x one skill. Only scalar save/load data.
struct SkillRuntime
{
	uint64_t SkillId = 0;   // stable FNV-1a of the canonical section name
	SkillTypeData* Data = nullptr; // cached, not serialized
	int Order = 0;          // order in the unit's Skills= list, for UI only
	int Cooldown = 0;       // remaining cooldown frames
	int CooldownExpire = 0; // absolute frame when cooldown ends
	int ChargeCount = 0;    // current charges
	int RechargeTimer = 0;  // frames until next charge
	int ChargeExpire = 0;   // absolute frame when next charge arrives
	bool AutoCastEnabled = false;
	int AutoCastTimer = 0;
	bool CooldownScheduled = false;
	bool ChargeScheduled = false;
	int LastAvailability = -1; // cached UI availability, not serialized
	int LastCostAffordable = -1; // cached cost affordability, not serialized

	template <typename T>
	bool Serialize(T& stream)
	{
		return stream
			.Process(this->SkillId)
			.Process(this->Order)
			.Process(this->Cooldown)
			.Process(this->ChargeCount)
			.Process(this->RechargeTimer)
			.Process(this->AutoCastEnabled)
			.Process(this->AutoCastTimer)
			.Success();
	}

	bool Load(ExStreamReader& stream)
	{
		return this->Serialize(stream);
	}

	bool Save(ExStreamWriter& stream) const
	{
		return const_cast<SkillRuntime*>(this)->Serialize(stream);
	}
};
