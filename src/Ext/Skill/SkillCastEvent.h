#pragma once

#include <cstdint>

#include <GeneralStructures.h>
#include <HouseClass.h>
#include <TargetClass.h>
#include <TechnoClass.h>

#include <Ext/Common/SyncEventManager.h>

/// <summary>
/// UI 触发的技能施法。一条命令一个施法者；v1 只处理 Self 目标。
/// </summary>
namespace SkillCastEvent
{
	inline constexpr SyncEventManager::MsgId Id = SyncEventManager::MsgId::SkillCast;

	enum class TargetKind : uint8_t
	{
		Self = 0,
		Cell = 1,
		Object = 2
	};

#pragma pack(push, 1)
	struct EventData
	{
		TargetClass Caster;
		uint64_t SkillId;
		uint8_t Kind;
		CellStruct Cell;
		TargetClass Target;

		EventData()
			: Caster(nullptr)
			, SkillId(0)
			, Kind(0)
			, Cell{}
			, Target(nullptr)
		{
		}
	};
#pragma pack(pop)

	static_assert(sizeof(EventData) <= SyncEventManager::LargePayloadMax,
		"SkillCastEvent payload must fit the large tunnel");

	void Raise(TechnoClass* caster, uint64_t skillId, TargetKind kind, CellStruct cell, AbstractClass* target);
	void Respond(SyncEventManager::Event* pEvent);
}
