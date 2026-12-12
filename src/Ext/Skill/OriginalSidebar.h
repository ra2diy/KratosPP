#pragma once

#include <array>
#include <windows.h>
#include <windowsx.h>
#include <GadgetClass.h>
#include <cstdint>
#include <string>
#include <vector>

struct CommandButtonData;
class SkillButton;

namespace OriginalSidebar
{
	struct Slot
	{
		uint64_t SkillId = 0;
		CommandButtonData* Data = nullptr;
		SkillButton* Button = nullptr;
		int TabIndex = 0;
		std::string TooltipAnsi{};
	};

	struct TabState
	{
		bool Active = false;
		RectangleStruct Rect{};
		int TopRow = 0;
		std::vector<Slot> Slots{};
	};

	void Reset();
	void Rebuild();
	const std::array<TabState, 4>& GetTabs();
	bool HasOverride();
	bool TakeoverActive();
	bool HandleClick();
	bool HandleClickAt(const Point2D& point, GadgetFlag flags);
	bool UpdateHover();
	void RefreshLayout();
	bool HitTest(const Point2D& point);
	bool IsCursorOverSidebar();
	void ScrollActiveTab(int delta);
	void SyncSkillTooltip();
	void QueueClick(const Point2D& point, GadgetFlag flags);
	void ProcessPendingClick();
	void LayoutPanels();
	Slot* SlotAt(int tabIndex, int visibleSlot);
}
