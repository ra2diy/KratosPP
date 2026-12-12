#include "SkillTypeData.h"

#include <cstdlib>
#include <utility>

#include <TechnoTypeClass.h>
#include <Common/INI/INI.h>
#include <Ext/Helper/StringEx.h>
#include <Utilities/Debug.h>
#include <Extension/WarheadTypeExt.h>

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

	void ParseSeqAnim(const std::string& text, SkillActionAnimData& data)
	{
		if (text.empty())
		{
			return;
		}
		std::string line = text;
		std::vector<std::string> parts{};
		split(line, ",", &parts);
		if (parts.size() >= 1)
		{
			data.SeqStartFrame = std::atoi(parts[0].c_str());
		}
		if (parts.size() >= 2)
		{
			data.SeqCountFrames = std::atoi(parts[1].c_str());
		}
		if (parts.size() >= 3)
		{
			data.SeqFacingMultiplier = std::atoi(parts[2].c_str());
		}
	}
	FactoryAnimData ReadFactoryAnim(INIBufferReader* reader, const char* name)
	{
		const std::string prefix = std::string(name) + ".";
		FactoryAnimData data{};
		data.Anim = ReadString(reader, (prefix + "Anim").c_str(), "");
		data.AnimDamaged = ReadString(reader, (prefix + "AnimDamaged").c_str(), "");
		data.ZAdjust = ReadInt(reader, (prefix + "ZAdjust").c_str(), 0);
		data.YSort = ReadInt(reader, (prefix + "YSort").c_str(), 0);
		return data;
	}

	SkillActionAnimData ReadActionAnim(INIBufferReader* reader, const char* name)
	{
		const std::string prefix = std::string(name) + ".";
		SkillActionAnimData data{};
		data.Seq = ReadString(reader, (prefix + "Seq").c_str(), "");
		ParseSeqAnim(data.Seq, data);
		data.StartFrame = ReadInt(reader, (prefix + "StartFrame").c_str(), 0);
		data.FramesPerFacing = ReadInt(reader, (prefix + "FramesPerFacing").c_str(), 0);
		data.Facings = ReadInt(reader, (prefix + "Facings").c_str(), 0);
		data.FrameRate = ReadInt(reader, (prefix + "FrameRate").c_str(), 1);
		data.Loop = reader->Get(("Skill." + prefix + "Loop").c_str(), data.Loop);
		data.LoopInterval = ReadInt(reader, (prefix + "LoopInterval").c_str(), 0);
		return data;
	}

	void ReadStageEffects(INIBufferReader* reader, const std::string& stage,
		SkillStageData& out)
	{
		const std::string prefix = "Skill." + stage + ".";
		const auto startWeaponIds = reader->GetList<std::string>(prefix + "StartWeapons", {});
		for (const std::string& id : startWeaponIds)
		{
			if (WeaponTypeClass* weapon = WeaponTypeClass::Find(id.c_str()))
			{
				out.Hooks.StartWeapons.push_back(weapon);
			}
		}
		out.Hooks.StartAttachEffects = reader->GetList<std::string>(prefix + "StartAttachEffects", {});
		const auto endWeaponIds = reader->GetList<std::string>(prefix + "EndWeapons", {});
		for (const std::string& id : endWeaponIds)
		{
			if (WeaponTypeClass* weapon = WeaponTypeClass::Find(id.c_str()))
			{
				out.Hooks.EndWeapons.push_back(weapon);
			}
		}
		out.Hooks.EndAttachEffects = reader->GetList<std::string>(prefix + "EndAttachEffects", {});

		const auto weaponIds = reader->GetList<std::string>(prefix + "Weapons", {});
		const auto weaponIntervals = reader->GetList<int>(prefix + "WeaponIntervals", {});
		for (size_t i = 0; i < weaponIds.size(); ++i)
		{
			if (WeaponTypeClass* weapon = WeaponTypeClass::Find(weaponIds[i].c_str()))
			{
				const int interval = i < weaponIntervals.size() ? weaponIntervals[i] : 0;
				out.Weapons.push_back({ weapon, std::max(0, interval) });
			}
			else
			{

			}
		}

		const auto aeIds = reader->GetList<std::string>(prefix + "AttachEffects", {});
		const auto aeIntervals = reader->GetList<int>(prefix + "AttachEffectIntervals", {});
		for (size_t i = 0; i < aeIds.size(); ++i)
		{
			const int interval = i < aeIntervals.size() ? aeIntervals[i] : 0;
			out.AttachEffects.push_back({ aeIds[i], std::max(0, interval) });
		}

		const auto removeIds = reader->GetList<std::string>(prefix + "RemoveEffects", {});
		const auto removeIntervals = reader->GetList<int>(prefix + "RemoveEffectIntervals", {});
		for (size_t i = 0; i < removeIds.size(); ++i)
		{
			const int interval = i < removeIntervals.size() ? removeIntervals[i] : 0;
			out.RemoveEffects.push_back({ removeIds[i], std::max(0, interval) });
		}

		const auto spawnIds = reader->GetList<std::string>(prefix + "SpawnTypes", {});
		const auto spawnIntervals = reader->GetList<int>(prefix + "SpawnIntervals", {});
		const auto spawnAEs = reader->GetList<std::string>(prefix + "SpawnAttachEffects", {});
		const auto spawnMissions = reader->GetList<Mission>(prefix + "SpawnForceMissions", {});
		const Mission defaultSpawnMission = reader->Get(prefix + "Spawn.ForceMission", Mission::None);
		for (size_t i = 0; i < spawnIds.size(); ++i)
		{
			const int interval = i < spawnIntervals.size() ? spawnIntervals[i] : 0;
			const Mission mission = i < spawnMissions.size() ? spawnMissions[i] : defaultSpawnMission;
			out.Spawns.push_back({ spawnIds[i], spawnAEs, std::max(0, interval), mission });
		}

		out.GrantTechs = reader->GetList<std::string>(prefix + "GrantTech", {});
		const std::string buildingEffect = uppercase(reader->Get<std::string>(
			(prefix + "BuildingEffect").c_str(), ""));
		if (buildingEffect == "ENGINEERCAPTURE" || buildingEffect == "ENGINEER"
			|| buildingEffect == "CAPTURE")
		{
			out.BuildingEffect = SkillBuildingEffect::EngineerCapture;
		}
		else if (buildingEffect == "SPYINFILTRATE" || buildingEffect == "SPY"
			|| buildingEffect == "INFILTRATE")
		{
			out.BuildingEffect = SkillBuildingEffect::SpyInfiltrate;
		}
		const std::string ownerTransfer = uppercase(reader->Get<std::string>(
			(prefix + "OwnerTransfer").c_str(), ""));
		if (ownerTransfer == "TOCASTER")
		{
			out.OwnerTransfer = SkillOwnerTransfer::ToCaster;
		}
		else if (ownerTransfer == "TOTARGET")
		{
			out.OwnerTransfer = SkillOwnerTransfer::ToTarget;
		}
		out.KillOccupying = reader->Get(
			(prefix + "KillOccupying").c_str(), out.KillOccupying);
		out.PlacementWaitFrames = std::max(0, reader->Get(
			(prefix + "PlacementWaitFrames").c_str(), out.PlacementWaitFrames));
		const std::string spawnOnTerrains = uppercase(reader->Get<std::string>(
			(prefix + "SpawnOnTerrains").c_str(), "DEFAULT"));
		if (spawnOnTerrains == "AMPHIBIOUS")
		{
			out.SpawnOnTerrains = FoundationTerrainMode::Amphibious;
		}
		else if (spawnOnTerrains == "NAVY")
		{
			out.SpawnOnTerrains = FoundationTerrainMode::Navy;
		}
		else if (spawnOnTerrains == "EVERYWHERE")
		{
			out.SpawnOnTerrains = FoundationTerrainMode::Everywhere;
		}
		else
		{
			out.SpawnOnTerrains = FoundationTerrainMode::Default;
		}
		if (!buildingEffect.empty() || !ownerTransfer.empty())
		{

		}
		int teleportDistance = -1;
		out.TeleportEnabled = reader->TryGet(prefix + "TeleportDistance", teleportDistance);
		if (out.TeleportEnabled)
		{
			out.TeleportDistance = teleportDistance;
		}

		bool stageSetTarget = false;
		if (reader->TryGet(prefix + "SetTarget", stageSetTarget))
		{
			out.SetTarget = stageSetTarget ? 1 : 0;
		}

	}
	void ParseOwnedTypeCounts(INIBufferReader* reader, const std::string& typesKey,
		const std::string& numsKey, std::vector<SkillOwnedTypeCount>& out)
	{
		const std::vector<std::string> types = reader->GetList<std::string>(typesKey, {});
		const std::vector<std::string> minimums = reader->GetList<std::string>(numsKey, {});
		for (size_t i = 0; i < types.size(); ++i)
		{
			std::string typeId = types[i];
			trim(typeId);
			if (typeId.empty())
			{
				continue;
			}
			const int minimum = i < minimums.size()
				? std::max(1, std::atoi(minimums[i].c_str()))
				: 1;
			TechnoTypeClass* type = TechnoTypeClass::Find(typeId.c_str());
			if (!type)
			{

				continue;
			}
			out.push_back(SkillOwnedTypeCount{ typeId, minimum, type });
		}
	}
	void ReadAvailability(INIBufferReader* reader, const std::string& prefix, SkillAvailabilityConditions& out)
	{
		out.WithTechs = reader->GetList<std::string>(prefix + "WithTech", {});
		out.WithoutTechs = reader->GetList<std::string>(prefix + "WithoutTech", {});
		out.WithPrerequisites = reader->GetList<std::string>(prefix + "WithPrerequisite", {});
		ParseOwnedTypeCounts(reader, prefix + "WithOwnedTypes", prefix + "WithOwnedTypesNums", out.WithOwnedTypeCounts);
		out.WithoutPrerequisites = reader->GetList<std::string>(prefix + "WithoutPrerequisite", {});
		ParseOwnedTypeCounts(reader, prefix + "WithoutOwnedTypes", prefix + "WithoutOwnedTypesNums", out.WithoutOwnedTypeCounts);
		out.WithAttachEffects = reader->GetList<std::string>(prefix + "WithAttachEffects", {});
		out.WithoutAttachEffects = reader->GetList<std::string>(prefix + "WithoutAttachEffects", {});
		out.WithMarks = reader->GetList<std::string>(prefix + "WithMarks", {});
		out.WithoutMarks = reader->GetList<std::string>(prefix + "WithoutMarks", {});
		out.BelowVeteran = reader->Get(prefix + "BelowVeteran", false);
		out.BelowElite = reader->Get(prefix + "BelowElite", false);
	}

	SkillEffectTargetType ParseEffectTarget(const std::string& value)
	{
		const std::string key = uppercase(value);
		if (key == "SELF") return SkillEffectTargetType::Self;
		if (key == "TARGET") return SkillEffectTargetType::Target;
		return SkillEffectTargetType::Auto;
	}

	void ReadStagePreview(INIBufferReader* reader, const std::string& stage, SkillStageData& out)
	{
		const std::string prefix = stage + ".";
		out.PreviewSHP = ReadString(reader, (prefix + "PreviewSHP").c_str(), "");
		if (out.PreviewSHP.empty())
		{
			out.PreviewSHP = ReadString(reader, (prefix + "SpawnUnitPreviewSHP").c_str(), "");
		}
		out.PreviewPalette = ReadString(reader, (prefix + "PreviewPalette").c_str(), "");
		if (out.PreviewPalette.empty())
		{
			out.PreviewPalette = ReadString(reader, (prefix + "SpawnUnitPreviewPalette").c_str(), "");
		}
		out.PreviewShards = ReadString(reader, (prefix + "PreviewShards").c_str(), "");
		out.PreviewHigh = ReadInt(reader, (prefix + "PreviewHigh").c_str(), 0);
		out.PreviewLow = ReadInt(reader, (prefix + "PreviewLow").c_str(), 0);
		out.PreviewFacings = std::clamp(
			ReadInt(reader, (prefix + "PreviewFacings").c_str(), 1), 1, 128);
		out.PreviewAnimLength = std::max(1,
			ReadInt(reader, (prefix + "PreviewAnimLength").c_str(), 1));
		out.PreviewShardSpacing = std::max(1,
			ReadInt(reader, (prefix + "PreviewShardSpacing").c_str(), 0));
		out.AnimRate = std::max(1,
			ReadInt(reader, (prefix + "AnimRate").c_str(), 1));
		const std::string previewOrigin = uppercase(ReadString(
			reader, (prefix + "PreviewOrigin").c_str(), "Cursor"));
		if (previewOrigin == "UNIT")
		{
			out.PreviewOrigin = SkillPreviewOrigin::Unit;
		}
		else if (previewOrigin == "RECORD")
		{
			out.PreviewOrigin = SkillPreviewOrigin::Record;
		}
		else
		{
			out.PreviewOrigin = SkillPreviewOrigin::Cursor;
		}
	}
	SkillEffectSettings ReadStageSettings(INIBufferReader* reader, const std::string& stage)
	{
		const std::string prefix = "Skill." + stage + ".";
		SkillEffectSettings settings{};
		settings.Weapon.TargetType = ParseEffectTarget(
			reader->Get<std::string>(prefix + "WeaponTargetType", "Auto"));
		settings.Weapon.IsOnTurret = reader->Get(prefix + "Weapon.IsOnTurret", false);
		settings.Weapon.OmniFire = reader->Get(prefix + "Weapon.OmniFire", false);
		settings.Weapon.FireFLH = reader->Get(prefix + "Weapon.FireFLH", CoordStruct::Empty);
		settings.Weapon.TargetFLH = reader->Get(prefix + "Weapon.TargetFLH", CoordStruct::Empty);
		settings.Weapon.FireToTarget = reader->Get(prefix + "Weapon.FireToTarget", false);
		settings.AttachEffectTargetType = ParseEffectTarget(
			reader->Get<std::string>(prefix + "AttachEffectTargetType", "Auto"));
		return settings;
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

			return false;
		}

		// Section existence probe: some INI include layers expose a section through
		// GetSection but not through HasSection. Any real skill has at least one key.
		std::string probe;
		if (!reader->TryGet<std::string>("Skill.Name", probe)
			&& !reader->TryGet<std::string>("Skill.Cast.AttachEffects", probe)
			&& !reader->TryGet<std::string>("Skill.Cast.Weapon", probe)
			&& !reader->TryGet<std::string>("Skill.Type", probe))
		{

			return false;
		}

		data = {};
		data.Id = skillId;
		data.ID = section;
		data.Name = ReadString(reader, "Name", section.c_str());
		data.Description = ReadString(reader, "Description", "");
		data.Marks = reader->GetList<std::string>("Skill.Marks", {});
		const std::vector<int> versus = reader->GetList<int>("Skill.Versus", {});
		if (!versus.empty())
		{
			for (size_t i = 0; i < data.Versus.size() && i < versus.size(); ++i)
			{
				data.Versus[i] = versus[i] != 0 ? 1 : 0;
			}
		}
		for (const std::string& armor : WarheadTypeExt::GetArmorNames())
		{
			int value = -1;
			if (reader->TryGet("Skill.Versus." + armor, value))
			{
				data.VersusCustom[lowercase(armor)] = value != 0 ? 1 : 0;
			}
		}

		const std::string target = uppercase(ReadString(reader, "Type", "Self"));
		if (target == "PRODUCTION")
		{
			data.Type = SkillType::Production;
		}
		else if (target == "FACTORY")
		{
			data.Type = SkillType::Factory;
		}
		else if (target == "TARGET" || target == "GROUND" || target == "OBJECT")
		{
			data.Type = SkillType::Target;
			const bool legacyGround = target == "GROUND";
			data.AllowGround = reader->Get("Skill.Target.AllowGround", legacyGround);
			data.AllowAir = reader->Get("Skill.Target.AllowAir", true);
			data.AllowGroundTarget = reader->Get("Skill.Target.AllowGroundTarget", true);
			data.UseOnSelf = reader->Get("Skill.UseOnSelf", false);
			data.SetTarget = reader->Get("Skill.SetTarget", false);
			data.RecordClickPoint = reader->Get("Skill.RecordClickPoint", false);
			data.UseRecordedPoint = reader->Get("Skill.UseRecordedPoint", false);
			data.UseRecordedPointForRange = reader->Get("Skill.UseRecordedPointForRange", false);
			data.FireOnce = reader->Get("Skill.FireOnce", false);
			data.SubjectToCliffs = reader->Get("Skill.SubjectToCliffs", false);
			data.SubjectToWalls = reader->Get("Skill.SubjectToWalls", false);
		}
		else
		{
			data.Type = SkillType::Self;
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
		int designatorRange = 0;
		if (reader->TryGet<int>("Skill.DesignatorRange", designatorRange))
		{
			data.HasDesignatorRange = true;
			data.DesignatorRange = designatorRange;
		}
		data.Designators = reader->GetList<std::string>("Skill.Designators", {});
		data.AnyDesignator = reader->Get("Skill.AnyDesignator", false);
		std::string designatorHouses{};
		if (reader->TryGet<std::string>("Skill.Designator.Houses", designatorHouses))
		{
			data.DesignatorHouses.clear();
			for (const std::string& value : reader->GetList<std::string>("Skill.Designator.Houses", {}))
			{
				const std::string key = uppercase(value);
				if (key == "OWNER") data.DesignatorHouses.push_back(SkillHouseFilter::Owner);
				else if (key == "ALLIES" || key == "ALLY") data.DesignatorHouses.push_back(SkillHouseFilter::Allies);
				else if (key == "TEAM") data.DesignatorHouses.push_back(SkillHouseFilter::Team);
				else if (key == "ENEMY") data.DesignatorHouses.push_back(SkillHouseFilter::Enemy);
				else if (key == "NEUTRAL") data.DesignatorHouses.push_back(SkillHouseFilter::Neutral);
			}
		}
		int inhibitorRange = 0;
		if (reader->TryGet<int>("Skill.InhibitorRange", inhibitorRange))
		{
			data.HasInhibitorRange = true;
			data.InhibitorRange = inhibitorRange;
		}
		data.Inhibitors = reader->GetList<std::string>("Skill.Inhibitors", {});
		data.AnyInhibitor = reader->Get("Skill.AnyInhibitor", false);
		std::string inhibitorHouses{};
		if (reader->TryGet<std::string>("Skill.Inhibitor.Houses", inhibitorHouses))
		{
			data.InhibitorHouses.clear();
			for (const std::string& value : reader->GetList<std::string>("Skill.Inhibitor.Houses", {}))
			{
				const std::string key = uppercase(value);
				if (key == "OWNER") data.InhibitorHouses.push_back(SkillHouseFilter::Owner);
				else if (key == "ALLIES" || key == "ALLY") data.InhibitorHouses.push_back(SkillHouseFilter::Allies);
				else if (key == "TEAM") data.InhibitorHouses.push_back(SkillHouseFilter::Team);
				else if (key == "ENEMY") data.InhibitorHouses.push_back(SkillHouseFilter::Enemy);
				else if (key == "NEUTRAL") data.InhibitorHouses.push_back(SkillHouseFilter::Neutral);
			}
		}
		int adjacentRange = 0;
		if (reader->TryGet<int>("Skill.Adjacent", adjacentRange))
		{
			data.HasAdjacentRange = true;
			data.AdjacentRange = adjacentRange;
		}
		data.ApproachTarget = reader->Get("Skill.ApproachTarget", false);
		data.OpportunityFire = reader->Get("Skill.OpportunityFire", false);
		const std::string selectCaster = uppercase(ReadString(reader, "SelectCaster", "All"));
		data.SelectCaster = selectCaster == "NEAREST"
			? SkillSelectCaster::Nearest : SkillSelectCaster::All;
		data.NextSkill = ReadString(reader, "Next", "");
		data.NextCount = std::max(1, ReadInt(reader, "Next.Count", 1));
		data.NextDelay = std::max(0, ReadInt(reader, "Next.Delay", 0));
		const std::string nextTarget = uppercase(ReadString(reader, "Next.Target", "Keep"));
		data.NextMode = uppercase(ReadString(reader, "Next.Mode", "Auto")) == "READY"
			? SkillNextMode::Ready : SkillNextMode::Auto;
		data.NextTarget = nextTarget == "RETARGET"
			? SkillNextTarget::Retarget
			: (nextTarget == "SELF" ? SkillNextTarget::Self : SkillNextTarget::Keep);
		data.SpawnType = ReadString(reader, "Cast.SpawnType", "");
		data.SpawnAttachEffects = reader->GetList<std::string>("Skill.Cast.SpawnAttachEffects", {});

		const std::string productionDuration = ReadString(reader, "Production.Duration", "0");
		data.ProductionDurationGlobal = uppercase(productionDuration) == "GLOBAL";
		data.ProductionDuration = data.ProductionDurationGlobal
			? 0 : std::max(0, std::atoi(productionDuration.c_str()));
		data.ProductionBuildTimeMultiplier = reader->Get(
			"Skill.Production.BuildTimeMultiplier", 1.0f);
		const std::string prodMode = uppercase(ReadString(reader, "Production.Mode", "Effect"));
		data.ProductionMode = prodMode == "BUILDING"
			? SkillProductionMode::Building : SkillProductionMode::Effect;
		const std::string prodPay = uppercase(ReadString(reader, "Production.Payment", "Upfront"));
		data.ProductionPayment = prodPay == "PERSTEP"
			? SkillProductionPayment::PerStep : SkillProductionPayment::Upfront;
		data.ProductionBuildingType = ReadString(reader, "Production.BuildingType", "");
		data.QueueName = ReadString(reader, "QueueName", "");
		if (data.QueueName.empty())
		{
			data.QueueName = data.ID;
		}
		data.ProductionAttachEffects = reader->GetList<std::string>("Skill.Production.AttachEffects", {});

		data.Factory.UnitType = ReadString(reader, "Factory.UnitType", "");
		data.Factory.SpawnCell = reader->Get("Skill.Factory.SpawnCell", CellStruct{});
		data.Factory.ExitFLH = reader->Get("Skill.Factory.ExitFLH", CoordStruct::Empty);
		data.Factory.MoveTime = std::max(0, ReadInt(reader, "Factory.MoveTime", 0));
		data.Factory.SpawnInitialDelay = std::max(0, ReadInt(reader, "Factory.SpawnInitialDelay", 0));
		const std::string spawnFacing = uppercase(ReadString(reader, "Factory.SpawnFacing", "E"));
		int spawnFacingValue = 64;
		if (!spawnFacing.empty())
		{
			if (spawnFacing == "NONE" || spawnFacing == "DEFAULT" || spawnFacing == "-1") spawnFacingValue = -1;
			else if (spawnFacing == "N" || spawnFacing == "NORTH") spawnFacingValue = 0;
			else if (spawnFacing == "NE" || spawnFacing == "NORTHEAST") spawnFacingValue = 32;
			else if (spawnFacing == "E" || spawnFacing == "EAST") spawnFacingValue = 64;
			else if (spawnFacing == "SE" || spawnFacing == "SOUTHEAST") spawnFacingValue = 96;
			else if (spawnFacing == "S" || spawnFacing == "SOUTH") spawnFacingValue = 128;
			else if (spawnFacing == "SW" || spawnFacing == "SOUTHWEST") spawnFacingValue = 160;
			else if (spawnFacing == "W" || spawnFacing == "WEST") spawnFacingValue = 192;
			else if (spawnFacing == "NW" || spawnFacing == "NORTHWEST") spawnFacingValue = 224;
			else spawnFacingValue = std::atoi(spawnFacing.c_str());
		}
		data.Factory.SpawnFacing = std::clamp(spawnFacingValue, -1, 255);
		data.Factory.MoveToExit = reader->Get("Skill.Factory.MoveToExit", true);
		data.Factory.CreateAtRally = reader->Get("Skill.Factory.CreateAtRally", false);
		data.Factory.CreatePointAnim = ReadString(reader, "Factory.CreatePointAnim", "");
		data.Factory.RallyPointAnim = ReadString(reader, "Factory.RallyPointAnim", "");
		data.Factory.ArcHeight = ReadInt(reader, "Factory.ArcHeight", 0);
		data.Factory.ArcPeakPercent = reader->Get("Skill.Factory.ArcPeakPercent", 50.0);
		data.Factory.DoorTime = std::max(1, ReadInt(reader, "Factory.DoorTime", 1));
		data.Factory.HideBody = reader->Get("Skill.Factory.HideBody", false);
		data.Factory.HideBib = reader->Get("Skill.Factory.HideBib", false);
		data.Factory.HideIdleAnim = reader->Get("Skill.Factory.HideIdleAnim", false);
		const std::string factoryDoor = uppercase(ReadString(reader, "Factory.Door", "Auto"));
		data.Factory.Door = factoryDoor == "GROUND" ? SkillFactoryDoor::Ground
			: (factoryDoor == "AIR" ? SkillFactoryDoor::Air : SkillFactoryDoor::Auto);
		data.Factory.AttachEffects = reader->GetList<std::string>("Skill.Factory.AttachEffects", {});
		data.Factory.GroundUnder = ReadFactoryAnim(reader, "Factory.Ground.Under");
		data.Factory.GroundOver = ReadFactoryAnim(reader, "Factory.Ground.Over");
		data.Factory.AirUnder = ReadFactoryAnim(reader, "Factory.Air.Under");
		data.Factory.AirOver = ReadFactoryAnim(reader, "Factory.Air.Over");

		data.InitialCooldown = ReadInt(reader, "InitialCooldown", 0);
		data.Cooldown = ReadInt(reader, "Cooldown", 0);
		data.MaxCharges = ReadInt(reader, "MaxCharges", 0);
		data.InitialCharges = ReadInt(reader, "InitialCharges", data.MaxCharges);
		data.ChargeTime = ReadInt(reader, "ChargeTime", 0);

		data.Queueable = reader->Get("Skill.Queueable", data.Queueable);
		data.DrawIndicatorLine = reader->Get("Skill.DrawIndicatorLine", data.DrawIndicatorLine);
		if (data.ID == "PL_HTNK_QUEUE")
		{
			Debug::Log("[QueueProbe] load %s queueable=%d charges=%d/%d\n",
				data.ID.c_str(), data.Queueable ? 1 : 0,
				data.InitialCharges, data.MaxCharges);
		}
		const std::string costMoneyText = ReadString(reader, "Cost.Money", "0");
		const std::string costRootText = ReadString(reader, "Cost", "");
		data.CostDynamic = uppercase(costMoneyText) == "DYNAMIC"
			|| uppercase(costRootText) == "DYNAMIC";
		data.CostMoney = data.CostDynamic ? 0 : std::atoi(costMoneyText.c_str());
		data.CostHealth = ReadInt(reader, "Cost.Health", 0);
		data.CostAmmo = ReadInt(reader, "Cost.Ammo", 0);
		data.CostCounter = ReadString(reader, "Cost.Counter", "");
		data.CostCounterMarks = reader->GetList<std::string>("Skill.Cost.CounterMark", {});
		data.CostCounterOr = uppercase(ReadString(reader, "Cost.CounterGate", "AND")) == "OR";

		std::string amountText = ReadString(reader, "Cost.CounterAmount", "1");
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

		data.Windup.Duration = ReadInt(reader, "Windup.Duration", 0);
		data.Channel.Duration = ReadInt(reader, "Channel.Duration", 0);
		data.Cast.Duration = ReadInt(reader, "Cast.Duration", 0);

		ReadStageEffects(reader, "Windup", data.Windup);
		ReadStageEffects(reader, "Channel", data.Channel);
		ReadStageEffects(reader, "Cast", data.Cast);
		if (data.Cast.Spawns.empty() && !data.SpawnType.empty())
		{
			data.Cast.Spawns.push_back({ data.SpawnType, data.SpawnAttachEffects, 0 });
		}
		data.Windup.Anim = ReadActionAnim(reader, "Windup");
		data.Channel.Anim = ReadActionAnim(reader, "Channel");
		data.Cast.Anim = ReadActionAnim(reader, "Cast");
		data.Windup.Settings = ReadStageSettings(reader, "Windup");
		data.Channel.Settings = ReadStageSettings(reader, "Channel");
		data.Cast.Settings = ReadStageSettings(reader, "Cast");		ReadStagePreview(reader, "Windup", data.Windup);
		ReadStagePreview(reader, "Channel", data.Channel);
		ReadStagePreview(reader, "Cast", data.Cast);		const std::string repeat = uppercase(ReadString(reader, "Repeat", "No"));
		data.Repeat = repeat == "YES" || repeat == "TRUE" || repeat == "1";
		data.CursorInRange = ReadString(reader, "Cursor.InRange", "Attack");
		data.CursorOutOfRange = ReadString(reader, "Cursor.OutOfRange", "AttackOutOfRange");
		data.CursorNoCast = ReadString(reader, "Cursor.NoCast", "NoMove");
		if (data.CursorInRange.empty()) data.CursorInRange = "Attack";
		if (data.CursorOutOfRange.empty()) data.CursorOutOfRange = "AttackOutOfRange";
		if (data.CursorNoCast.empty()) data.CursorNoCast = "NoMove";
		data.FailSound = ReadString(reader, "FailSound", "");
		data.FailEva = ReadString(reader, "FailEva", "");
		data.PreviewRange = ReadInt(reader, "PreviewRange", 0);
		data.RangeCircle = reader->Get("Skill.RangeCircle", false);
		data.RangeCircleCombine = reader->Get("Skill.RangeCircle.Combine", false);
		{
			static const std::map<std::string, LandType> landNames{
				{"CLEAR", LandType::Clear}, {"ROAD", LandType::Road},
				{"WATER", LandType::Water}, {"ROCK", LandType::Rock},
				{"WALL", LandType::Wall}, {"TIBERIUM", LandType::Tiberium},
				{"BEACH", LandType::Beach}, {"ROUGH", LandType::Rough},
				{"ICE", LandType::Ice}, {"RAILROAD", LandType::Railroad},
				{"TUNNEL", LandType::Tunnel}, {"WEEDS", LandType::Weeds}};
			std::vector<std::string> parts{};
			std::string lands = ReadString(reader, "NotAffectLands", "");
			split(lands, ",", &parts);
			for (std::string part : parts)
			{
				trim(part);
				const std::string key = uppercase(part);
				auto it = landNames.find(key);
				if (it != landNames.end())
				{
					data.NotAffectLands.push_back(it->second);
				}
			}
		}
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


		data.PrerequisiteLists.clear();
		data.PrerequisiteLists.push_back(reader->GetList<std::string>("Skill.Prerequisite", {}));
		const int extraPrerequisiteLists = reader->Get<int>("Skill.Prerequisite.Lists", 0);
		if (extraPrerequisiteLists > 0)
		{
			data.PrerequisiteLists.resize(extraPrerequisiteLists + 1);
		}
		for (int i = 0; i <= extraPrerequisiteLists; ++i)
		{
			const std::string key = "Skill.Prerequisite.List" + std::to_string(i);
			auto list = reader->GetList<std::string>(key, {});
			if (!list.empty())
			{
				data.PrerequisiteLists[i] = std::move(list);
			}
		}
		for (auto& list : data.PrerequisiteLists)
		{
			for (std::string& item : list) trim(item);
			list.erase(std::remove(list.begin(), list.end(), ""), list.end());
		}
		data.PrerequisiteOverrides = reader->GetList<std::string>("Skill.PrerequisiteOverride", {});
		data.PrerequisiteNegatives = reader->GetList<std::string>("Skill.Prerequisite.Negative", {});
		for (std::string& item : data.PrerequisiteOverrides) trim(item);
		for (std::string& item : data.PrerequisiteNegatives) trim(item);
		data.RequireAE = reader->GetList<std::string>("Skill.RequireAE", {});
		data.RequireMark = reader->GetList<std::string>("Skill.RequireMark", {});
		data.RequireMode = uppercase(ReadString(reader, "RequireMode", "All")) == "ANY"
			? SkillRequireMode::Any : SkillRequireMode::All;
		data.OnFail = uppercase(ReadString(reader, "OnFail", "Hide")) == "DISABLE"
			? SkillOnFail::Disable : SkillOnFail::Hide;

		ReadAvailability(reader, "Skill.Hide.", data.HideConditions);
		ReadAvailability(reader, "Skill.Disable.", data.DisableConditions);
		data.DefaultAvailability = uppercase(ReadString(reader, "Default", "Available")) == "HIDE"
			? SkillAvailability::Hide
			: (uppercase(ReadString(reader, "Default", "Available")) == "DISABLE"
				? SkillAvailability::Disable : SkillAvailability::Available);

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
	if (_invalidIds.find(canonical) != _invalidIds.end())
	{
		return nullptr;
	}

	const uint64_t skillId = Hash(canonical);
	auto collision = _skills.find(skillId);
	if (collision != _skills.end())
	{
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

	_invalidIds.erase(canonical);
	_ids[canonical] = skillId;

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
	_invalidIds.clear();
}
