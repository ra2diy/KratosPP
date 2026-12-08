#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <WeaponTypeClass.h>
#include <Ext/ObjectType/FilterData.h>
#include <Ext/Common/PlacementManager.h>


enum class SkillType : int
{
	Self = 0,
	Target = 1,
	Production = 2
};

enum class SkillRequireMode : int
{
	All = 0,
	Any = 1
};

enum class SkillEffectTargetType : int
{
	Auto = 0,
	Self = 1,
	Target = 2
};

enum class SkillNextMode
{
	Auto,
	Ready
};

enum class SkillBuildingEffect
{
	None = 0,
	EngineerCapture = 1,
	SpyInfiltrate = 2
};

enum class SkillOwnerTransfer
{
	None = 0,
	ToCaster = 1,
	ToTarget = 2
};

enum class SkillNextTarget
{
	Keep,
	Retarget,
	Self
};

enum class SkillSelectCaster
{
	All,
	Nearest
};

enum class SkillProductionMode : int
{
	Effect = 0,
	Building = 1
};

enum class SkillProductionState : int
{
	Idle = 0,
	Producing = 1,
	OnHoldManual = 2,
	OnHoldNoFunds = 3,
	Ready = 4,
	Placing = 5
};

enum class SkillProductionPayment : int
{
	Upfront = 0,
	PerStep = 1
};
enum class SkillOnFail : int
{
	Hide = 0,
	Disable = 1
};

/// <summary>
/// 一个 [SkillXxx] 段的静态定义。没有全局注册表顺序，Id 由段名确定性派生。
/// </summary>
struct SkillActionAnimData
{
	std::string Seq{};
	int SeqStartFrame = 0;
	int SeqCountFrames = 0;
	int SeqFacingMultiplier = 0;
	int StartFrame = 0;
	int FramesPerFacing = 0;
	int Facings = 0;
	int FrameRate = 1;
	bool Loop = false;
	int LoopInterval = 0;
};

struct SkillChannelWeaponData
{
	WeaponTypeClass* Weapon = nullptr;
	int Interval = 0;
};

struct SkillChannelAttachData
{
	std::string Effect{};
	int Interval = 0;
};

struct SkillSpawnData
{
	std::string Type{};
	std::vector<std::string> AttachEffects{};
	int Interval = 0;
	Mission ForceMission = Mission::None;
};

struct SkillWeaponSettings
{
	SkillEffectTargetType TargetType = SkillEffectTargetType::Auto;
	bool IsOnTurret = false;
	bool OmniFire = false;
	CoordStruct FireFLH = CoordStruct::Empty;
	CoordStruct TargetFLH = CoordStruct::Empty;
	bool FireToTarget = false;
};

struct SkillEffectSettings
{
	SkillWeaponSettings Weapon{};
	SkillEffectTargetType AttachEffectTargetType = SkillEffectTargetType::Auto;
};
struct SkillStageHooks
{
	std::vector<WeaponTypeClass*> StartWeapons{};
	std::vector<std::string> StartAttachEffects{};
	std::vector<WeaponTypeClass*> EndWeapons{};
	std::vector<std::string> EndAttachEffects{};
};
enum class SkillAvailability : int
{
	Available = 0,
	Disable = 1,
	Hide = 2
};

class TechnoTypeClass;

struct SkillOwnedTypeCount
{
	std::string Type{};
	int Minimum = 1;
	TechnoTypeClass* Resolved = nullptr;
};
struct SkillAvailabilityConditions
{
	std::vector<std::string> WithTechs{};
	std::vector<std::string> WithoutTechs{};
	std::vector<std::string> WithPrerequisites{};
	std::vector<std::string> WithoutPrerequisites{};
	std::vector<SkillOwnedTypeCount> WithOwnedTypeCounts{};
	std::vector<SkillOwnedTypeCount> WithoutOwnedTypeCounts{};
	std::vector<std::string> WithAttachEffects{};
	std::vector<std::string> WithoutAttachEffects{};
	std::vector<std::string> WithMarks{};
	std::vector<std::string> WithoutMarks{};
	bool BelowVeteran = false;
	bool BelowElite = false;
};
struct SkillStageData
{
	int Duration = 0;
	int TeleportDistance = -1;
	bool TeleportEnabled = false;
	SkillActionAnimData Anim{};
	SkillStageHooks Hooks{};
	std::vector<SkillChannelWeaponData> Weapons{};
	std::vector<SkillChannelAttachData> AttachEffects{};
	std::vector<SkillChannelAttachData> RemoveEffects{};
	std::vector<SkillSpawnData> Spawns{};
	std::string SpawnUnitPreviewSHP{};
	std::string SpawnUnitPreviewPalette{};
	int PreviewHigh = 0;
	int PreviewLow = 0;
	int AnimRate = 1;
	std::vector<std::string> GrantTechs{};
	SkillBuildingEffect BuildingEffect = SkillBuildingEffect::None;
	SkillOwnerTransfer OwnerTransfer = SkillOwnerTransfer::None;
	bool KillOccupying = false;
	FoundationTerrainMode SpawnOnTerrains = FoundationTerrainMode::Default;
	SkillEffectSettings Settings{};
};
struct SkillTypeData
{
	uint64_t Id = 0; // 段名 canonical 后的 64-bit FNV-1a，跨端/存档稳定
	std::string ID{};
	std::string Name{};
	std::string Description{};
	std::vector<std::string> Marks{};
	std::vector<int> Versus{ 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
	std::map<std::string, int> VersusCustom{};

	SkillType Type = SkillType::Self;
	bool AllowGround = false;
	bool AllowAir = true;
	bool AllowGroundTarget = true;
	bool UseOnSelf = false;
	int Range = 0;
	int MinRange = 0;
	bool GlobalRange = false;
	bool ApproachTarget = false;
	bool OpportunityFire = false;
	SkillSelectCaster SelectCaster = SkillSelectCaster::All;
	std::string NextSkill{};
	int NextCount = 1;
	int NextDelay = 0;
	SkillNextTarget NextTarget = SkillNextTarget::Keep;
	SkillNextMode NextMode = SkillNextMode::Auto;
	std::string SpawnType{};
	std::vector<std::string> SpawnAttachEffects{};

	int ProductionDuration = 0;
	bool ProductionDurationGlobal = false;
	float ProductionBuildTimeMultiplier = 1.0f;
	SkillProductionMode ProductionMode = SkillProductionMode::Effect;
	SkillProductionPayment ProductionPayment = SkillProductionPayment::Upfront;
	std::string ProductionBuildingType{};
	std::string QueueName{};
	std::vector<std::string> ProductionAttachEffects{};
	int InitialCooldown = 0;
	int Cooldown = 0;
	int InitialCharges = 0;
	int MaxCharges = 0;
	int ChargeTime = 0;

	int CostMoney = 0;
	int CostHealth = 0;
	int CostAmmo = 0;
	std::string CostCounter{};
	int CostCounterAmount = 1;
	std::vector<std::string> CostCounterMarks{};
	std::vector<int> CostCounterAmounts{};
	bool CostCounterOr = false;

	SkillStageData Windup{};
	SkillStageData Cast{};
	SkillStageData Channel{};
	SkillAvailabilityConditions HideConditions{};
	SkillAvailabilityConditions DisableConditions{};
	SkillAvailability DefaultAvailability = SkillAvailability::Available;

	std::string CursorInRange = "Attack";
	std::string CursorOutOfRange = "AttackOutOfRange";
	std::string CursorNoCast = "NoMove";
	std::string FailSound{};
	std::string FailEva{};
	int PreviewRange = 0;
	bool RangeCircle = false;
	bool RangeCircleCombine = false;
	bool AutoCast = false;
	bool AutoCastDefaultEnabled = true;
	int AutoCastRange = 0;
	int AutoCastInterval = 15;
	FilterData AutoCastTargetFilter{};
	FilterData TargetFilter{};
	bool Repeat = false;

	std::vector<std::string> RequireAE{};
	std::vector<std::string> RequireMark{};
	SkillRequireMode RequireMode = SkillRequireMode::All;
	SkillOnFail OnFail = SkillOnFail::Hide;

	bool HasBuildingEffect() const
	{
		return this->Windup.BuildingEffect != SkillBuildingEffect::None
			|| this->Channel.BuildingEffect != SkillBuildingEffect::None
			|| this->Cast.BuildingEffect != SkillBuildingEffect::None;
	}

	bool HasOwnerTransfer() const
	{
		return this->Windup.OwnerTransfer != SkillOwnerTransfer::None
			|| this->Channel.OwnerTransfer != SkillOwnerTransfer::None
			|| this->Cast.OwnerTransfer != SkillOwnerTransfer::None;
	}

	const SkillStageData& GetAimStage() const
	{
		if (this->Windup.Duration > 0)
		{
			return this->Windup;
		}
		if (this->Channel.Duration > 0)
		{
			return this->Channel;
		}
		return this->Cast;
	}

	const SkillEffectSettings& GetAimSettings() const
	{
		return this->GetAimStage().Settings;
	}
};

inline std::string ResolveProductionBuildingType(const SkillTypeData* data)
{
	if (!data)
	{
		return {};
	}
	return !data->ProductionBuildingType.empty()
		? data->ProductionBuildingType : data->SpawnType;
}

/// <summary>
/// 自动注册表：任何地方第一次引用段名时，读 [段名] 并登记。
/// 没有 [SkillTypes]，不依赖引用顺序；Id = uppercase(trim(段名)) 的 64-bit FNV-1a。
/// </summary>
class SkillTypeRegistry
{
public:
	/// <summary>引用即注册；段不存在/撞 hash 返回 nullptr。</summary>
	static SkillTypeData* GetOrRegister(const std::string& id);

	static SkillTypeData* Get(uint64_t id);
	static uint64_t GetId(const std::string& id);
	static const std::map<uint64_t, SkillTypeData>& GetAll();
	static void Clear();

private:
	static uint64_t Hash(const std::string& canonicalId);

	inline static std::map<uint64_t, SkillTypeData> _skills{};
	inline static std::map<std::string, uint64_t> _ids{};
};
