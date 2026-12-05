# 技能系统设计（UI 部分）

> 状态：设计稿，未实现。  
> 关联：`designs/技能系统-技能设计.md`。技能定义、冷却/充能、施法订单见技能文档；本文只写按钮、命令集、位置、优先级和交互。

## 0. 本版范围

保留：

- `CommandButton` + `CommandSet` 两层分离。
- Unit UI / Global UI 两种 Scope，可同时显示。
- 多 caster 只显示一个技能图标，充能显示可用总数。
- 子 UI（按钮打开另一个 `CommandSet`）。
- 位置模式：固定屏幕（Phobos 左侧 / 星际右下侧）、跟随选中单位。
- 引导进度、暂停/恢复/取消控制；后台引导在单位行动时也显示进度。
- 前置条件不满足时隐藏或标灰。

已移除 / 不做：

- `SkillUI` 这种把“技能和按钮”混在一起的旧命名，统一为 `CommandSet` / `CommandButton`。
- `GlobalSkillUI` 这种单独的单位字段；是否全局由 Set 的 `Scope` 决定。
- `AutoSkillButtons`、动态技能集 UI；按钮全部预先写好。
- `ChargeDisplay=Stored`；充能固定显示“可用总数”。
- 共享冷却/充能池。
- 独立的 Production UI 或 `EffectGiftBox` 专用控件；引导控制是通用的 `ChannelTogglePause` / `ChannelCancel`。

---

## 1. 定位与分层

UI 是**独立的配置层**，不是技能的属性，也不是单位类型的属性差异。

| 层 | 职责 |
| --- | --- |
| `SkillDef` | 这是哪个技能：目标、消耗、时序、效果、前置条件 |
| `CommandButton` | 单个按钮：图标、文字、动作（放技能 / 打开子 UI / 返回）、UI 门槛 |
| `CommandSet` | 一组按钮：Scope、位置、布局、优先级、按钮列表 |
| 单位绑定 | `[TechnoType] CommandSets=...`，只此一个入口 |

两类 UI：

- **Unit UI**：`Scope=Unit`，跟随选中集，显示选中单位的技能。
- **Global UI**：`Scope=Global`，不跟随选中，显示地图上 caster 单位的技能。

两类可以同时显示，各自独立竞争优先级。

`Anchor=Unit` 的 Unit UI 就是“固定在选中单位上的 UI”，它仍然是 Unit 层，只是位置跟随单位。

---

## 2. 数据模型

### 2.1 单位绑定

```ini
[MTNK]
CommandSets=UnitBar,GlobalBar
```

- 顶层 Set 写在这里；单位绑定一个 `Scope=Global` 的 Set，就等于把这个类型的单位登记为该 Set 的 caster。
- `Skills=` 仍负责技能归属；`CommandSets=` 只决定 UI。按钮通过 `Skill=` 绑到该单位已拥有的技能，技能本身不持有 PCX 图标。
- 子 Set 不写进绑定，由 `OpenSet` 按钮引用。
- 不再有 `GlobalSkillUI` 这种单独入口。

### 2.2 CommandSet

```ini
[UnitBar]
Scope=Unit|Global|Inherit
Priority=100

Anchor=Screen|Unit|Parent
ScreenAnchor=TopLeft|Top|TopRight|Left|Center|Right|BottomLeft|Bottom|BottomRight
X=0
Y=0

Layout=Vertical|Horizontal|Grid
Columns=
Rows=
MaxRows=
MaxColumns=
ButtonWidth=60
ButtonHeight=48
Spacing=0

Background=
Palette=

; Unit Scope
VisibleSelection=Single|Any

; Global Scope
CasterSelection=NearestReady|FirstReady

Buttons=BtnFireball,BtnSub

; 可选：整个 Set 的前置条件
RequireAE=
RequireMark=
RequireMode=All
```

字段说明：

| 字段 | 说明 |
| --- | --- |
| `Scope` | `Unit`：选中单位；`Global`：当前玩家的 caster；`Inherit`：子 Set 继承父 Set。 |
| `Priority` | 同层多个 Set 竞争时，只显示最高优先级；数值越大越优先。 |
| `Anchor` | `Screen` 固定屏幕；`Unit` 跟随选中单位；`Parent` 子 Set 复用父级按钮行原点（保持原位，不漂移）；`X/Y` 在 `Parent` 下忽略。 |
| `ScreenAnchor` | `Anchor=Screen` 时的屏幕锚点。 |
| `X/Y` | 锚点偏移；`Anchor=Unit` 时是相对单位的屏幕偏移。 |
| `Layout` | `Vertical` 单列向下；`Horizontal` 单行向右；`Grid` 按 `Columns` 排。 |
| `Columns/Rows` | 网格的列数/行数；与 `MaxRows/MaxColumns` 配合处理溢出。 |
| `MaxRows/MaxColumns` | 单列/单行/单页的按钮上限；溢出后续可加多列/分页。 |
| `ButtonWidth/Height` | 按钮尺寸。 |
| `Spacing` | 按钮间距。 |
| `Background/Palette` | 可选 PCX 背景与调色板。 |
| `VisibleSelection` | Unit Scope：`Single` 只在单选时参与；`Any` 多选也参与。 |
| `CasterSelection` | Global Scope：有目标选最近可用，无目标选第一个可用。 |
| `Buttons` | 显式按钮列表；顺序就是布局顺序。 |
| `RequireAE/Mark/Mode` | 整个 Set 的前置条件；不满足则整个 Set 不作为候选。 |

### 2.3 CommandButton

```ini
[BtnFireball]
Action=CastSkill|OpenSet|Back|Cancel|ChannelTogglePause|ChannelCancel
Skill=Fireball
CommandSet=SubSet

Icon=
IconFrame=0
Palette=
Text=
Description=
Hotkey=

RequireAE=
RequireMark=
RequireMode=All
OnFail=Hide|Disable
```

| 字段 | 说明 |
| --- | --- |
| `Action=CastSkill` | 技能按钮；按钮自己的 `Icon/UIName` 决定外观，`Skill` 只决定行为。引导技能在任务进行中时，左键打开控制子 UI，而不是再次施法。 |
| `Action=OpenSet` | 打开 `CommandSet` 指定的子 UI。 |
| `Action=Back` | 返回父 Set；只在子 Set 里有意义。 |
| `Action=Cancel` | 独立取消按钮：关闭当前子 Set 并回到顶层；必须单独占一个按钮，不能和 `OpenSet` 共用。 |
| `Action=ChannelTogglePause` | 暂停/恢复 subject 上 `Skill` 指定的引导任务；没有活动任务时禁用/空操作。 |
| `Action=ChannelCancel` | 取消 subject 上 `Skill` 指定的引导任务，按技能配置退款；没有活动任务时禁用/空操作。 |
| `Skill` | `CastSkill` / `ChannelTogglePause` / `ChannelCancel` 引用的技能；第一次引用时自动注册（技能设计 §3.1），不需要额外注册表。 |
| `CommandSet` | `OpenSet` 引用的子 Set。 |
| `Icon` | 原版 SHP 图标文件名；`IconFrame` 选帧，`Palette` 预留给自定义调色板（当前默认 `CAMEO_PAL`）。 |
| `IconPCX` | PCX 图标文件名（60x48，洋红透明）；`Icon` 不存在时才使用。 |
| `UIName` | CSF 标签，走 `StringTable::LoadString`，与原版 `UIName=` 一致；按钮文字优先用它。 |
| `Text/Description` | `Text` 是字面文字，作为 CSF 缺失/调试时的回退；`Description` 说明文字。 |
| `Hotkey` | 可选快捷键。 |
| `RequireAE/Mark/Mode` | 按钮级前置条件；`CastSkill` 时是额外 UI 门槛，执行侧仍只校验技能级条件。 |
| `OnFail` | 前置条件不满足时 `Hide` 或 `Disable`；默认 `Hide`。 |

### 2.4 位置预设

```ini
Preset=PhobosLeft
; 或
Preset=StarCraftBottomRight
; 或
Preset=UnitAttached
```

| 预设 | 等价默认 |
| --- | --- |
| `PhobosLeft` | `Anchor=Screen, ScreenAnchor=Left, Layout=Vertical, ButtonWidth=60, ButtonHeight=48` |
| `StarCraftBottomRight` | `Anchor=Screen, ScreenAnchor=BottomRight, Layout=Grid, Columns=4, ButtonWidth=60, ButtonHeight=48` |
| `UnitAttached` | `Anchor=Unit, Layout=Horizontal, X=0, Y=-64` |

预设只填默认值，显式字段覆盖。

---

## 3. Scope=Unit

### 3.1 候选与优先级

- 候选来自当前选中单位绑定的顶层 `Scope=Unit` Set。
- 过滤：`VisibleSelection` 不满足的、没有可显示按钮的。
- 取 `Priority` 最高的一个；同优先级按 Set 定义顺序，再按单位 `UniqueID`。
- 最高优先级的 Set 没有可显示按钮时，顺延到下一个。
- 单位死亡、变身、取消选中后重新计算。
- `Anchor=Unit` 的 Set 也在这一层竞争；赢了才跟随单位。

### 3.2 subject

- `VisibleSelection=Single`：只有单选时参与；subject 就是那个单位。
- `VisibleSelection=Any`：多选也参与；subject 取第一个匹配的选中单位（按 `UniqueID` 稳定）。
- 绑定在单位类型上，天然实现“选中特定单位才显示”。
- 如果 Set 的按钮对应的技能不在 subject 的 `Skills=` 里，按钮隐藏。

### 3.3 按钮状态

- 按 subject 单位自己的 `SkillRuntime` 显示冷却/充能。
- 前置条件不满足：按 `OnFail` 隐藏或标灰。
- 冷却/充能不足：标灰，不隐藏。
- 按钮点击时仍按技能 `CasterPolicy` 对整个选中集决议：
  - `AllSelected`：所有满足条件的选中单位各放一次；
  - `NearestSingle`：只放最近的一个。
- 其他单位不满足条件就不放；部分成功是正常语义。
- 按钮状态按 subject 显示；集体施法时其他单位各自校验。想避免这种差异，用 `VisibleSelection=Single`。

### 3.4 跟随单位

- `Anchor=Unit` 时，Set 跟随 subject 的屏幕位置 + `X/Y` 偏移。
- 单位不可见/在屏幕外/取消选中：隐藏。
- 只有 `Scope=Unit` 允许 `Anchor=Unit`；Global Set 没有单一跟随对象。
- 位置要 clamp 在屏幕内，避免被边缘裁掉。

### 3.5 选中变化

- 选中集变化：Unit 瞄准取消，Unit 子 UI 关闭，重新计算 subject。
- Global UI 的瞄准不受选中集变化影响。

---

## 4. Scope=Global

### 4.1 caster 集合

- 候选来自当前玩家拥有的、绑定了 `Scope=Global` Set 的单位。
- caster 条件：属于 `CurrentPlayer`、存活、不在 `InLimbo`。
- 同优先级按 Set 定义顺序，再按 caster `UniqueID`。
- 只有**获胜 Set** 的 caster 参与聚合；低优先级 Set 的 caster 完全不贡献按钮和充能。
- 获胜 Set 没有可显示按钮时，顺延到下一个。

### 4.2 聚合

全局栏是“**每个技能一个按钮，按钮聚合所有 caster 的状态**”，不是每个 caster 一个按钮。

对技能 `S`，caster 集合 `C` 为获胜 Set 绑定的、满足 Set 级条件的当前玩家 caster：

- `present(S)`：`C` 里拥有 `S` 的 caster。
- `eligible(S)`：`present(S)` 里满足技能级/按钮级前置条件的 caster。
- `ready(S)`：`eligible(S)` 里冷却已好、充能 > 0、代价可付、且没有正在进行的同技能引导的 caster。
- 按钮存在：`present(S)` 非空。
- 按钮可用：`ready(S)` 非空。
- **显示的总充能数** = `sum(c.charges for c in ready(S))`，只算现在能用的；冷却中的 caster 即使有充能也不计入。
- 冷却遮罩：`ready(S)` 为空时，取 `eligible(S)` 里“最近会变得可用”的 caster 的剩余时间，即 `max(剩余冷却, 下一点充能剩余)` 的最小值。
- 无充能技能：不显示数字，只看 `ready(S)` 是否非空。
- 范围不参与 `ready` 判定；点目标后按选中的 caster 走接近/失败逻辑。`Range=Global` 就没有这个问题。
- 金钱是 House 级共享：多个 caster 同时扣钱时，可用充能数是上限，实际次数还受当前钱数限制；点击/前摇时校验。计数器是每个 caster 自己的，`ready` 口径准确。

### 4.3 前置条件

- 技能级/按钮级前置条件不满足的 caster 不计入 `eligible(S)`。
- Set 级条件在 Global 下过滤 caster 集合：不满足的 caster 不参与任何按钮的聚合；都不满足则 Set 不作为候选。
- `present(S)` 非空但 `eligible(S)` 为空：按 `OnFail` 隐藏或标灰。
- 隐藏且所有按钮都隐藏：这个 Set 不作为候选，按优先级顺延。
- 标灰的按钮仍占位，Set 继续显示。

### 4.4 点击时选谁

- `Self` 技能：从 `ready(S)` 里取第一个，按 `UniqueID`。
- `Ground` / `Object` 技能：从 `ready(S)` 里取离目标最近的，平局按 `UniqueID`。
- 命令带这个 caster；收端不重新聚合、不重新选。

### 4.5 caster 变化

- caster 死亡、被卖、进运输机、换主人：从聚合里移除。
- 最后一个拥有某技能的 caster 消失：按钮消失。
- 新 caster 出现：按钮/充能数更新。
- 同一个技能在多个 caster 上：只出一个图标，充能数相加。
- caster 的技能被前置条件锁住：它的充能不计入可用总数。

---

## 5. 两层 UI 的关系

- Unit UI 和 Global UI **可以同时显示**。
- 两层各自独立竞争：
  - Unit 层：选中集里的 Unit Set，按优先级取最高。
  - Global 层：当前玩家的 Global Set，按优先级取最高。
- 同一个技能可能同时出现在两层：
  - Unit UI 显示选中单位自己的充能；
  - Global UI 显示所有 caster 的可用总数；
  - 两者数字不同是预期。
- 如果以后想让两层互斥，再加 `Exclusive` 或统一优先级池；v1 不做。

---

## 6. 子 UI

### 6.1 打开与返回

```ini
[BtnSub]
Action=OpenSet
CommandSet=SubSet

[SubSet]
Scope=Inherit
Anchor=Parent
OpenMode=Replace|Popup
Buttons=BtnSubSkill,BtnBack

[BtnBack]
Action=Back
```

- `OpenSet` 打开另一个 `CommandSet`。
- 子 Set 默认 `Scope=Inherit`，继承父 Set 的 subject：
  - 父是 Unit：subject 是同一选中单位；
  - 父是 Global：subject 是同一批 caster，按钮继续聚合。
- `OpenMode=Replace`：子 Set 直接替换父 Set 的面板内容；`Back` 返回。
- `OpenMode=Popup`：子 Set 按 `Anchor` 定位到父按钮/父面板旁边；可关闭。
- 子 Set 不写进 `CommandSets=`；不参与优先级竞争。

### 6.2 关闭条件

- `Back` 按钮。
- 右键/关闭按钮。
- 选中集变化、caster 集合变化。
- 父 Set 不再是获胜 Set。
- 子 Set 的前置条件不再满足。
- 深度超过上限（建议 8 层）。

关闭后回到顶层 Set；如果父 Set 也不再生效，重新按优先级选下一个。

### 6.3 子 UI 里的按钮

- 可以是 `CastSkill`、`OpenSet`（嵌套）、`Back`。
- 按钮级前置条件照常生效。
- 子 Set 也可以有自己的 `RequireAE/Mark`，不满足就关闭/不打开。

---

## 7. 位置模式

位置属于 `CommandSet`，不属于 `CommandButton`。

| 模式 | 配置 | 用途 |
| --- | --- | --- |
| 固定屏幕 | `Anchor=Screen` + `ScreenAnchor` + `X/Y` | Phobos 左侧、星际右下侧 |
| 跟随选中单位 | `Anchor=Unit` + `X/Y` 偏移 | 固定在选中单位上的 UI |
| 父级相对 | `Anchor=Parent` | 子 UI 弹窗 |

### 7.1 固定屏幕

- `PhobosLeft`：`ScreenAnchor=Left`，竖向排列，PCX 背景可选。
- `StarCraftBottomRight`：`ScreenAnchor=BottomRight`，网格排列。
- `X/Y` 是相对锚点的偏移，不是绝对坐标；需要绝对坐标时用 `ScreenAnchor=TopLeft` + `X/Y`。
- 分辨率变化时 clamp 到屏幕内。

### 7.2 跟随单位

- `Anchor=Unit`，`X/Y` 是相对 subject 屏幕位置的偏移。
- 只有 `Scope=Unit` 允许；Global Set 没有单一跟随对象。
- 单位不可见/在屏幕外/取消选中：隐藏。
- 位置每帧更新；按钮尺寸/布局不变。

### 7.3 父级相对

- 子 Set 的 `Anchor=Parent`：相对父按钮或父面板定位。
- `OpenMode=Replace` 时通常沿用父面板位置；`Popup` 时按 `Anchor` 定位。

### 7.4 预设

- `Preset=PhobosLeft`
- `Preset=StarCraftBottomRight`
- `Preset=UnitAttached`

预设填默认值，显式字段覆盖。

---

## 8. 交互

### 8.1 触发

```
点技能按钮 / 按快捷键
  → 进入瞄准（Self 技能直接施法）
  → 左键选目标
  → 发 SkillCast
  → 右键取消瞄准
```

- 瞄准阶段拦截鼠标：左键选目标、右键取消，不能顺手把移动/攻击命令发给单位。
- 同一时间只允许一个瞄准会话；点另一个技能会顶掉当前瞄准。
- Unit UI 的瞄准在选中集变化时取消；Global UI 的瞄准不受选中集变化影响。
- 只有右键、再点按钮、caster 死亡/失效才取消 Global 瞄准。

### 8.2 接近 / 前摇 / 引导

- **前台引导/普通施法**：右键 = 正常 Stop/Move 命令，天然同步取消；不需要额外的取消事件。
- **后台引导**（`ChannelMode=Background`）：移动/攻击/停止/另一个技能都不取消；只有控制子 UI 里的 `ChannelCancel`、施法者失效、Targeted 目标失效能结束。
- 技能自己发的接近移动带 `SelfIssuedOrder`，不能被自己的移动命令取消。
- 后台引导不占单位订单，右键移动不会打断它；UI 不要拿 mission/destination 变化去推断后台任务结束。

### 8.3 引导进度与控制

- 引导技能按钮在任务进行中显示**进度条**；暂停时显示暂停标记。
- 任务未开始：左键开始（Self 技能直接开始）。
- 任务进行中：左键打开一个小控制子 UI，而不是再次施法；子 UI 里放：
  - `Action=ChannelTogglePause`：暂停/恢复；
  - `Action=ChannelCancel`：取消并按技能配置退款。
- 没有活动引导任务时，这两个按钮禁用/空操作。
- Unit UI 用 subject 的 `SkillRuntime` 显示进度；后台引导即使单位在移动/攻击，进度也继续。
- Global UI 的多 caster 引导进度聚合需要单独定义；v1 建议带进度/可暂停的引导技能只在 Unit UI 显示，Global 只显示“能否开始”。

### 8.4 按钮状态

- 隐藏：前置条件不满足且 `OnFail=Hide`；技能不在 `Skills=`；Set 不可见。
- 标灰：冷却中、充能不足、代价不足、`OnFail=Disable`。
- 可用：冷却好、充能 > 0、代价可付、前置条件满足。
- 引导中：显示进度；暂停时显示暂停标记；按钮左键打开控制子 UI。
- 冷却遮罩：显示剩余冷却；充能数：显示可用总数。
- hover 高亮；tooltip 后续再做。

---

## 9. 前置条件与按钮状态

### 9.1 三层条件

| 层级 | 作用 | 默认失败行为 |
| --- | --- | --- |
| `SkillDef` | 技能契约；UI + 执行都校验 | `Hide` |
| `CommandButton` | 按钮/入口门槛；UI 侧 | `Hide` |
| `CommandSet` | 整个 Set 的可见性 | 隐藏并顺延 |

- 技能级条件管执行；按钮级条件只管 UI/动作入口。需要阻止执行的条件写到 `SkillDef`。
- 冷却/充能/代价不足属于运行时不可用：标灰，不隐藏。
- 前置条件不满足：默认隐藏；`OnFail=Disable` 可改成标灰。
- 技能按钮的 `OnFail` 以 `CommandButton` 自己的为准；没写就沿用 `SkillDef` 的 `OnFail`。

### 9.2 Global 聚合

- 不满足条件的 caster 不计入 `present/eligible/ready`。
- `present` 非空但 `eligible` 为空：按钮按 `OnFail` 隐藏/标灰。
- 隐藏且全部按钮隐藏：Set 不作为候选，顺延。

### 9.3 条件变化

- 前置条件来自 AE/标记；AE 增删时重新计算。
- 技能级条件失效：取消正在进行的 `SkillOrder`。
- 按钮级条件失效：只影响 UI/入口，不取消已开始的技能（除非同时是技能级条件）。
- Set 级条件失效：Set 隐藏，子 UI 关闭；已开始的技能不受影响。

---

## 10. 联机、存档、性能

### 10.1 联机

- UI 纯本机：显示谁的技能、优先级、聚合、灰显/隐藏都不同步。
- 命令带发起端已经选好的 caster；收端不重新聚合、不重新选。
- Global UI 的 caster 选择是本机的；命令带结果。
- Unit UI 的 subject 是本机的；命令带结果。
- UI 不应产生任何模拟状态；点击只构造 `SkillCast`。

### 10.2 存档

- UI 是静态配置，不进存档。
- 技能运行时/订单由技能系统存档；UI 读当前状态。
- 不存“当前显示哪个 Set”“当前子 UI”这类本机 UI 状态。

### 10.3 性能

- 每帧只读：选中集、技能运行时、AE 名称/标记。
- 前置条件可以按帧缓存，AE 增删时失效。
- Global 聚合是 `caster 数 × 按钮数`，量级很小；不需要每帧全量重建。
- 按钮布局/位置只在 subject/屏幕变化时更新；跟随单位时每帧更新位置。

---

## 11. V1 范围与后续

### V1

- `CommandButton` / `CommandSet` 仍显式配置，不自动生成按钮；但 `Skill=` 引用本身会自动注册技能定义（技能设计 §3.1）。
- Unit UI + Global UI，两层可同时显示。
- Unit UI：`Single/Any`、优先级、subject。
- Global UI：多 caster 聚合成一个按钮、可用总充能、优先级。
- 子 UI：`OpenSet` + `Back`，默认 `Replace`。
- 位置：固定屏幕（Phobos 左侧 / 星际右下侧）、跟随选中单位。
- 前置条件：技能级/按钮级/Set 级，默认隐藏；冷却/充能标灰。
- 引导进度条、暂停/恢复/取消控制子 UI；后台引导在单位行动时也显示进度。
- 带进度/可暂停的引导技能 v1 只在 Unit UI 显示；Global 多 caster 的进度聚合后续再做。
- 复杂 UI（拖拽、动画、富文本 tooltip、Popup）后续再做。

### 后续

- `OpenMode=Popup` 的完整交互。
- 拖拽调位置、位置记忆。
- 多列/分页溢出。
- 富文本 tooltip、冷却动画。
- 快捷键自定义。
- 如果确实需要大量外源技能，再考虑 `GrantSkill` 和动态按钮；本版不做。

---

## 12. 示例

```ini
[MTNK]
Skills=Fireball,Dash,Nuke,SubSkill
CommandSets=UnitBar,GlobalBar

[UnitBar]
Scope=Unit
Priority=100
Anchor=Screen
ScreenAnchor=BottomRight
X=-8
Y=-8
Layout=Grid
Columns=4
ButtonWidth=60
ButtonHeight=48
Spacing=4
VisibleSelection=Any
Buttons=BtnFireball,BtnSub

[GlobalBar]
Scope=Global
Priority=100
Anchor=Screen
ScreenAnchor=Left
X=0
Y=0
Layout=Vertical
ButtonWidth=60
ButtonHeight=48
Spacing=0
CasterSelection=NearestReady
Buttons=BtnNuke

[BtnFireball]
Action=CastSkill
Skill=Fireball

[BtnNuke]
Action=CastSkill
Skill=Nuke

[BtnSub]
Action=OpenSet
CommandSet=SubSet
Icon=SUBICON
Text=More

[SubSet]
Scope=Inherit
Anchor=Parent
OpenMode=Replace
Buttons=BtnSubSkill,BtnBack

[BtnSubSkill]
Action=CastSkill
Skill=SubSkill

[BtnBack]
Action=Back
```

```ini
; 引导控制子 UI（生产/可暂停引导通用）
[BtnBuildDrone]
Action=CastSkill
Skill=BuildDrone

[BtnManage]
Action=OpenSet
CommandSet=ChannelControl

[ChannelControl]
Scope=Inherit
Anchor=Parent
OpenMode=Replace
Buttons=BtnTogglePause,BtnCancel

[BtnTogglePause]
Action=ChannelTogglePause
Skill=BuildDrone

[BtnCancel]
Action=ChannelCancel
Skill=BuildDrone
```

```ini
; 技能前置条件：没有 StanceFire AE 或 Elite 标记时，按钮隐藏
[Fireball]
RequireAE=StanceFire
RequireMark=Elite
RequireMode=All
OnFail=Hide
```

---

## 13. 边界

- 按钮引用的技能不在 subject 的 `Skills=` 里：按钮隐藏；加载时建议告警。
- Global Set 里同一个技能只应有一个 `CastSkill` 按钮；重复会导致多个图标，加载时建议告警。
- 一个 Set 的所有按钮都隐藏：Set 不作为候选，按优先级顺延。
- `Anchor=Unit` 只用于 `Scope=Unit`；Global Set 配了也回退为 `Screen` 或隐藏。
- `Anchor=Parent` 只用于子 Set；顶层 Set 配了按 `Screen` 处理。
- Unit 多选时 subject 取第一个匹配单位（按 `UniqueID` 稳定）；`VisibleSelection=Single` 可以强制单选。
- Global 低优先级 Set 的 caster 不参与聚合；要合并显示就把它们绑到同一个 Set。
- 同一技能在 Unit UI 和 Global UI 同时出现时，数字不同是预期：一个是选中单位的，一个是所有 caster 的可用总数。
- 按钮级前置条件只管 UI/入口；要阻止执行，写到 `SkillDef`。
- 强制施法（`SkillForceCast`）不经过 UI；不需要按钮，也不受按钮前置条件影响。
- 生产类不是新技能类型：它是 `ChannelMode=Background` + `ChannelCostMoney` + `EffectAE=GiftBoxAE`；没有 `Kind=Production`，也没有 `EffectGiftBox`。
- 后台引导不占 `SkillOrder`，单位移动/攻击/停止/放别的技能都不取消它；UI 不得用 mission/destination 变化去推断后台任务结束。
- 后台引导的进度/暂停/取消是每技能的任务状态；Global 多 caster 的进度聚合 v1 不做，只在 Unit UI 显示。
- `ChannelInterrupt=ManualOnly` 只用于后台引导；前台配 `ManualOnly` 按后台处理。
