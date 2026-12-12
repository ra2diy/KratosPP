#include <GameClasses.h>
#include <Helpers/Macro.h>
#include <map>

#include <Common/EventSystems/EventSystem.h>
#include <Ext/Skill/CommandUI.h>
#include <Ext/Skill/SkillTypeData.h>
#include <Ext/Skill/SkillUI.h>
#include <Ext/Skill/OriginalSidebar.h>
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

	using SetOwningHouseFn = bool(__thiscall*)(TechnoClass*, HouseClass*, bool);
	std::map<void*, SetOwningHouseFn> OwnerHookOriginals{};

	bool __fastcall SetOwningHouseEvent(TechnoClass* unit, void*,
		HouseClass* newOwner, bool announce)
	{
		if (!unit)
		{
			return false;
		}
		void* vtable = *reinterpret_cast<void***>(unit);
		auto original = OwnerHookOriginals.find(vtable);
		if (original == OwnerHookOriginals.end())
		{
			return false;
		}

		HouseClass* oldOwner = unit->Owner;
		const bool result = original->second(unit, newOwner, announce);
		if (result && unit->Owner != oldOwner)
		{
			SkillUIManager::NotifyHouseInventoryChanged(oldOwner);
			SkillUIManager::NotifyHouseInventoryChanged(unit->Owner);
			SkillUIManager::EnqueueSkillUiEvent(SkillUiEventType::UnitOwnerChanged,
			unit, oldOwner, unit->Owner);
		}
		return result;
	}
}

void SkillOwnerHook_Install(TechnoClass* unit)
{
	if (!unit)
	{
		return;
	}
	void** vtable = *reinterpret_cast<void***>(unit);
	if (!vtable || OwnerHookOriginals.find(vtable) != OwnerHookOriginals.end())
	{
		return;
	}

	// TechnoClass::SetOwningHouse is the virtual immediately before
	// vt_entry_3D8 in YRpp, i.e. vtable byte offset 0x3D4.
	void** slot = &vtable[0x3D4 / sizeof(void*)];
	SetOwningHouseFn original = reinterpret_cast<SetOwningHouseFn>(*slot);
	if (!original || original == reinterpret_cast<SetOwningHouseFn>(&SetOwningHouseEvent))
	{
		return;
	}

	DWORD oldProtect = 0;
	if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProtect))
	{
		return;
	}
	OwnerHookOriginals.emplace(vtable, original);
	*slot = reinterpret_cast<void*>(&SetOwningHouseEvent);
	VirtualProtect(slot, sizeof(void*), oldProtect, &oldProtect);
}

class SkillUIHook
{
public:
	SkillUIHook()
	{
		EventSystems::Render.AddHandler(Events::GScreenRenderEvent, SkillUIManager::OnGScreenRender);
		EventSystems::General.AddHandler(Events::ObjectUnInitEvent, SkillUIManager::OnObjectUnInit);
		EventSystems::General.AddHandler(Events::ScenarioClearClassesEvent, ClearSkillTypes);
		EventSystems::SaveLoad.AddHandler(Events::LoadGameEvent, SkillUIManager::OnLoadGame);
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

	SkillButton* button = SkillUIManager::Instance.GetCurrentButton();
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
