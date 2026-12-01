#include <GameClasses.h>
#include "SkillUI.h"

#include <algorithm>`r`n#include <exception>
#include <string>
#include <utility>

#include <PCX.h>
#include <ObjectClass.h>
#include <WWMouseClass.h>
#include <Drawing.h>
#include <MouseClass.h>
#include <Surface.h>

#include <Common/INI/INI.h>
#include <Ext/Helper/CastEx.h>
#include <Ext/Helper/Scripts.h>
#include <Ext/Helper/StringEx.h>
#include <Ext/Skill/CommandUI.h>
#include <Ext/Skill/SkillCastEvent.h>
#include <Ext/Skill/SkillStatus.h>
#include <Ext/Skill/SkillTypeData.h>
#include <Extension/TechnoExt.h>
#include <Extension/TechnoTypeExt.h>
#include <Utilities/Debug.h>
#include <Utilities/Macro.h>

SkillUIManager SkillUIManager::Instance{};

namespace
{
	int ClampInt(int value, int minValue, int maxValue)
	{
		return std::max(minValue, std::min(value, maxValue));
	}

	using GScreenButtonFn = bool(__thiscall*)(GScreenClass*, GadgetClass*);
	static const GScreenButtonFn GScreenAddButton = reinterpret_cast<GScreenButtonFn>(0x4F4410);
	static const GScreenButtonFn GScreenRemoveButton = reinterpret_cast<GScreenButtonFn>(0x4F4450);


}

SkillButton::SkillButton(int slot, int x, int y, int width, int height)
	: GadgetClass(x, y, width, height, static_cast<GadgetFlag>(static_cast<int>(GadgetFlag::LeftPress) | static_cast<int>(GadgetFlag::RightPress)), false)
	, Slot(slot)
{
}

bool SkillButton::Draw(bool forced)
{
	if (!forced)
	{
		return false;
	}

	if (!SkillUIManager::Instance.Visible || !this->Button || !this->Subject)
	{
		return false;
	}

	TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(this->Subject);
	if (!ext)
	{
		return false;
	}

	SkillStatus* status = ext->GetScript<SkillStatus>();
	if (!status)
	{
		return false;
	}

	const uint64_t skillId = this->Button->SkillId;
	SkillRuntime* runtime = status->GetRuntime(skillId);
	SkillTypeData* skill = SkillTypeRegistry::Get(skillId);
	if (!runtime || !skill)
	{
		return false;
	}

	DSurface* surface = DSurface::Composite;
	RectangleStruct rect{ this->X, this->Y, this->Width, this->Height };
	surface->FillRect(&rect, Drawing::RGB_To_Int(32, 32, 32));

	if (!this->Button->Icon.empty())
	{
		if (!this->Button->IconLoaded)
		{
			this->Button->IconLoaded = true;
			PCX::Instance->LoadFile(this->Button->Icon.c_str());
			this->Button->IconSurface = PCX::Instance->GetSurface(this->Button->Icon.c_str());
			if (!this->Button->IconSurface)
			{
				Debug::Log("[CommandButton] icon [%s] not found for [%s]\n",
					this->Button->Icon.c_str(), this->Button->ID.c_str());
			}
		}
		if (this->Button->IconSurface)
		{
			RectangleStruct iconRect{ this->X, this->Y, this->Width, this->Height };
			PCX::Instance->BlitToSurface(&iconRect, surface, this->Button->IconSurface);
		}
	}

	surface->DrawRect(&rect, this->IsHovering
		? Drawing::RGB_To_Int(240, 220, 120)
		: Drawing::RGB_To_Int(180, 180, 180));

	const std::string label = !this->Button->Text.empty()
		? this->Button->Text
		: (skill->Name.empty() ? skill->ID : skill->Name);
	std::wstring name = String2WString(label);
	if (name.size() > 6)
	{
		name = name.substr(0, 6);
	}

	RectangleStruct bounds = rect;
	Point2D pos{ this->X + 2, this->Y + 2 };
	const COLORREF textColor = status->IsDisabled(skillId)
		? Drawing::RGB_To_Int(120, 120, 120)
		: Drawing::RGB_To_Int(240, 240, 240);
	surface->DrawText(name.c_str(), &bounds, &pos, textColor, 0,
		TextPrintType::Point8 | TextPrintType::FullShadow);

	if (runtime->Cooldown > 0)
	{
		std::wstring cooldown = std::to_wstring(runtime->Cooldown);
		Point2D cooldownPos{ this->X + 2, this->Y + this->Height - 14 };
		surface->DrawText(cooldown.c_str(), &bounds, &cooldownPos,
			Drawing::RGB_To_Int(255, 220, 120), 0,
			TextPrintType::Point8 | TextPrintType::FullShadow);
	}

	if (skill->MaxCharges > 0)
	{
		std::wstring charges = L"x" + std::to_wstring(runtime->ChargeCount);
		Point2D chargesPos{ this->X + this->Width - 18, this->Y + this->Height - 14 };
		surface->DrawText(charges.c_str(), &bounds, &chargesPos, textColor, 0,
			TextPrintType::Point8 | TextPrintType::FullShadow);
	}

	return true;
}

void SkillButton::OnMouseEnter()
{
	this->IsHovering = true;
	MouseClass::Instance->UpdateCursor(MouseCursorType::Default, false);
}

void SkillButton::OnMouseLeave()
{
	this->IsHovering = false;
	MouseClass::Instance->UpdateCursor(MouseCursorType::Default, false);
}

bool SkillButton::Action(GadgetFlag flags, DWORD* pKey, KeyModifier modifier)
{
	if (static_cast<int>(flags) & static_cast<int>(GadgetFlag::LeftPress))
	{
		SkillUIManager::Instance.OnButtonClick(this->Slot);
	}
	return this->GadgetClass::Action(flags, pKey, modifier);
}

SkillBar::SkillBar(int x, int y, int width, int height)
	: GadgetClass(x, y, width, height, static_cast<GadgetFlag>(0), false)
{
}

bool SkillBar::Draw(bool forced)
{

	if (!SkillUIManager::Instance.Visible)
	{
		return false;
	}

	DSurface* surface = DSurface::Composite;
	RectangleStruct rect{ this->X, this->Y, this->Width, this->Height };
	surface->FillRect(&rect, Drawing::RGB_To_Int(18, 18, 18));
	surface->DrawRect(&rect, Drawing::RGB_To_Int(80, 80, 80));

	for (SkillButton* button : SkillUIManager::Instance.Buttons)
	{
		if (button)
		{
			button->Draw(true);
		}
	}

	return true;
}

bool SkillBar::Clicked(DWORD* pKey, GadgetFlag flags, int x, int y, KeyModifier modifier)
{
	return false;
}

void SkillBar::OnMouseEnter()
{
	this->IsHovering = true;
}

void SkillBar::OnMouseLeave()
{
	this->IsHovering = false;
}

void SkillUIManager::InitClear()
{
	for (SkillButton* button : this->Buttons)
	{
		if (button)
		{
			GScreenRemoveButton(GScreenClass::Instance.get(), button);
			GameDelete(button);
		}
	}
	this->Buttons.clear();

	if (this->Bar)
	{
		GScreenRemoveButton(GScreenClass::Instance.get(), this->Bar);
		GameDelete(this->Bar);
		this->Bar = nullptr;
	}

	this->Visible = false;
	this->Subject = nullptr;
}

void SkillUIManager::InitIO()
{
	if (this->Bar || !this->Buttons.empty())
	{
		this->InitClear();
	}

	INIBufferReader* reader = INI::GetSection(INI::Rules, "SkillUI");
	if (reader)
	{
		this->ButtonWidth = reader->Get("ButtonWidth", this->ButtonWidth);
		this->ButtonHeight = reader->Get("ButtonHeight", this->ButtonHeight);
		this->Spacing = reader->Get("Spacing", this->Spacing);
		this->MaxButtons = reader->Get("MaxButtons", this->MaxButtons);
	}

	this->ButtonWidth = ClampInt(this->ButtonWidth, 16, 128);
	this->ButtonHeight = ClampInt(this->ButtonHeight, 16, 128);
	this->Spacing = ClampInt(this->Spacing, 0, 32);
	this->MaxButtons = ClampInt(this->MaxButtons, 1, 32);

	this->Bar = GameCreate<SkillBar>(0, 0, 10, 10);
	if (this->Bar)
	{
		this->Bar->Zap();
		this->Bar->Disabled = true;
		GScreenAddButton(GScreenClass::Instance.get(), this->Bar);
	}

	for (int i = 0; i < this->MaxButtons; ++i)
	{
		SkillButton* button = GameCreate<SkillButton>(i, 0, 0, this->ButtonWidth, this->ButtonHeight);
		if (!button)
		{
			continue;
		}
		button->Zap();
		button->Button = nullptr;
		button->Disabled = true;
		GScreenAddButton(GScreenClass::Instance.get(), button);
		this->Buttons.push_back(button);
	}
}

void SkillUIManager::Hide()
{
	this->Visible = false;
	this->Subject = nullptr;
	if (this->Bar)
	{
		this->Bar->Disabled = true;
	}
	for (SkillButton* button : this->Buttons)
	{
		if (button)
		{
			button->Button = nullptr;
			button->Subject = nullptr;
			button->Disabled = true;
		}
	}
}

void SkillUIManager::Update()
{

	TechnoClass* subject = nullptr;
	for (int i = 0; i < ObjectClass::CurrentObjects->Count; ++i)
	{
		TechnoClass* techno = abstract_cast<TechnoClass*>(ObjectClass::CurrentObjects->GetItem(i));
		if (techno && techno->IsAlive && !techno->InLimbo)
		{
			subject = techno;
			break;
		}
	}

	if (!subject)
	{
		this->Hide();
		return;
	}

	TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(subject);
	if (!ext)
	{
		this->Hide();
		return;
	}

	SkillStatus* status = ext->GetScript<SkillStatus>();
	if (!status)
	{
		this->Hide();
		return;
	}

	TechnoTypeExt::TypeData* typeData = GetTypeData<TechnoTypeExt, TechnoTypeExt::TypeData>(subject->GetTechnoType());
	if (!typeData || typeData->CommandSets.empty())
	{
		this->Hide();
		return;
	}

	CommandSetData* set = CommandSetRegistry::GetOrRegister(typeData->CommandSets.front());
	if (!set || set->Scope != CommandScope::Unit)
	{
		this->Hide();
		return;
	}

	std::vector<CommandButtonData*> entries{};
	for (const auto& buttonId : set->Buttons)
	{
		CommandButtonData* button = CommandSetRegistry::GetButton(buttonId);
		if (!button || button->Action != CommandAction::CastSkill || button->SkillId == 0)
		{
			continue;
		}
		if (!status->HasSkill(button->SkillId) || !status->IsVisible(button->SkillId))
		{
			continue;
		}
		entries.push_back(button);
	}

	const int count = std::min(static_cast<int>(entries.size()), this->MaxButtons);
	if (count <= 0)
	{
		this->Hide();
		return;
	}

	int columns = 1;
	int rows = count;
	if (set->Layout == CommandLayout::Horizontal)
	{
		columns = count;
		rows = 1;
	}
	else if (set->Layout == CommandLayout::Grid)
	{
		columns = set->Columns > 0 ? set->Columns : std::min(4, count);
		columns = std::max(1, std::min(columns, count));
		rows = (count + columns - 1) / columns;
	}

	const int buttonWidth = ClampInt(set->ButtonWidth, 16, 128);
	const int buttonHeight = ClampInt(set->ButtonHeight, 16, 128);
	const int spacing = ClampInt(set->Spacing, 0, 32);
	const int gridWidth = columns * buttonWidth + (columns - 1) * spacing;
	const int gridHeight = rows * buttonHeight + (rows - 1) * spacing;

	const RectangleStruct& view = DSurface::ViewBounds.get();
	const std::string anchor = uppercase(set->ScreenAnchor);
	int x = view.X + set->X;
	int y = view.Y + set->Y;
	if (anchor == "BOTTOMRIGHT")
	{
		x = view.X + view.Width + set->X - gridWidth;
		y = view.Y + view.Height + set->Y - gridHeight;
	}
	else if (anchor == "BOTTOMLEFT")
	{
		y = view.Y + view.Height + set->Y - gridHeight;
	}
	else if (anchor == "TOPRIGHT")
	{
		x = view.X + view.Width + set->X - gridWidth;
	}
	else if (anchor != "TOPLEFT")
	{
		Debug::Log("[CommandSet] [%s] ScreenAnchor=%s is not implemented yet\n",
			set->ID.c_str(), set->ScreenAnchor.c_str());
		this->Hide();
		return;
	}

	this->BarX = x - 4;
	this->BarY = y - 4;
	this->BarW = gridWidth + 8;
	this->BarH = gridHeight + 8;

	if (this->Bar)
	{
		this->Bar->SetPosition(this->BarX, this->BarY);
		this->Bar->SetDimension(this->BarW, this->BarH);
		this->Bar->Disabled = false;
	}

	for (int i = 0; i < static_cast<int>(this->Buttons.size()); ++i)
	{
		SkillButton* button = this->Buttons[i];
		if (!button)
		{
			continue;
		}

		if (i < count)
		{
			const int row = i / columns;
			const int column = i % columns;
			button->Button = entries[i];
			button->Subject = subject;
			button->SetPosition(x + column * (buttonWidth + spacing),
				y + row * (buttonHeight + spacing));
			button->SetDimension(buttonWidth, buttonHeight);
			button->Disabled = status->IsDisabled(entries[i]->SkillId);
		}
		else
		{
			button->Button = nullptr;
			button->Subject = nullptr;
			button->Disabled = true;
		}
	}

	this->Subject = subject;
	this->Visible = true;
}

void SkillUIManager::OnButtonClick(int slot)
{
	if (!this->Visible || slot < 0 || slot >= static_cast<int>(this->Buttons.size()))
	{
		return;
	}

	SkillButton* button = this->Buttons[slot];
	if (!button || !button->Button || !button->Subject)
	{
		return;
	}
	if (button->Button->Action != CommandAction::CastSkill || button->Button->SkillId == 0)
	{
		return;
	}

	TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(button->Subject);
	if (!ext)
	{
		return;
	}

	SkillStatus* status = ext->GetScript<SkillStatus>();
	if (!status || !status->CanCast(button->Button->SkillId))
	{
		return;
	}

	SkillCastEvent::Raise(button->Subject, button->Button->SkillId,
		SkillCastEvent::TargetKind::Self, CellStruct{}, nullptr);
}

bool SkillUIManager::IsMouseOver() const
{
	if (!this->Visible || !this->Bar)
	{
		return false;
	}

	WWMouseClass* mouse = WWMouseClass::Instance;
	if (!mouse)
	{
		return false;
	}

	Point2D point{};
	if (!mouse->GetCoords(&point))
	{
		return false;
	}

	return point.X >= this->BarX && point.X < this->BarX + this->BarW
		&& point.Y >= this->BarY && point.Y < this->BarY + this->BarH;
}

void SkillUIManager::OnGScreenRender(EventSystem* sender, Event e, void* args)
{
	if (args == EventArgsLate)
	{
		return;
	}

	try
	{
		SkillUIManager::Instance.Update();
	}
	catch (const std::exception& ex)
	{
		(void)ex;
		SkillUIManager::Instance.Hide();
	}
	catch (...)
	{
		SkillUIManager::Instance.Hide();
	}
}
