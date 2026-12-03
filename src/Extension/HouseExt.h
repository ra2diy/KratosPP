#pragma once

#include <HouseClass.h>

#include "GOExtension.h"

/// <summary>
/// 所属方永久科技标识。只存字符串，不绑定建筑/AE。
/// </summary>
class HouseTech : public Component
{
public:
	DECLARE_COMPONENT(HouseTech, Component);

	HouseClass* Owner = nullptr;
	std::vector<std::string> Techs{};

	static HouseTech* Get(HouseClass* house);
	bool HasTech(const std::string& tech) const;
	void Grant(const std::string& tech);
	void Revoke(const std::string& tech);

	virtual void Clean() override
	{
		Component::Clean();
		Owner = nullptr;
		Techs.clear();
	}

#pragma region save/load
	template <typename T>
	bool Serialize(T& stream)
	{
		return stream
			.Process(this->Techs)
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
		return const_cast<HouseTech*>(this)->Serialize(stream);
	}
#pragma endregion
};

class HouseExt : public GOExtension<HouseClass, HouseExt>
{
public:
	static constexpr DWORD Canary = 0x11111111;
	// static constexpr size_t ExtPointerOffset = 0x16098;

	/// @brief 创建Component实例，并加入到GameObject中.
	/// 创建时需要使用new，不能使用GameCreate.
	/// @param globalScripts 待附加的脚本列表
	/// @param ext ExtData
	static void AddGlobalScripts(std::list<std::string>& globalScripts, ExtData* ext);

	static HouseExt::ExtContainer ExtMap;
};
