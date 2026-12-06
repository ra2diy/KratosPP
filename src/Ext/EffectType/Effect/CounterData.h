#pragma once

#include <string>
#include <vector>
#include <map>

#include <GeneralStructures.h>

#include <Common/INI/INIConfig.h>

#include <Ext/EffectType/Effect/EffectData.h>
#include <Ext/Helper/MathEx.h>
#include <Ext/EffectType/Effect/StackData.h>

class TechnoClass;

namespace CounterChange
{
	using Handler = void(*)(TechnoClass* unit, const std::string& mark, double oldValue, double newValue);
	void Subscribe(Handler handler);
	void Unsubscribe(Handler handler);
	void Notify(TechnoClass* unit, const std::string& mark, double oldValue, double newValue);
}

enum class CounterAction : int
{
	INIT = 0,
	ADD = 1,
	SUB = 2,
	MUL = 3,
};

template <>
inline bool Parser<CounterAction>::TryParse(const char* pValue, CounterAction* outValue)
{
	switch (toupper(static_cast<unsigned char>(*pValue)))
	{
	case 'I':
		if (outValue)
		{
			*outValue = CounterAction::INIT;
		}
		return true;
	case 'A':
		if (outValue)
		{
			*outValue = CounterAction::ADD;
		}
		return true;
	case 'S':
		if (outValue)
		{
			*outValue = CounterAction::SUB;
		}
		return true;
	case 'M':
		if (outValue)
		{
			*outValue = CounterAction::MUL;
		}
		return true;
	default:
		if (outValue)
		{
			*outValue = CounterAction::ADD;
		}
		return true;
	}
}

enum class CounterReaction : int
{
	NORMAL = 0,
	HITPOINT = 1,
	SHIELD = 2,
};

template <>
inline bool Parser<CounterReaction>::TryParse(const char* pValue, CounterReaction* outValue)
{
	switch (toupper(static_cast<unsigned char>(*pValue)))
	{
	case 'H':
		if (outValue)
		{
			*outValue = CounterReaction::HITPOINT;
		}
		return true;
	case 'S':
		if (outValue)
		{
			*outValue = CounterReaction::SHIELD;
		}
		return true;
	default:
		if (outValue)
		{
			*outValue = CounterReaction::NORMAL;
		}
		return true;
	}
}

enum class CounterType : int
{
	Number = 0,
	HP = 1,
	MaxHP = 2,
};

class CounterEntity
{
public:
	bool Enable = false;
	Point2D RemoveWhenNum = { 0, -1 };

	virtual void Read(INIBufferReader* reader, std::string title)
	{
		RemoveWhenNum = reader->Get(title + "RemoveWhenNum", RemoveWhenNum);
		Enable = RemoveWhenNum.Y >= 0 && RemoveWhenNum.Y >= RemoveWhenNum.X;
	}

#pragma region save/load
	template <typename T>
	bool Serialize(T& stream)
	{
		return stream
			.Process(this->Enable)
			.Process(this->RemoveWhenNum)

			.Success();
	};

	virtual bool Load(ExStreamReader& stream, bool registerForChange)
	{
		return this->Serialize(stream);
	}
	virtual bool Save(ExStreamWriter& stream) const
	{
		return const_cast<CounterEntity*>(this)->Serialize(stream);
	}
#pragma endregion
};

class CounterReactionEntity
{
public:
	int Limit = -1;

	double Protect = 1;
	double Percent = 1;

	std::vector<std::string> OnlyReactionWarheads{};
	std::vector<std::string> NotReactionWarheads{};

	virtual void Read(INIBufferReader* reader, std::string title)
	{
		Limit = reader->Get(title + "Limit", Limit);

		Protect = reader->GetPercent(title + "Protect", Protect);
		Protect = std::clamp(Protect, 0.0, 1.0);
		Percent = reader->GetPercent(title + "Percent", Percent);
		Percent = std::max(0.0, Percent);

		OnlyReactionWarheads = reader->GetList(title + "OnlyReactionWarheads", OnlyReactionWarheads);
		ClearIfGetNone(OnlyReactionWarheads);

		NotReactionWarheads = reader->GetList(title + "NotReactionWarheads", NotReactionWarheads);
		ClearIfGetNone(NotReactionWarheads);
	}

	bool WarheadOnMark(const char* warheadId)
	{
		bool hasWhiteList = !OnlyReactionWarheads.empty();
		bool hasBlackList = !NotReactionWarheads.empty();
		bool mark = !hasWhiteList;
		if (hasWhiteList)
		{
			for (const std::string id : OnlyReactionWarheads)
			{
				if (id == warheadId)
				{
					mark = true;
					break;
				}
			}
		}
		if ((!mark || !hasWhiteList) && hasBlackList)
		{
			for (const std::string id : NotReactionWarheads)
			{
				if (id == warheadId)
				{
					mark = false;
					break;
				}
			}
		}
		return mark;
	}

#pragma region save/load
	template <typename T>
	bool Serialize(T& stream)
	{
		return stream
			.Process(this->Limit)

			.Process(this->Protect)
			.Process(this->Percent)
			.Process(this->OnlyReactionWarheads)
			.Process(this->NotReactionWarheads)

			.Success();
	};

	virtual bool Load(ExStreamReader& stream, bool registerForChange)
	{
		return this->Serialize(stream);
	}
	virtual bool Save(ExStreamWriter& stream) const
	{
		return const_cast<CounterReactionEntity*>(this)->Serialize(stream);
	}
#pragma endregion
};

class CounterData : public EffectData
{
public:
	EFFECT_DATA(Counter);

	std::string Mark{};

	double Num = 0;
	CounterType NumType = CounterType::Number;
	bool NumFromSource = false;

	double Min = 0;
	double Max = -1;
	CounterAction Action = CounterAction::ADD;
	bool AttachIfNotFound = true;
	double RecoverAmount = 0;
	int RecoverRate = 0;

	// 计数器归零自动移除列表，key：0 = 无序号（与 Counter0 同槽，后写覆盖），i = Counter<i> 序号。
	// 用 map 按键覆写（FeedbackAttach 同款机制）：INI 依赖链多文件重复 Read 同一配置时，
	// 同 key 后写覆盖先写，天然去重；不同 key 并存。
	std::map<int, CounterEntity> RemoveWhenNums{};

	CounterReaction ReactionMode = CounterReaction::NORMAL;

	CounterReactionEntity Reaction{};

	virtual void Read(INIBufferReader* reader) override
	{
		Read(reader, "Counter.");
	}

	virtual void Read(INIBufferReader* reader, std::string title) override
	{
		EffectData::Read(reader, title);

		Mark = reader->Get(title + "Mark", Mark);

		// 初始数字特殊格式
		std::string numStr{ "" };
		numStr = reader->Get(title + "Num", numStr);
		if (IsNotNone(numStr))
		{
			if (std::regex_match(numStr, INIReader::Number))
			{
				int buffer = 0;
				const char* pFmt = "%d";
				if (sscanf_s(numStr.c_str(), pFmt, &buffer) == 1)
				{
					Num = buffer;
					NumType = CounterType::Number;
				}
			}
			else
			{
				const char v = *uppercase(numStr).substr(0, 1).c_str();
				switch (v)
				{
				case 'H': // HP
					Num = 0;
					NumType = CounterType::HP;
					break;
				case 'M': // MAXHP
					Num = 0;
					NumType = CounterType::MaxHP;
					break;
				}
			}
		}
		NumFromSource = reader->Get(title + "NumFromSource", NumFromSource);

		Min = reader->Get(title + "Min", Min);
		Max = reader->Get(title + "Max", Max);
		Action = reader->Get(title + "Action", Action);
		AttachIfNotFound = reader->Get(title + "AttachIfNotFound", AttachIfNotFound);
		RecoverAmount = reader->Get(title + "RecoverAmount", RecoverAmount);
		RecoverRate = reader->Get(title + "RecoverRate", RecoverRate);

		// 读取无序号的，挂在 key 0
		CounterEntity defaultEntity;
		defaultEntity.Read(reader, title);
		if (defaultEntity.Enable)
		{
			RemoveWhenNums[0] = defaultEntity;
		}
		// 读取有序号的，序号即 key
		for (int i = 0; i < 128; i++)
		{
			CounterEntity entity{};
			entity.Read(reader, "Counter" + std::to_string(i) + ".");
			if (entity.Enable)
			{
				RemoveWhenNums[i] = entity;
			}
		}

		ReactionMode = reader->Get(title + "Reaction", ReactionMode);
		ReactionMode = reader->Get(title + "ReactionMode", ReactionMode);
		Reaction.Read(reader, title + "Reaction.");

		Enable = IsNotNone(Mark);
	}

	bool CanAttach() const
	{
		return AttachIfNotFound && (Action == CounterAction::ADD || Action == CounterAction::INIT);
	}

#pragma region save/load
	template <typename T>
	bool Serialize(T& stream)
	{
		return stream
			.Process(this->Mark)
			.Process(this->Num)
			.Process(this->NumType)
			.Process(this->NumFromSource)
			.Process(this->Min)
			.Process(this->Max)
			.Process(this->Action)
			.Process(this->AttachIfNotFound)
			.Process(this->RecoverAmount)
			.Process(this->RecoverRate)
			.Process(this->RemoveWhenNums)

			.Process(this->ReactionMode)
			.Process(this->Reaction)

			.Success();
	};

	virtual bool Load(ExStreamReader& stream, bool registerForChange) override
	{
		EffectData::Load(stream, registerForChange);
		return this->Serialize(stream);
	}
	virtual bool Save(ExStreamWriter& stream) const override
	{
		EffectData::Save(stream);
		return const_cast<CounterData*>(this)->Serialize(stream);
	}
#pragma endregion
};
