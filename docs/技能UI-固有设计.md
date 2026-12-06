# 技能 UI 固有设计

本文记录已经确定、不能随手推翻的设计决策。改 UI 控制器前先读这里；与本文冲突的局部修复不做。

## 1. 职责边界

```text
SkillStatus
  技能业务状态、cost、冷却、充能、生产、施法资格

SkillRuntime
  每个单位 x 每个技能的运行时状态

SkillUIManager
  面板选择、按钮状态、施法者池、点击下令、布局

SkillButton
  只显示状态、只负责触发下令
  不参与 CanCast 判定
```

按钮的 `CastDisabled` 只影响显示和是否接受点击；真正的释放资格始终由 `SkillStatus::CanCast / Pay` 决定。

### 1.1 按钮可用性属于按钮自己的 caster 集合

按钮的灰化不能读面板聚合，也不能回退到 `Subject` 单个单位。唯一来源是 `button->Units`：

```text
SkillButton::Availability = BuildAggregate(button->Units, skillId)
CastDisabled = !Availability.CanCast
TotalCharges = Availability.TotalCharges
```

规则：

```text
button->Units 里任意一个 caster CanCast=true
  -> 按钮不灰

button->Units 的总充能 > 0
  -> 不因充能灰

所有 caster 都不可用
  -> 才灰
```

事件更新：

```text
OnSkillChanged(unit, skillId)
  -> 只刷新 button->Units 包含 unit 的按钮
  -> 不是“panel.Units 包含 unit”
```

禁止：

```text
用 panel.Units / panel.Aggregates 决定按钮灰化
按钮没有聚合时直接读 Subject 的 runtime
把按钮灰化状态和维护它的单位事件耦合到面板级
```

面板聚合只负责：

```text
面板级总订单 / 总充能 / gclock / 生产状态
```

不负责单个按钮的 `CastDisabled`。

## 2. 队列数显

面板显示的是“该技能当前未完成的总量”：

```text
TotalOrders = 队列中的数量
            + 当前正在建造/暂停/缺钱的 1 单
```

不能用单独的 `GetProductionOrderCount()` 直接当总数，因为它不含正在建造的那一单。

显示规则：

```text
total > 1
  -> 显示数字

total == 1 且不处于建造中
  -> 显示 1

total == 1 且处于建造中
  -> 不显示数字
```

“建造中”包括：

```text
Producing
OnHoldManual
OnHoldNoFunds
```

Ready 数单独显示，`Ready > 0` 就显示，不参与订单数。

## 3. gclock

gclock 的“是否绘制”和“取哪一帧”分开：

```text
是否绘制：
  生产技能 -> 处于 Producing / OnHoldManual / OnHoldNoFunds
  非生产   -> Charge 或 Cooldown 未就绪

帧：
  每帧实时读取单位状态计算
  生产：duration - GetProductionProgress
  充能/冷却：expire - now
```

生产 gclock 只看建造状态，不看 remain 是否 >=0。

Charge 与 Cooldown 同时存在时：

```text
取 remain 更小的那个
用对应项的 duration 计算帧
```

单位各自的 CD 独立到期，不能假设所有 caster 同帧恢复。

## 4. 施法者池

施法者池是活跃 targeting 的候选集合。

```text
BeginTargeting:
  TargetingPool = 当前满足条件的施法者

单位自己报告:
  CooldownStart / ChargeSpend / 不可用
    -> 从 TargetingPool 移除

  CooldownExpire / 重新可用
    -> 自己加入 TargetingPool
```

禁止：

```text
每帧遍历所有单位重算 TargetingPool
点击时遍历全场单位
把 TargetingPool 覆盖成“当前可用单位”
```

点击时只遍历 `TargetingPool`，再逐个检查该单位的最终 `CanCast`。

## 5. All / Nearest

由技能标签决定：

```text
Skill.SelectCaster=All
  目标技能：池内所有满足条件的 caster 都释放

Skill.SelectCaster=Nearest
  目标技能：只保留离目标最近的一个
```

## 6. 建造是 Gateway

Production 技能不是“直接释放”的技能，它是生产网关：

```text
生产技能
  -> 排队 / 建造 / Ready

Ready
  -> 消耗 Ready
  -> 如果有 Skill.Next，进入 Next 技能
  -> 没有 Next，才走当前技能的 BeginPlacement
```

因此：

```text
Next 技能自己决定 SelectCaster=All 还是 Nearest
placement 必须是单发
```

`BeginPlacement` 永远只选一个单位，即使 `SelectCaster=All`：

```text
Nearest -> 选最近
否则    -> 选一个可用的
```

放置/指派不要在多单位上批量执行。

## 7. 面板选择

候选面板名来自当前选中所有单位：

```text
typeData->CommandSets
+ status->GetGrantedCommandSets()
+ ActiveOverrides（BtnMore 打开的 Set）
```

筛选：

```text
Scope = Unit / Global
非 Global
```

按 `UI.Group` 分组：

```text
同一 Group：同一时刻只有一个 active 面板
不同 Group：可以同时存在
未配置 UI.Group 且未配置 UI.Type：默认组
旧 UI.Type：作为 UI.Group 的兼容别名
```

默认组名：

```text
THISPANELISBLESSEDBYKENOSIS
```

`Priority` 只在同一 Group 内比较，不能跨 Group 覆盖。  
同优先级时优先 `Combine=Yes`，仍相同则保留稳定注册顺序并打 `[SkillGroup] conflict` 日志。

Group 与 Anchor 职责分离：

```text
Group  只决定互斥/覆盖
Anchor 只决定显示位置
```

子面板要覆盖父面板，配置相同 `UI.Group` 并用更高 `Priority`。

BtnMore 不是特殊控制器：

```text
OpenSet -> 把目标 Set 加入 ActiveOverrides
之后仍走同一套候选 + Priority 选择
Back -> 移除最近加入的 Override
```

## 8. Anchor

只保留两个基准：

```text
Unit
Screen
```

Screen 固定位置：

```text
TopLeft
TopRight
BottomLeft
BottomRight
TopCenter
BottomCenter
```

不再有 `Parent` 或 `Inherit`。子面板要覆盖父面板，就配置相同 `UI.Group` 并用更高 `Priority`。

## 9. Autocast

Autocast 是技能属性，不是按钮属性：

```text
SkillTypeData::AutoCast          技能是否支持
SkillRuntime::AutoCastEnabled    单位 x 技能的开关
```

显示：

```text
任意一个拥有该技能的单位启用 -> 显示启用
```

右键：

```text
任意启用 -> 全部关闭
全部关闭 -> 全部启用
```

生产技能的右键只处理 hold / cancel / queue，不混入 autocast。

## 10. 状态与事件

已删除 `DrawCache` 和 `BuildDrawCache`。

值/时间变化只更新状态：

```text
ReportUiChange
  -> EnqueueReport(unit, skillId)
  -> 本帧队列按 unit + skill 合并
  -> Update 开头 FlushReports
  -> SkillUiReport::Emit
  -> OnSkillChanged(unit, skillId)
  -> 更新该单位 contribution
  -> 刷新该单位所属按钮
```

结构变化才重建面板：

```text
GrantSkill / RevokeSkill
GrantCommandSet / RevokeCommandSet
RequirementChange
选择变化
```

生产、冷却、充能、队列、autocast、cost 变化不整面板重建。

## 10.1 订阅与报告过滤

订阅按以下层级建立：

```text
unit -> skillId -> { panelId, group }
```

注册来源：

```text
UnitPanel / ExtraPanel / TypedPanels / GlobalPanels
每个可用按钮的 button->Units
```

规则：

```text
面板激活 -> 注册自己的 unit + skill
ClearPanel -> 精确注销该 panelId
Hide -> 清空订阅和待处理报告
面板/GlobalPanel 重建 -> 重建订阅

非结构报告：
  无订阅 -> 不 Enqueue，不 Emit，不更新贡献

UnitLifecycle：
  必须先过 HasSubscription(unit)
  无面板订阅 -> 不记录

结构报告：
  始终放行，由面板重建处理
```

报告队列：

```text
同一 unit + skill 本帧只保留一条
structural 会覆盖成强制处理
Flush 前再次检查订阅，避免面板在排队后隐藏
```

## 10.2 贡献按单位维护

`SkillContribution` 是**单位级缓存**，不是面板级缓存。

```text
Contributions[unit, skillId]
```

`RescanContributions(units)` 必须：

```text
对传入的每个 unit：
  只删除这个 unit 的旧 contribution
  重新扫描这个 unit 当前拥有的技能
其他单位的 contribution 保留
```

禁止：

```text
Contributions.clear()
```

原因：

```text
一个面板只带一个单位时，
不能清掉其他面板/其他单位的贡献。
否则按钮总充能、订单数、聚合可用性会突然只剩最后扫描的单位。
```

`BuildAggregate(units, skillId)` 只按传入单位集合求和；  
不在集合里的旧 contribution 不参与显示。

`ContributionsDirty` / `InvalidateAllPanels` 只用于：

```text
结构变化
读档/开局
选择集合变化
```

不能用于日常冷却、充能、生产进度变化。

## 11. 绝对到期

```text
SkillRuntime::CooldownExpire
SkillRuntime::ChargeExpire
```

UI 显示：

```text
remain = max(0, expire - now)
```

`CanCast` 也优先按 `CooldownExpire > now` 判断，不依赖逐帧递减的 `Cooldown` 是否及时。

## 12. 未完成 / 已知缺口

```text
没有最小堆，只有绝对时间字段
CooldownExpire / ChargeExpire 尚未序列化，读档后可能丢失 gclock
值变化仍可能触发部分全量重建
GlobalPanel 仍有 60 帧兜底
```

订阅与报告队列已经在 P4 完成；剩余性能项属于 P5/P6。

### 12.1 仍存在的全量路径

```text
InvalidateAllPanels
  来自 Grant/Revoke/Requirement/Awake/Clean
  结构变化才允许，日常值变化禁止

UpdateGlobalPanel
  GlobalDirty 或 60 帧兜底时清空并重建全部 GlobalPanels
  属于 P6 待移除的轮询/全量路径

ContributionsDirty
  结构/选择变化时触发贡献重扫
  日常冷却/充能/生产进度变化禁止触发

EnsureContributions
  不同面板传入不同单位集合时会反复按单位重扫
  不再清空全体，但仍有重复扫描开销
```

已经消除：

```text
RescanContributions 不再 Contributions.clear()
Cost affordability 变化不再 NotifyUIChanged()
```

原则：

```text
单个单位的冷却/充能/生产/cost 变化
只能更新该单位的 contribution 和包含它的按钮
不能清空 Contributions
不能 InvalidateAllPanels
```
