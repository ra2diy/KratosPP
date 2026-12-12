#include "HouseExt.h"
#include <Ext/Skill/SkillUI.h>

void HouseExt::AddGlobalScripts(std::list<std::string>& globalScripts, ExtData* ext)
{
	if (ext)
	{
		HouseTech* tech = ext->FindOrAttach<HouseTech>();
		if (tech)
		{
			tech->Owner = ext->OwnerObject();
		}
	}
}

HouseTech* HouseTech::Get(HouseClass* house)
{
	if (!house)
	{
		return nullptr;
	}
	HouseExt::ExtData* ext = HouseExt::ExtMap.Find(house);
	if (!ext)
	{
		return nullptr;
	}
	HouseTech* tech = ext->FindOrAttach<HouseTech>();
	if (tech)
	{
		tech->Owner = house;
	}
	return tech;
}

bool HouseTech::HasTech(const std::string& tech) const
{
	return std::find(this->Techs.begin(), this->Techs.end(), tech) != this->Techs.end();
}

void HouseTech::Grant(const std::string& tech)
{
	if (!tech.empty() && !this->HasTech(tech))
	{
		this->Techs.push_back(tech);
		SkillUIManager::NotifyHouseTechChanged(this->Owner);
		Debug::Log("[HouseTech] grant [%s] house=%p total=%d\n",
			tech.c_str(), this->Owner, static_cast<int>(this->Techs.size()));
	}
}

void HouseTech::Revoke(const std::string& tech)
{
	const auto it = std::find(this->Techs.begin(), this->Techs.end(), tech);
	if (it != this->Techs.end())
	{
		this->Techs.erase(it);
		SkillUIManager::NotifyHouseTechChanged(this->Owner);
		Debug::Log("[HouseTech] revoke [%s] house=%p total=%d\n",
			tech.c_str(), this->Owner, static_cast<int>(this->Techs.size()));
	}
}

HouseExt::ExtContainer HouseExt::ExtMap{};
