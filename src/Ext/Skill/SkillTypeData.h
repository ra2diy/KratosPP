#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <WeaponTypeClass.h>
#include <Ext/ObjectType/FilterData.h>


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
	std::string Sequence{};
	std::string Seq{};
	int SeqStartFrame = 0;
	int SeqCountFrames = 0;
	int SeqFacingMultiplier = 0;
	std::string SeqFacing{};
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

struct SkillStageHooks
{
	std::vector<WeaponTypeClass*> StartWeapons{};
	std::vector<std::string> StartAttachEffects{};
	std::vector<WeaponTypeClass*> EndWeapons{};
	std::vector<std::string> EndAttachEffects{};
};
struct SkillTypeData
{
	uint64_t Id = 0; // 段名 canonical 后的 64-bit FNV-1a，跨端/存档稳定
	std::string ID{};
	std::string Name{};
	std::string Description{};

	SkillType Type = SkillType::Self;
	bool AllowGround = false;
	bool AllowAir = true;
	bool AllowGroundTarget = true;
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
	Mission ProductionForceMission = Mission::Construction;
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

	int Windup = 0;
	int Channel = 0;
	int Cast = 0;
	std::vector<SkillChannelWeaponData> WindupWeapons{};
	std::vector<SkillChannelAttachData> WindupAttachEffects{};
	std::vector<SkillChannelWeaponData> ChannelWeapons{};
	std::vector<SkillChannelAttachData> ChannelAttachEffects{};
	std::vector<SkillChannelWeaponData> CastWeapons{};
	std::vector<SkillChannelAttachData> CastAttachEffects{};
	SkillActionAnimData WindupAnim{};
	SkillActionAnimData ChannelAnim{};
	SkillActionAnimData CastAnim{};
	SkillStageHooks WindupHooks{};
	SkillStageHooks ChannelHooks{};
	SkillStageHooks CastHooks{};

	bool EffectWeaponIsOnTurret = false;
	bool OmniFire = false;
	CoordStruct EffectWeaponFLH = CoordStruct::Empty;
	CoordStruct EffectWeaponTargetFLH = CoordStruct::Empty;
	bool EffectWeaponFireToTarget = false;
	SkillEffectTargetType WeaponTargetType = SkillEffectTargetType::Auto;
	SkillEffectTargetType AttachEffectTargetType = SkillEffectTargetType::Auto;
	std::string CursorInRange = "Attack";
	std::string CursorOutOfRange = "AttackOutOfRange";
	std::string CursorNoCast = "NoMove";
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
};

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
