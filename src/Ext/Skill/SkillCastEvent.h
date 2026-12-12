#pragma once

#include <cstdint>
#include <vector>

#include <GeneralStructures.h>
#include <HouseClass.h>
#include <TargetClass.h>
#include <TechnoClass.h>

#include <Ext/Common/SyncEventManager.h>

/// <summary>
/// UI 触发的技能施法与生产命令。按包携带多个施法者，支持 Self、Cell、Object 目标。
/// </summary>
namespace SkillCommandEvent
{
	inline constexpr SyncEventManager::MsgId Id = SyncEventManager::MsgId::SkillCommand;

	enum class Command : uint8_t
	{
		AutoCastToggle = 0,
		ProductionAdd = 1,
		ProductionSuspend = 2,
		ProductionResume = 3,
		ProductionCancelQueue = 4,
		ProductionCancelOrder = 5,
		ProductionCancelReady = 6,
		PlaceProduction = 7,
		ProductionReadySelect = 8,
		CancelPending = 9
	};

	inline constexpr size_t MaxCasters = 16;

#pragma pack(push, 1)
	struct EventData
	{
		uint8_t Count;
		TargetClass Casters[MaxCasters];
		uint64_t SkillId;
		uint8_t CommandKind;
		uint8_t Enabled;
		CellStruct Cell;

		EventData()
			: Count(0)
			, SkillId(0)
			, CommandKind(0)
			, Enabled(0)
			, Cell{}
		{
		}
	};
#pragma pack(pop)

	static_assert(sizeof(EventData) <= SyncEventManager::LargePayloadMax,
		"SkillCommandEvent payload must fit the large tunnel");

	bool Raise(TechnoClass* caster, uint64_t skillId, Command command,
		CellStruct cell = CellStruct{}, bool enabled = true);
	bool EnqueueBatch(const std::vector<TechnoClass*>& casters, uint64_t skillId,
		Command command, CellStruct cell = CellStruct{}, bool enabled = true);
	void Respond(SyncEventManager::Event* pEvent);
}

namespace SkillCastEvent
{
	inline constexpr SyncEventManager::MsgId Id = SyncEventManager::MsgId::SkillCast;

	enum class TargetKind : uint8_t
	{
		Self = 0,
		Cell = 1,
		Object = 2
	};

	inline constexpr size_t MaxCasters = 16;

#pragma pack(push, 1)
	struct EventData
	{
		uint8_t Count;
		TargetClass Casters[MaxCasters];
		uint64_t SkillId;
		uint8_t Kind;
		uint8_t Queue;
		CellStruct Cell;
		TargetClass Target;

		EventData()
			: Count(0)
			, SkillId(0)
			, Kind(0)
			, Queue(0)
			, Cell{}
			, Target(nullptr)
		{
		}
	};
#pragma pack(pop)

	static_assert(sizeof(EventData) <= SyncEventManager::LargePayloadMax,
		"SkillCastEvent payload must fit the large tunnel");

	void Raise(TechnoClass* caster, uint64_t skillId, TargetKind kind, CellStruct cell, AbstractClass* target);
	bool EnqueueBatch(const std::vector<TechnoClass*>& casters, uint64_t skillId,
		TargetKind kind, CellStruct cell, AbstractClass* target, bool queue = false);
	void Respond(SyncEventManager::Event* pEvent);
}
