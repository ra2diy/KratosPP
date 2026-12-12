#include <exception>
#include <Windows.h>

#include <GeneralStructures.h>
#include <TechnoClass.h>
#include <FootClass.h>
#include <InfantryClass.h>

#include <Extension.h>
#include <Utilities/Macro.h>

#include <Extension/TechnoExt.h>
#include <Extension/WarheadTypeExt.h>

#include <Ext/TechnoType/TechnoStatus.h>
#include <Ext/Skill/SkillStatus.h>

DEFINE_HOOK(0x5194EF, InfantryClass_DrawIt_InAir_Shadow_Skip, 0x5)
{
	GET(InfantryClass*, pInf, EBP);
	if (pInf->Type->NoShadow || pInf->CloakState != CloakState::Uncloaked)
	{
		return 0x51958A;
	}
	return 0;
}

#pragma region Infantry death anims
DEFINE_HOOK(0x5184F7, Infantry_ReceiveDamage_DeathAnim, 0x8)
{
	GET(InfantryClass*, pInf, ESI);
	if (TechnoStatus* status = GetStatus<TechnoExt, TechnoStatus>(pInf))
	{
		if (status->PlayDestroyAnims())
		{
			if (pInf->Type->NotHuman || pInf->IsInAir())
			{
				pInf->UnInit();
				return 0x5185E5;
			}
			return 0x5185F1;
		}
	}
	return 0;
}
#pragma endregion

// DEFINE_HOOK(0x51F5C0, Infantry_Mission_Hunt_Deploy, 0x6)
// {
// 	GET(InfantryClass*, pInf, ESI);
// 	Sequence doing = pInf->SequenceAnim;
// 	AbstractClass* pTarget = pInf->Target;
// 	if (!pInf->Owner->IsControlledByHuman()
// 		&& pTarget && pInf->IsCloseEnough(pTarget, pInf->SelectWeapon(pTarget))
// 		&& doing != Sequence::Deploy && doing != Sequence::Deployed && doing != Sequence::DeployedFire && doing != Sequence::DeployedIdle)
// 	{
// 		int result = pInf->UpdateDeplory();
// 		if (result != -1)
// 		{
// 			R->EAX(result);
// 			return 0x51F5BE;
// 		}
// 	}
// 	return 0;
// }

DEFINE_HOOK_AGAIN(0x518F82, InfantryClass_GetCurrentFrame_SkillAction, 0x6)
DEFINE_HOOK(0x518F29, InfantryClass_GetCurrentFrame_SkillAction, 0x5)
{
	GET(InfantryClass*, pInf, EBP);
	int custom = -1;
	if (TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(pInf))
	{
		if (SkillStatus* status = ext->GetScript<SkillStatus>())
		{
			custom = status->GetInfantryActionFrame(pInf);
		}
	}

	if (custom >= 0)
	{
		R->EAX(custom);
	}

	if (R->Origin() == 0x518F82)
	{
		// add eax,ecx; pop ebx; add esp,20h
		if (custom < 0)
		{
			R->EAX(R->EAX() + R->ECX());
		}
		R->EBX(R->Stack<int>(0));
		R->ESP(R->ESP() + 4 + 0x20);
		return 0x518F88;
	}

	// add eax,ecx; add esp,20h
	if (custom < 0)
	{
		R->EAX(R->EAX() + R->ECX());
	}
	R->ESP(R->ESP() + 0x20);
	return 0x518F2E;
}
