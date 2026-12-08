#include <GameClasses.h>
#include <Helpers/Macro.h>

#include <Common/EventSystems/EventSystem.h>
#include <Ext/Skill/CommandUI.h>
#include <Ext/Skill/SkillTypeData.h>
#include <Ext/Skill/SkillUI.h>
#include <Ext/Skill/SkillStatus.h>
#include <Extension/TechnoExt.h>
#include <Utilities/Macro.h>

namespace
{
	void ClearSkillTypes(EventSystem* sender, Event e, void* args)
	{
		(void)sender;
		(void)e;
		(void)args;
		SkillUIManager::Instance.DetachReferences();
		SkillTypeRegistry::Clear();
		CommandSetRegistry::Clear();
	}
}

class SkillUIHook
{
public:
	SkillUIHook()
	{
		EventSystems::Render.AddHandler(Events::GScreenRenderEvent, SkillUIManager::OnGScreenRender);
		EventSystems::General.AddHandler(Events::ObjectUnInitEvent, SkillUIManager::OnObjectUnInit);
		EventSystems::General.AddHandler(Events::ScenarioClearClassesEvent, ClearSkillTypes);
	}
};

static SkillUIHook _skillUIHook;

DEFINE_HOOK(0x6A5082, SidebarClass_InitClear_SkillUI, 0x5)
{
	SkillUIManager::Instance.InitClear();
	return 0;
}

DEFINE_HOOK(0x5F44A0, SelectionClass_Deselect_SkillUI, 0xA)
{
	SkillUIManager::NotifySelectionChanged();
	return 0;
}

DEFINE_HOOK(0x5F4520, SelectionClass_Select_SkillUI, 0x6)
{
	SkillUIManager::NotifySelectionChanged();
	return 0;
}

DEFINE_HOOK(0x6A5839, SidebarClass_InitIO_SkillUI, 0x5)
{
	SkillUIManager::Instance.InitIO();
	return 0;
}


// 游戏缓存了“当前悬停 gadget”全局指针 0x8B3E94。动态删除按钮/面板时必须清掉，
// 否则下一次 GadgetClass::Input 会访问已释放对象。
DEFINE_HOOK_AGAIN(0x4E13B2, GadgetClass_DTOR_ClearCurrentOverGadget_SkillUI, 0x6)
DEFINE_HOOK(0x4E1A84, GadgetClass_DTOR_ClearCurrentOverGadget_SkillUI, 0x6)
{
	GadgetClass* const pThis = (R->Origin() == 0x4E1A84)
		? R->ESI<GadgetClass*>()
		: R->ECX<GadgetClass*>();

	GadgetClass*& current = Make_Global<GadgetClass*>(0x8B3E94);
	if (current == pThis)
	{
		current = nullptr;
	}
	SkillUIManager::OnGadgetDestroyed(pThis);
	return 0;
}
DEFINE_HOOK(0x4AE51E, DisplayClass_GetToolTip_SkillUI, 0x6)
{
	enum { ApplyToolTip = 0x4AE69D };

	SkillButton* button = SkillUIManager::Instance.CurrentButton;
	if (button && button->Button)
	{
		R->EAX(reinterpret_cast<unsigned int>(button->GetTooltipText()));
		return ApplyToolTip;
	}

	if (SkillUIManager::Instance.IsMouseOver())
	{
		R->EAX(0);
		return ApplyToolTip;
	}

	return 0;
}
DEFINE_HOOK(0x692419, DisplayClass_ProcessClickCoords_SkillTargeting, 0x7)
{
	enum { DoNothing = 0x6925FC };

	if (SkillUIManager::Instance.IsTargeting()
		&& SkillUIManager::Instance.IsMouseOver())
	{
		return DoNothing;
	}

	if (SkillUIManager::Instance.IsTargeting())
	{
		GET(CellStruct*, pCell, ESI);
		if (pCell)
		{
			SkillUIManager::Instance.TargetClickCell = *pCell;
			SkillUIManager::Instance.TargetClickCellValid = true;
		}
		return DoNothing;
	}

	if (SkillUIManager::Instance.IsMouseOver()
		|| SkillUIManager::Instance.ConsumeSuppressClick())
	{
		return DoNothing;
	}

	return 0;
}
DEFINE_HOOK(0x6FFBE0, TechnoClass_ClickedMission_CancelSkill, 0x6)
{
	TechnoClass* techno = R->ECX<TechnoClass*>();
	if (techno)
	{
		TechnoExt::ExtData* ext = TechnoExt::ExtMap.Find(techno);
		SkillStatus* status = ext ? ext->GetScript<SkillStatus>() : nullptr;
		if (status)
		{
			status->OnNewOrder();
		}
	}
	return 0;
}
