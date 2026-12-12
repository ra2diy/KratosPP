#pragma once

#include <string>
#include <vector>

#include "EffectData.h"

enum class SkillOpMode : int
{
	SET = 0,
	ADD = 1,
	SUB = 2,
};

template <>
inline bool Parser<SkillOpMode>::TryParse(const char* pValue, SkillOpMode* outValue)
{
	switch (toupper(static_cast<unsigned char>(*pValue)))
	{
	case 'S':
		if (outValue) *outValue = SkillOpMode::SET;
		return true;
	case 'A':
		if (outValue) *outValue = SkillOpMode::ADD;
		return true;
	case 'U':
	case 'D':
		if (outValue) *outValue = SkillOpMode::SUB;
		return true;
	default:
		if (outValue) *outValue = SkillOpMode::SET;
		return true;
	}
}

struct SkillValueOp
{
	std::string Skill{};
	SkillOpMode Mode = SkillOpMode::SET;
	int Value = 0;
};

struct SkillGrantOp
{
	std::string Skill{};
	std::string CommandSet{};
};

class SkillData : public EffectData
{
public:
	EFFECT_DATA(Skill);

	std::vector<SkillValueOp> Cooldowns{};
	std::vector<SkillValueOp> Charges{};
	std::vector<std::string> Grants{};
	std::vector<std::string> CommandSetGrants{};
	std::string ForceCastToSource{};
	std::string ForceCastToVictim{};
	bool ForceCastToTarget = false;
	std::vector<std::string> Removes{};
	std::vector<std::string> GrantTechs{};
	std::vector<std::string> RemoveTechs{};
	std::vector<std::string> KillChannelingSkills{};
	std::vector<std::string> KillChannelingMarks{};
	std::vector<std::string> KillAffectTypes{};
	std::vector<std::string> KillNotAffectTypes{};
	std::vector<std::string> KillAffectMarks{};
	std::vector<std::string> KillNotAffectMarks{};
	bool KillAll = false;

	virtual void Read(INIBufferReader* reader) override
	{
		Read(reader, "Skill.");
	}

	virtual void Read(INIBufferReader* reader, std::string title) override
	{
		EffectData::Read(reader, title);

		Cooldowns = ReadValueOps(reader, title + "Cooldown");
		Charges = ReadValueOps(reader, title + "Charge");
		Grants = reader->GetList<std::string>(title + "Grant", std::vector<std::string>{});
		CommandSetGrants = reader->GetList<std::string>(title + "CommandSetGrant", std::vector<std::string>{});
		ForceCastToSource = reader->Get<std::string>(title + "ForceCastToSource", "");
		ForceCastToVictim = reader->Get<std::string>(title + "ForceCastToVictim", "");
		ForceCastToTarget = reader->Get<bool>(title + "ForceCastToTarget", false);
		trim(ForceCastToSource);
		trim(ForceCastToVictim);
		Removes = reader->GetList<std::string>(title + "Remove", std::vector<std::string>{});
		KillChannelingSkills = reader->GetList<std::string>(title + "KillChanneling", std::vector<std::string>{});
		KillChannelingMarks = reader->GetList<std::string>(title + "KillChannelingMarks", std::vector<std::string>{});
		KillAffectTypes = reader->GetList<std::string>(title + "KillChanneling.AffectTypes", std::vector<std::string>{});
		KillNotAffectTypes = reader->GetList<std::string>(title + "KillChanneling.NotAffectTypes", std::vector<std::string>{});
		KillAffectMarks = reader->GetList<std::string>(title + "KillChanneling.AffectMarks", std::vector<std::string>{});
		KillNotAffectMarks = reader->GetList<std::string>(title + "KillChanneling.NotAffectMarks", std::vector<std::string>{});
		KillAll = reader->Get<bool>(title + "KillChanneling.KillAll", false);
		GrantTechs = reader->GetList<std::string>(title + "GrantTech", std::vector<std::string>{});
		RemoveTechs = reader->GetList<std::string>(title + "RemoveTech", std::vector<std::string>{});
		for (std::string& skill : Grants) trim(skill);
		for (std::string& set : CommandSetGrants) trim(set);
		for (std::string& skill : Removes) trim(skill);
		Grants.erase(std::remove(Grants.begin(), Grants.end(), ""), Grants.end());
		CommandSetGrants.erase(std::remove(CommandSetGrants.begin(), CommandSetGrants.end(), ""), CommandSetGrants.end());
		Removes.erase(std::remove(Removes.begin(), Removes.end(), ""), Removes.end());

		Enable = !Cooldowns.empty() || !Charges.empty() || !Grants.empty()
			|| !CommandSetGrants.empty() || !ForceCastToSource.empty()
			|| !ForceCastToVictim.empty() || ForceCastToTarget
			|| !Removes.empty()
			|| !KillChannelingSkills.empty() || !KillChannelingMarks.empty()
			|| !KillAffectTypes.empty() || !KillNotAffectTypes.empty()
			|| !KillAffectMarks.empty() || !KillNotAffectMarks.empty() || KillAll
			|| !GrantTechs.empty() || !RemoveTechs.empty();
	}

	static std::vector<SkillValueOp> ReadValueOps(INIBufferReader* reader, const std::string& base)
	{
		std::vector<SkillValueOp> result{};
		for (int i = 1; i < 64; ++i)
		{
			const std::string index = std::to_string(i);
			bool usedBare = false;
			std::string skill = reader->Get<std::string>(base + ".Target" + index, "");
			if (skill.empty() && i == 1)
			{
				skill = reader->Get<std::string>(base + ".Target", "");
				usedBare = !skill.empty();
			}
			trim(skill);
			if (skill.empty())
			{
				continue;
			}
			SkillValueOp op{};
			op.Skill = skill;
			const std::string mode = reader->Get<std::string>(
				usedBare ? base + ".Mode" : base + ".Mode" + index, "SET");
			Parser<SkillOpMode>::TryParse(mode.c_str(), &op.Mode);
			op.Value = reader->Get<int>(
				usedBare ? base + ".Num" : base + ".Num" + index, 0);
			result.push_back(op);
		}
		return result;
	}

	static bool ParseValueOp(const std::string& item, SkillValueOp& out)
	{
		std::vector<std::string> parts{};
		size_t start = 0;
		while (start <= item.size())
		{
			const size_t split = item.find(':', start);
			parts.push_back(item.substr(start, split == std::string::npos ? std::string::npos : split - start));
			if (split == std::string::npos)
			{
				break;
			}
			start = split + 1;
		}
		if (parts.size() < 2)
		{
			return false;
		}

		out.Skill = parts[0];
		trim(out.Skill);
		if (parts.size() >= 3)
		{
			SkillOpMode mode = SkillOpMode::SET;
			if (Parser<SkillOpMode>::TryParse(parts[1].c_str(), &mode))
			{
				out.Mode = mode;
			}
			out.Value = std::atoi(parts[2].c_str());
		}
		else
		{
			out.Value = std::atoi(parts[1].c_str());
		}
		return !out.Skill.empty();
	}

	template <typename T>
	bool Serialize(T& stream)
	{
		return stream
			.Process(this->Cooldowns)
			.Process(this->Charges)
			.Process(this->Grants)
			.Process(this->CommandSetGrants)
			.Process(this->ForceCastToSource)
			.Process(this->ForceCastToVictim)
			.Process(this->ForceCastToTarget)
			.Process(this->Removes)
			.Process(this->KillChannelingSkills)
			.Process(this->KillChannelingMarks)
			.Process(this->KillAffectTypes)
			.Process(this->KillNotAffectTypes)
			.Process(this->KillAffectMarks)
			.Process(this->KillNotAffectMarks)
			.Process(this->KillAll)
			.Process(this->GrantTechs)
			.Process(this->RemoveTechs)
			.Success();
	}

	virtual bool Load(ExStreamReader& stream, bool registerForChange) override
	{
		EffectData::Load(stream, registerForChange);
		return this->Serialize(stream);
	}
	virtual bool Save(ExStreamWriter& stream) const override
	{
		EffectData::Save(stream);
		return const_cast<SkillData*>(this)->Serialize(stream);
	}

private:
	static void trim(std::string& value)
	{
		while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front()))) value.erase(value.begin());
		while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) value.pop_back();
	}
};
