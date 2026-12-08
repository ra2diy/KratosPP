#pragma once

#include <map>
#include <deque>
#include <queue>

#include <TargetClass.h>

#include <Common/Components/ScriptComponent.h>

#include <Ext/Skill/SkillRuntime.h>
#include <Ext/Skill/SkillTypeData.h>

namespace SkillPerf
{
	extern uint64_t Frames;
	extern uint64_t SelectionScanUnits;
	extern uint64_t StatusUpdateCalls;
	extern uint64_t StatusUpdateTicks;
	extern uint64_t PanelBuilds;
	extern uint64_t AnyCanCastCalls;
	extern uint64_t AnyCanCastUnits;
	extern uint64_t GlobalRebuilds;
	extern uint64_t GlobalUnitsScanned;
	extern uint64_t StatusUpdateUs;
	extern uint64_t UIUpdateUs;
	extern uint64_t DrawUs;
}

enum class SkillUiChangeKind : uint8_t
{
	CooldownStart,
	CooldownExpire,
	CooldownChange,
	ChargeGain,
	ChargeSpend,
	ChargeChange,
	AutoCastToggle,
	ProductionStart,
	ProductionSuspend,
	ProductionResume,
	ProductionProgress,
	ProductionReady,
	ProductionCancel,
	ProductionPlace,
	QueueChange,
	PendingStart,
	PendingEnd,
	SkillGrant,
	SkillRevoke,
	RequirementChange,
	CostChange,
	CostGrant,
	UnitLifecycle,
};

struct SkillUiChangeReport
{
	TechnoClass* Unit = nullptr;
	uint64_t SkillId = 0;
	SkillUiChangeKind Kind = SkillUiChangeKind::CooldownChange;
	int OldValue = 0;
	int NewValue = 0;
	int OldExpire = 0;
	int NewExpire = 0;
	bool Structural = false;
	const char* Source = "";
};

namespace SkillUiReport
{
	extern uint64_t Emitted;
	extern uint64_t Unique;

	void Emit(TechnoClass* unit, uint64_t skillId, SkillUiChangeKind kind,
		int oldValue, int newValue, int oldExpire, int newExpire,
		bool structural, const char* source);
	void LogStats();
}
class AttachEffect;
class BuildingClass;
class BuildingTypeClass;

/// <summary>
/// 每个 Techno 身上的技能运行时组件。技能归属由 TechnoType 的 Skills= 决定。
/// </summary>
struct SkillStageRuntime
{
	int Timer = 0;
	std::vector<int> WeaponTimers{};
	std::vector<int> AttachTimers{};
	std::vector<int> RemoveTimers{};
	std::vector<int> SpawnTimers{};
};

struct SkillChannelingFilter
{
	std::vector<std::string> AffectTypes{};
	std::vector<std::string> NotAffectTypes{};
	std::vector<std::string> AffectMarks{};
	std::vector<std::string> NotAffectMarks{};
	bool KillAll = false;
};

struct SkillFootprintInfo
{
	std::vector<CellStruct> Cells{};
	std::vector<bool> Hard{};
	bool AnyHard = false;
	bool AnySoft = false;
	bool CanCreate = false;
};

class SkillStatus : public TechnoScript
{
public:
	TECHNO_SCRIPT(SkillStatus);

	virtual void Awake() override;
	virtual void OnUpdate() override;
	virtual void Clean() override;
	virtual void OnRemove() override;

	bool HasSkill(uint64_t skillId) const;
	bool HasAnySkill() const;
	void ReportUiChange(uint64_t skillId, SkillUiChangeKind kind, int oldValue, int newValue, const char* source, bool structural = false);
	void CheckCostReports(int availableMoney = -1);
	void UpdateCostWatchers();
	static void OnHealthChanged(TechnoClass* unit, int oldValue, int newValue);
	static void OnAmmoChanged(TechnoClass* unit, int oldValue, int newValue);
	static void OnMoneyChanged(HouseClass* house, int oldValue, int newValue);
	static void OnCounterChanged(TechnoClass* unit, const std::string& mark, double oldValue, double newValue);
	SkillAvailability EvaluateAvailability(const SkillTypeData* data);
	SkillAvailability EvaluateAvailabilityRaw(const SkillTypeData* data);
	SkillRuntime* GetRuntime(uint64_t skillId);
	bool GrantSkill(const std::string& skill);
	bool GrantCommandSet(const std::string& commandSet);
	bool RevokeCommandSet(const std::string& commandSet);
	bool RevokeSkill(uint64_t skillId);
	bool RestoreSkill(uint64_t skillId, const SkillRuntime& runtime);
	void SetSkillCooldown(uint64_t skillId, int cooldown);
	void SetSkillCharges(uint64_t skillId, int charges);
	std::vector<std::string> GetGrantedCommandSets() const;

	/// <summary>UI/执行共用的可用性判定（冷却、充能、前置条件、当前可付代价）。</summary>
	bool CanCast(uint64_t skillId);

	/// <summary>按钮/Set 级 RequireAE/Mark 检查，不涉及技能本身。</summary>
	bool CheckRequirements(const std::vector<std::string>& requireAE, const std::vector<std::string>& requireMark, SkillRequireMode mode);

	/// <summary>前置条件失败时按 OnFail 决定按钮是否还显示。</summary>
	bool IsVisible(uint64_t skillId);

	/// <summary>按钮是否应标灰。</summary>
	bool IsDisabled(uint64_t skillId);

	/// <summary>同步事件收端/发端共用的执行入口。</summary>
	void ExecuteCast(uint64_t skillId, uint8_t targetKind, CellStruct cell, TargetClass target, bool autoCast = false);

	/// <summary>目标确认入口：射程内直接施法，射程外先走到射程边缘。</summary>
	void RequestCast(uint64_t skillId, uint8_t targetKind, CellStruct cell, TargetClass target, bool autoCast = false);

	bool HasPendingCast() const;
	bool IsChanneling(uint64_t skillId) const;
	bool KillChanneling(const SkillChannelingFilter& filter);
	bool IsAutoCastEnabled(uint64_t skillId);
	bool IsValidTarget(uint64_t skillId, AbstractClass* target);
	void ToggleAutoCast(uint64_t skillId);
	void SetAutoCastEnabled(uint64_t skillId, bool enabled);
	void CancelPendingCast(bool report = true);
	void OnNewOrder();
	void LockChannel();
	bool IsProducing(uint64_t skillId) const;
	void StartProduction(uint64_t skillId);
	void AddProductionOrder(uint64_t skillId, bool announce = true);
	void SuspendProduction(uint64_t skillId, bool manual);
	void ResumeProduction(uint64_t skillId);
	void CancelQueuedProduction(uint64_t skillId);
	void CancelProductionOrder(uint64_t skillId);
	void CancelProductionReady(uint64_t skillId);
	void LogProductionState(const char* tag, uint64_t skillId);
	bool PlaceProductionAt(uint64_t skillId, const CellStruct& cell);
	bool RequestPlaceProduction(uint64_t skillId, const CellStruct& cell);
	bool TryStartClearingFootprint(uint64_t skillId, const CellStruct& cell);
	uint64_t TakeReadyNextSkill(uint64_t productionSkillId);
	void SetPendingReadyProduction(uint64_t productionSkillId);
	void MarkReadyNextConsumed(uint64_t nextSkillId);
	static bool IsProductionConstruction(const BuildingClass* building);
	static std::vector<CellStruct> GetFootprintCells(BuildingTypeClass* type,
		const CellStruct& origin);
	static SkillFootprintInfo AnalyzeFootprint(BuildingTypeClass* type,
		const CellStruct& origin, HouseClass* owner);
	SkillProductionState GetProductionState(uint64_t skillId) const;
	int GetProductionProgress(uint64_t skillId) const;
	int GetProductionReadyCount(uint64_t skillId) const;
	int GetProductionOrderCount(uint64_t skillId) const;
	bool IsProductionActive(uint64_t skillId) const;
	bool IsProductionHeld(uint64_t skillId) const;
	bool IsProductionNoFunds(uint64_t skillId) const;
	bool HasProductionOrder(uint64_t skillId) const;
	bool IsProductionQueueBusy(const std::string& queueName) const;
	bool IsProductionQueueHeld(const std::string& queueName) const;
	void StartNextInQueue(const std::string& queueName);
	bool IsReadyNextBlocked(uint64_t nextSkillId) const;
	bool HasReadyNext(uint64_t nextSkillId) const;
	bool CanExecuteReadyNext(uint64_t nextSkillId) const;
	int GetReadyNextCount(uint64_t nextSkillId) const;
	int GetSHPBodyFrame(TechnoClass* unit) const;
	int GetInfantryActionFrame(InfantryClass* infantry) const;

	struct ProductionRuntime
	{
		SkillProductionState State = SkillProductionState::Idle;
		SkillProductionMode Mode = SkillProductionMode::Effect;
		SkillProductionPayment Payment = SkillProductionPayment::Upfront;
		int Progress = 0;
		int TotalSteps = 0;
		int TotalCost = 0;
		int Paid = 0;
		int Balance = 0;
		bool NonMoneyPaid = false;
		BuildingClass* PlacedBuilding = nullptr;
		CellStruct PendingPlaceCell{};
		bool PendingPlace = false;
		bool ClearingPlace = false;
		int ClearTimer = 0;
		int ClearCheckTimer = 0;
		uint64_t ReadyNextSkill = 0;
		int ReadyCount = 0;
		bool ProducingActive = false;
	};

	struct PendingCastData
	{
		bool Active = false;
		bool IssuingCommand = false;
		uint64_t SkillId = 0;
		uint8_t Kind = 0;
		CellStruct Cell{};
		TargetClass Target{};
		CellStruct MoveCell{};
		bool Aiming = false;
		bool AutoCast = false;
		bool Retreating = false;
		bool EngineApproach = false;
		bool RangeApproach = false;
		SkillStageRuntime Windup{};
		SkillStageRuntime Cast{};
		SkillStageRuntime Channel{};
	};

	int ActionElapsed = 0;
	int ActionStartFrame = 0;
	int ActionFramesPerFacing = 0;
	int ActionFacings = 0;
	int ActionCountFrames = 0;
	int ActionFacingMultiplier = 0;
	int ActionFrameRate = 1;
	bool ActionActive = false;
	bool ActionSHP = false;
	bool ActionLoop = false;
	bool ActionOneShot = false;
	int ActionOneShotTimer = 0;
	int ActionLoopTimer = 0;
	int ActionLoopInterval = 0;

	int LastKnownBalance = -1;
	int LastKnownAmmo = -2;
	int AutoCastEnabledCount = 0;
	HouseClass* LastOwner = nullptr;
	bool LastLimbo = false;
	std::map<uint64_t, SkillRuntime> Runtimes{};
	bool RuntimesInitialized = false;
	std::vector<std::string> GrantedCommandSets{};
	std::map<uint64_t, ProductionRuntime> Productions{};
	std::map<std::string, std::deque<uint64_t>> ProductionQueues{};
	PendingCastData Pending{};
	bool IssuingClearOrder = false;
	bool PendingSpawnClear = false;
	uint64_t PendingReadyProduction = 0;
	std::vector<FootClass*> SpawnClearUnits{};
	uint64_t SpawnClearSkill = 0;
	uint8_t SpawnClearKind = 0;
	CellStruct SpawnClearCell{};
	TargetClass SpawnClearTarget{};
	bool SpawnClearAuto = false;
	int SpawnClearTimer = 0;
	int SpawnClearCheck = 0;
	uint64_t ChainNextSkill = 0;
	int ChainRemaining = 0;
	int ChainDelay = 0;
	int ChainDepth = 0;
	bool ChainActive = false;
	uint8_t ChainKind = 0;
	CellStruct ChainCell{};
	TargetClass ChainTarget{};
	SkillNextTarget ChainNextTargetMode = SkillNextTarget::Keep;

#pragma region save/load
	template <typename T>
	bool Serialize(T& stream)
	{
		return stream
			.Process(this->Runtimes)
			.Success();
	}

	virtual bool Load(ExStreamReader& stream, bool registerForChange) override
	{
		Component::Load(stream, registerForChange);
		return this->Serialize(stream);
	}

	virtual bool Save(ExStreamWriter& stream) const override
	{
		Component::Save(stream);
		return const_cast<SkillStatus*>(this)->Serialize(stream);
	}
#pragma endregion

public:
	bool IsInRange(const CellStruct& targetCell, int range, int minRange = 0);
	bool IsTooClose(const CellStruct& targetCell, int minRange);

private:
	void RebuildRuntimes();
	bool CheckPreconditions(const SkillTypeData* data);
	bool CanPay(const SkillTypeData* data, bool includeMoney = true, int availableMoney = -1);
	bool Pay(const SkillTypeData* data, bool includeMoney = true);
	void EnsureAmmoInitialized();
	void RefreshCostAffordability(bool checkMoney, bool checkCounter,
		bool checkHealth, bool checkAmmo, const std::string& mark,
		int availableMoney, const char* source);
	AbstractClass* ResolveEffectTarget(const SkillTypeData* data, TargetClass target, CellStruct cell);
	void ApplyWeaponEffect(const SkillTypeData* data, WeaponTypeClass* weapon, TargetClass target, CellStruct cell,
		const SkillEffectSettings& settings);
	void ApplyAttachEffect(const SkillTypeData* data, const std::vector<std::string>& effects, TargetClass target, CellStruct cell,
		const SkillEffectSettings& settings);
	void ApplySpawnType(const SkillTypeData* data, const std::string& spawnType,
		const std::vector<std::string>& attachEffects, CellStruct cell, bool consumeReady,
		Mission forceMission = Mission::None);
	void InitSpawnTimers(const std::vector<SkillSpawnData>& spawns, std::vector<int>& timers);
	void TickSpawnTimers(const SkillTypeData* data, const std::vector<SkillSpawnData>& spawns,
		std::vector<int>& timers, CellStruct cell, bool consumeReady);
	void ApplySpawnEnd(const SkillTypeData* data, const std::vector<SkillSpawnData>& spawns,
		CellStruct cell, bool consumeReady);
	void ApplyBuildingEffect(const SkillTypeData* data, const SkillStageData& stage,
		TargetClass target, CellStruct cell);
	void ApplyEngineerBuildingEffect(BuildingClass* building, HouseClass* newOwner);
	void ApplyOwnershipTransfer(TechnoClass* subject, HouseClass* newOwner);
	void ApplyOwnerTransfer(const SkillTypeData* data, const SkillStageData& stage,
		TargetClass target, CellStruct cell);
	void ApplyTeleport(const SkillTypeData* data, const SkillStageData& stage, CellStruct cell);
	void ApplyGrantTechs(const SkillStageData& stage);
	void ApplyRemoveEffect(const std::string& effect);
	void ApplyRemoveEffectsEnd(const SkillStageData& stage);
	bool CanSpawnAt(const SkillTypeData* data, const CellStruct& cell);
	void UpdateSpawnClear();
	void QueueNext(const SkillTypeData* data, uint8_t targetKind, CellStruct cell, TargetClass target);
	SkillRuntime MakeRuntime(const SkillTypeData* data, int order) const;
	SkillRuntime* EnsureRuntime(const SkillTypeData* data);
	void ProcessNext();
	void ApplyStageHooks(const SkillTypeData* data, const SkillStageHooks& hooks, bool start, TargetClass target, CellStruct cell,
		const SkillEffectSettings& settings);
	void InitStageRuntime(const SkillTypeData* data, const SkillStageData& stage, SkillStageRuntime& runtime,
		TargetClass target, CellStruct cell);
	void TickStageRuntime(const SkillTypeData* data, const SkillStageData& stage,
		SkillStageRuntime& runtime, TargetClass target, CellStruct cell, bool consumeReady);
	void PlayEVA(const char* name);
	struct ExpiryEntry
	{
		int At = 0;
		uint64_t SkillId = 0;
		uint8_t Kind = 0;
	};
	struct ExpiryGreater
	{
		bool operator()(const ExpiryEntry& a, const ExpiryEntry& b) const
		{
			return a.At > b.At;
		}
	};
	bool HasPendingWork() const;
	void ProcessRuntimeExpiries();
	std::priority_queue<ExpiryEntry, std::vector<ExpiryEntry>, ExpiryGreater> ExpiryHeap{};
	void ProcessPendingCast();
	void UpdateProductions();
	void ProcessAutoCast();
	void MoveToRange(const CellStruct& targetCell, int range);
	void MoveAwayFromTarget(const CellStruct& targetCell, int minRange);
	bool StartEngineApproach(AbstractClass* target);
	void StartActionAnim(const SkillActionAnimData& action, bool shpOnly);
	void StartCast(const SkillTypeData* data, uint8_t targetKind, CellStruct cell, TargetClass target, bool autoCast);
	void StartChannel(const SkillTypeData* data, uint8_t targetKind, CellStruct cell, TargetClass target, bool autoCast);
	void BeginStage(const SkillTypeData* data, const SkillStageData& stage,
		SkillStageRuntime& runtime, uint8_t targetKind, CellStruct cell,
		TargetClass target, bool autoCast, bool hooksBeforePending);
	void StartStageAnim(const SkillStageData& stage, bool force);
	void FinishStage(const SkillTypeData* data, const SkillStageData& stage,
		CellStruct cell, TargetClass target, bool spawnConsume, bool hooksBeforeEffects);
	void StopActionAnim();
	bool IsAimingReady(const SkillTypeData* data, uint8_t targetKind, const CellStruct& cell, TargetClass target);
	void UpdateAim(const SkillTypeData* data, uint8_t targetKind, const CellStruct& cell, TargetClass target);
	AttachEffect* GetAE();
};
