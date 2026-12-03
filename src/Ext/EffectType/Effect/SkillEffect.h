#pragma once

#include <string>
#include <vector>

#include <TechnoClass.h>

#include "../EffectScript.h"
#include <Ext/Skill/SkillRuntime.h>
#include "SkillData.h"

class SkillEffect : public EffectScript
{
public:
	EFFECT_SCRIPT(Skill);

	virtual void Clean() override;
	virtual void OnStart() override;

	template <typename T>
	bool Serialize(T& stream)
	{
		return stream.Success();
	}

	virtual bool Load(ExStreamReader& stream, bool registerForChange) override
	{
		EffectScript::Load(stream, registerForChange);
		return this->Serialize(stream);
	}
	virtual bool Save(ExStreamWriter& stream) const override
	{
		EffectScript::Save(stream);
		return const_cast<SkillEffect*>(this)->Serialize(stream);
	}

private:
	struct ValueSnapshot
	{
		uint64_t SkillId = 0;
		bool Existed = false;
		SkillRuntime Runtime{};
	};

	struct GrantSnapshot
	{
		uint64_t SkillId = 0;
		bool Existed = false;
		SkillRuntime Runtime{};
	};

	std::vector<ValueSnapshot> CooldownSnapshots{};
	std::vector<ValueSnapshot> ChargeSnapshots{};
	std::vector<GrantSnapshot> GrantSnapshots{};
	std::vector<GrantSnapshot> RemoveSnapshots{};
	std::vector<std::string> AddedCommandSets{};
	std::vector<std::string> AddedTechs{};
	std::vector<std::string> RemovedTechs{};

	void Revert();
};
