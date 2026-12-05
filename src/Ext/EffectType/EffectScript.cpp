#include "EffectScript.h"

#include <Ext/Helper/Status.h>

AttachEffectScript* EffectScript::GetAE()
{
	if (!_ae)
	{
		_ae = dynamic_cast<AttachEffectScript*>(_parent);
	}
	return _ae;
}

void EffectScript::Start()
{
	_started = true;
	EffectData* data = GetData();
	if (data && data->GetEffectScriptName() == "SkillEffect")
	{
		Debug::Log("[SkillAE] EffectScript::Start name=%s pObject=%p\n", Name.c_str(), pObject);
	}
	OnStart();
}

void EffectScript::Pause()
{
	_pause = true;
	OnPause();
}

void EffectScript::Recover()
{
	if (!_started)
	{
		Start();
	}
	else
	{
		OnRecover();
		_pause = false;
	}
}
