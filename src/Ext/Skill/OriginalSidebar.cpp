#include "OriginalSidebar.h"

#include <algorithm>
#include <GameClasses.h>
#include <Helpers/Macro.h>
#include <SidebarClass.h>
#include <Surface.h>
#include <WWMouseClass.h>
#include <ToolTipManager.h>
#include <CCToolTip.h>

#include <Ext/Skill/CommandUI.h>
#include <Ext/Skill/SkillUI.h>
#include <Ext/Common/CommonStatus.h>
#include <Utilities/Debug.h>

namespace OriginalSidebar
{

	namespace
	{
		std::array<TabState, 4> Tabs{};

		const CommandSetData* CollectorOf(const SkillPanel& panel)
		{
			return panel.Set && panel.Set->Collector ? panel.Set : nullptr;
		}

		bool PanelOverrideActive(const SkillPanel& panel)
		{
			const CommandSetData* collector = CollectorOf(panel);
			if (collector && collector->OverrideOriginal)
			{
				return true;
			}
			const SkillGroupData* group = SkillGroupRegistry::Find(panel.Group);
			return group && group->OverrideOriginal;
		}

		int ResolveTab(const SkillPanel& panel, const CommandButtonData* button)
		{
			if (button && button->OverrideGoTo >= 0 && button->OverrideGoTo < 4)
			{
				return button->OverrideGoTo;
			}
			const CommandSetData* collector = CollectorOf(panel);
			if (collector && collector->OriginalTab >= 0 && collector->OriginalTab < 4)
			{
				return collector->OriginalTab;
			}
			const SkillGroupData* group = SkillGroupRegistry::Find(panel.Group);
			if (group && group->OriginalTab >= 0 && group->OriginalTab < 4)
			{
				return group->OriginalTab;
			}
			if (SidebarClass::Instance)
			{
				const int active = SidebarClass::Instance->ActiveTabIndex;
				if (active >= 0 && active < 4)
				{
					return active;
				}
			}
			return 0;
		}

		int VisibleRows()
		{
			const int height = DSurface::SidebarBounds().Height;
			return std::clamp((height - 110) / 50, 1, 30);
		}
	}

	bool TakeoverActive()
	{
		for (const auto& [id, set] : CommandSetRegistry::GetAllSets())
		{
			if (set.Collector && set.OverrideOriginal)
			{
				return true;
			}
		}
		for (const auto& [id, group] : SkillGroupRegistry::GetAll())
		{
			if (group.OverrideOriginal)
			{
				return true;
			}
		}
		return false;
	}

	Slot* SlotAt(int tabIndex, int visibleSlot)
	{
		if (tabIndex < 0 || tabIndex >= 4 || visibleSlot < 0)
		{
			return nullptr;
		}
		auto& slots = Tabs[tabIndex].Slots;
		return visibleSlot < static_cast<int>(slots.size()) ? &slots[visibleSlot] : nullptr;
	}


	void RefreshLayout()
	{
		LayoutPanels();
	}

	void LayoutPanels()
	{
		if (!SidebarClass::Instance || !TakeoverActive())
		{
			return;
		}
		for (const SkillPanel& panel : SkillUIManager::Instance.GetPanels())
		{
			if (!panel.Global)
			{
				continue;
			}
			const SkillGroupData* group = SkillGroupRegistry::Find(panel.Group);
			if (!PanelOverrideActive(panel) || (group && group->HasNonGlobalMember))
			{
				continue;
			}
			if (panel.Bar && !panel.Bar->InGScreen)
			{
				panel.Bar->InGScreen = GScreenClass::Instance->AddButton(panel.Bar);
			}
			const int panelTab = ResolveTab(panel, nullptr);
			if (Tabs[panelTab].Rect.Width <= 0)
			{
				const RectangleStruct sidebar = DSurface::SidebarBounds();
				Tabs[panelTab].Rect = {
					sidebar.X + 20,
					sidebar.Y + 69,
					120, VisibleRows() * 50 };
			}
			if (panel.Bar)
			{
				panel.Bar->SidebarSurface = true;
				panel.Bar->X = Tabs[panelTab].Rect.X;
				panel.Bar->Y = Tabs[panelTab].Rect.Y;
				panel.Bar->Width = Tabs[panelTab].Rect.Width;
				panel.Bar->Height = Tabs[panelTab].Rect.Height;
			}
			for (SkillButton* button : panel.Buttons)
			{
				if (!button || !button->Button)
				{
					continue;
				}
				button->LayoutVisible = false;
				const int tabIndex = ResolveTab(panel, button->Button);
				if (tabIndex != SidebarClass::Instance->ActiveTabIndex)
				{
					continue;
				}
				const auto& slots = Tabs[tabIndex].Slots;
				for (int i = 0; i < static_cast<int>(slots.size()); ++i)
				{
					if (slots[i].Button != button)
					{
						continue;
					}
					const int row = i / 2 - Tabs[tabIndex].TopRow;
					if (row < 0 || row >= VisibleRows())
					{
						break;
					}
					button->SidebarSurface = true;
					const int column = i % 2;
					const RectangleStruct& tabRect = Tabs[tabIndex].Rect;
					button->X = tabRect.X + column * 60 + (column > 0 ? 4 : 0);
					button->Y = tabRect.Y + row * 50;
					button->LayoutVisible = true;
					if (!button->InGScreen)
					{
						button->InGScreen = GScreenClass::Instance->AddButton(button);
					}
					break;
				}
			}
		}

	}

	namespace
	{
		Point2D PendingPoint{};
		GadgetFlag PendingFlags = GadgetFlag::LeftPress;
		bool HasPendingClick = false;
	}

	bool IsCursorOverSidebar()
	{
		if (!TakeoverActive())
		{
			return false;
		}
		POINT point{};
		if (!GetCursorPos(&point))
		{
			return false;
		}
		HWND hwnd = GetForegroundWindow();
		if (hwnd)
		{
			ScreenToClient(hwnd, &point);
		}
		const RectangleStruct bounds = DSurface::SidebarBounds();
		return point.x >= bounds.X && point.x < bounds.X + bounds.Width
			&& point.y >= bounds.Y && point.y < bounds.Y + bounds.Height;
	}

	void ScrollActiveTab(int delta)
	{
		if (!SidebarClass::Instance || !TakeoverActive())
		{
			return;
		}
		const int tab = SidebarClass::Instance->ActiveTabIndex;
		if (tab < 0 || tab >= 4)
		{
			return;
		}
		const int rows = VisibleRows();
		const int maxTop = std::max(0,
			(static_cast<int>(Tabs[tab].Slots.size()) + 1) / 2 - rows);
		const int next = std::clamp(Tabs[tab].TopRow + delta, 0, maxTop);
		if (next == Tabs[tab].TopRow)
		{
			return;
		}
		Tabs[tab].TopRow = next;
		RefreshLayout();
	}

	bool HitTest(const Point2D& point)
	{
		if (!TakeoverActive())
		{
			return false;
		}
		for (const SkillPanel& panel : SkillUIManager::Instance.GetPanels())
		{
			if (!panel.Global)
			{
				continue;
			}
			const SkillGroupData* group = SkillGroupRegistry::Find(panel.Group);
			if (!PanelOverrideActive(panel) || (group && group->HasNonGlobalMember))
			{
				continue;
			}
			for (SkillButton* button : panel.Buttons)
			{
				if (button && button->Button && button->LayoutVisible
					&& point.X >= button->X && point.X < button->X + button->Width
					&& point.Y >= button->Y && point.Y < button->Y + button->Height)
				{
					return true;
				}
			}
		}
		return false;
	}

	void QueueClick(const Point2D& point, GadgetFlag flags)
	{
		PendingPoint = point;
		PendingFlags = flags;
		HasPendingClick = true;
	}

	void ProcessPendingClick()
	{
		if (!HasPendingClick)
		{
			return;
		}
		HasPendingClick = false;
		HandleClickAt(PendingPoint, PendingFlags);
	}

	bool UpdateHover()
	{
		if (!TakeoverActive() || !WWMouseClass::Instance)
		{
			return false;
		}
		Point2D point{};
		if (!WWMouseClass::Instance->GetCoords(&point))
		{
			return false;
		}
		for (const SkillPanel& panel : SkillUIManager::Instance.GetPanels())
		{
			if (!panel.Global)
			{
				continue;
			}
			const SkillGroupData* group = SkillGroupRegistry::Find(panel.Group);
			if (!PanelOverrideActive(panel) || (group && group->HasNonGlobalMember))
			{
				continue;
			}
			for (SkillButton* button : panel.Buttons)
			{
				if (button && button->Button && button->LayoutVisible
					&& point.X >= button->X && point.X < button->X + button->Width
					&& point.Y >= button->Y && point.Y < button->Y + button->Height)
				{
					SkillUIManager::Instance.CurrentButtonId = button->ButtonId;
					return true;
				}
			}
		}
		return false;
	}


	bool HandleClickAt(const Point2D& point, GadgetFlag flags)
	{
		if (!TakeoverActive())
		{
			return false;
		}
		for (const SkillPanel& panel : SkillUIManager::Instance.GetPanels())
		{
			if (!panel.Global)
			{
				continue;
			}
			const SkillGroupData* group = SkillGroupRegistry::Find(panel.Group);
			if (!PanelOverrideActive(panel) || (group && group->HasNonGlobalMember))
			{
				continue;
			}
			for (SkillButton* button : panel.Buttons)
			{
				if (!button || !button->Button || !button->LayoutVisible)
				{
					continue;
				}
				if (point.X >= button->X && point.X < button->X + button->Width
					&& point.Y >= button->Y && point.Y < button->Y + button->Height)
				{
					button->Action(flags, nullptr, KeyModifier::None);
					return true;
				}
			}
		}
		return false;
	}

	bool HandleClick()
	{
		if (!SidebarClass::Instance || !WWMouseClass::Instance)
		{
			return false;
		}
		Point2D point{};
		if (!WWMouseClass::Instance->GetCoords(&point))
		{
			return false;
		}
		const GadgetFlag flags = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0
			? GadgetFlag::RightPress : GadgetFlag::LeftPress;
		return HandleClickAt(point, flags);
	}

	std::string ToAnsi(const wchar_t* text)
	{
		if (!text || !*text)
		{
			return {};
		}
		const int size = WideCharToMultiByte(CP_ACP, 0, text, -1, nullptr, 0, nullptr, nullptr);
		if (size <= 1)
		{
			return {};
		}
		std::string result(static_cast<size_t>(size - 1), '\0');
		WideCharToMultiByte(CP_ACP, 0, text, -1, result.data(), size, nullptr, nullptr);
		return result;
	}

	void Reset()
	{
		for (TabState& tab : Tabs)
		{
			tab = {};
		}
	}

	void Rebuild()
	{
		Reset();
		bool any = false;
		for (const SkillPanel& panel : SkillUIManager::Instance.GetPanels())
		{
			if (!panel.Global)
			{
				continue;
			}
			const SkillGroupData* group = SkillGroupRegistry::Find(panel.Group);
			if (!PanelOverrideActive(panel))
			{
				continue;
			}
			if (group && group->HasNonGlobalMember)
			{
				Debug::Log("[OriginalSidebar] group [%s] has non-global member; skipped\n",
					panel.Group.c_str());
				continue;
			}
			any = true;
			for (SkillButton* button : panel.Buttons)
			{
				if (!button || !button->Button || button->Button->Action != CommandAction::CastSkill)
				{
					continue;
				}
				const int tabIndex = ResolveTab(panel, button->Button);
				Tabs[tabIndex].Active = true;
				Tabs[tabIndex].Slots.push_back(Slot{
					button->Button->SkillId, button->Button, button, tabIndex,
					ToAnsi(button->GetTooltipText()) });
				static bool loggedSlotState = false;
				if (!loggedSlotState)
				{
					loggedSlotState = true;
					ButtonRuntime* runtime = button->Runtime();
					Debug::Log("[OriginalSidebar] state tab=%d btn=%s layout=%d disabled=%d "
						"bar=%p barDisabled=%d contrib=%zu aggVisible=%d aggCanCast=%d\n",
						tabIndex, button->Button->ID.c_str(), button->LayoutVisible,
						button->Disabled, panel.Bar,
						panel.Bar ? panel.Bar->Disabled : -1,
						runtime ? runtime->Contributions.size() : 0,
						runtime ? runtime->Aggregate.Visible : -1,
						runtime ? runtime->Aggregate.CanCast : -1);
				}
			}
		}
		if (any)
		{
			Debug::Log("[OriginalSidebar] slots t0=%zu t1=%zu t2=%zu t3=%zu\n",
				Tabs[0].Slots.size(), Tabs[1].Slots.size(),
				Tabs[2].Slots.size(), Tabs[3].Slots.size());
		}
		LayoutPanels();
	}

	const std::array<TabState, 4>& GetTabs()
	{
		return Tabs;
	}

	bool HasOverride()
	{
		for (const TabState& tab : Tabs)
		{
			if (tab.Active)
			{
				return true;
			}
		}
		return false;
	}
}

void OriginalSidebar::SyncSkillTooltip()
	{
		CCToolTip* toolTip = CCToolTip::Instance;
		if (!toolTip)
		{
			return;
		}
		static ToolTip tip{};
		SkillButton* current = SkillUIManager::Instance.GetCurrentButton();
		if (!current || !current->Button)
		{
			toolTip->CurrentToolTip = nullptr;
			return;
		}
		tip.GadgetID = 500;
		tip.Bounds = { current->X, current->Y, current->Width, current->Height };
		tip.Text = nullptr;
		tip.field_18 = false;
		toolTip->CurrentToolTip = &tip;
		toolTip->Process();
	}

DEFINE_HOOK(0x6A6E98, OriginalSidebar_DrawAfterNativeFooter, 0x5)
{
	if (!OriginalSidebar::TakeoverActive())
	{
		return 0;
	}
	static int lastActiveTab = -1;
	if (SidebarClass::Instance && SidebarClass::Instance->ActiveTabIndex != lastActiveTab)
	{
		lastActiveTab = SidebarClass::Instance->ActiveTabIndex;
		OriginalSidebar::RefreshLayout();
	}
	OriginalSidebar::SyncSkillTooltip();
	for (const SkillPanel& panel : SkillUIManager::Instance.GetPanels())
	{
		if (panel.Bar && panel.Bar->SidebarSurface)
		{
			panel.Bar->Draw(true);
		}
	}
	return 0;
}

DEFINE_HOOK(0x6AAD23, OriginalSidebar_NativeClickRelay, 0x6)
{
	if (!OriginalSidebar::TakeoverActive())
	{
		return 0;
	}
	if (WWMouseClass::Instance)
	{
		Point2D point{};
		if (WWMouseClass::Instance->GetCoords(&point))
		{
			const GadgetFlag flags = (GetAsyncKeyState(VK_RBUTTON) & 0x8000)
				? GadgetFlag::RightPress : GadgetFlag::LeftPress;
			OriginalSidebar::HandleClickAt(point, flags);
		}
	}
	return 0x6AAD14;
}

DEFINE_HOOK(0x6A9692, OriginalSidebar_SkipNativeCameoDraw, 0xE)
{
	if (!OriginalSidebar::TakeoverActive())
	{
		return 0;
	}
	return 0x6AA01C;
}

DEFINE_HOOK(0x777991, OriginalSidebar_WheelScroll, 0x7)
{
	const int wParam = R->ECX();
	const int delta = static_cast<short>(wParam >> 16);
	if (OriginalSidebar::IsCursorOverSidebar())
	{
		if (delta != 0)
		{
			OriginalSidebar::ScrollActiveTab(delta > 0 ? -1 : 1);
		}
	}
	else if (delta != 0 && WWMouseClass::Instance)
	{
		Point2D point{};
		if (WWMouseClass::Instance->GetCoords(&point))
		{
			SkillUIManager::Instance.ScrollPanelAt(point, delta > 0 ? -1 : 1);
		}
	}
	R->ECX(wParam);
	*reinterpret_cast<volatile BYTE*>(0xB73561) = 1;
	return 0;
}
