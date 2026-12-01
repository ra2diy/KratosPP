# Phobos 侧边栏实现调研

> 调研对象：Phobos `develop` 分支的 Exclusive SuperWeapon Sidebar（PR #1384 后续版本）。
> 关键源码：`src/Ext/Sidebar/SWSidebar/*`、`src/Ext/Sidebar/Hooks.cpp`、`src/Ext/Sidebar/Body.cpp`、`src/Misc/PhobosToolTip.cpp`、`src/Commands/*`。
> 目的：搞清楚“侧边栏按钮”在引擎里到底是怎么挂上去、怎么画、怎么收鼠标、怎么增删的，作为 Kratos `CommandSet`/`CommandButton` 的实现参考。

---

## 1. 结论摘要

Phobos 没有改原版 `SidebarClass` 的 cameo 布局，而是：

1. 用 `GadgetClass` 派生自定义控件：`SWColumnClass`（列/背景）、`SWButtonClass`（按钮）、`ToggleSWButtonClass`（开关）。
2. 用 `GameCreate<T>` 创建，`Zap()` 初始化，`GScreenClass::Instance.AddButton(gadget)` 挂到游戏的 gadget 列表。
3. 在 `SidebarClass::InitClear`（0x6A5082）/`InitIO`（0x6A5839）的时机建/拆。
4. 在 `DisplayClass::ProcessClickCoords` 的 0x692419 处拦截：鼠标在侧边栏上时直接返回 0x6925FC，吞掉地图点击。
5. 用 `SidebarClass::AddCameo`（0x6A6316）/`StripClass::RecheckCameo`（0x6AA790）钩子，把超武 cameo 从原版侧边栏“搬”到自绘侧边栏。
6. 列的 `Draw` 负责背景和调用 `button->Draw(true)`；按钮自己画图标、hover 框、冷却、进度。
7. 动态增删时必须清掉游戏的“当前悬停 gadget”全局指针 `0x8B3E94`，否则会留下悬垂指针。

---

## 2. 引擎侧：Gadget 列表

### 2.1 基本机制

`GadgetClass` 是游戏 UI 的基础控件。相关地址（YRpp 虚拟表顺序）：

| 方法 | 地址 | 作用 |
| --- | --- | --- |
| `GadgetClass::DrawAll(bool)` | 0x4E1570 | 遍历列表，对每个 gadget 调 `Draw(forced)` |
| `GadgetClass::Input()` | 0x4E1640 | 用鼠标坐标做 hit-test，维护 hover、`Clicked`、`Action` |
| `GadgetClass::Draw(bool)` | 0x4E1550 | 基类：`forced` 或 `NeedsRedraw` 才画 |
| `GadgetClass::Action()` | 0x4E1530 | 基类：设置 `NeedsRedraw`，调 `StickyProcess` |
| `GadgetClass::Clicked()` | 0x4E13F0 | 检查 `Disabled`、flags、矩形 |
| `GadgetClass::SetPosition()` | 0x4E1A20 | 改 X/Y |
| `GadgetClass::SetDimension()` | 0x4E1A40 | 改 W/H |

`GScreenClass::Instance.AddButton` / `RemoveButton` 负责把控件挂到/摘下屏幕的 gadget 列表。  
`GScreenClass::Instance` 同时也是 `DisplayClass`/`MouseClass` 等入口，实际列表由引擎维护。

### 2.2 绘制

- `DrawAll` 对列表里每个 gadget 调 `Draw(forced)`；GScreen 的渲染路径在战术画面之后调用它。
- `GadgetClass::Draw` 基类在 `forced=false` 且 `NeedsRedraw=false` 时直接返回 false。
- Phobos 的列重写 `Draw`，无视 `forced`，每次都画背景并调用每个按钮的 `Draw(true)`；按钮的 `Draw` 只在 `forced=true` 时画。
- 所以“按钮也在 GScreen 列表里，但真正画它的是列”这个结构是成立的：按钮自己 `Draw(false)` 返回 false，列强制画。

### 2.3 输入

- `GadgetClass::Input` 用鼠标坐标在列表里做 hit-test；`Disabled`（`+0x1e`）的 gadget 跳过。
- 命中后维护“当前悬停 gadget”全局指针 `0x8B3E94`，触发 `OnMouseEnter`/`OnMouseLeave`、`Clicked`、`Action`。
- `0x8B3E94` 是全局 `GadgetClass*`；如果删掉一个正在 hover 的 gadget 不清它，下一次输入就会访问已释放对象。

---

## 3. Phobos 的类结构

```text
SWSidebarClass（单例）
  ├─ std::vector<SWColumnClass*> Columns
  ├─ SWColumnClass* CurrentColumn
  ├─ SWButtonClass* CurrentButton
  ├─ ToggleSWButtonClass* ToggleButton
  └─ static CommandClass* Commands[10]

SWColumnClass : GadgetClass
  ├─ std::vector<SWButtonClass*> Buttons
  ├─ int MaxButtons
  └─ Draw / OnMouseEnter / OnMouseLeave / Clicked / AddButton / RemoveButton / ClearButtons / SetHeight

SWButtonClass : GadgetClass
  ├─ int SuperIndex
  ├─ int ColumnIndex
  ├─ bool IsHovering
  └─ Draw / OnMouseEnter / OnMouseLeave / Action / LaunchSuper

ToggleSWButtonClass : GadgetClass
  ├─ bool IsHovering / IsPressed
  └─ Draw / OnMouseEnter / OnMouseLeave / Action / UpdatePosition / SwitchSidebar
```

注意：当前 `develop` 版本里三者都直接继承 `GadgetClass`，不是 `ControlClass`。  
`SWButtonClass::Action` 末尾调用的是 `GadgetClass::Action`，没有 `ControlClass` 的 peer/ID 逻辑。  
这比 `ControlClass` 更轻，适合自绘按钮；`ControlClass` 只在需要 peer、ID、焦点等原版控件行为时才需要。

---

## 4. 生命周期

### 4.1 初始化/清理挂点

```cpp
DEFINE_HOOK(0x6A5082, SidebarClass_InitClear_InitializeNewButtons, 0x5)
{
    SWSidebarClass::Instance.InitClear();
    MessageColumnClass::Instance.InitClear();
    return 0;
}

DEFINE_HOOK(0x6A5839, SidebarClass_InitIO_InitializeNewButtons, 0x5)
{
    SWSidebarClass::Instance.InitIO();
    MessageColumnClass::Instance.InitIO();
    return 0;
}
```

- `0x6A5082` 在 `SidebarClass::Init_Clear` 的尾部；场景清理/重开时调用。
- `0x6A5839` 在 `SidebarClass::Init_IO` 的尾部；场景 IO 初始化时调用。
- 这两个地址是原版侧边栏生命周期里最稳定的“建/拆自定义控件”时机。

### 4.2 InitClear

```cpp
void SWSidebarClass::InitClear()
{
    CurrentColumn = nullptr;
    CurrentButton = nullptr;

    if (ToggleButton) {
        ToggleButton = nullptr;
        GScreenClass::Instance.RemoveButton(ToggleButton);
        GameDelete(ToggleButton);
    }

    for (auto column : Columns) {
        column->ClearButtons();          // RemoveButton + GameDelete
        GScreenClass::Instance.RemoveButton(column);
        GameDelete(column);
    }
    Columns.clear();
}
```

- 先解绑当前指针，再 `RemoveButton`，再 `GameDelete`。
- `SWColumnClass::ClearButtons` 对每个按钮 `RemoveButton` + `GameDelete`。
- 析构时还有 `0x8B3E94` 的清理（见 §9）。

### 4.3 InitIO

```cpp
void SWSidebarClass::InitIO()
{
    if (!Phobos::UI::SuperWeaponSidebar || Unsorted::ArmageddonMode)
        return;

    // 用 SideExt 的 On/Off PCX 尺寸创建 ToggleButton
    // GameCreate<ToggleSWButtonClass>(0,0,width,height)
    // Zap(); GScreenClass::Instance.AddButton(toggleButton);

    for (auto superIdx : ScenarioExt::Global()->SWSidebar_Indices)
        AddButton(superIdx);
}
```

- 开关按钮需要 `SuperWeaponSidebar_OnPCX` / `OffPCX` 至少一个存在；尺寸取两者最大值。
- 按钮从 `ScenarioExt::Global()->SWSidebar_Indices` 恢复；这是存档/读档后重建的关键。

---

## 5. 按钮如何进入侧边栏

### 5.1 AddButton

```cpp
bool SWSidebarClass::AddButton(int superIdx)
{
    if (!Phobos::UI::SuperWeaponSidebar || DisableEntry) return false;

    auto pSWType = SuperWeaponTypeClass::Array.GetItemOrDefault(superIdx);
    if (!pSWType) return false;

    auto pSWExt = SWTypeExt::Fetch(pSWType);
    if (!pSWExt->SW_ShowCameo) return false;
    if (!pSWExt->SuperWeaponSidebar_Allow.Get(RulesExt::Global()->SuperWeaponSidebar_AllowByDefault))
        return false;

    unsigned ownerBits = 1u << HouseClass::CurrentPlayer->Type->ArrayIndex;
    if ((pSWExt->SuperWeaponSidebar_RequiredHouses & ownerBits) == 0) return false;
    if (pSWExt->SuperWeaponSidebar_Significance < Phobos::Config::SuperWeaponSidebar_RequiredSignificance)
        return false;

    if (Columns.empty() && !AddColumn()) return false;
    if (already exists) return true;
    return Columns.back()->AddButton(superIdx);
}
```

- `DisableEntry` 用于 `SWColumnClass::AddButton` 把挤出的按钮塞回原版侧边栏时避免递归。
- 去重：遍历所有列的按钮，已有同 `SuperIndex` 就直接返回 true。
- 先按配置/阵营/意义过滤，再决定是否创建。
- 新按钮总是先加到最后一列。
- 注意构造函数的副作用：`SWColumnClass` 构造时把自己 push 到 `SWSidebarClass::Columns`；`SWButtonClass` 构造时把自己 push 到 `Columns.back()->Buttons`。所以 `AddColumn` 只负责 `GameCreate/Zap/AddButton`，`SWColumnClass::AddButton` 只负责创建按钮、挂载、排序。

### 5.2 列满时的处理

```cpp
bool SWColumnClass::AddButton(int superIdx)
{
    if (buttonCount >= MaxButtons && !SWSidebarClass::Instance.AddColumn())
    {
        // 比较新按钮和当前列最后一个按钮的优先级/排序
        // 如果要插到最后一个之前，则：
        //   RemoveButton(backIdx);
        //   sidebar.DisableEntry = true;
        //   SidebarClass::Instance.AddCameo(Special, backIdx);  // 塞回原版侧边栏
        //   sidebar.DisableEntry = false;
    }

    auto button = GameCreate<SWButtonClass>(superIdx, 0, 0, 60, 48);
    button->Zap();
    GScreenClass::Instance.AddButton(button);
    SWSidebarClass::Instance.SortButtons();
    toggleButton->UpdatePosition();
}
```

- `MaxButtons` 由 `AddColumn` 按“金字塔”配置算出。
- 列满且不能再开列时，选择把排序靠后的旧按钮挤回原版侧边栏；这是超武侧边栏特有的“容量/优先级”逻辑。
- 对 Kratos 的静态预置按钮，通常不需要这套挤占逻辑；如果做动态技能/条件显示，可以简化为“隐藏/移除”。

### 5.3 从原版侧边栏搬走

```cpp
DEFINE_HOOK(0x6A6316, SidebarClass_AddCameo_SuperWeapon_SWSidebar, 0x6)
{
    enum { ReturnFalse = 0x6A65FF };
    // 读 stack 参数 whatAmI / index
    if (whatAmI 不是 Special/SuperWeaponType/Super) return 0;
    if (SWSidebarClass::Instance.AddButton(index)) {
        ScenarioExt::Global()->SWSidebar_Indices.emplace_back(index);
        return ReturnFalse;   // 跳过原版 AddCameo
    }
    return 0;
}
```

```cpp
DEFINE_HOOK(0x6AA790, StripClass_RecheckCameo_RemoveCameo, 0x6)
{
    enum { ShouldRemove = 0x6AA7B6, ShouldNotRemove = 0x6AAA68 };
    // 如果该 super 仍 present，且 AddButton 成功：
    //    记录 index，return ShouldRemove;  // 从原版 strip 移除
    // 否则 return ShouldNotRemove;
}
```

- `0x6A6316`：原版 `SidebarClass::AddCameo` 内，超武 cameo 添加时尝试转交给 SW 侧边栏；成功则跳过原版添加。
- `0x6AA790`：原版 `StripClass::RecheckCameo` 内，超武仍存在时尝试转交；成功则从原版 strip 移除。
- `SidebarExt::AresTabCameo_RemoveCameo` 里也加了同样的逻辑，用于 Ares 的 cameo 移除路径。

### 5.4 科技树更新时重算

```cpp
DEFINE_HOOK(0x4F92FB, HouseClass_UpdateTechTree_SWSidebar, 0x7)
{
    enum { SkipGameCode = 0x4F9302 };
    GET(HouseClass*, pHouse, ESI);
    pHouse->AISupers();
    if (pHouse->IsCurrentPlayer())
        SWSidebarClass::RecheckCameo();
    return SkipGameCode;
}
```

- 原版科技树更新时，超武可用性会变；这里重算按钮集合。
- `RecheckCameo` 移除不再 present 的超武、重新排序、删空列、更新开关位置。

---

## 6. 布局

配置读取挂在 `0x5FACDF OptionsClass_LoadSettings`。配置项（`uimd.ini [Sidebar]` + `[Phobos]`）：

- `SuperWeaponSidebar`：总开关。
- `Interval`：列间距（也是背景宽度的一部分）。
- `LeftOffset`：cameo 左边到列左边的距离。
- `CameoHeight`：上下两个 cameo 顶部的间距（>= 48）。
- `Max`：第一列最大 cameo 数，同时受屏幕高度限制。
- `MaxColumns`：最大列数。
- `Pyramid`：是否金字塔式递减列容量。

`AddColumn`：

```cpp
maxButtons = Pyramid ? (Max - columns.size()) : Max;
width  = 60 + Interval;
height = CameoHeight;
```

`SortButtons`（核心布局）：

```cpp
// 1. 收集所有按钮，清空列
// 2. stable_sort：PriorityHouses 命中当前玩家的优先；其余按 BuildType::SortsBefore
// 3. 垂直居中：
location_Y = (ViewBounds.Height - min(buttonCount, Max) * CameoHeight) / 2;
location   = { LeftOffset, location_Y + (CameoHeight - 48) / 2 };

for (button : sorted) {
    column = columns[columnIdx];
    if (rowIdx == 0)
        column->SetPosition(location.X - LeftOffset,
                            location_Y - topPCXHeight);
    column->Buttons.push_back(button);
    button->SetColumn(columnIdx);
    button->SetPosition(location.X, location.Y);

    rowIdx++;
    capacity = Pyramid ? (Max - columnIdx) : Max;
    if (rowIdx >= capacity) {
        rowIdx = 0;
        columnIdx++;
        if (Pyramid) location_Y += CameoHeight / 2;
        location.X += 60 + Interval;
        location.Y = location_Y + (CameoHeight - 48) / 2;
    } else {
        location.Y += CameoHeight;
    }
}

for (column : columns)
    column->SetHeight(column->Buttons.size() * CameoHeight);
```

- 第一列最多 `Max` 个；金字塔模式下后续列依次少一个，列整体向下偏移半格，形成斜边。
- 列高度只算按钮部分，`SetHeight` 再加 top/bottom PCX 高度。
- 开关位置：有列时贴最后一列右侧；无列时贴屏幕左缘、垂直居中。

---

## 7. 绘制

### 7.1 列

```cpp
bool SWColumnClass::Draw(bool forced)
{
    if (!SWSidebarClass::IsEnabled()) return false;

    cameoWidth = 60, cameoHeight = 48;
    backgroundWidth = Interval + cameoWidth;

    // CenterPCX：每个按钮位置上画一块背景
    for (button : Buttons)
        BlitToSurface({ X, button->Y - halfInterval, backgroundWidth, CameoHeight }, Composite, CenterPCX);

    // TopPCX：列顶
    BlitToSurface({ X, Y, backgroundWidth, topHeight }, Composite, TopPCX);

    // BottomPCX：列底
    BlitToSurface({ X, Y + Height - bottomHeight, backgroundWidth, bottomHeight }, Composite, BottomPCX);

    for (button : Buttons)
        button->Draw(true);

    return true;
}
```

- 列 `Draw` 不看 `forced`，每次都画；这是为了绕开 `NeedsRedraw` 的时机问题。
- 按钮由列强制画，避免按钮自己的 `Draw(false)` 返回 false。
- 所有绘制目标都是 `DSurface::Composite`。

### 7.2 按钮

`SWButtonClass::Draw(true)`：

1. `if (!forced) return false;`
2. 取 `HouseClass::CurrentPlayer->Supers[SuperIndex]`、`SWTypeExt`。
3. 画 cameo：
   - 优先 `SWTypeExt::SidebarPCX`（PCX）；
   - 否则 `Type->SidebarImage`（SHP），用 `SidebarPal`/`CAMEO_PAL`；
   - `XXICON.SHP` + 缺失 cameo 的 PCX 兼容逻辑。
4. hover 时画 `Drawing::TooltipColor` 边框。
5. 不能付钱 / Ares 目标约束不满足时画 `DARKEN.SHP` 暗化。
6. 就绪时画快捷键（第一列前 10 个）或 `NameReadiness()` 文本。
7. `ShouldDrawProgress()` 时画 `GCLOCK2.SHP` 的充能/进度帧。
8. 返回 true。

- `DrawSHP` 用 `BlitterFlags::bf_400`、`ZGradient::Ground`、`Brightness=1000`；暗化用 `bf_400 | Darken`。
- 文本用 `TextPrintType::FullShadow | Point8 | Background | Center`。
- 图标/文字位置以按钮左上角 `X/Y` 为基准。

### 7.3 开关

`ToggleSWButtonClass::Draw`：

- 有列才画；取 `SideExt` 的 On/Off PCX（按 `IsEnabled` 选）。
- 画 PCX；hover 时画边框。
- 不画时返回 false。

---

## 8. 输入

### 8.1 hover 与点击

- `SWColumnClass::OnMouseEnter`：设置 `CurrentColumn = this`，`MouseClass::UpdateCursor(Default,false)`。
- `SWColumnClass::OnMouseLeave`：清 `CurrentColumn`，恢复光标。
- `SWButtonClass::OnMouseEnter`：
  - `IsHovering = true`；
  - `CurrentButton = this`；
  - 调所属列的 `OnMouseEnter()`（所以 `CurrentColumn` 也会被设置）；
  - 存/改 `CCToolTip` 延迟。
- `SWButtonClass::OnMouseLeave`：反向清理。
- `SWColumnClass::Clicked` 恒返回 false；列只负责 hover/背景/子按钮绘制，不消费点击。
- `SWButtonClass::Action`：
  - 右键：`DisplayClass::Instance.CurrentSWTypeIndex = -1`（取消当前超武瞄准）。
  - 左键：恢复光标、播 `GUIBuildSound`、`LaunchSuper()`。
  - 末尾调 `GadgetClass::Action(...)`。
- `ToggleSWButtonClass::Action`：
  - 左键按下记 `IsPressed`。
  - 左键释放且 `IsPressed`：`SwitchSidebar()`。
  - 末尾调 `GadgetClass::Action(...)`。

### 8.2 吞掉地图点击

```cpp
DEFINE_HOOK(0x692419, DisplayClass_ProcessClickCoords_SkipOnNewButtons, 0x7)
{
    enum { DoNothing = 0x6925FC };
    return (SWSidebarClass::IsEnabled() && SWSidebarClass::Instance.CurrentColumn
        || SWSidebarClass::Instance.ToggleButton && SWSidebarClass::Instance.ToggleButton->IsHovering
        || MessageColumnClass::Instance.IsBlocked())
        ? DoNothing : 0;
}
```

- `0x692419` 在 `DisplayClass::ProcessClickCoords` 内，已经完成坐标/格子换算、准备处理点击。
- `0x6925FC` 是函数尾部的一套返回 false 的 epilogue（`pop edi/esi/ebp; xor al,al; pop ebx; add esp,0x18; ret 0x18`）。
- 条件：SW 侧边栏启用且鼠标在任意列上（`CurrentColumn` 非空），或开关按钮 hover，或消息列占用；直接吞掉这次地图点击。
- 这是**必须**的：没有它，点侧边栏按钮会同时给地图下移动/攻击命令。

### 8.3 光标

- 进入/离开列、按钮时 `MouseClass::Instance.UpdateCursor(MouseCursorType::Default, false)`，避免游戏把光标改成攻击/移动光标。

---

## 9. 动态增删的悬停指针坑

引擎用全局 `0x8B3E94` 记录“当前鼠标悬停的 gadget”。  
如果动态删除一个 gadget 而不清这个指针，下一次 `GadgetClass::Input` 会访问已释放对象。

Phobos 的处理：

```cpp
DEFINE_HOOK_AGAIN(0x4E13B2, GadgetClass_DTOR_ClearCurrentOverGadget, 0x6)
DEFINE_HOOK(0x4E1A84, GadgetClass_DTOR_ClearCurrentOverGadget, 0x6)
{
    GadgetClass* const pThis = (R->Origin() == 0x4E1A84)
        ? R->ESI<GadgetClass*>()
        : R->ECX<GadgetClass*>();
    AnnounceInvalidPointer(Make_Global<GadgetClass*>(0x8B3E94), pThis);
    return 0;
}
```

- `0x4E13B2` / `0x4E1A84` 是 `GadgetClass` 析构的两条路径；钩子在析构时把 `0x8B3E94` 清掉。
- `SWButtonClass` / `SWColumnClass` 的析构函数还额外判断 `this == 0x8B3E94` 时调 `OnMouseLeave()`，作为保险。
- Kratos 如果做“前置条件隐藏/子 UI 切换/按钮重建”，一定会动态删 gadget，这个钩子必须照搬；否则随机崩溃。

其他清理：

- `SWSidebarClass::RemoveColumn`、`RemoveButton` 调 `AnnounceInvalidPointer(CurrentColumn/CurrentButton, ...)`。
- `GameCreate` 创建的 gadget 必须 `GameDelete`，不能直接 `delete`。
- `RemoveButton` 先摘列表，再 `GameDelete`。

---

## 10. Tooltip

> 下面这段的地址按 PR #1384 的版本；`develop` 当前实现思路相同，具体行号可能变。

Phobos 在 `DisplayClass::GetToolTip` 和 `CCToolTip::Draw2` 上做了 SW 侧边栏的专门处理：

- `0x4AE51E DisplayClass_GetToolTip_HelpText`（6 字节，`ApplyToolTip=0x4AE69D`）：
  - 如果 SW 侧边栏启用且 `CurrentButton`：
    - 标记 `PhobosToolTip::Instance.IsCameo = true`；
    - 有富文本 tooltip 就 `HelpText_Super(button->SuperIndex)`，否则返回 `pSuper->Type->UIName`；
    - 返回 `ApplyToolTip`。
  - 如果 `CurrentColumn` 或开关 hover：`R->EAX(0)`，返回 `ApplyToolTip`（不显示 tooltip）。
- `CCToolTip::Draw2` 相关钩子（0x478EE1 / 0x478EF8 / 0x478FDC）：
  - 有 `CurrentButton` 时，tooltip 锚到 `pColumn->X + pColumn->Width + 2`、`pButton->Y + 3`；
  - 否则用原版侧边栏的锚点（`SidebarBounds.X - width - 2`，`Y -= 40`）；
  - 调整文字矩形，保证 tooltip 不压住按钮。

对 Kratos v1 可以先不做富文本 tooltip；但“鼠标在按钮上时不要让游戏弹原版 tooltip”这个判断要留。

---

## 11. 超武发射与热键

### 11.1 LaunchSuper

`SWButtonClass::LaunchSuper` 基本复刻原版超武发射：

1. 取 `CurrentPlayer->Supers[SuperIndex]`、`SWTypeExt`。
2. `manual = !SW_ManualFire`，`unstoppable = UseChargeDrain && Draining && SW_Unstoppable`。
3. `CanFire()` 检查；不满足播 `EVA_Impatient`。
4. 钱不够播 `EVA_InsufficientFunds` + 消息。
5. Ares 目标约束检查。
6. 不需要手动选目标 / AI 目标：
   - `EventClass::OutList.Add(EventClass(HouseIndex, EventType::SpecialPlace, swIndex, CellStruct::Empty))`
7. 需要手动选目标：
   - 清 `CurrentBuilding/CurrentBuildingType/...`；
   - 关修复/出售/电力/规划/信标模式；
   - `DisplayClass::Instance.CurrentSWTypeIndex = swIndex`；
   - `MapClass::Instance.UnselectAll()`；
   - 播 `EVA_SelectTarget`。
8. 返回是否成功。

对 Kratos 的 `CommandButton.Action=CastSkill`，区别是：
- 不走超武系统，走 `SkillCast`；
- 目标选择用 Kratos 自己的瞄准状态；
- 不碰 `CurrentSWTypeIndex`（除非以后要复用超武光标）。

### 11.2 热键

- `FireTacticalSWCommandClass<0..9>`：取第一列前 10 个按钮，`LaunchSuper()`。
- `ToggleSWSidebar`：`ToggleSWButtonClass::SwitchSidebar()`。
- 在 `0x533066 CommandClassCallback_Register` 里 `MakeCommand<...>()`。
- 热键标签用 `CommandClass::Hotkeys` 查表画在按钮上。

---

## 12. 存档

- `ScenarioExt::ExtData`：
  - `bool SWSidebar_Enable`（默认 true）；
  - `std::vector<int> SWSidebar_Indices`。
- 两者进 `ScenarioExt` 的 `Serialize`；读档后 `InitIO` 用 `SWSidebar_Indices` 重建按钮。
- 开关状态也保存；读档后侧边栏保持开/关。
- `SidebarExt` 自己的 `Serialize` 是空的；不要往 `SidebarExt` 塞 SW 状态。

---

## 13. 对 Kratos `CommandSet` 的映射

| Phobos | Kratos |
| --- | --- |
| `SWSidebarClass` | `CommandSetManager`（按 Scope/优先级选获胜 Set） |
| `SWColumnClass` | `CommandSet` 面板（背景、布局、按钮列表） |
| `SWButtonClass` | `CommandButton` 控件（图标、进度、hover、点击） |
| `ToggleSWButtonClass` | 显隐/开关按钮（可选） |
| `AddCameo` / `RecheckCameo` | 不需要；Kratos 按钮是预制/由 Set 决定，不是原版 cameo |
| 超武 `LaunchSuper` | `CommandButton.Action=CastSkill` → `SkillCast` |
| SW 充能/进度 | `SkillRuntime` / `BackgroundChannel` 的进度 |

实现建议：

1. **控件基类用 `GadgetClass`**，不要默认 `ControlClass`；只有需要 peer/ID/焦点时才用 `ControlClass`。
2. **生命周期**：在 `0x6A5082` / `0x6A5839` 建/拆 `CommandSetManager` 的 gadget。
3. **点击拦截**：在 `0x692419` 检查 Kratos 自己的 `CurrentUI`/`CurrentColumn`/sub-UI；返回 `0x6925FC`。不能只判断“鼠标在某个矩形”，还要判断当前是否有 UI 在前台（子 UI 优先）。
4. **悬停指针**：动态删 `CommandButton`/`CommandSet` 前，必须清 `0x8B3E94`；照搬 `0x4E13B2`/`0x4E1A84` 钩子，或在删除前调用 `OnMouseLeave`。
5. **绘制**：面板 `Draw` 画背景 + 子按钮 `Draw(true)`；按钮 `Draw(true)` 画图标/进度/边框；目标 `DSurface::Composite`。
6. **布局**：先做单列/固定屏幕，复用 Phobos 的 `Max`/`Interval`/`CameoHeight` 思路；`Anchor=Unit` 时每帧更新面板/按钮的 `SetPosition`。
7. **Global UI 聚合**：Phobos 没有多 caster 概念；Kratos 的 `CommandSetManager` 负责按 `present/eligible/ready` 聚合，按钮 `Draw` 只读结果。不要把这套塞进按钮。
8. **子 UI**：Phobos 没有；Kratos 可以在打开子 Set 时重建按钮列表（RemoveButton + GameDelete + 新按钮）或只改绘制内容/位置。重建时注意悬停指针和输入顺序。
9. **进度**：生产/引导进度直接在按钮 `Draw` 里画（矩形/进度条/`GCLOCK2` 均可），数据来自 `SkillRuntime`，不要用 AE 当账本。
10. **Tooltip**：v1 可先不做富文本；至少要避免原版 tooltip 在自绘按钮上乱弹。后续再照 `0x4AE51E` + `CCToolTip` 钩子做锚定。

---

## 14. 风险与注意点

1. **`0x8B3E94` 悬垂指针**：动态 UI 的头号崩溃源；删 gadget 必须清。
2. **地图点击穿透**：不拦 `0x692419`，点按钮会同时给地图下命令。
3. **绘制顺序**：列和按钮都在 GScreen 列表；列 `Draw` 强制画按钮，按钮自己 `Draw(false)` 返回 false；不要两边都画导致双绘。
4. **`Disabled` 只管输入**：禁用的按钮仍可能被列画出来；视觉禁用状态要在 `Draw` 里自己处理。
5. **`GameCreate`/`GameDelete`**：不能用 `new/delete` 混用。
6. **分辨率/锚点**：`DSurface::ViewBounds`、`GameOptionsClass::ScreenHeight`；重设分辨率要重算位置。
7. **存档/读档**：`ScenarioExt` 的按钮索引/开关状态要保存；读档后重建顺序不能乱。
8. **Ares 兼容**：超武 cameo 的搬移要同时改 `AddCameo`、`RecheckCameo`、Ares 的 `AresTabCameo_RemoveCameo`；Kratos 技能不是 cameo，通常不需要这套，但如果以后把技能做成原版 cameo，要一并处理。
9. **输入顺序/焦点**：子 UI/弹窗要优先于主面板；`CurrentColumn` 只能有一个，嵌套时要维护栈或“当前最上层 UI”。
10. **性能**：`Draw` 每帧画 PCX/SHP 没问题；不要每帧重建按钮；只在 Set 切换/条件变化时重建。

---

## 15. 证据清单

Phobos（`develop`）：

- `src/Ext/Sidebar/SWSidebar/SWSidebarClass.cpp/.h`
- `src/Ext/Sidebar/SWSidebar/SWColumnClass.cpp/.h`
- `src/Ext/Sidebar/SWSidebar/SWButtonClass.cpp/.h`
- `src/Ext/Sidebar/SWSidebar/ToggleSWButtonClass.cpp/.h`
- `src/Ext/Sidebar/Hooks.cpp`（InitClear/InitIO/ProcessClickCoords/Gadget DTOR）
- `src/Ext/Sidebar/Body.cpp`（Ares cameo 搬移）
- `src/Ext/Side/Body.h`（On/Off/Top/Center/Bottom PCX）
- `src/Ext/Scenario/Body.h`（SWSidebar_Enable / SWSidebar_Indices）
- `src/Ext/SWType/Body.h`（Allow/Priority/RequiredHouses/Significance/SidebarPCX）
- `src/Misc/PhobosToolTip.cpp`（GetToolTip / CCToolTip 锚定）
- `src/Commands/FireTacticalSW.h`、`ToggleSWSidebar.cpp`
- `docs/User-Interface.md`（Exclusive SuperWeapon Sidebar 配置）

引擎地址（YRpp / 反汇编）：

- `0x6A5082` `SidebarClass::Init_Clear` 尾部
- `0x6A5839` `SidebarClass::Init_IO` 尾部
- `0x692419` `DisplayClass::ProcessClickCoords` 内
- `0x6925FC` 返回 false 的 epilogue
- `0x6A6316` `SidebarClass::AddCameo` 内
- `0x6AA790` `StripClass::RecheckCameo` 内
- `0x4F92FB` `HouseClass::UpdateTechTree` 内
- `0x4E13B2` / `0x4E1A84` `GadgetClass` 析构
- `0x8B3E94` 当前悬停 gadget 全局指针
- `0x4E1570` `GadgetClass::DrawAll`
- `0x4E1640` `GadgetClass::Input`
- `0x4E1550` `GadgetClass::Draw`
- `0x4E1530` `GadgetClass::Action`
- `0x4E13F0` `GadgetClass::Clicked`
- `0x4AE51E` `DisplayClass::GetToolTip`
- `0x533066` `CommandClassCallback::Register`
- `0x5FACDF` `OptionsClass::LoadSettings`（读取 SW 侧边栏配置）
