# 技能 UI 报告制度与 Group 面板方案

日期：2026-12-06  
状态：设计定稿前的实施方案，替换旧版“Panel 级 dirty + 每帧缓存”方案。

## 1. 已确认的决策

```text
1. 面板用 UI.Group 字符串注册，不预设面板类型
2. 默认 Group 名称：ThisPanelIsBlessedByKenosis
3. Group 与 Anchor 分离
4. 同一 Group 只有一个 active 面板
5. active 选择：Priority + Combine + 当前 ~ 切换
6. active 面板向 Units 注册订阅
7. 订阅按技能出现条件刷新
8. 无订阅时不产生 UI 报告
9. 先完成报告机制，再做 Group/贡献聚合
10. 报告合并按 unit + skill，不做复杂事件总线
```

默认 Group 是一个签名性质的名字：

```ini
UI.Group=ThisPanelIsBlessedByKenosis
```

没有配置 `UI.Group` 的面板全部归入这个默认组，因此旧配置中多个未分组面板会变成同组互斥。迁移时需要给旧面板补明确的 Group。

## 2. Group 与 Anchor

### 2.1 Group

Group 只表示“互斥类别”：

```text
同 Group：同一时刻只有一个 active 面板
不同 Group：可以同时存在
```

示例：

```text
Global1
Global2
mypanel
Unit
Extra
ThisPanelIsBlessedByKenosis
```

字符串做规范化：

```text
去首尾空格
大小写统一
空字符串使用默认 Group
```

### 2.2 Anchor

Anchor 表示显示位置，不参与互斥判断：

```text
UI.Group=Global1
UI.Anchor=RightBottom
```

或者继续使用现有的 ScreenAnchor 配置。

不能让 Group 同时承担“类别”和“位置”两个语义，否则：

```text
两个不同 Group 想显示在同一位置
同一 Group 想显示在不同位置
```

都会变得无法表达。

### 2.3 同位置冲突

不同 Group 使用同一个 Anchor 时，需要明确：

```text
叠加
分列
还是后激活覆盖
```

首版建议：

```text
不同 Group 不允许静默覆盖
检测到同 Anchor 多 active 时打日志，并保留确定的显示顺序
```

## 3. active 面板选择

同一 Group 的候选面板：

```text
1. Priority 高者优先
2. Combine 规则匹配者优先
3. 当前 ~ 切换选中的面板优先
4. 仍相同则按稳定注册顺序
```

`~` 切换的结果只在当前选择/面板上下文有效；选择单位或类型变化后重新计算。

active 切换顺序必须是：

```text
旧 active 注销订阅
新 active 建立 Units/Buttons
新 active 注册订阅
新 active 首次聚合
```

不能反过来，否则旧面板会在新面板建立期间继续收报告。

## 4. 报告机制先于 Group 聚合

第一阶段不接 Panel，只做报告本身。

### 4.1 报告结构

建议使用固定大小、无字符串的 POD：

```text
SkillUiChangeReport
  unit
  skillId
  kind
  oldValue
  newValue
  expireTime
  structural
  source
```

`kind` 至少覆盖：

```text
CooldownStart
CooldownExpire
ChargeGain
ChargeSpend
AutoCastToggle
ProductionStart
ProductionSuspend
ProductionResume
ProductionProgress
ProductionReady
ProductionCancel
ProductionPlace
QueueChange
PendingStart
PendingEnd
SkillGrant
SkillRevoke
RequirementChange
UnitLifecycle
```

### 4.2 报告入口

现有 setter 已经是集中入口：

```text
SetSkillCooldown
SetSkillCharges
SetAutoCastEnabled
GrantSkill
RevokeSkill
RestoreSkill
StartProduction
AddProductionOrder
SuspendProduction
ResumeProduction
CancelQueuedProduction
CancelProductionOrder
CancelProductionReady
PlaceProductionAt
```

AE 已经通过这些 setter 修改 CD / 充能，因此只要在 setter 内发报告，AE 会自动覆盖。

OnUpdate 中的边界也必须报告：

```text
Cooldown > 0 -> 0
RechargeTimer 到点
AutoCast 到点
生产进度完成
Pending 结束
```

### 4.3 帧合并

本帧报告进入队列，按：

```text
unit + skill
```

合并，同一单位同一技能只保留最终状态。

不要在报告时直接重建 Panel。  
报告只产生“变化”，Panel 更新在帧末统一处理。

### 4.4 影子模式

第一阶段报告只记录，不改变 UI 行为：

```text
报告数
合并后报告数
按 kind 分类
按 source 分类
无订阅丢弃数
```

验收：

```text
无变化帧报告数为 0
冷却跨 0 产生 1 条
充能增加产生 1 条
AE 修改 CD 产生报告
同一单位同一技能同帧最多 1 条
```

只有影子报告覆盖率稳定后，才允许接 Panel。

### 4.5 报告范围（以当前 parser 为准）

旧说明书落后，报告范围以：

```text
SkillTypeData.cpp
CommandUI.cpp
```

为准。`docs/技能系统+UI-标签清单.ini` 是标签清单基准，但实际是否实现仍以 parser 为准。

#### A. 结构报告

这些标签/状态改变按钮是否存在、面板是否 active：

```text
Skills=
UI.CommandSets=
UI.Scope
UI.IsGlobal
UI.Priority
UI.Anchor
UI.Combine
UI.VisibleSelection
UI.Buttons
UI.Slot1..Slot32
UI.RequireAE
UI.RequireMark
UI.RequireMode
Skill.RequireAE
Skill.RequireMark
Skill.RequireMode
Skill.OnFail
UI.OnFail
Skill.Default
Skill.Hide.*
Skill.Disable.*
```

`Skill.Hide.*` / `Skill.Disable.*` 包括：

```text
WithTech
WithoutTech
WithPrerequisite
WithoutPrerequisite
WithOwnedTypes / WithOwnedTypesNums
WithoutOwnedTypes / WithoutOwnedTypesNums
WithAttachEffects
WithoutAttachEffects
WithMarks
WithoutMarks
BelowVeteran
BelowElite
```

这些条件的输入来自技能外部：

```text
House Tech
前置建筑
拥有单位类型与数量
AE
Mark
Veterancy
```

必须由外部系统报告：

```text
RequirementChange
```

否则按钮可见性/置灰会漏刷新。

#### B. 值报告

```text
Skill.InitialCooldown
Skill.Cooldown
Skill.MaxCharges
Skill.InitialCharges
Skill.ChargeTime
Skill.Cost.Money
Skill.Cost.Health
Skill.Cost.Ammo
Skill.Cost.Counter
Skill.Cost.CounterMark
Skill.Cost.CounterAmount
Skill.Cost.CounterGate
Skill.QueueName
Skill.Production.Duration
Skill.Production.Payment
Skill.Production.Mode
Skill.Production.BuildingType
Skill.Next.Mode=Ready
Skill.AutoCast
Skill.AutoCast.DefaultEnabled
Skill.AutoCast.Interval
```

值报告包括：

```text
CooldownStart / CooldownExpire / CooldownChange
ChargeGain / ChargeSpend / ChargeChange
ProductionStart / Suspend / Resume / Ready / Cancel / Place
QueueChange
AutoCastToggle
PendingStart / PendingEnd
SkillGrant / SkillRevoke
```

资源类：

```text
Money / Ammo / Health / AE Counter
```

不经过技能 setter，必须单独监听：

```text
ResourceChange
CostAffordabilityChange
```

#### C. 时间报告

```text
Cooldown 到期
ChargeTime 到期
Production.Duration 完成
AutoCast.Interval 到期
Next.Delay 到期
```

只报到期值，绘制时算剩余。

#### D. 不报告

```text
Skill.Name / Description
Skill.Type
Skill.Range / MinRange / GlobalRange
Skill.ApproachTarget / OpportunityFire
Skill.Target.*
Skill.AutoCast.Affect* / NotAffect*
Skill.Cursor.*
Skill.Repeat
Skill.SelectCaster
Skill.Marks
Skill.Versus / Skill.Versus.<Armor>
Skill.UseOnSelf
Skill.<Stage>.Weapons / AttachEffects / Spawn / Anim
Skill.<Stage>.RemoveEffects / GrantTech
Skill.FailSound / FailEva
UI.Layout / Columns / Rows / ButtonWidth / Height / Spacing
UI.Icon / IconFrame / IconPCX / UIName / Text / Description / Hotkey
UI.Background / Palette / X / Y
```

这些只影响执行、输入、预览或静态外观。

#### E. 当前 parser 尚未实现的标签

```text
UI.Group              -> 待实现，Group 方案的前提
UI.CasterSelection    -> 旧文档写过，但 CommandUI.cpp 未解析
```

#### F. AE / 其它运行时来源

AE 的效果器标签：

```text
Skill.Cooldown.Target1..4 / Mode / Num
Skill.Charge.Target1..4 / Mode / Num
Skill.Grant
Skill.CommandSetGrant
Skill.Remove
Skill.GrantTech
Skill.RemoveTech
Skill.KillChanneling.*
```

处理分类：

```text
Cooldown/Charge -> 通过 SetSkillCooldown / SetSkillCharges 产生值报告
Grant / CommandSetGrant -> 结构报告
Remove -> 结构报告
GrantTech / RemoveTech -> 外部条件变化，需 RequirementChange
KillChanneling -> 执行/中断；被中断时产生 PendingEnd
```

目标与 AutoCast 过滤：

```text
Skill.Target.AffectTypes / NotAffectTypes
Skill.Target.OnlyAffectMarks / NotAffectMarks
Skill.AutoCast.AffectTypes / NotAffectTypes
Skill.AutoCast.OnlyAffectMarks / NotAffectMarks
```

这些只影响目标选择，不改变按钮结构、数字或置灰，不进入 UI 报告。

`Skill.<Stage>.RemoveEffects`、`GrantTech`、`SpawnForceMissions`、Spawn 预览、`Skill.FailSound/FailEva` 已解析，但属于执行/反馈，不进入 UI 报告。

#### G. 第一阶段实际覆盖

已经接报告入口：

```text
SetSkillCooldown
SetSkillCharges
SetAutoCastEnabled
GrantSkill / RevokeSkill / RestoreSkill
GrantCommandSet / RevokeCommandSet
StartProduction / Suspend / Resume
CancelQueuedProduction / CancelProductionOrder / CancelProductionReady
Ready 完成
PlaceProductionAt
OnUpdate 冷却跨 0
OnUpdate 充能增加
ExecuteCast 开始
CancelPendingCast 结束
```

当前只做影子统计：

```text
[SkillReport] emitted=... unique=... pending=...
```

不驱动 Panel，不改变 UI 行为。

尚未接：

```text
Skill.Hide.* / Skill.Disable.* 的外部条件
Money / Ammo / Health / AE Counter
单位生命周期
UI.Group 注册
```

这些是下一阶段，不应假装已覆盖。

## 5. 订阅与路由

### 5.1 订阅表

单位侧只需要保存很小的订阅集合：

```text
group
panelId
skillSet
```

一个单位可能同时属于：

```text
Group=Unit
Group=Extra
Group=Global1
```

所以不能只保存一个“本面板技能”集合，要按 Group 保存。

### 5.2 激活时注册

active 面板激活时：

```text
遍历该面板 Units
对每个单位注册 group + panelId + skillSet
```

skillSet 由该面板当前按钮涉及的技能决定。

### 5.3 注销

以下情况必须注销：

```text
Group active 切换
同组面板覆盖
面板隐藏
面板 Units 变化
单位死亡 / Limbo / 移除
选择变化
技能移除
CommandSet 变化
```

注销必须按：

```text
group + panelId
```

精确移除，不能只清空技能集合。

### 5.4 技能出现条件刷新

面板按钮可能因为以下条件出现或消失：

```text
RequireAE
RequireMark
RequireMode
CommandSet 授予/移除
技能授予/移除
单位类型/Combine 变化
```

这些变化必须刷新订阅：

```text
旧技能移除订阅
新技能加入订阅
```

否则会出现：

```text
按钮已经出现，但单位不报告该技能
按钮已经消失，单位还在报告旧技能
```

### 5.5 无订阅不报告

推荐在报告产生前先查订阅：

```text
该技能没有任何 active 订阅
-> 不构造报告
-> 不入队
-> 不路由
```

这是最简单的实现，也是性能最好的路径。

前提：

```text
面板激活时会做一次全量快照
```

因此，面板未激活期间漏掉的中间报告没有关系；激活时重新建立完整状态即可。

### 5.6 多 Group 并集

一个单位可能同时被多个 active Group 订阅。

报告过滤取并集：

```text
任意一个 active 订阅包含该 skill
-> 报告
```

路由时只更新订阅了该 skill 的 active Panel。

## 6. Panel 贡献与聚合

### 6.1 UnitContribution

每个 Panel 保存：

```text
UnitContribution[unitId][skillId]
  castable
  totalCharges
  readyCount
  orderCount
  holdCount
  activeCount
  noFundsCount
  cooldownExpire
  chargeExpire
  productionRemain
```

### 6.2 聚合更新

收到报告时：

```text
old = contribution[unit][skill]
new = 读取该单位最新状态
aggregate -= old
aggregate += new
contribution = new
```

不重新扫描 Panel Units。

### 6.3 最短剩余

每个 skill 维护：

```text
cooldownHeap
chargeHeap
productionHeap
```

元素使用绝对到期时间，旧元素通过 version 懒删除。

绘制时：

```text
remain = max(0, expire - now)
```

不再每帧递减缓存。

## 7. 结构 / 值 / 时间分离

### 7.1 结构变化

```text
选择变化
ActiveGroupType 变化
Group active 切换
面板覆盖
单位死亡 / Limbo / 移除
CommandSet 变化
技能授予/移除
按钮集合变化
```

处理：

```text
重建 BasePanel
重建 Units/Buttons
重建 UnitContribution
清空旧聚合
```

这是低频路径，允许扫描当前可显示单位。

### 7.2 值变化

```text
冷却跨 0
充能增加/减少
Ready / HOLD / 订单
生产开始/暂停/恢复/完成/取消
AutoCast 开关
Pending 开始/结束
```

处理：

```text
只更新变化单位的贡献
聚合减旧加新
不重建按钮
```

### 7.3 时间变化

```text
gclock 剩余
生产进度显示
充能剩余
```

处理：

```text
不置脏
不改聚合
绘制时按 expire 计算
```

## 8. 静态面板保证

以下条件同时满足时，BasePanel 必须完全静态：

```text
选中单位未变化
没有单位死亡/Limbo/移除
没有切换 Group 或 active 面板
没有 CommandSet / 技能结构变化
没有按钮集合变化
```

此时不扫描 Units，不重算按钮，不重建 Panel。

允许独立更新的只有：

```text
gclock 覆盖层
生产进度覆盖层
hover
tooltip
目标选择/放置预览
```

## 9. 报告量评估

无订阅时：

```text
0 条报告
```

有 active 面板时，报告量只与：

```text
本帧发生变化的单位数
× 这些单位实际变化的技能数
```

有关，不与 Panel 单位总数有关。

几千个单位同时冷却跨 0 的最坏情况：

```text
几千条报告
-> 按 unit + skill 合并
-> 每个单位一次贡献更新
```

可能形成一次帧内峰值，但远小于“每帧扫描几千单位 × 全部技能”。

为了控制峰值：

1. 报告结构固定大小，避免每条报告分配字符串。
2. 报告队列预留容量。
3. 帧末合并后再处理。
4. 同一 Panel 同一技能的批量变化可以合并为一次聚合修正。
5. 报告路径不打日志，日志只做影子统计。

## 10. 实现顺序

### 第一阶段：完备报告机制

```text
SkillUiChangeReport
ChangeKind
ReportSkillChanged
本帧合并队列
影子统计
覆盖率验收
```

不接 Group，不改 Panel。

### 第二阶段：Group 注册

```text
UI.Group
默认 Group
同组 active 选择
Priority + Combine + ~
Group 覆盖生命周期
```

### 第三阶段：订阅

```text
Unit -> group/panel/skillSet
active 时注册
切换/隐藏/死亡注销
技能出现条件刷新
```

### 第四阶段：贡献增量

```text
UnitContribution
聚合减旧加新
castableCount
charges
Ready/Order/HOLD
```

### 第五阶段：绝对到期

```text
expireTime
最小堆
懒删除
gclock 覆盖层
```

### 第六阶段：删旧轮询

在报告覆盖率和兜底稳定后，再删除：

```text
每帧 Panel 全量重建
每帧 AnyUnitCanCast
每帧目标池刷新
每帧选择扫描
60 帧 GlobalPanel 兜底
```

## 11. 不变量

```text
HasSkill 先于 CanCast
无技能单位不进入可用性计算
一个 Group 同时只有一个 active
不同 Group 可以同时存在
按钮数量 = 当前面板槽位数
结构变化才重建按钮
值变化不重建按钮
时间变化不改变聚合
无订阅不产生报告
同一帧同一单位同一技能最多一次贡献更新
```

## 12. 验收场景

```text
1. 1000 单位空闲，无 active 面板
   -> 报告数 0

2. 1 个单位冷却跨 0
   -> 报告 1 条，技能正确

3. 10 个单位同时充能完成
   -> 报告 10 条，合并后 10 条

4. AE 修改 3 个单位 CD
   -> 报告 3 条，不触发 UI 全扫

5. 同组两个面板切换
   -> 旧订阅清空，新面板只收自己的技能

6. 单位同时属于 Unit 和 Global1
   -> 两个 Group 的订阅都收到对应报告

7. 面板按钮因 RequireAE 出现
   -> 新技能订阅建立，报告开始到达

8. 面板隐藏
   -> 订阅注销，报告停止，不残留聚合

9. 单位死亡
   -> 所有订阅注销，贡献清零

10. 同组覆盖
   -> 旧聚合清空，新面板首次全量建立
```

## 13. 最终目标

```text
Group 只负责互斥
Anchor 只负责位置
active 面板只订阅自己的单位与技能
无订阅不报告
报告只更新变化单位贡献
结构变化才重建
时间显示走到期计算
```

这样面板在大多数帧是静态的，报告量和 UI 扫描量都只与真实变化相关。
