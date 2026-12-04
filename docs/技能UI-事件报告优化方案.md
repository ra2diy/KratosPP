# 技能 UI 事件报告优化方案

## 1. 目标

把技能 UI 的可用性刷新，从“每帧轮询所有单位 × 所有按钮”改为“状态变化时报告 + 按 Panel 合并 dirty”。

保留：

- `SkillStatus::OnUpdate` 每帧推进冷却、充能、生产进度
- 选中单位、类型、CommandSet 的现有交互

改变：

- UI 不再每帧重新计算所有按钮的 `AnyUnitCanCast`
- 只有状态跨过边界或面板输入变化时，才重建对应 Panel

## 2. 当前轮询点

### 2.1 `UpdateGlobalPanel`

`SkillUI.cpp` 中，即使 `GlobalDirty == false`，仍然每帧遍历所有全局 Panel 的按钮：

```cpp
if (!this->GlobalDirty)
{
    for (SkillPanel& panel : this->GlobalPanels)
    {
        for (SkillButton* button : panel.Buttons)
        {
            const bool anyCanCast = ... AnyUnitCanCast(...);
            button->CastDisabled = ...;
        }
    }
    return;
}
```

这是当前最明显的固定开销。

### 2.2 `AnyUnitCanCast`

```cpp
for (TechnoClass* unit : units)
{
    ...
    if (status
        && status->HasSkill(skillId)
        && status->CheckRequirements(...)
        && status->CanCast(skillId))
    {
        return true;
    }
}
```

没有技能的单位会在 `HasSkill` 短路，这是正确的；  
但按钮循环在外层时，复杂度仍然是：

```text
单位数 × 按钮数
```

### 2.3 生产技能点击

`OnButtonClick` 中，非 `Nearest` 分支会对所有 caster 执行：

```cpp
for (SkillStatus* status : statuses)
{
    status->AddProductionOrder(...);
}
```

对于“生产技能只是 gateway”的语义，这通常不是期望行为。  
100 个 E2 选中时一次点击可能产生 100 个订单。

## 3. 目标结构

```text
GlobalPanel       1 个
UnitPanel         1 个
ExtraPanels       N 个，按 AE 授予签名分组
```

面板数量不随单位数量增长。

### 3.1 主面板

```cpp
SkillPanel UnitPanel;
```

只有当前 `ActiveGroupType` 的 `ActiveUnits` 参与。

`~` 切换类型时：

```text
ActiveGroupType 变化
-> ActiveUnits 变化
-> 只重建 UnitPanel
-> 未切换的类型不建面板、不算槽位
```

### 3.2 全局面板

```cpp
SkillPanel GlobalPanel;
```

不再使用多个全局 Panel 纵向排列。  
多个全局 CommandSet 通过优先级、SetStack 或统一槽位合并处理。

### 3.3 AE 额外面板

```cpp
std::vector<SkillPanel> ExtraPanels;
```

分组 key：

```text
TechnoTypeClass*
+ Base CommandSet
+ GrantedCommandSets 集合
+ 必要的 AE 条件签名
```

同一签名的 1000 个单位只产生 1 个 ExtraPanel。

## 4. 报告机制

### 4.1 Revision

每个 `SkillStatus` 增加一个 UI 版本号：

```cpp
uint64_t UIVersion = 0;
```

任何影响按钮可用性的状态变化：

```cpp
++UIVersion;
SkillUIManager::MarkStatusDirty(this, skillId);
```

### 4.2 Dirty 范围

```cpp
bool UnitPanelDirty;
bool GlobalDirty;
bool ExtraDirty;
```

按影响范围标记，不要所有变化都重建全部 Panel。

### 4.3 合并

`OnUpdate` 中不直接重建 UI，只报告：

```text
本帧所有报告
-> 合并成 dirty 集合
-> 下一帧 UI Update 统一处理
-> 每个 Panel 最多重建一次
```

避免 100 个 E2 同时装填完成时连续重建 100 次。

## 5. 需要报告的事件

### 5.1 冷却 / 充能

只在跨边界时报告：

```text
Cooldown > 0 -> Cooldown == 0
ChargeCount 增加
ChargeCount 减少
RechargeTimer 完成一次充能
```

不要每帧报告。

### 5.2 施法状态

```text
PendingCast 开始
PendingCast 结束
Channel 开始/结束
AutoCast 开关变化
```

### 5.3 生产状态

```text
StartProduction
Suspend / Resume
Ready
队列增加 / 删除
订单取消
生产完成
```

### 5.4 AE / CommandSet

```text
AttachEffect 授予 CommandSet
AttachEffect 移除 CommandSet
GrantCommandSet / RevokeCommandSet
RequireAE / RequireMark 结果变化
```

报告 `ExtraDirty`。

### 5.5 选择与面板输入

```text
ObjectClass::CurrentObjects 变化
ActiveGroupType 变化
CurrentSet / SetStack 变化
```

报告 `UnitPanelDirty`。

### 5.6 单位生命周期

```text
单位创建
单位死亡
单位进入/离开 Limbo
单位换 Owner
```

报告 `GlobalDirty` 或对应 Panel。

## 6. 可用性与执行分离

### 6.1 可用性

```text
Panel 组内任意一个单位 CanCast
-> 按钮可用
```

### 6.2 执行

```text
只选择一个可用 caster
```

推荐：

```ini
Skill.SelectCaster=Nearest
```

或新增 `One` 语义。

生产 gateway 不应默认对所有 caster 下单。

## 7. Panel 级缓存

每个 Panel 刷新时扫描一次组内单位：

```cpp
struct PanelCastCache
{
    std::unordered_map<uint64_t, TechnoClass*> FirstCaster;
};
```

伪流程：

```text
for unit in panel.Units:
    if !unit.HasSkill: continue
    for skill in panel buttons:
        if cache has skill: continue
        if unit.CanCast(skill):
            cache[skill] = unit
```

按钮绘制：

```text
cache.contains(skillId)
```

下指令：

```text
cache[skillId]
```

复杂度从：

```text
单位数 × 按钮数
```

降到：

```text
单位数 × 单位自身技能数 + 按钮数
```

## 8. 低频兜底

纯事件机制可能漏掉外部变化：

- 金钱变化导致 `CanPay`
- 单位被捕获或换 Owner
- 超时空 / Limbo
- 外部脚本直接改 AE
- 外部取消生产

建议保留：

```text
每 30～60 帧一次 Reconcile
```

只做轻量检查：

```text
当前 Panel 的聚合可用性是否与缓存一致
```

不是全场逐帧轮询。

## 9. 性能预期

以：

```text
1000 个 HTNK
10 个按钮
```

为例：

### 当前

```text
最坏 1000 × 10 = 10000 次 CanCast / 帧
```

### 报告后

大多数帧：

```text
0 次 CanCast
```

只有：

```text
装填完成
生产完成
切换选择/类型
AE 变化
```

才重建对应 Panel。

## 10. 实施顺序

1. 保留现有每帧计时器，不改技能状态机
2. 增加 `SkillStatus::UIVersion` 和 `SkillUIManager::Mark...Dirty`
3. 在冷却、充能、生产、AE、选择变化处报告
4. `UpdateGlobalPanel` 去掉 `!GlobalDirty` 下的每帧 `AnyUnitCanCast`
5. 将 GlobalPanels 收敛为单个 GlobalPanel
6. 将 ExtraPanel 改为按 AE 签名分组的 ExtraPanels
7. 增加 PanelCastCache，按钮只查缓存
8. 生产 gateway 执行改为选择一个 caster
9. 增加 30～60 帧 Reconcile 兜底
10. 压测 1000 单位 + 多按钮场景

## 11. 不变量

- `HasSkill` 仍然先于 `CanCast`
- 无技能单位不进入 `EvaluateAvailability`
- Panel 数量不随单位数量增长
- 绘制按钮数量 = Panel 槽位数
- 未切换的类型不计算槽位
- 同一帧同一 Panel 最多重建一次

## 12. Panel 类别抽象

不要固定成：

```text
UnitPanel
GlobalPanel
ExtraPanel
```

而是：

```text
PanelKey + PanelPolicy + PanelInstance
```

### 12.1 PanelKey

```cpp
struct PanelKey
{
    CommandScope Scope;
    CommandAnchor Anchor;
    std::string ScreenAnchor;
    TechnoClass* Subject;
    uint64_t Signature;
};
```

`Signature` 包含：

```text
Base CommandSet
GrantedCommandSets
必要的 AE 条件
```

同一个 key 只对应一个 `SkillPanel`。

### 12.2 PanelPolicy

```cpp
enum class PanelPolicy
{
    SingletonPerAnchor, // 屏幕四角/边缘，每个 anchor 一个
    PerSubject,         // 跟随 unit / parent，每个 subject 一个
    PerSignature        // AE 授予签名，每个签名一个
};
```

映射：

```text
固定右下        SingletonPerAnchor(Screen + BottomRight)
固定顶端        SingletonPerAnchor(Screen + Top)
跟随单位        PerSubject(Unit)
AE 额外面板     PerSignature(Unit + BaseSet + GrantedSets)
```

以后新增：

```text
hover 面板
多选组面板
小地图旁面板
Parent Set 面板
```

只增加新的 key 维度或 policy，不需要改主循环。

### 12.3 管理器

```cpp
std::vector<PanelInstance> Panels;
std::unordered_map<PanelKey, size_t, PanelKeyHash> Index;
```

流程：

```text
CollectKeys(selection, sets)
-> 保留仍存在的 key
-> 删除过期 key
-> 新建缺失 key
-> 只重建 Dirty 的 instance
```

`SkillStatus` 的报告只标记相关 key：

```text
SingletonPerAnchor -> 标记该 anchor
PerSubject         -> 标记该 subject
PerSignature       -> 标记该签名
```

### 12.4 左右分列的全局面板

可以有多种实现。

#### 方案 A：一个宽面板，内部左右分列

```text
Layout=Grid
Columns=3
Rows=1
```

槽位示意：

```text
[左列技能] [中间 Nothing/图片] [右列技能]
```

中间的按钮：

```ini
UI.Action=Nothing
UI.Icon=图片
```

当前 `CommandAction::Nothing` 已经存在，点击不会执行技能。

面板背景：

```ini
UI.Background=...
UI.Palette=...
```

#### 方案 B：两个固定边缘面板

```text
SingletonPerAnchor(Screen + TopLeft)
SingletonPerAnchor(Screen + TopRight)
```

各自放左/右列。

当前 `ScreenAnchor` 已支持：

```text
TopLeft
TopRight
BottomLeft
BottomRight
```

如果要严格的“屏幕左中 / 右中”，需要再增加：

```text
CenterLeft
CenterRight
```

#### 注意事项

现在按钮尺寸是 CommandSet 级别：

```text
ButtonWidth
ButtonHeight
```

不是单按钮尺寸。  
如果中间图片需要跨槽或大图，有两种做法：

1. 使用面板 `Background` 放大图
2. 后续给 `CommandButtonData` 增加 `Width/Height/Span`

在当前结构下，放一个单槽 Nothing 图片是直接可行的。

### 12.5 结论

- 固定屏幕面板可以多个，不必强制 1 个
- 每个 anchor 一个 singleton 是 policy，而不是硬编码
- 跟随单位的面板是 `PerSubject` 特例，需要可见性/数量裁剪
- AE 面板是 `PerSignature`
- 一个 Panel 内部可以用 `Columns + Nothing` 做左右分列和中间图片
- 未来新增面板类别只需要扩展 `PanelKey` 和 `PanelPolicy`