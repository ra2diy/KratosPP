#include "SkillTypeData.h"

#include <cstdlib>
#include <utility>

#include <Common/INI/INI.h>
#include <Ext/Helper/StringEx.h>
#include <Utilities/Debug.h>

namespace
{
	std::string ReadString(INIBufferReader* reader, const char* key, const char* def = "")
	{
		const std::string full = std::string("Skill.") + key;
		return reader->Get<std::string>(full.c_str(), def);
	}

	int ReadInt(INIBufferReader* reader, const char* key, int def)
	{
		const std::string full = std::string("Skill.") + key;
		return reader->Get<int>(full.c_str(), def);
	}

	SkillActionAnimData ReadActionAnim(INIBufferReader* reader, const char* name)
	{
		const std::string prefix = std::string("Action.") + name + ".";
		SkillActionAnimData data{};
		data.Sequence = ReadString(reader, (prefix + "Sequence").c_str(), "");
		data.StartFrame = ReadInt(reader, (prefix + "StartFrame").c_str(), 0);
		data.FramesPerFacing = ReadInt(reader, (prefix + "FramesPerFacing").c_str(), 0);
		data.CountFrames = ReadInt(reader, (prefix + "CountFrames").c_str(), 0);
		data.FacingMultiplier = ReadInt(reader, (prefix + "FacingMultiplier").c_str(), 0);
		data.FrameRate = ReadInt(reader, (prefix + "FrameRate").c_str(), 1);
		data.Loop = reader->Get(("Skill." + prefix + "Loop").c_str(), data.Loop);
		data.LoopInterval = ReadInt(reader, (prefix + "LoopInterval").c_str(), 0);
		return data;
	}

	SkillEffectTargetType ParseEffectTarget(const std::string& value)
	{
		const std::string key = uppercase(value);
		if (key == "SELF") return SkillEffectTargetType::Self;
		if (key == "TARGET") return SkillEffectTargetType::Target;
		return SkillEffectTargetType::Auto;
	}

	std::string Canonical(const std::string& id)
	{
		std::string value = id;
		trim(value);
		return uppercase(value);
	}

	bool ReadSkill(const std::string& id, uint64_t skillId, SkillTypeData& data)
	{
		std::string section = id;
		trim(section);
		if (section.empty())
		{
			return false;
		}

		INIBufferReader* reader = INI::GetSection(INI::Rules, section.c_str());
		if (!reader)
		{
			Debug::Log("[Skill] [%s] section reader is null, skipped\n", id.c_str());
			return false;
		}

		// Section existence probe: some INI include layers expose a section through
		// GetSection but not through HasSection. Any real skill has at least one key.
		std::string probe;
		if (!reader->TryGet<std::string>("Skill.Name", probe)
			&& !reader->TryGet<std::string>("Skill.AttachEffects", probe)
			&& !reader->TryGet<std::string>("Skill.EffectWeapon", probe)
			&& !reader->TryGet<std::string>("Skill.TargetType", probe))
		{
			Debug::Log("[Skill] [%s] section not found, skipped\n", id.c_str());
			return false;
		}

		data = {};
		data.Id = skillId;
		data.ID = section;
		data.Name = ReadString(reader, "Name", section.c_str());
		data.Description = ReadString(reader, "Description", "");

		const std::string target = uppercase(ReadString(reader, "TargetType", "Self"));
		if (target == "TARGET" || target == "GROUND" || target == "OBJECT")
		{
			data.TargetType = SkillTargetType::Target;
			const bool legacyGround = target == "GROUND";
			data.AllowGround = reader->Get("Skill.Target.AllowGround", legacyGround);
			data.AllowAir = reader->Get("Skill.Target.AllowAir", true);
			data.AllowGroundTarget = reader->Get("Skill.Target.AllowGroundTarget", true);
		}
		else
		{
			data.TargetType = SkillTargetType::Self;
		}

		const std::string range = ReadString(reader, "Range", "");
		if (uppercase(range) == "GLOBAL")
		{
			data.GlobalRange = true;
			data.Range = 0;
		}
		else
		{
			data.Range = range.empty() ? 0 : std::atoi(range.c_str());
		}
		data.MinRange = ReadInt(reader, "MinRange", 0);
		data.ApproachTarget = reader->Get("Skill.ApproachTarget", false);
		data.OpportunityFire = reader->Get("Skill.OpportunityFire", false);

		data.InitialCooldown = ReadInt(reader, "InitialCooldown", 0);
		data.Cooldown = ReadInt(reader, "Cooldown", 0);
		data.MaxCharges = ReadInt(reader, "MaxCharges", 0);
		data.InitialCharges = ReadInt(reader, "InitialCharges", data.MaxCharges);
		data.ChargeTime = ReadInt(reader, "ChargeTime", 0);

		data.CostMoney = ReadInt(reader, "CostMoney", 0);
		data.CostHealth = ReadInt(reader, "CostHealth", 0);
		data.CostAmmo = ReadInt(reader, "CostAmmo", 0);
		data.CostCounter = ReadString(reader, "CostCounter", "");
		data.CostCounterMarks = reader->GetList<std::string>("Skill.CostCounterMark", {});
		data.CostCounterOr = uppercase(ReadString(reader, "CostCounterGate", "AND")) == "OR";

		std::string amountText = ReadString(reader, "CostCounterAmount", "1");
		std::vector<std::string> amountParts{};
		split(amountText, ",", &amountParts);
		data.CostCounterAmounts.clear();
		for (const std::string& part : amountParts)
		{
			data.CostCounterAmounts.push_back(std::max(0, std::atoi(part.c_str())));
		}
		if (data.CostCounterAmounts.empty())
		{
			data.CostCounterAmounts.push_back(1);
		}
		data.CostCounterAmount = data.CostCounterAmounts.front();

		data.Windup = ReadInt(reader, "Windup", 0);
		data.Channel = ReadInt(reader, "Channel", 0);
		data.ChannelTick = ReadInt(reader, "ChannelTick", 0);
		const auto windupWeapons = reader->GetList<std::string>("Skill.WindupWeapons", {});
		const auto windupWeaponIntervals = reader->GetList<int>("Skill.WindupWeaponIntervals", {});
		for (size_t i = 0; i < windupWeapons.size(); ++i)
		{
			const std::string& id = windupWeapons[i];
			if (WeaponTypeClass* weapon = WeaponTypeClass::Find(id.c_str()))
			{
				const int interval = i < windupWeaponIntervals.size()
					? windupWeaponIntervals[i] : 0;
				data.WindupWeapons.push_back({ weapon, std::max(0, interval) });
			}
			else
			{
				Debug::Log("[Skill] [%s] windup weapon [%s] not found\n", data.ID.c_str(), id.c_str());
			}
		}

		const auto windupAEs = reader->GetList<std::string>("Skill.WindupAttachEffects", {});
		const auto windupAEIntervals = reader->GetList<int>("Skill.WindupAttachEffectIntervals", {});
		for (size_t i = 0; i < windupAEs.size(); ++i)
		{
			const int interval = i < windupAEIntervals.size()
				? windupAEIntervals[i] : 0;
			data.WindupAttachEffects.push_back({ windupAEs[i], std::max(0, interval) });
		}
		const auto channelWeapons = reader->GetList<std::string>("Skill.ChannelWeapons", {});
		const auto channelWeaponIntervals = reader->GetList<int>("Skill.ChannelWeaponIntervals", {});
		for (size_t i = 0; i < channelWeapons.size(); ++i)
		{
			const std::string& id = channelWeapons[i];
			if (WeaponTypeClass* weapon = WeaponTypeClass::Find(id.c_str()))
			{
				const int interval = i < channelWeaponIntervals.size()
					? channelWeaponIntervals[i] : data.ChannelTick;
				data.ChannelWeapons.push_back({ weapon, std::max(0, interval) });
			}
			else
			{
				Debug::Log("[Skill] [%s] channel weapon [%s] not found\n", data.ID.c_str(), id.c_str());
			}
		}

		const auto channelAEs = reader->GetList<std::string>("Skill.ChannelAttachEffects", {});
		const auto channelAEIntervals = reader->GetList<int>("Skill.ChannelAttachEffectIntervals", {});
		for (size_t i = 0; i < channelAEs.size(); ++i)
		{
			const int interval = i < channelAEIntervals.size()
				? channelAEIntervals[i] : data.ChannelTick;
			data.ChannelAttachEffects.push_back({ channelAEs[i], std::max(0, interval) });
		}
		data.WindupAnim = ReadActionAnim(reader, "Windup");
		data.ChannelAnim = ReadActionAnim(reader, "Channel");
		data.CastAnim = ReadActionAnim(reader, "Cast");

		const std::string weaponId = ReadString(reader, "EffectWeapon", "");
		if (!weaponId.empty())
		{
			data.EffectWeapon = WeaponTypeClass::Find(weaponId.c_str());
			if (!data.EffectWeapon)
			{
				Debug::Log("[Skill] [%s] effect weapon [%s] not found\n", section.c_str(), weaponId.c_str());
			}
		}
		data.AttachEffects = reader->GetList<std::string>("Skill.AttachEffects", {});
		data.WeaponTargetType = ParseEffectTarget(ReadString(reader, "WeaponTargetType", "Auto"));
		data.AttachEffectTargetType = ParseEffectTarget(ReadString(reader, "AttachEffectTargetType", "Auto"));
		data.EffectWeaponIsOnTurret = reader->Get("Skill.EffectWeapon.IsOnTurret", false);
		data.OmniFire = reader->Get("Skill.OmniFire", false);
		data.EffectWeaponFLH = reader->Get("Skill.EffectWeapon.FireFLH", CoordStruct::Empty);
		data.EffectWeaponTargetFLH = reader->Get("Skill.EffectWeapon.TargetFLH", CoordStruct::Empty);
		data.EffectWeaponFireToTarget = reader->Get("Skill.EffectWeapon.FireToTarget", false);
		const std::string repeat = uppercase(ReadString(reader, "Repeat", "No"));
		data.Repeat = repeat == "YES" || repeat == "TRUE" || repeat == "1";
		data.CursorInRange = ReadString(reader, "Cursor.InRange", "Attack");
		data.CursorOutOfRange = ReadString(reader, "Cursor.OutOfRange", "AttackOutOfRange");
		data.CursorNoCast = ReadString(reader, "Cursor.NoCast", "NoMove");
		data.PreviewRange = ReadInt(reader, "PreviewRange", 0);
		data.RangeCircle = reader->Get("Skill.RangeCircle", false);
		data.AutoCast = reader->Get("Skill.AutoCast", false);
		data.AutoCastDefaultEnabled = reader->Get("Skill.AutoCast.DefaultEnabled", true);
		data.AutoCastRange = ReadInt(reader, "AutoCast.Range", 0);
		data.AutoCastInterval = ReadInt(reader, "AutoCast.Interval", 15);
		data.AutoCastTargetFilter.AffectsOwner = false;
		data.AutoCastTargetFilter.AffectsAllies = false;
		data.AutoCastTargetFilter.AffectsEnemies = true;
		data.AutoCastTargetFilter.AffectsCivilian = false;
		data.AutoCastTargetFilter.Read(reader, "Skill.AutoCast.");
		data.TargetFilter.Read(reader, "Skill.Target.");


		data.RequireAE = reader->GetList<std::string>("Skill.RequireAE", {});
		data.RequireMark = reader->GetList<std::string>("Skill.RequireMark", {});
		data.RequireMode = uppercase(ReadString(reader, "RequireMode", "All")) == "ANY"
			? SkillRequireMode::Any : SkillRequireMode::All;
		data.OnFail = uppercase(ReadString(reader, "OnFail", "Hide")) == "DISABLE"
			? SkillOnFail::Disable : SkillOnFail::Hide;

		return true;
	}
}

uint64_t SkillTypeRegistry::Hash(const std::string& canonicalId)
{
	// FNV-1a 64-bit: same section name => same id on every client/save.
	uint64_t hash = 14695981039346656037ULL;
	for (unsigned char c : canonicalId)
	{
		hash ^= c;
		hash *= 1099511628211ULL;
	}
	return hash == 0 ? 1 : hash;
}

SkillTypeData* SkillTypeRegistry::GetOrRegister(const std::string& id)
{
	const std::string canonical = Canonical(id);
	if (canonical.empty())
	{
		return nullptr;
	}

	auto existing = _ids.find(canonical);
	if (existing != _ids.end())
	{
		return Get(existing->second);
	}

	const uint64_t skillId = Hash(canonical);
	auto collision = _skills.find(skillId);
	if (collision != _skills.end())
	{
		Debug::Log("[Skill] hash collision: [%s] and [%s] -> %016llX, skipped\n",
			collision->second.ID.c_str(), id.c_str(), static_cast<unsigned long long>(skillId));
		return nullptr;
	}

	SkillTypeData data{};
	if (!ReadSkill(id, skillId, data))
	{
		return nullptr;
	}

	auto [inserted, ok] = _skills.emplace(skillId, std::move(data));
	if (!ok)
	{
		return nullptr;
	}

	_ids[canonical] = skillId;
	Debug::Log("[Skill] auto-registered [%s] id=%016llX\n",
		inserted->second.ID.c_str(), static_cast<unsigned long long>(skillId));
	return &inserted->second;
}

SkillTypeData* SkillTypeRegistry::Get(uint64_t id)
{
	auto it = _skills.find(id);
	return it == _skills.end() ? nullptr : &it->second;
}

uint64_t SkillTypeRegistry::GetId(const std::string& id)
{
	SkillTypeData* data = GetOrRegister(id);
	return data ? data->Id : 0;
}

const std::map<uint64_t, SkillTypeData>& SkillTypeRegistry::GetAll()
{
	return _skills;
}

void SkillTypeRegistry::Clear()
{
	_skills.clear();
	_ids.clear();
}
