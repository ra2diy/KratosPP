#pragma once

#include <cstdint>
#include <vector>

#include <GadgetClass.h>
#include <TechnoClass.h>

#include <Common/EventSystems/EventSystem.h>

class SkillStatus;
struct CommandButtonData;

/// <summary>
/// 单个技能按钮。自己只负责画和收鼠标；数据由 SkillUIManager 在每帧 Update 时绑定。
/// </summary>
class SkillButton : public GadgetClass
{
public:
	SkillButton(int slot, int x, int y, int width, int height);
	~SkillButton() override = default;

	virtual bool Draw(bool forced) override;
	virtual void OnMouseEnter() override;
	virtual void OnMouseLeave() override;
	virtual bool Action(GadgetFlag flags, DWORD* pKey, KeyModifier modifier) override;

	int Slot = -1;
	CommandButtonData* Button = nullptr;
	TechnoClass* Subject = nullptr;
	bool IsHovering = false;
};

/// <summary>
/// 技能条背景/容器。负责画背景，并强制画子按钮；按钮自己 Draw(false) 不画。
/// </summary>
class SkillBar : public GadgetClass
{
public:
	SkillBar(int x, int y, int width, int height);
	~SkillBar() override = default;

	virtual bool Draw(bool forced) override;
	virtual bool Clicked(DWORD* pKey, GadgetFlag flags, int x, int y, KeyModifier modifier) override;
	virtual void OnMouseEnter() override;
	virtual void OnMouseLeave() override;

	bool IsHovering = false;
};

/// <summary>
/// 技能 UI 管理器。v1：右下角固定技能条，显示当前选中单位的技能。
/// </summary>
class SkillUIManager
{
public:
	static SkillUIManager Instance;

	void InitClear();
	void InitIO();
	void Update();

	void OnButtonClick(int slot);
	bool IsMouseOver() const;

	static void OnGScreenRender(EventSystem* sender, Event e, void* args);

	std::vector<SkillButton*> Buttons{};
	SkillBar* Bar = nullptr;

	bool Visible = false;
	TechnoClass* Subject = nullptr;

	int OffsetX = 8;
	int OffsetY = 8;
	int ButtonWidth = 60;
	int ButtonHeight = 48;
	int Spacing = 4;
	int MaxButtons = 8;

	int BarX = 0;
	int BarY = 0;
	int BarW = 0;
	int BarH = 0;

private:
	void Hide();
	SkillStatus* GetSubjectStatus() const;
};
