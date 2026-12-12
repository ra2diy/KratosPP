#include <exception>
#include <Windows.h>

#include <AnimClass.h>
#include <BuildingClass.h>
#include <TechnoClass.h>
#include <UnitClass.h>

#include <Extension.h>
#include <Utilities/Macro.h>

#include <Extension/TechnoExt.h>

#include <Ext/Common/CommonStatus.h>
#include <Ext/Common/ScenarioInitScope.h>
#include <Ext/TechnoType/TechnoStatus.h>

#include <Ext/Helper/Scripts.h>

#pragma region Building explosion anims

DEFINE_HOOK(0x441A26, BuildingClass_Destroy_Explosion_Remap, 0x5)
{
	GET(TechnoClass*, pTechno, ESI);
	GET(AnimClass*, pAnim, EBP);
	if (pAnim)
	{
		pAnim->Owner = pTechno->Owner;
	}
	return 0x4418EC;
}

DEFINE_HOOK(0x441B22, BuildingClass_Destroy_Exploding_Remap, 0x6)
{
	GET(TechnoClass*, pTechno, ESI);
	GET(AnimClass*, pAnim, EBP);
	if (pAnim)
	{
		pAnim->Owner = pTechno->Owner;
	}
	return 0;
}

DEFINE_HOOK(0x441D41, BuildingClass_Destroy_DestroyAnim_Remap, 0x6)
{
	GET(TechnoClass*, pTechno, ESI);
	GET(AnimClass*, pAnim, EDI);
	if (pAnim)
	{
		pAnim->Owner = pTechno->Owner;
	}
	return 0;
}
#pragma endregion

// GiftBox will release a building onto a cell of existing buildings.
// if that gift is not a virtual unit like Stand. I will add it to the occupy objects,
// When a building want to clear occupy spot, check if there has another building at the same cell,
// Skip the change the OccFlag of this cell.
DEFINE_HOOK(0x453E02, BuildingClass_Clear_Occupy_Spot_Skip, 0x6)
{
	GET(TechnoClass*, pTechno, ESI);
	GET(CellClass*, pCell, EAX);
	ObjectClass* pObject = pCell->FirstObject;
	do
	{
		if (pObject)
		{
			switch (pObject->WhatAmI())
			{
			case AbstractType::Building:
			{
				if (pObject != pTechno)
				{
					// skip change the OccFlag of this cell
					return 0x453E12;
				}
				break;
			}
			}
		}
	} while (pObject && (pObject = pObject->NextObject) != nullptr);
	return 0;
}

// Mission_Construction 完成建造动画后原顺序是：
//   Begin_Mode(Idle); Place(0); QueueMission(Guard); ClearBuildup;
// ForcePlace 的建筑需要重建 Idle/ActiveAnim。
DEFINE_HOOK(0x449AC5, BuildingClass_MissionConstruction_BeforeIdle, 0x5)
{
	GET(BuildingClass*, pBuilding, ESI);

	TechnoStatus* pStatus = GetStatus<TechnoExt, TechnoStatus>(pBuilding);
	if (pStatus && pStatus->ForcePlaced)
	{
		pStatus->ForcePlaced = false;
		pBuilding->BState = BStateType::None; // LastSuperStage = -1
		// Begin_Mode 只在 ScenarioInit 下才会 PlayAnim(baIdle/baActive...)；
		// ForcePlace 之前 DestroyNthAnim(All) 已经把 Unlimbo 生成的
		// ActiveAnim（NACNST 的钳子）删掉了，这里必须重新生成。
		ScenarioInitScope scope;
		pBuilding->BeginMode(BStateType::Idle);

		// BeginMode(Idle) 已重建 Idle/Active；只补 SuperAnim 对应的 Super 槽
		pBuilding->PlayNthAnim(BuildingAnimSlot::Super);
	}
	else
	{
		pBuilding->BeginMode(BStateType::Idle);
	}
	return 0x449ACE;
}

#pragma region BuildingWaypoints

static bool __fastcall BuildingTypeClass_CanUseWaypoint(BuildingTypeClass* pThis)
{
	return General::Data()->BuildingWaypoints;
}
DEFINE_FUNCTION_JUMP(VTABLE, 0x7E4610, BuildingTypeClass_CanUseWaypoint)

DEFINE_HOOK(0x4AE95E, DisplayClass_sub_4AE750_DisallowBuildingNonAttackPlanning, 0x5)
{
	enum { SkipGameCode = 0x4AE982 };

	GET(ObjectClass* const, pObject, ECX);
	LEA_STACK(CellStruct*, pCell, STACK_OFFSET(0x20, 0x8));

	const auto action = pObject->MouseOverCell(pCell);

	if (!PlanningNodeClass::PlanningModeActive || pObject->WhatAmI() != AbstractType::Building || action == Action::Attack)
		pObject->CellClickedAction(action, pCell, pCell, false);

	return SkipGameCode;
}

#pragma endregion
