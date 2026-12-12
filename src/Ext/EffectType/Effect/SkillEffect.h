#pragma once

#include <string>

#include <TechnoClass.h>

#include "../EffectScript.h"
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
		return stream
			.Process(this->_count)
			.Success();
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
	int _count = 0;
};
