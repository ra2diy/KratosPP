# 技能系统与 UI 配置手册

## 阅读约定

本手册按配置所在的位置组织，顺序固定为：全局配置、单位类型、CommandSet、CommandButton、Skill、AE Skill 效果器。

- `[General]`、`[SkillUI]`：全局段。
- `[TechnoType]`：单位类型段，载入技能与面板引用。
- `[CommandSet]`、`[CommandButton]`：面板与按钮定义。
- `[SkillXxx]`：技能定义。
- `[EffectXxx]` 的 Skill 效果器：写在 AE 段里的技能操作。

每条配置统一写成：

```text
键=默认值 ; 作用；其他可用值：值=含义；值=含义
```

只有一个可用值，或语义是引用其他键时，直接写该值或引用对象，不写省略式引用。

```text
<Stage> = Windup / Channel / Cast
<X>     = 1..63
<N>     = 1..32
空      = 不写、留空
```

## 目录

1. General（全局配置）
2. 单位类型（TechnoType）
3. CommandSet
4. CommandButton
5. Skill
   - 5.1 基础与选择
   - 5.2 目标过滤
   - 5.3 目标限制
   - 5.4 费用、冷却、充能
   - 5.5 可用性
   - 5.6 阶段
   - 5.7 阶段效果
   - 5.8 阶段效果设置
   - 5.9 预览
   - 5.10 接续与施法队列
   - 5.11 点击点与 FireOnce
   - 5.12 连发、光标与反馈
   - 5.13 自动施法
   - 5.14 Production
   - 5.15 Factory
6. AE：Skill 效果器

## 一、General（全局配置）

### [General]

施法队列是单位级资源：每个施法者一份，队列里可以混排不同技能的条目，点击入队与接续技能共用同一份容量。

```ini
QueueLimit=5 ; 每个施法者施法队列的容量，按待执行次数计，所有技能共用这份容量；其他可用值：0=关闭队列，点击不再入队、接续技能也不再排入；正整数=队列最多容纳的次数
```

队列满时，只有队列里已有本技能条目，新的点击才会覆盖本技能的下一条（覆盖位置在本技能的条目之间轮转）；队列里没有本技能条目时，这次点击直接作废。接续技能按 `Skill.Next.Count` 占容量，剩余容量不足时按剩余容量截断，剩余容量为 0 时接续链在这里断开。

### [SkillUI]

面板的按钮宽高、间距、列数与可见窗口都由各套 Set 自己的 `UI.*` 与同名组段的设置决定，本段只提供本地面板的循环键。

```ini
UI.FocusKey=192 ; 循环本地面板的按键，值为虚拟键码，按下沿触发一次；其他可用值：1..255=虚拟键码，192 即 ~ 键，越界夹到该范围
```

多个本地面板同时存在时只显示优先级最高的一个，按 `UI.FocusKey` 在这些面板之间循环；切换选中单位后回到优先级最高的那个。全局面板始终显示，不参与循环。

## 二、单位类型（TechnoType）

技能与面板都挂在单位类型上：`Skills=` 决定这个类型能释放什么，`UI.CommandSets=` 决定它出现在哪些面板里。两处都是引用即注册——段名第一次被引用时读取并登记，段名比较不区分大小写与首尾空格，同一段名只登记一份。

```ini
Skills= ; 该类型拥有的技能段名列表，逗号分隔；空=该类型没有任何技能；其他可用值：技能段名=引用该技能定义并让该类型拥有它
UI.CommandSets= ; 该类型绑定的顶层 CommandSet 段名列表，逗号分隔；空=该类型不参与任何技能面板；其他可用值：CommandSet 段名=引用该面板定义，多套 Set 按 UI.Group 归并到同一块面板
```

技能段要能被当成技能，段内至少要有 `Skill.Name`、`Skill.Type`、`Skill.Cast.AttachEffects`、`Skill.Cast.Weapon` 之一，四者都没有时该段读不出来，引用了也不报错、只是不产生技能。CommandSet 段要能被当成面板，段内至少要有 `UI.Buttons`、`UI.Slot1`、`UI.Layout`、`UI.Collect`、`UI.CollectTags`、`UI.OverrideOriginal` 之一。按钮只在单位确实拥有对应技能、且技能当前可见时才出现，单位类型写了技能不等于按钮一定在。

面板成员的条件是单位存活、不在 limbo、属于当前玩家。本地面板还要求单位在当前选中列表里；全局面板只收在该面板里至少有一个可见按钮的单位。附加效果可以在运行时给单位授予技能与面板，被授予的技能与面板会和单位类型绑定的技能与面板一起进同一个组。

## 三、CommandSet

一块面板的身份是 `UI.Group`：同一个组的 Set 汇入同一块面板，不同组各成面板；组名比较不区分大小写与首尾空格。组内同一时刻只有一套 Set 作为 base，取 `UI.Priority` 最大者，同优先级时优先 `UI.StackMode=Add` 的那套；其余 Set 只在 base 的 `UI.StackMode=Add` 或 `UI.Combine=Yes` 时参与。组里的 Set 来自单位类型的 `UI.CommandSets=` 引用与运行时授予。

```ini
UI.Group= ; 面板分组键，引用组名（面板身份）；空=落入默认组 THISPANELISBLESSEDBYKENOSIS，所有不写 UI.Group 的 Set 共用一块面板；其他可用值：任意组名=同一组名并进同一块面板，该名字同时就是承载整组设置的同名组段的段名
UI.IsGlobal=No ; 该 Set 属于哪类面板；其他可用值：Yes=全局面板，成员取当前玩家所有拥有可见按钮的单位，始终显示且不参与循环；No=本地面板，成员只取当前选中的单位，同一时刻只显示一个本地面板
UI.Priority=0 ; 组优先级，取组内各 Set 的最大值，决定本地面板的显示顺序与 base 的选取；其他可用值：任意整数=优先级，数值大者优先，同值优先 StackMode=Add 的 Set
UI.Combine=No ; 是否把其余 Set 的按钮填进 base 的空槽，与 StackMode=Add 同时开时按合并处理；其他可用值：Yes=全部按钮按槽号排成网格，base 的 UI.SlotN 先占槽、base 的 UI.Buttons 顺序补最小空槽、其余 Set 填剩余空槽；No=面板只显示 base 这一套
UI.StackMode=Replace ; 多套 Set 的接续方式；其他可用值：Replace=只显示 base 这一套；Add=其余 Set 依次接在上一套最后一个按钮的位置上，按优先级从高到低接续
UI.StackOffset=0,0 ; StackMode=Add 时本套 Set 的起点偏移（像素，X,Y），默认 0,0 会与上一套最后一个按钮重合；其他可用值：整数对=相对上一套最后一个按钮的偏移，续行常用 0,52 这类值
UI.Buttons= ; 本套 Set 的顺序按钮列表，逗号分隔，引用 CommandButton 段名（按钮）；空=没有顺序按钮；其他可用值：CommandButton 段名列表=按书写顺序出按钮，与 UI.SlotN 同时写时两批都进面板，同一按钮在组内只出现一次
UI.Slot<N>= ; 第 N 槽（N=1..32）的候选按钮列表，逗号分隔，引用 CommandButton 段名（按钮）；空=该槽不出按钮；其他可用值：CommandButton 段名列表=按顺序取第一个未隐藏的候选，只有会变灰的候选时取第一个，同一槽只出一个按钮
```

槽位决定按钮在面板里的顺序，合并时还决定它落在第几格；槽位不改变 base 与堆叠的判定，一块面板最多 32 个按钮。`UI.Combine=Yes` 时 base 的槽位先占位，即使该槽的按钮当前被隐藏也不让位，其余 Set 只填剩下的空槽。

按钮的排布与整块面板的落点分开处理：先按按钮实际占用测出整块面板，再按 base 的屏幕锚点与偏移落位，所以多段堆叠、合并与 Collector 面板都能按外接框对齐。

```ini
UI.Anchor=Screen ; 面板定位方式；其他可用值：Screen=按 UI.ScreenAnchor 与 UI.X/UI.Y 定位；Unit=跟随代表单位的屏幕位置加 UI.X/UI.Y 偏移，只对本地面板生效，全局面板写了回退 Screen
UI.ScreenAnchor=BottomRight ; 屏幕锚点，上沿类锚点整体下移 8 像素；其他可用值：TopLeft、TopRight、BottomLeft、BottomRight、TopCenter、BottomCenter、MiddleLeft、LeftMiddle=对应屏幕角与边中点，其余写法面板不显示
UI.X=-8 ; 水平偏移（像素），加在锚点坐标或代表单位屏幕坐标上；其他可用值：任意整数=像素偏移
UI.Y=-8 ; 垂直偏移（像素），加在锚点坐标或代表单位屏幕坐标上；其他可用值：任意整数=像素偏移
UI.Layout=Grid ; 普通堆叠布局下本套按钮的排布方式，Collector 与合并面板固定用网格；其他可用值：Grid=按 UI.Columns 换行的网格；Horizontal=单行；Vertical=单列
UI.Columns=0 ; 每行按钮数；其他可用值：0=按按钮数单行排列；正整数=每行按钮数，Collector 与合并面板夹到 1..32
UI.ButtonWidth=60 ; 本套按钮宽度（像素）；其他可用值：16..128=实际宽度，越界夹到边界
UI.ButtonHeight=48 ; 本套按钮高度（像素）；其他可用值：16..128=实际高度，越界夹到边界
UI.Spacing=4 ; 本套按钮间距（像素）；其他可用值：0..32=实际间距，越界夹到边界
UI.Background= ; 面板底板 SHP，取第 0 帧，只有 base Set 的值生效；空=不画底板，悬浮面板用纯色深底加灰边；其他可用值：SHP 文件名=按 UI.Palette 绘制底板
UI.Palette= ; 底板 SHP 的调色板，引用调色板名（绘图调色板）；空=引用 PALETTE.PAL（原版默认调色板）；其他可用值：调色板名=按该调色板绘制底板
UI.Cloak=gclock2.shp ; 进度时钟遮罩 SHP，按面板 base Set 读取，引用 SHP 文件名（时钟图）；空 或 加载失败=不画时钟；其他可用值：SHP 文件名=至少 2 帧，按冷却或生产的剩余比例切帧
UI.Darken=darken.shp ; 变灰遮罩 SHP，按面板 base Set 读取，引用 SHP 文件名（变灰图）；空 或 加载失败=不画遮罩；其他可用值：SHP 文件名=技能不可释放或充能为 0 时盖在按钮上
```

单位锚点跟随代表单位：代表单位是当前选中列表里第一个属于该组的单位，没有选中成员时回退到该组的焦点成员；面板每帧按代表单位的屏幕位置平移，并整块夹在视口内、四周留 4 像素。

Collector 只改变按钮来源，不改变组身份：`UI.Collect=Yes` 的 Set 不自带按钮表，改为扫描全部已注册按钮，只收 `UI.Action=CastSkill` 且技能有效的按钮，标签命中 `UI.CollectTags`（为空即全收），按 `UI.CollectPriority` 从大到小排序，同优先级按按钮段名排序；面板成员里至少有一个单位能看到该按钮才收进面板。Collector 要在组内生效（作为 base，或被 base 的 `UI.StackMode=Add`/`UI.Combine=Yes` 纳入）才接管按钮来源，它自己的 `UI.Buttons` 与 `UI.SlotN` 不参与，面板的按钮也全部来自收集结果、不再取组内其余 Set 的按钮表。

```ini
UI.Collect=No ; 是否把该 Set 变成 Collector；其他可用值：Yes=按钮表改为扫描已注册按钮并按 UI.CollectTags 收集 CastSkill 按钮；No=按自身 UI.Buttons 与 UI.SlotN 出按钮
UI.CollectTags= ; Collector 收集的标签，逗号分隔、不区分大小写；空=收集全部匹配的 CastSkill 按钮；其他可用值：标签列表=只收 UI.Tags 与其中任意一项命中的按钮
```

悬浮面板的可见窗口由下面四个键控制，超出窗口的按钮不画；这四个键不认普通 Set 上的值：面板是 Collector 时取 Collector 的值，Collector 没有设置（0 或 None）时改用同名组段的设置。

原版侧栏接管由 `UI.OverrideOriginal` 打开：只要有一块 Collector 或一个已读取的组段写了 Yes，原版 cameo 就整体停画（四页一起）；开了接管的组，其全局面板排进侧栏槽位。只有全局面板能进侧栏，组里出现非全局 Set 时整组回退为悬浮；没有能进侧栏的全局面板时侧栏会空着，打开接管前先确认组里确实有全局面板。接管状态下只摆当前页的槽位（两列、列距 64、行高 50），只排 CastSkill 按钮，滚轮在侧栏上时翻当前页的起始行。

```ini
UI.MaxRows=0 ; 悬浮面板可见窗口的最大行数，只有 Collector 或同名组段上的值参与，接管原版侧栏时不生效；其他可用值：0=不裁剪；正整数=最多显示的行数
UI.MaxColumns=0 ; 悬浮面板可见窗口的最大列数，只有 Collector 或同名组段上的值参与，接管原版侧栏时不生效；其他可用值：0=不裁剪；正整数=最多显示的列数
UI.ScrollMode=None ; 悬浮面板的滚轮方向，Collector 上的值优先、其次是同名组段，接管原版侧栏时不生效；其他可用值：None=不滚动；Rows=按行滚动；Columns=按列滚动
UI.ScrollStep=1 ; 滚轮每格滚动的行数或列数；其他可用值：正整数=每次滚动的行/列数，最小 1
UI.OverrideOriginal=No ; 是否把本组的面板排进原版侧栏，只有 Collector 或同名组段上写才生效；其他可用值：Yes=原版 cameo 停画，本组全局面板占用侧栏槽位；No=面板按 UI.Anchor 悬浮
UI.OriginalTab=-1 ; 面板排进侧栏时落在第几页，按钮的 UI.OverrideGoTo 优先、其次是 Collector 的值、再次是同名组段的值；其他可用值：0..3=指定页；-1=跟随原版当前页；STRUCTURES、TECH、POWER、RESOURCE、INFRASTRUCTURE、DONTCARE=第 0 页；DEFENSES、COMBAT=第 1 页；INFANTRY=第 2 页；UNITS、AIRCRAFT=第 3 页；其余写法=-1
```

与 `UI.Group` 同名的组段承载整组设置：只有某个 Set 的 `UI.Group` 指向它时才会被读取，段内至少要有 `UI.OverrideOriginal`、`UI.OriginalTab`、`UI.MaxRows`、`UI.MaxColumns`、`UI.ScrollMode`、`UI.ScrollStep` 之一，段名就是组名，段内再写 `UI.Group` 会被忽略。选页与可见窗口都先取面板实际采用的 Collector，Collector 没写时才用组段的值；组段的 `UI.OverrideOriginal` 直接对该组所有全局面板生效。同一个组不能同时注册本地面板与全局面板，后注册的一方创建失败，那批单位不进这个组，所以全局面板要用独立的 `UI.Group`。

## 四、CommandButton

按钮是独立段：一个按钮绑定一次施法或一次面板跳转，图标、提示、热键与出现条件都在按钮上，技能定义本身不带图标。段内至少要有 `UI.Action`、`UI.Skill`、`UI.Icon`、`UI.IconPCX`、`UI.UIName`、`UI.Text` 之一，否则整段不注册；SHP 图标固定按 CAMEO_PAL 绘制，PCX 图标按按钮尺寸铺开。

```ini
UI.Action=CastSkill ; 按钮触发的动作；其他可用值：CastSkill=释放 UI.Skill 绑定的技能；OpenSet=把 UI.CommandSet 指向的面板压入本地覆盖栈；Back=弹出覆盖栈最上面一层；Cancel=清空覆盖栈；Nothing=只显示图标与提示、不响应点击；ChannelTogglePause 与 ChannelCancel=按 Nothing 处理；其余写法=按 CastSkill
UI.Skill= ; CastSkill 绑定的技能段名，引用技能段名（要释放的技能）；空=CastSkill 按钮不出现；其他可用值：技能段名=注册按钮时同时登记该技能定义，单位仍需在 Skills= 里拥有它才会显示按钮
UI.CommandSet= ; OpenSet 打开的面板段名，引用 CommandSet 段名（要打开的面板）；空=该 OpenSet 按钮不出现；其他可用值：CommandSet 段名=点击后压入本地覆盖栈，重复点击不重复入栈，指向全局面板时忽略
UI.Tags= ; 供 Collector 收集的标签，逗号分隔、不区分大小写；空=不带标签；其他可用值：标签列表=与 UI.CollectTags 有交集即被收集，写了 UI.Tags 的段即使没有被任何 Set 引用也会被登记
UI.CollectPriority=0 ; Collector 内的排序优先级，降序排列，同优先级按按钮段名排序；其他可用值：任意整数=优先级
UI.Icon= ; 按钮图标的 SHP 文件名，固定用 CAMEO_PAL 绘制；空=改用 UI.IconPCX；其他可用值：SHP 文件名=取 UI.IconFrame 指定的帧
UI.IconFrame=0 ; UI.Icon 使用的帧号；其他可用值：0 及以上=该 SHP 的帧索引
UI.IconPCX= ; 按钮图标的 PCX 文件名，只在没有 SHP 图标时使用；空=没有图标，按钮只画底色；其他可用值：PCX 文件名=按按钮尺寸铺开该图
UI.UIName= ; 提示文本的 CSF 字符串名，引用 CSF 键名（提示字符串）；空=改用 UI.Text；其他可用值：CSF 键名=按该键取字符串，取不到时继续回退
UI.Text= ; 提示文本的直接文本，在 UI.UIName 取不到字符串时使用；空=回退到技能名，再回退到按钮段名；其他可用值：任意文本=直接显示
UI.Hotkey= ; 按钮热键，按下沿触发一次，只对当前激活面板里的按钮生效；空=无热键；其他可用值：A-Z、0-9、F1-F12、Space、Tab、Enter、Esc=对应按键
UI.RequireAE= ; 按钮出现所需的 AE 名列表，逗号分隔、不区分大小写；空=不要求 AE；其他可用值：AE 名列表=面板成员里要有单位满足这些 AE 才显示按钮
UI.RequireMark= ; 按钮出现所需的 AE mark 列表，逗号分隔、不区分大小写；空=不要求 mark；其他可用值：mark 名列表=面板成员里要有单位满足这些 mark 才显示按钮
UI.RequireMode=All ; UI.RequireAE 与 UI.RequireMark 的组合方式；其他可用值：All=AE 全有且 mark 全有；Any=AE 或 mark 命中任意一个即可
UI.OnFail=Hide ; UI.RequireAE 与 UI.RequireMark 不满足时按钮的去向；其他可用值：Hide=按钮不出现在面板；Disable=按钮照常列出，不做额外变灰
UI.OverrideGoTo=-1 ; 该按钮排进原版侧栏时强制所在的页，优先于 Collector 与同名组段的设置；其他可用值：0..3=指定页；-1=跟随 Collector 与同名组段；STRUCTURES、TECH、POWER、RESOURCE、INFRASTRUCTURE、DONTCARE=第 0 页；DEFENSES、COMBAT=第 1 页；INFANTRY=第 2 页；UNITS、AIRCRAFT=第 3 页；其余写法=-1
```

CastSkill 按钮的可见性由技能决定：面板作用域里至少一个单位拥有该技能、且该技能当前可见，按钮才进面板；这些单位都不可释放时按钮变灰，变灰的 CastSkill 按钮左键不响应。按钮上的 `UI.RequireAE`、`UI.RequireMark` 只决定按钮列不列出来，不参与变灰。非 CastSkill 按钮（`OpenSet`、`Back`、`Cancel`、`Nothing`）不绑定技能，按动作类型决定是否可见。

覆盖栈只作用于本地面板：`OpenSet` 压一层并把该 Set 所属的组重建，`Back` 弹一层，`Cancel` 清空；目标为全局面板时 `OpenSet` 忽略。提示文本取 `UI.UIName` 解析出的 CSF 字符串，取不到时用 `UI.Text`，再取不到用技能名，最后用按钮段名；CastSkill 按钮需要资金时在提示末尾追加一行资金费用。右键对生产技能做暂停与撤销，对写了 `Skill.AutoCast=Yes` 的技能切换自动施法开关，其余技能右键不响应。

## 五、Skill

一个技能就是 Rules 里的一个段，段名就是它的身份，单位类型在自己的技能列表里写这个段名来拥有它。技能段读的键分成五组：基础与选择、目标过滤、目标限制、费用冷却充能、可用性。

### 5.1 基础与选择

这一组决定技能叫什么、属于哪一类、由谁出手、够不够得着。

```ini
Skill.Name=段名 ; 技能名，未写或写空时用段名，按钮提示在界面名与按钮文本都为空时回退到它，按名字中断引导时也按它匹配；其他可用值：任意文本=自定义名称
Skill.Description=空 ; 技能说明文本，只作配置记录，不进入按钮文字、提示与任何判定；其他可用值：任意文本=只在段里留档
Skill.Marks=空 ; 技能自身的标记列表，只用于按标记中断正在引导的技能；其他可用值：标记名列表=供打断引导的标记名单匹配，不参与选目标
Skill.Type=Self ; 技能类型；其他可用值：Self=自身技能，点按钮直接对自己释放；Target=目标技能，点按钮后选单位或地面格；Production=生产技能，下单读条，完成后进入待用或直接结算；Factory=工厂技能，下单读条，完成后直接出厂；Ground=与 Target 相同，且允许点地面格的开关默认打开；Object=与 Target 相同
Skill.SelectCaster=All ; 一次点击派几个施法者出手；其他可用值：All=所有满足条件的施法者一起出手；Nearest=只派一个，目标技能取离目标最近的，生产与工厂技能取该队列剩余生产时间最短的
Skill.Range=0 ; 施法距离（格），按施法者到目标格的平面距离比较，超出时只有可移动单位会靠近；其他可用值：正整数=射程格数，距离不超过射程算够得着；GLOBAL=全图，不做距离判定；0=不限制距离；负数=与 0 相同
Skill.MinRange=0 ; 最小施法距离（格），只在 Skill.Range 大于 0 时参与判定，目标比它近时先退到它之外再施法；其他可用值：正整数=最小距离，太近要后退；0=不检查；负数=不检查
Skill.ApproachTarget=No ; 超出射程时用哪种方式接近，只对点选对象目标生效；其他可用值：Yes=交给引擎的接近流程；No=用攻击任务接近
Skill.OpportunityFire=No ; 接近途中进入射程后是否立刻施法；其他可用值：Yes=进入射程立刻结算，不打断移动；No=先停步再施法
Skill.SetTarget=No ; 每个阶段开始时是否把本次目标写进施法者的攻击目标并转入攻击状态，阶段里没写同名键时按它执行，只对目标技能读取；其他可用值：Yes=写入并转入攻击；No=不写，也不清掉原有目标
```

距离判定只在射程大于 0 时发生：射程写 0 或 GLOBAL 的技能不比较距离，也不会因为目标太远而失败，最小射程同时失效。

接近顺序固定：先看是否小于最小射程，太近就先后退到最小射程之外，再判断是否超出射程。不能移动的单位不会靠近也不会后退，直接判失败。

施法者池每次点击都重新解析：已经死亡、在场外、正在施法、冷却未结束、充能不足、前置不满足、付不起费用的单位会被剔除；池里还有可用单位，这次瞄准就继续。开启施法队列后，挑最近一个时先比该技能已排入队列的条数，再比距离。

### 5.2 目标过滤

这一组只在目标技能（含 Ground、Object）里读取，自身、生产、工厂技能写了不生效。它回答两件事：什么能当目标，点到自己怎么处理。

```ini
Skill.Target.AllowGround=No ; 是否允许把地面格当作目标，技能类型写 Ground 时默认 Yes；其他可用值：Yes=允许点地面格；No=只能点单位与建筑
Skill.Target.AllowAir=Yes ; 是否允许以空中单位为目标；其他可用值：Yes=空中单位可选；No=空中单位不可选
Skill.Target.AllowGroundTarget=Yes ; 是否允许以地面单位为目标；其他可用值：Yes=地面单位可选；No=地面单位不可选
Skill.UseOnSelf=No ; 点到施法者本人（本次瞄准池或当前选中集合里的单位）时怎么处理，带建筑效果的技能不走这一项；其他可用值：Yes=以该单位为对象目标继续施法，仍要过目标过滤；No=吞掉这次点击，不施法也不退出瞄准
Skill.Target.AffectTypes=空 ; 可作为目标的类型白名单，按类型 ID 精确匹配并区分大小写；其他可用值：类型名列表=只接受名单内的类型；空=不限制
Skill.Target.NotAffectTypes=空 ; 不可作为目标的类型黑名单，优先于白名单；其他可用值：类型名列表=名单内类型不可选；空=不限制
Skill.Target.OnlyAffectMarks=空 ; 目标必须携带的标记白名单；其他可用值：标记名列表=命中其中任意一个即可；空=不限制
Skill.Target.NotAffectMarks=空 ; 目标不能携带的标记黑名单；其他可用值：标记名列表=一个都不能命中，目标没有任何标记时通过；空=不限制
Skill.Target.AffectsOwner=Yes ; 同阵营自己的单位是否可选，与友军项同时写时以本项为准；其他可用值：Yes=可选；No=不可选
Skill.Target.AffectsAllies=Yes ; 友军是否可选，写本项会同时把同阵营项设成同一个值；其他可用值：Yes=可选；No=不可选
Skill.Target.AffectsEnemies=Yes ; 敌军是否可选；其他可用值：Yes=可选；No=不可选
Skill.Target.AffectsCivilian=Yes ; 平民是否可选，平民指无主、已战败、没有阵营类型或多人被动阵营；其他可用值：Yes=可选；No=不可选
Skill.Target.AffectBuilding=Yes ; 建筑这一类目标是否可选；其他可用值：Yes=可选；No=不可选
Skill.Target.AffectInfantry=Yes ; 步兵这一类目标是否可选；其他可用值：Yes=可选；No=不可选
Skill.Target.AffectUnit=Yes ; 载具这一类目标是否可选；其他可用值：Yes=可选；No=不可选
Skill.Target.AffectAircraft=Yes ; 飞机这一类目标是否可选；其他可用值：Yes=可选；No=不可选
Skill.Versus=1,1,1,1,1,1,1,1,1,1,1 ; 11 个原版护甲的目标开关，依次是 None、Flak、Plate、Light、Medium、Heavy、Wood、Steel、Concrete、Special_1、Special_2；其他可用值：1=该护甲的目标可选；0=不可选；写少了缺项按 1，多写忽略，非 0 一律按 1
Skill.Versus.<护甲名>=1 ; 自定义护甲的目标开关，护甲名取护甲表里声明过的名字；其他可用值：1=该护甲的目标可选；0=不可选；名字对不上整行不生效
```

对象目标的判定顺序：活着且不在场外；目标格通过地形与遮挡检查；空中目标看允许空中、地面目标看允许地面单位；阵营；分类开关；类型名单；护甲开关；标记。

带建筑效果的技能只接受建筑目标：跳过空中/地面开关与护甲，只按阵营、分类、类型名单、标记判。带归属转移的技能按普通对象目标判。

点空地只有允许点地面格时才是合法目标；格子里是树这类非单位物体时按空地处理。名单里只写 None 等同于清空。

阵营判定顺序：同一阵营取同阵营开关，平民取平民开关，盟友取友军开关，其余取敌军开关。

段内武器真正开火前会按同一套规则再复核一次目标，不合规就跳过这次开火。

### 5.3 目标限制

这一组是独立于射程的额外门槛：不看射程，也不会因为射程写成全图而被跳过。每条限制自带范围参数，与射程各算各的。

```ini
Skill.SubjectToCliffs=No ; 施法者到目标格的直线路径上有悬崖时是否禁止施法；其他可用值：Yes=有悬崖不可施法；No=不看悬崖
Skill.SubjectToWalls=No ; 施法者到目标格的直线路径上有墙时是否禁止施法；其他可用值：Yes=有墙不可施法；No=不看墙
Skill.NotAffectLands=空 ; 禁止作为目标格的地形名单，逗号分隔；空=不限制地形；其他可用值：地形名列表=名单内地形不可作为目标，可取 Clear、Road、Water、Rock、Wall、Tiberium、Beach、Rough、Ice、Railroad、Tunnel、Weeds
Skill.DesignatorRange=不写 ; 目标格附近必须有引导单位的检查范围，只有写了才启用；其他可用值：0=只检查目标格；正整数=目标格周围 N 格；负数=不检查；不写=不检查
Skill.Designators=空 ; 算作引导单位的类型名单，按类型 ID 精确匹配并区分大小写；其他可用值：类型名列表=名单内类型才算引导单位；空=没有引导单位，未开放任意类型时一律不可施法
Skill.AnyDesignator=No ; 是否不限制引导单位类型；其他可用值：Yes=任意单位都算引导单位，仍受引导阵营筛选；No=只认引导类型名单
Skill.Designator.Houses=owner ; 引导单位的阵营筛选，逗号分隔可写多个，写空等于名单为空；其他可用值：owner=同阵营；allies=同阵营与盟友；team=只算盟友不含自己；enemy=非盟友且非中立；neutral=中立阵营
Skill.InhibitorRange=不写 ; 目标格附近抑制单位的检查范围，只有写了才启用；其他可用值：0=只检查目标格；正整数=目标格周围 N 格；负数=不检查；不写=不检查
Skill.Inhibitors=空 ; 算作抑制单位的类型名单，按类型 ID 精确匹配并区分大小写；其他可用值：类型名列表=名单内类型才算抑制单位；空=名单为空，未开放任意类型时这条限制永远不通过
Skill.AnyInhibitor=No ; 是否不限制抑制单位类型；其他可用值：Yes=任意单位都算抑制单位，仍受抑制阵营筛选；No=只认抑制类型名单
Skill.Inhibitor.Houses=enemy ; 抑制单位的阵营筛选，逗号分隔可写多个，写空等于名单为空；其他可用值：owner=同阵营；allies=同阵营与盟友；team=只算盟友不含自己；enemy=非盟友且非中立；neutral=中立阵营
Skill.Adjacent=不写 ; 目标格附近必须有我方基地节点的检查范围，只有写了才启用；其他可用值：0=只认目标格上的基地节点；正整数=以目标格为中心、上下左右各 N 格的正方形；负数=不检查；不写=不检查
```

引导单位：存活、血量大于 0、不在场外、未停用、阵营匹配、类型匹配、落在检查范围内，满足任意一个就通过。

抑制单位：条件与引导相同，另外建筑必须通电；找到一个抑制单位就不允许施法。

名单为空又没有开放任意类型时，引导与抑制这两条限制都不通过。阵营名单写空或写错时结果不同：引导永远不通过，抑制永远通过，因为没有单位能被算作抑制单位。

基地节点：来源是标了基地节点的单位，替身要显式允许当基地节点才参与；归属与施法者相同，或可为他方建造且与施法者盟友。

目标格取法与放置预览一致：先取光标所在格，取不到按点击解析，再取不到按鼠标位置换算。

瞄准与放置预览不通过时，光标切到不可施法光标；预览结果按「技能 + 格子」缓存 15 帧，同一格连续轮询不重算；点击施法或落建筑时强制重算，不通过就拒绝。

### 5.4 费用、冷却、充能

技能有三个独立资源维度：付多少、多久能再放、能存几发。

```ini
Skill.Cost.Money=0 ; 资金费用，正数扣款，负数返还且不受付得起限制；其他可用值：正整数=扣该金额；负整数=直接加钱；DYNAMIC=按要产出的建筑或单位的造价乘本阵营造价倍率计价
Skill.Cost.Health=0 ; 生命费用，正数要求当前生命严格高于该值再扣掉，负数治疗；其他可用值：正整数=扣该生命值且不会扣到死；负整数=回复该生命值，最多回满；0=不花生命
Skill.Cost.Ammo=0 ; 弹药费用，正数扣发并立即开始装填；其他可用值：正整数=扣该发数，要求类型本身带弹药且当前弹药足够；0=不花弹药；负数=不生效
Skill.Cost.Counter=空 ; 附加效果计数器名，只在 Skill.Cost.CounterMark 为空时生效；其他可用值：计数器名=读施法者身上该计数器的数量
Skill.Cost.CounterMark=空 ; 附加效果计数器名单，非空时忽略 Skill.Cost.Counter；其他可用值：计数器名列表=按名单逐个判定与扣减
Skill.Cost.CounterGate=AND ; 多个计数器的判定方式；其他可用值：AND=每个都够才扣；OR=任意一个够就扣，只扣命中的第一个
Skill.Cost.CounterAmount=1 ; 与 Skill.Cost.CounterMark 对齐的数量；其他可用值：正整数列表=逐项对应数量，写少了缺项按第一项；0=数量要求为 0，但计数器本身仍然必须存在
Skill.InitialCooldown=0 ; 技能获得时写入的初始冷却帧数；其他可用值：正整数=该帧数；0=无初始冷却；负数按 0
Skill.Cooldown=0 ; 每次支付后写入的冷却帧数，每逻辑帧减 1；其他可用值：正整数=冷却帧数；0=不冷却；负数按 0
Skill.MaxCharges=0 ; 最大充能数，决定能存几发，同时限制生产订单数；其他可用值：正整数=充能上限；0=不启用充能，也不限制订单
Skill.InitialCharges=空 ; 初始充能，未写时等于最大充能，超过上限夹到上限；其他可用值：0 到最大充能=初始点数
Skill.ChargeTime=0 ; 每回 1 点充能需要的帧数；其他可用值：正整数=每该帧数回 1 点，回满即停；0=永不自动回复
```

一次施法只结算一次费用：任何一项不够就整次不扣、施法失败，按钮同时显示为不可用。扣减顺序固定为资金、生命、弹药、计数器、充能、冷却。

扣费时机：没有前摇的技能在起手通过后、进入引导前结算；有前摇的技能在前摇结算完、进入引导前结算。前摇被打断或取消时，这一次不扣费。

生产与工厂技能在下单时按付款方式结算资金：一次付清，或按读条进度逐帧扣，付不起转缺资金暂停，资金恢复后自动续上。

冷却写 0 表示不冷却；冷却未结束时不能再施法。生产与工厂技能不把冷却当下单门槛，能否下单只看前置、费用与剩余充能。

充能上限同时限制生产：就绪数、排队数与正在读条的那一单加起来达到当前充能数就拒绝下单，充能为 0 时也不能下单。

普通技能每次支付扣 1 点充能。生产与工厂技能支付时不扣充能，改在接续就绪被取走、或建筑放置成功时扣 1 点；工厂技能既不产生就绪也不放置，只把充能当订单上限用。

冷却与充能每逻辑帧推进，单位在场外时同样推进。

### 5.5 可用性

这一组决定按钮出不出现、灰不灰，以及要求施法者身上带什么。

```ini
Skill.Default=Available ; 没有任何隐藏或变灰条件命中时的兜底状态；其他可用值：Available=正常可用；Disable=默认就变灰；Hide=默认不出现
Skill.Prerequisite=空 ; 出现前置，同一组里全部满足才通过，不通过按隐藏处理；其他可用值：建筑段名或通用前置列表=全部满足才通过；空=无前置
Skill.Prerequisite.Lists=0 ; 额外前置组数，总组数为该值加 1，任意一组全满足即通过；其他可用值：正整数=额外组数；0=只有一组
Skill.Prerequisite.ListN=空 ; 第 N 组前置，N 从 0 开始按连续编号写，只有编号不超过额外组数的才读取，写了就覆盖同编号那一组；其他可用值：建筑段名或通用前置列表=全部满足该组即通过
Skill.PrerequisiteOverride=空 ; 拥有其中任意一个就跳过全部前置组；其他可用值：建筑段名或通用前置列表=命中即通过
Skill.Prerequisite.Negative=空 ; 拥有其中任意一个就直接隐藏，先于跳过判定；其他可用值：建筑段名或通用前置列表=命中即隐藏
Skill.RequireAE=空 ; 施法者必须具备的附加效果名；其他可用值：效果名列表=按判定方式核对，默认方式下要全部具备；空=不要求
Skill.RequireMark=空 ; 施法者必须具备的标记名；其他可用值：标记名列表=按判定方式核对，默认方式下要全部具备；空=不要求
Skill.RequireMode=All ; 附加效果与标记的判定方式；其他可用值：All=效果全有且标记全有；Any=效果或标记命中任意一个即可
Skill.OnFail=Hide ; 附加效果与标记要求不满足时的表现，只作用于这两项要求；其他可用值：Hide=按钮不出现；Disable=按钮出现但变灰
Skill.Hide.WithTech=空 ; 阵营科技全部具备时隐藏；其他可用值：科技名列表=全部具备才命中；空=不启用
Skill.Hide.WithoutTech=空 ; 阵营科技一个都不具备时隐藏；其他可用值：科技名列表=一个都没有才命中；空=不启用
Skill.Hide.WithPrerequisite=空 ; 阵营当前拥有这些类型时隐藏，算的是拥有总数，含未完工与不在场；其他可用值：类型名列表=全部拥有才命中；空=不启用
Skill.Hide.WithoutPrerequisite=空 ; 阵营当前不拥有这些类型时隐藏；其他可用值：类型名列表=全部都不拥有才命中；空=不启用
Skill.Hide.WithOwnedTypes=空 ; 这些类型在场数量分别达到阈值时隐藏；其他可用值：类型名列表=全部达到阈值才命中；空=不启用
Skill.Hide.WithOwnedTypesNums=空 ; Skill.Hide.WithOwnedTypes 的阈值列表，逐项对齐；其他可用值：正整数列表=逐项阈值，缺项按 1，0 与负数按 1
Skill.Hide.WithoutOwnedTypes=空 ; 这些类型在场数量分别低于阈值时隐藏；其他可用值：类型名列表=全部低于阈值才命中；空=不启用
Skill.Hide.WithoutOwnedTypesNums=空 ; Skill.Hide.WithoutOwnedTypes 的阈值列表，逐项对齐；其他可用值：正整数列表=逐项阈值，缺项按 1，0 与负数按 1
Skill.Hide.WithAttachEffects=空 ; 施法者身上全部具备这些附加效果时隐藏；其他可用值：效果名列表=全部具备才命中；空=不启用
Skill.Hide.WithoutAttachEffects=空 ; 施法者身上一个都没有这些附加效果时隐藏；其他可用值：效果名列表=一个都没有才命中；空=不启用
Skill.Hide.WithMarks=空 ; 施法者身上全部具备这些标记时隐藏；其他可用值：标记名列表=全部具备才命中；空=不启用
Skill.Hide.WithoutMarks=空 ; 施法者身上一个都没有这些标记时隐藏；其他可用值：标记名列表=一个都没有才命中；空=不启用
Skill.Hide.BelowVeteran=No ; 等级低于老兵时是否隐藏；其他可用值：Yes=只有精英单位命中隐藏；No=不按等级隐藏
Skill.Hide.BelowElite=No ; 等级低于精英时是否隐藏；其他可用值：Yes=没有低于精英的等级，永不命中；No=不按等级隐藏
Skill.Disable.WithTech=空 ; 阵营科技全部具备时变灰；其他可用值：科技名列表=全部具备才命中；空=不启用
Skill.Disable.WithoutTech=空 ; 阵营科技一个都不具备时变灰；其他可用值：科技名列表=一个都没有才命中；空=不启用
Skill.Disable.WithPrerequisite=空 ; 阵营当前拥有这些类型时变灰，算的是拥有总数，含未完工与不在场；其他可用值：类型名列表=全部拥有才命中；空=不启用
Skill.Disable.WithoutPrerequisite=空 ; 阵营当前不拥有这些类型时变灰；其他可用值：类型名列表=全部都不拥有才命中；空=不启用
Skill.Disable.WithOwnedTypes=空 ; 这些类型在场数量分别达到阈值时变灰；其他可用值：类型名列表=全部达到阈值才命中；空=不启用
Skill.Disable.WithOwnedTypesNums=空 ; Skill.Disable.WithOwnedTypes 的阈值列表，逐项对齐；其他可用值：正整数列表=逐项阈值，缺项按 1，0 与负数按 1
Skill.Disable.WithoutOwnedTypes=空 ; 这些类型在场数量分别低于阈值时变灰；其他可用值：类型名列表=全部低于阈值才命中；空=不启用
Skill.Disable.WithoutOwnedTypesNums=空 ; Skill.Disable.WithoutOwnedTypes 的阈值列表，逐项对齐；其他可用值：正整数列表=逐项阈值，缺项按 1，0 与负数按 1
Skill.Disable.WithAttachEffects=空 ; 施法者身上全部具备这些附加效果时变灰；其他可用值：效果名列表=全部具备才命中；空=不启用
Skill.Disable.WithoutAttachEffects=空 ; 施法者身上一个都没有这些附加效果时变灰；其他可用值：效果名列表=一个都没有才命中；空=不启用
Skill.Disable.WithMarks=空 ; 施法者身上全部具备这些标记时变灰；其他可用值：标记名列表=全部具备才命中；空=不启用
Skill.Disable.WithoutMarks=空 ; 施法者身上一个都没有这些标记时变灰；其他可用值：标记名列表=一个都没有才命中；空=不启用
Skill.Disable.BelowVeteran=No ; 等级低于老兵时是否变灰；其他可用值：Yes=只有精英单位命中变灰；No=不按等级变灰
Skill.Disable.BelowElite=No ; 等级低于精英时是否变灰；其他可用值：Yes=没有低于精英的等级，永不命中；No=不按等级变灰
```

判定顺序固定：前置不通过就隐藏；隐藏条件命中就隐藏；变灰条件命中就变灰；都没有才落到默认状态。前置不通过一定隐藏，与默认状态无关。隐藏与变灰条件只会把技能隐藏或变灰，不会反过来让它变成可用。

隐藏与变灰条件里，不同项之间是或，同一项内的多个名字是和：带 With 的要全部具备，带 Without 的要全部不具备。

出现前置里可以写建筑段名，也可以写通用前置 POWER、FACTORY、BARRACKS、RADAR、TECH、PROC；升级建筑按核心建筑在场且升级挂在它上面判定；PROC 额外认规则里的备用采矿厂。隐藏与变灰条件里的拥有类型项只认类型名，不认这些通用前置词。

拥有数量分两种口径：带 Prerequisite 的那两项算当前拥有总数（含未完工与不在场），带 OwnedTypes 的那两项只算在场数量。

科技、附加效果、标记的名字比较不区分大小写。拥有数量条件里的类型名解析不到时那一项忽略；前置列表里的类型名解析不到时按未拥有处理。

变灰只让按钮不可点，技能本身仍然存在；隐藏则整个按钮不出现。

### 5.6 阶段

一次施法按前摇、引导、释放三段推进。键名统一写成 `Skill.<Stage>.*`，`<Stage>` 取 `Windup`、`Channel`、`Cast`；三段各自读自己的同名键，任何一段的写法都不会顶替另一段。

```ini
Skill.<Stage>.Duration=0 ; 这一段持续的帧数；其他可用值：0=这一段不占帧，按本节的零时长规则处理；正整数=持续帧数；负数=按 0 处理
Skill.<Stage>.SetTarget= ; 这一段开始时是否把本次目标写进引擎攻击目标；其他可用值：留空=引用 Skill.SetTarget（技能级的目标写入开关）；Yes=写入目标并让单位转入攻击任务；No=不写入，也不清除已有目标
Skill.<Stage>.Seq= ; 步兵的动作帧序列，写法为 起始帧,帧数,朝向倍数；其他可用值：留空=不播动作；起始帧,帧数,朝向倍数=只解析前三段，多写的段忽略，帧数不大于 0 时不播
Skill.<Stage>.StartFrame=0 ; 载具动作的起始帧；其他可用值：0=不播动作；正整数=起始帧，必须同时给出 FramesPerFacing 才播
Skill.<Stage>.FramesPerFacing=0 ; 载具动作每个朝向占用的帧数；其他可用值：0=不播动作；正整数=每个朝向的帧数
Skill.<Stage>.Facings=0 ; 载具动作的朝向数；其他可用值：0=引用类型自身的 Facings（类型也没写时按 8）；正整数=朝向数
Skill.<Stage>.FrameRate=1 ; 每张动作帧停留的帧数；其他可用值：小于 1=按 1；正整数=停留帧数
Skill.<Stage>.Loop=No ; 动作是否循环播放；其他可用值：No=播到最后一帧后停住；Yes=从头循环
```

执行规则：

- 顺序固定为前摇、引导、释放。前摇时长大于 0 时先跑前摇，结束才进引导；引导结束才进释放；某一段为 0 时按下面的零时长规则处理。
- 动作分两套且互不回落：步兵只读 `Seq`，载具只读 `StartFrame` 与 `FramesPerFacing`；建筑与飞机没有动作分支，写动画不生效。
- 步兵进入有正时长的阶段时锁定朝向：有对象目标就朝对象，只有格子就朝格子，无目标则保持进入时朝向；阶段期间每帧强制保持，阶段结束或取消时解除。载具不锁定，仍按引擎规则转向。
- 目标写入是三态：不写、写 -1、写认不出的值都等于继承 `Skill.SetTarget`；Yes 在段开始时写入本次目标（有目标单位就写单位，否则写点击格）并转入攻击任务；No 只表示不写，前面段写过的目标不会被清掉。
- 无目标施法不写引擎目标：自己、生产、以及点到自己身上的释放都不写，段上写 Yes 也不生效。
- 目标跟随只对「对象目标、且没有写 `Skill.Cast.SpawnType`」的技能生效：每帧把落点同步到目标当前位置，目标死亡或进入 Limbo 就清掉攻击目标并取消这次施法。写了生成类型的技能不做这套同步，按最后一次落点继续。
- 前摇结束时先结算这一段的结束效果，再重新校验可用性并支付；校验或支付不过就不进引导，费用不扣，但结束效果已经发生。

零时长：

- 前摇为 0：整段跳过，传送、目标写入、开始与结束钩子、结束结算全都不跑。要让前摇的传送生效，必须给它正时长。
- 引导为 0：仍写目标、仍传送，然后跑开始钩子与结束结算；段内的周期武器与附加效果不触发。
- 释放为 0：仍写目标、仍传送，然后开始钩子、段内每个武器与每个附加效果各结算一次（不看间隔），最后做结束结算并产生接续。

### 5.7 阶段效果

阶段效果按段配置：段首、段内周期、段尾三组，以及段结束时的科技、建筑效果与归属变更。

```ini
Skill.<Stage>.StartWeapons= ; 这一段开始时各开火一次的武器；其他可用值：留空=不触发；武器名列表=按名单各开火一次，找不到的条目跳过
Skill.<Stage>.StartAttachEffects= ; 这一段开始时各附加一次的 AE；其他可用值：留空=不触发；AE 名列表=按名单各附加一次
Skill.<Stage>.EndWeapons= ; 这一段结束时各开火一次的武器；其他可用值：留空=不触发；武器名列表=按名单各开火一次，找不到的条目跳过
Skill.<Stage>.EndAttachEffects= ; 这一段结束时各附加一次的 AE；其他可用值：留空=不触发；AE 名列表=按名单各附加一次
Skill.<Stage>.Weapons= ; 这一段内按间隔开火的武器；其他可用值：留空=不触发；武器名列表=与 WeaponIntervals 逐项对齐
Skill.<Stage>.WeaponIntervals=0 ; 与 Weapons 逐项对齐的间隔帧；其他可用值：项数不足=缺少的项按 0；0=段开始时开火一次；正整数=段内每 N 帧开火一次，第一次落在第 N 帧；负数=按 0
Skill.<Stage>.AttachEffects= ; 这一段内按间隔附加的 AE；其他可用值：留空=不触发；AE 名列表=与 AttachEffectIntervals 逐项对齐
Skill.<Stage>.AttachEffectIntervals=0 ; 与 AttachEffects 逐项对齐的间隔帧；其他可用值：项数不足=缺少的项按 0；0=段开始时附加一次；正整数=段内每 N 帧附加一次；负数=按 0
Skill.<Stage>.RemoveEffects= ; 这一段内按间隔移除的 AE；其他可用值：留空=不触发；AE 名列表=与 RemoveEffectIntervals 逐项对齐
Skill.<Stage>.RemoveEffectIntervals=0 ; 与 RemoveEffects 逐项对齐的间隔帧；其他可用值：项数不足=缺少的项按 0；0=段结束时移除一次；正整数=段内每 N 帧移除一次，结束时不再补移除；负数=按 0
Skill.<Stage>.SpawnTypes= ; 这一段内按间隔生成的类型；其他可用值：留空=不生成；类型名列表=与 SpawnIntervals 逐项对齐
Skill.<Stage>.SpawnIntervals=0 ; 与 SpawnTypes 逐项对齐的间隔帧；其他可用值：项数不足=缺少的项按 0；0=段结束时生成一次；正整数=段内每 N 帧生成一次，结束时不再补生成；负数=按 0
Skill.<Stage>.SpawnAttachEffects= ; 附加到本段每个生成物上的 AE，整段共用同一份名单；其他可用值：留空=不附加；AE 名列表=每个生成物各附加一次
Skill.<Stage>.SpawnForceMissions= ; 与 SpawnTypes 逐项对齐的初始任务；其他可用值：留空=用 Spawn.ForceMission；任务名列表=生成后按项下任务，生成物是建筑时不下任务
Skill.<Stage>.Spawn.ForceMission=None ; SpawnForceMissions 没写到对应项时的默认任务；其他可用值：None=不下任务；任务名=生成后下该任务
Skill.<Stage>.GrantTech= ; 这一段结束时给施法者所属阵营追加的科技；其他可用值：留空=不追加；科技名列表=逐个追加，已有的不重复加，只加不减
Skill.<Stage>.BuildingEffect= ; 这一段结束时对目标建筑执行工程师语义；其他可用值：留空=不执行；ENGINEER / ENGINEERCAPTURE / CAPTURE=己方或盟友修理、中立不可占领建筑修理、可占领建筑改归属，敌方不可占领建筑无效；SPY / SPYINFILTRATE / INFILTRATE=目标必须可渗透，按目标建筑自身的渗透规则结算
Skill.<Stage>.OwnerTransfer= ; 这一段结束时改归属；其他可用值：留空=不改；TOCASTER=目标归施法者；TOTARGET=施法者归目标
Skill.<Stage>.TeleportDistance= ; 这一段开始时把施法者向目标传送；其他可用值：不写=不传送；-1=直接到点击格；0=原地不动；正整数=沿施法者到点击格的连线最多走 N 格；-2 及以下=关闭
Skill.<Stage>.KillOccupying=No ; 生成或放置建筑时是否压掉地基上的已有建筑；其他可用值：No=地基上有建筑就让本次生成失败；Yes=直接炸掉地基上的建筑（含友军）
Skill.<Stage>.SpawnOnTerrains=Default ; 生成或放置建筑时的地形通过条件；其他可用值：Default=Overlay、地形对象、Rock、Wall、Water 都拒绝；Amphibious=Overlay、地形对象、Rock、Wall 拒绝，放行水面；Navy=整片地基都必须是水面，且没有 Overlay 与地形对象；Everywhere=不看地形
Skill.Cast.PlacementWaitFrames=0 ; 建筑延迟落地的最大等待帧数；其他可用值：0=按地基格数自动（120 + 格数 × 3）；正整数=等待帧数
Skill.Cast.SpawnType= ; 单数写法的生成类型，仅在 Cast.SpawnTypes 为空时生效；其他可用值：留空=不生成；类型名=等价于 Cast.SpawnTypes 写这一项、间隔写 0
```

间隔的真实含义只有两种：

- 间隔不大于 0 是「整段只结算一次」：Weapons 与 AttachEffects 在段开始时结算，RemoveEffects 与 SpawnTypes 在段结束时结算。
- 间隔为正数是「段内周期触发」：第一次落在第 N 帧，段结束时不再补一次。间隔大于段长时，这一项在段内一次都不触发。

结算顺序：

- 段开始：写目标、传送、开始钩子，然后立刻结算间隔不大于 0 的 Weapons 与 AttachEffects。
- 段结束：前摇与释放先跑结束钩子，再生成、移除、科技、建筑效果、归属变更；引导反过来，先做这五项，最后跑结束钩子。

建筑效果与归属：

- 建筑效果只对建筑生效：目标本身不是建筑时取目标格上的建筑内容，取不到就什么都不做。写了它，整条技能只接受对象目标且目标必须是建筑，点到非建筑直接判失败；此时目标过滤只看阵营、类型、标记三项，不再看护甲与空中/地面开关。
- 归属变更同样把整条技能限制为对象目标，目标必须是有阵营的单位或建筑，不能是施法者自己。建筑走工程师语义（友军修理、可占领建筑改归属），非建筑直接改归属并清掉原目标与路径。

传送、地基与地形：

- 传送落点不可用时，建筑会就近找可放置格，仍找不到就退回原位。
- 压掉地基建筑与地形判定是两件事：地形与 Overlay 在 Default、Amphibious、Navy 下始终是硬拒绝，KillOccupying 不能绕过；地基上的建筑只看 KillOccupying。单位生成不看这两项。
- 生产建筑的放置固定读取释放段的 KillOccupying、SpawnOnTerrains 与 PlacementWaitFrames。

### 5.8 阶段效果设置

段内的武器与附加效果共用一套目标设置，按段读取。

```ini
Skill.<Stage>.WeaponTargetType=Auto ; 段内武器打谁；其他可用值：Auto=按技能类型解析，目标技能打目标单位或目标格、自己与生产技能打自己；Target=目标技能打目标单位或目标格、自己与生产技能打自己；Self=固定打施法者自己
Skill.<Stage>.Weapon.IsOnTurret=No ; 武器原点取炮塔还是车体；其他可用值：No=取车体；Yes=取炮塔
Skill.<Stage>.Weapon.OmniFire=No ; 开始施法前是否要先转向目标；其他可用值：No=需要转向；Yes=不需要转向
Skill.<Stage>.Weapon.FireFLH=0,0,0 ; 武器原点的偏移量；其他可用值：0,0,0=不偏移；X,Y,Z=相对原点的坐标偏移
Skill.<Stage>.Weapon.TargetFLH=0,0,0 ; 非空时在「目标坐标 + 偏移」处生成一个不可见假目标当落点；其他可用值：0,0,0=直接用目标本身；X,Y,Z=按该偏移生成假目标
Skill.<Stage>.Weapon.FireToTarget=No ; 是否强制打施法者当前的引擎攻击目标；其他可用值：No=按 WeaponTargetType 与 TargetFLH 决定落点；Yes=只打引擎目标，没有引擎目标就不开火
Skill.<Stage>.AttachEffectTargetType=Auto ; 段内 AE 附加给谁；其他可用值：Auto=按技能类型（自己技能给自己，目标技能给目标，生产技能不附加）；Self=只给自己；Target=只给目标，目标是地面格时跳过
```

规则：

- 段内的开始钩子、周期武器与结束钩子都用同一段设置，不另读一套。
- 优先级从高到低是 WeaponTargetType=Self、FireToTarget、TargetFLH。写了自己目标时武器固定打施法者自己，另外两项都不看。
- 假目标的方向取「施法者到目标」；有取用点时取「取用点到目标」。
- OmniFire 只读第一个时长大于 0 的段，按前摇、引导、释放的顺序取第一个有正时长的段。
- 附加效果只认单位与建筑，目标是地面格时没有可附加对象，直接跳过。

### 5.9 预览

指向与建筑放置过程中可以画自定义预览图。预览按段配置，取段顺序是释放、引导、前摇，取第一个写了单图或 Shard 的段。

```ini
Skill.<Stage>.PreviewSHP= ; 预览用的 SHP；其他可用值：留空=这一段没有自定义预览；SHP 文件名=按该图预览
Skill.<Stage>.PreviewShards= ; Shard 链预览用的 SHP 名，非空时整段只走 Shard 模式并忽略 PreviewSHP；其他可用值：留空=不进入 Shard 模式；SHP 文件名=按该图铺 Shard 链
Skill.<Stage>.PreviewPalette= ; 预览使用的调色板文件名；其他可用值：留空=用预览类型自身的调色板并取当前玩家配色；调色板文件名=按该文件取色，名字无效时回落 PALETTE.PAL
Skill.<Stage>.PreviewLow=0 ; 预览的起始帧，也是多方向时的第 0 面基址；其他可用值：0=从第 0 帧开始；正整数=起始帧，超过总帧数时夹到最后一帧；负数=按 0
Skill.<Stage>.PreviewHigh=0 ; 不画方向时的播放上限帧；其他可用值：0=上限等于 PreviewLow，只播一张；正整数=上限帧，夹在 PreviewLow 与最后一帧之间
Skill.<Stage>.PreviewFacings=1 ; 预览方向数；其他可用值：1=不画方向；2..128=按该方向数取面，超出范围时夹到 1 或 128
Skill.<Stage>.PreviewAnimLength=1 ; 每个方向占用的帧数；其他可用值：小于 1=按 1；正整数=每方向帧数，超过 (帧数 - PreviewLow) / Facings 时按该上限夹取
Skill.<Stage>.AnimRate=1 ; 预览每多少帧推进一张；其他可用值：小于 1=按 1；正整数=推进间隔帧数
Skill.<Stage>.PreviewShardSpacing=1 ; Shard 之间的间距；其他可用值：小于 1=按 1；正整数=间距（lepton）
Skill.<Stage>.PreviewOrigin=Cursor ; 预览原点与朝向的来源；其他可用值：Cursor=原点取鼠标所在格、不画方向；Unit=原点取单位、方向由单位指向鼠标；Record=原点取记录点、方向由记录点指向鼠标
```

规则：

- 预览只画在指向或建筑放置过程中。三段都没有自定义预览时，回落到目标类型自身的图像：建筑用建造动画的中间帧，单位用类型图像的静止帧。
- PreviewShards 非空即 Shard 模式，此时只用它，PreviewSHP 不参与。预览 SHP 加载失败时不画，也不回落到类型图像。
- Cursor 原点下 Shard 模式只画一块，不铺链。
- 建筑放置是 Cursor 原点的唯一例外：预览固定画在建筑锚点上，不跟随鼠标格。大于 2×2 的地基会把锚点向左上偏一格。
- 建筑预览还会标出地基格：被地形、Overlay 或已有建筑占住的是红块，可放置的是绿块。
- 方向按 Ares 自定义单位的 Facings 约定换算：先按 方向角 × Facings / 65536 取整，再偏移 Facings / 8，最后对 Facings 取模。Facings 为 128 时偏移是 16，推荐用 2 的幂且不小于 8。
- 画方向时帧号 = PreviewLow + 方向索引 × PreviewAnimLength + 播放步进，PreviewHigh 不参与；不画方向时帧号在 PreviewLow 到 PreviewHigh 之间循环，只有这时 PreviewHigh 才生效。
- PreviewAnimLength 会夹到 (帧数 - PreviewLow) / Facings，保证每个方向都能播完整帧；帧数不足时夹到最后一帧。
- Shard 数量 = min(128, floor(距离 / 间距) + 1)，包含原点，不会在鼠标端强行补最后一块。
- 原点单位取瞄准候选里的第一个单位；没有瞄准时取当前面板焦点单位。Record 原点在记录点不可用时回退到单位位置，取不到单位时不画。
- PreviewSHP 为空时才回落到旧写法 SpawnUnitPreviewSHP；PreviewPalette 为空时才回落到 SpawnUnitPreviewPalette。

### 5.10 接续与施法队列

接续让一次施法结算完成后自动接上另一段技能；接续与玩家排队共用同一个施法者队列。

```ini
Skill.Next= ; 这一段结束后接续的技能段名；其他可用值：留空=不接续；技能段名=接续到该技能，段不存在时接续不发生
Skill.Next.Count=1 ; 一次接续把下一段排入几次；其他可用值：小于 1=按 1；正整数=排入次数，超出队列剩余容量时按容量截断
Skill.Next.Delay=0 ; 下一段开始前的等待帧数，队首每帧减 1；其他可用值：0=立即尝试；正整数=等待帧数；负数=按 0
Skill.Next.Mode=Auto ; 生产技能读条完成后的接续方式；其他可用值：Auto=读条完成立即把下一段排入队列；Ready=停在待用，点生产按钮才使用这一份待用
Skill.Next.Target=Keep ; 接续时下一段的目标来源；其他可用值：Keep=沿用本次的目标种类与目标；Retarget=让下一段重新选目标；Self=以施法者自己为目标
Skill.Queueable=No ; 点击是直接施法还是排进队列；其他可用值：No=点击立即施法；Yes=点击作为队列指令下发并执行
Skill.DrawIndicatorLine=No ; 是否画施法指示线；其他可用值：No=不画；Yes=画出施法者到待处理目标与队列目标的绿色折线
```

写在 `[General]` 下：

队列容量由 `[General]` 的 `QueueLimit` 决定：按待执行次数计，所有技能共用这份容量；0 关闭队列，点击与接续都不再排入。

接续的产生与推进：

- 产生接续的时机只有两个：释放段结算完成（含零时长释放），以及生产技能读条完成。前摇结束、引导结束都不产生接续。
- 接续走施法队列，不受 Queueable 限制，和玩家排队的条目共用同一条队列与容量。QueueLimit 为 0 或队列已满时不排入，接续链断在这里；一条排队条目按它的剩余次数占容量。
- 推进条件：有正在进行的施法、或正在建筑放置时不推进。队首等待帧大于 0 就减 1，后面的条目一起等。
- 队首目标是对象而对象已死亡或进入 Limbo 时，丢掉这一条并清掉引擎攻击目标。
- 可用性不过时只有「充能为 0」会清空整个队列，其它原因原地等待。
- 真正开始施法后丢掉队首；Count 还有余量就把剩余次数补回队首。
- 开始不了（目标被拒、类型不许、可移动单位又不在射程内）会清空整个队列。
- 生产与工厂类型的下一段从队列取出并下单；已经在下单中或已经有待用时不再重复下单。
- 目标来源：Keep 沿用本次目标；Retarget 时若下一段的自动施法已开启，这一条直接消费、不再额外施法，否则进入玩家目标选择；Self 以施法者自己为对象目标，仍要过下一段自己的目标过滤。
- 生产读条产生的接续没有可沿用的目标，目标种类为 0；此时 Keep 的目标技能不会发起，且队列会被清空。
- Next.Mode 只对生产技能读条完成时生效，其它技能的接续一律立即排队；工厂技能读完条直接出厂，不进入接续。
- 待用模式：读条完成不进队列，而是把接续技能记为待用并累加待用数；点生产按钮时优先处理待用——放置模式进入放置，否则进入下一段的目标选择。待用在下一段真正生成或放置出东西时才减 1，同时扣生产技能 1 点充能；待用数为 0 时，被它引用的技能不生成任何东西。

队列与指示线：

- 入队只对自己与目标技能有效，生产与工厂技能不入队。施法者要有这个技能、存活、不在 Limbo，且可用性判定通过。
- 施法进行中也能继续入队。队列还有空位就追加到队尾；队列已满时覆盖本技能在队列里的下一条，游标按本技能的条目轮转；队列已满且队列里没有本技能的条目时，这次点击不入队。
- 指示线只在技能面板显示时画，每帧重画：起点是施法者坐标，之后依次连待处理目标格与队列里的目标格；只连写了 DrawIndicatorLine=Yes 的段，自己为目标的条目跳过；纯绿直连，不做避让；单位来源是瞄准中的候选单位，没有瞄准时取当前选中单位。

### 5.11 点击点与 FireOnce

四个开关只对目标类技能读取，其它类型写了也不生效。

```ini
Skill.RecordClickPoint=No ; 施法开始时是否记录这次点击；其他可用值：No=不记录；Yes=记录本次点击，点对象记对象、点格子记格子，产生新记录时覆盖旧记录并清掉尚未取用的取用点
Skill.UseRecordedPoint=No ; 施法开始时是否取用一个已记录的点；其他可用值：No=不取用；Yes=取用一个已记录的点，取用后记录立即清空
Skill.UseRecordedPointForRange=No ; 射程与最小射程的原点是否改为记录点；其他可用值：No=以施法者自身为原点；Yes=以当前记录点为原点，记录点不可用时回退施法者
Skill.FireOnce=No ; 一次有效点击后是否关闭指向；其他可用值：No=按 Shift 与 Skill.Repeat 决定是否继续指向；Yes=点一次就关闭指向，不看 Shift 与 Skill.Repeat
```

记录与取用：

- 记录发生在施法校验通过、即将开始执行时。点对象保留对象引用，使用时取它的最新坐标；点格子记固定格子，使用时取该格含桥面的坐标。
- 取用只在已有有效记录时发生。取用点在这次施法里一直有效，本次施法的所有武器都从它出发。
- 取用点不会因为施法结束而消失，在下一条记录产生或取消瞄准之前一直保留，之后单独释放这条技能仍会用同一个点。
- 两条同时写在同一段上时，这次点击先记录、再被本段取用。
- 记录点优先于取用点：两者同时存在时按记录点算。

跟随与失效：

- 点对象时记录点跟随对象移动，点格子时固定不动。
- 记录点失效（对象死亡或进入 Limbo、格子无效）时，射程判定回退到施法者；以取用点为原点的武器结算直接跳过这一次，不会退回施法者位置开火。
- 没有取用点时，武器按施法者自身位置发射；有取用点时以取用点为原点，段内武器配置的偏移也相对该点计算。
- 射程原点改用记录点后，超程不再让可移动单位靠近，因为移动施法者不会改变记录点到目标的距离。射程圈、光标判定、施法准入与运行时接近判定用的是同一个原点。
- 右键或 Esc 取消瞄准会同时清掉记录点与取用点。
- FireOnce 只影响指向是否保持，接续照常产生。

### 5.12 连发、光标与反馈

```ini
Skill.Repeat=No ; 施法成功后是否继续指向；其他可用值：No=按住 Shift 才继续指向；Yes=不按 Shift 也继续指向
Skill.Cursor.InRange=Attack ; 射程内的鼠标光标；其他可用值：留空=回落 Attack；内置光标名=使用该光标；数字=按引擎光标索引；[MouseCursors] 里的自定义名=使用该自定义光标
Skill.Cursor.OutOfRange=AttackOutOfRange ; 射程外的鼠标光标；其他可用值：留空=回落 AttackOutOfRange；内置光标名=使用该光标；数字=按引擎光标索引；[MouseCursors] 里的自定义名=使用该自定义光标
Skill.Cursor.NoCast=NoMove ; 目标非法、太近、无格或指示器不通过时的鼠标光标；其他可用值：留空=回落 NoMove；内置光标名=使用该光标；数字=按引擎光标索引；[MouseCursors] 里的自定义名=使用该自定义光标
Skill.PreviewRange=0 ; 指向中是否在鼠标所在格中心额外画一个黄色圆；其他可用值：0=不画；正整数=半径（格）
Skill.RangeCircle=No ; 是否画红色射程圈；其他可用值：No=不画；Yes=指向中画候选单位的射程圈，鼠标停在施法按钮上时画该按钮单位的射程圈
Skill.RangeCircle.Combine=No ; 多个射程圈重叠时怎么画；其他可用值：No=按圆心逐个画整圆；Yes=只画没有被相邻圆盖住的弧段
Skill.FailSound= ; 释放失败时的音效；其他可用值：留空=不播；Voc 名=按该音效播放，名字认不出就不播
Skill.FailEva= ; 释放失败时的 EVA 语音；其他可用值：留空=不播；Vox 名=只播这条语音，FailSound 不生效
```

光标：

- 三种光标都支持整套内置光标名（Attack、AttackOutOfRange、Default、Move、NoMove、Select、Enter、NoEnter、Deploy、Sell、Repair、Disguise、Nuke、SpyTech 等）、数字索引与 [MouseCursors] 里的自定义名，名字比较忽略大小写；认不出的名字按当前情形回落到默认光标。
- 放置模式：没有有效格、或指示器不通过时用 NoCast；超出射程用 OutOfRange；其余用 InRange。
- 指向模式：目标非法（对象要过技能的目标过滤，地面目标要过地形）或距离小于最小射程时用 NoCast；超出射程用 OutOfRange；指到空处不改变光标，仍是射程内光标。
- 射程内与射程外的区分只在射程大于 0、射程不是 GLOBAL、技能不是自己时做；其它情况除指示器不通过外一律用 InRange。
- PreviewRange 只在指向中画，且技能不是自己、射程不是 GLOBAL；画的是鼠标所在格中心的圆，不参与施法判定。
- RangeCircle 要求射程大于 0，且技能不是自己、射程不是 GLOBAL；射程原点改用记录点的技能，圆心取记录点。

连发与退出：

- 连发判定：非 FireOnce，且按住 Shift 或 Repeat=Yes。连发状态下这次点击不会被吞掉，可以直接点下一个目标。
- 建筑放置走同一套判定：放置成功后按 Shift 与 Repeat 决定继续放置还是退出。
- 退出指向的路径：有效点击且不连发、右键原地按下与抬起、非连发状态下的 Esc、选中单位变化、候选单位清空。点其它施法按钮也会先关掉当前指向。
- 右键拖动只拖动视角，不退出指向；连发状态下 Esc 不响应。
- 无效点击不退出指向，只吞掉这一次点击；只是冷却、充能或费用暂时不够时也保持指向。
- 失去技能的单位点不出效果，但指向不会因此自动关闭。

### 5.13 自动施法

自动施法只替单位做「选目标、点按钮」这一步，发起之后走的是同一条施法管线。

```ini
Skill.AutoCast=No ; 是否允许自动施法；其他可用值：No=不允许，单位创建时也不会开，按钮右键打不开；Yes=允许，初始开关由 DefaultEnabled 决定
Skill.AutoCast.DefaultEnabled=Yes ; 允许自动施法时单位创建后的初始状态；其他可用值：Yes=默认开启；No=默认关闭
Skill.AutoCast.Range=0 ; 索敌半径（格）；其他可用值：0=引用 Skill.Range（仍为 0 时不索敌）；正整数=该半径；负数=全图扫描
Skill.AutoCast.Interval=15 ; 两次索敌尝试之间的帧数；其他可用值：小于 1=按 1；正整数=间隔帧数
Skill.AutoCast.AffectsOwner=No ; 是否把同阵营自己的单位算作目标；其他可用值：No=不算；Yes=算
Skill.AutoCast.AffectsAllies=No ; 是否把友军算作目标；其他可用值：No=不算；Yes=算，并连带把 AffectsOwner 置为 Yes
Skill.AutoCast.AffectsEnemies=Yes ; 是否把敌军算作目标；其他可用值：No=不算；Yes=算
Skill.AutoCast.AffectsCivilian=No ; 是否把平民算作目标；其他可用值：No=不算；Yes=算
Skill.AutoCast.AffectTypes= ; 目标类型白名单；其他可用值：留空=不限；类型名列表=只取名单内的类型
Skill.AutoCast.NotAffectTypes= ; 目标类型黑名单，优先于白名单；其他可用值：留空=不排除；类型名列表=排除名单内的类型
Skill.AutoCast.AffectBuilding=Yes ; 建筑是否可作为目标；其他可用值：No=不取建筑；Yes=取建筑
Skill.AutoCast.AffectInfantry=Yes ; 步兵是否可作为目标；其他可用值：No=不取步兵；Yes=取步兵
Skill.AutoCast.AffectUnit=Yes ; 载具是否可作为目标；其他可用值：No=不取载具；Yes=取载具
Skill.AutoCast.AffectAircraft=Yes ; 飞机是否可作为目标；其他可用值：No=不取飞机；Yes=取飞机
Skill.AutoCast.OnlyAffectMarks= ; 目标必须带的 AE 标记；其他可用值：留空=不限定；标记名列表=必须全部命中
Skill.AutoCast.NotAffectMarks= ; 目标不能带的 AE 标记；其他可用值：留空=不排除；标记名列表=带任一标记就排除
```

开关：

- 只有 AutoCast=Yes 才存在自动施法；非生产技能可以在按钮上右键切换，同一按钮下的单位一起改——只要有一个已开就全部关掉，否则全部打开。
- 生产与工厂技能的右键用于暂停与取消，不能切自动施法，只能在创建时由 DefaultEnabled 打开。
- 关闭会立刻取消这个单位正在进行的自动施法。

节奏：

- 每个施法者、每个技能各自计时。打开后立即进入第一次尝试，之后每 Interval 帧尝试一次。
- 有施法正在进行时不再索敌；可用性不过就等下一轮。

选目标：

- 自己技能直接对自己释放；生产与工厂技能按 Interval 下一单，和玩家下单走同一条订单路径，失败静默。
- 目标技能必须接受对象目标：写了建筑效果，或允许打空中、地面。射程写成 GLOBAL 的技能不参与自动施法。
- 只扫单位、建筑、步兵、载具、飞机这些对象，不点地面格，施法者自己永远不作为目标。
- 写了建筑效果的技能只把建筑当目标，此时不再判空中与地面开关。
- 目标先过自动施法的阵营、类型、标记过滤，再过技能自身的目标过滤（含护甲与地形），最后按平面距离取最近的一个，最小射程以内的跳过。
- 选中后走正常施法流程，超出射程会先靠近（仅可移动单位），不占用玩家的瞄准状态。
- 只有上面这些键参与索敌；同一前缀下的 AffectTechno、SortBy、AffectSelf、AffectInAir 等键不参与。
- 自动施法发起的施法同样按正常结算产生接续。

### 5.14 Production

`Skill.Type=Production` 的技能把“花费 + 读条”做成可排队的订单：点按钮只是下单，读条到点后按完成分支结算，放置类订单要等玩家选好位置才真正落地。读条、付款、队列、订单上限与提示音对 `Skill.Type=Factory` 同样成立，差别在读条完成之后：Factory 不出待用、不放置、不扣充能，直接出厂。

```ini
Skill.Production.Duration=0 ; 读条总帧数；其他可用值：0=不额外等待，下一帧读条完成；正整数=按该帧数读条，结果最少 1 帧；负数=按 0 读，下一帧读条完成；GLOBAL=按产出建筑的全局造价与全局建造速度换算帧数，结果最少 1 帧
Skill.Production.BuildTimeMultiplier=1.0 ; 乘在总帧数上的时长倍率；其他可用值：正数=按该倍数缩放总帧数；0=不缩放；负数=不缩放
Skill.Production.Payment=Upfront ; 下单时的付款方式；其他可用值：Upfront=下单当帧一次付清资金与其它成本；PerStep=下单当帧只付资金以外的成本，资金按读条进度逐帧扣，全程合计等于订单价格
Skill.Production.Mode=Effect ; 没有接续技能时读条完成后的去向；其他可用值：Effect=立刻按本技能的释放段结算一次；Building=进入待用，等玩家选好位置再放置建筑
Skill.Production.BuildingType= ; 要放置的建筑类型；空=引用 Skill.Cast.SpawnType（要放置的建筑）；其他可用值：任一建筑类型名=直接指定要放置的建筑
Skill.Production.AttachEffects= ; 放置出的建筑生成后附加的 AE 列表；空=不附加；其他可用值：AE 名列表=以施法者为来源逐个附加
Skill.QueueName= ; 订单队列名，同一施法者上的同名队列共用一条先进先出队列；空=引用技能段名（用本段名作队列名）；其他可用值：任意段名=与该段名的技能共用一条队列
```

读条按帧推进，进度到总帧数即完成，完成当帧就取下一条排队订单。`GLOBAL` 先取产出建筑：先 `Skill.Production.BuildingType`，空则 `Skill.Cast.SpawnType`，两者都取不到建筑时取接续技能的同类字段；再按该建筑的全局造价与全局建造速度换算帧数，取不到建筑时总帧数为 1 帧。两种写法最后都乘一次 `BuildTimeMultiplier`，正数才乘，结果最少 1 帧。读条期间不扣充能。

`Upfront` 在下单当帧把资金与其它成本一次付清。`PerStep` 在下单当帧只付资金以外的成本，资金按“订单价格 / 总帧数”逐帧扣，除不尽的余数摊在前几帧，全程合计等于订单价格；某一帧付不起就进入缺资金暂停，进度保留，资金恢复后自动续上，手动暂停不会被自动恢复。

下单要求技能当前可用（前置条件与 Hide/Disable 条件都通过），否则静默丢弃。队列名相同的订单在同一个施法者上共用一条先进先出队列：队列里已有排队订单、该队列正在读条、或该队列有手动暂停项时，新订单只排队不开始读条；缺资金暂停不阻挡新订单开始。读条完成后若队列里有手动暂停项，就不再往下取。排队订单轮到开始时若付不起或前置条件不再满足，这一单直接作废，后面的订单停在队列里，直到队列再次被推进才继续。

订单上限只在写了 `Skill.MaxCharges` 时生效：在制 1 个 + 排队数量 + 待用数量达到当前充能数量就拒绝下单，被拒的订单不进队列，也没有提示。

写了 `Skill.Next` 时，`Skill.Next.Mode=Ready` 且接续技能存在就进入待用（待用 +1 并记下接续技能），否则立刻把接续技能排进施法队列；接续的次数、延迟与目标处理取生产技能自己的接续配置。没有 `Skill.Next` 时按 `Skill.Production.Mode` 分支：`Effect` 立刻按本技能的释放段结算一次，`Building` 进入待用等玩家选位置。待用不占读条槽，队列继续开下一单；待用可以累积，上限由充能数量决定。`Effect` 只走释放段，不经过前摇与引导，也不再扣一次费用。

`Building` 模式下点按钮进入放置：跟随鼠标预览，左键落位，右键或 ESC 取消，取消不消耗待用。射程内直接落位；超出射程且施法者可以移动时先走到射程内再自动落位，施法者不能移动则直接失败。落位前依次检查地形门槛与地基：地形门槛由 `Skill.Cast.SpawnOnTerrains` 决定（`Default`=水面、岩石、墙、地形对象与覆盖物都算阻挡；`Navy`=只在水面可放，非水面算阻挡；`Everywhere`=任何地形都可放；`Amphibious`=Default 的地形阻挡减去水面，水面可放而岩石、墙、地形对象与覆盖物仍阻挡），占格建筑在未开 `Skill.Cast.KillOccupying` 时算阻挡，`Skill.NotAffectLands` 中的地形同样阻挡。放置成功扣掉 1 件待用、扣 1 点充能，并给新建筑附加 `Skill.Production.AttachEffects`（来源是施法者）。放置失败不扣待用、不扣充能、不生成建筑，也没有提示。

读条、完成读条、排队都不扣充能，真正扣充能只有两处：建筑放置成功时扣 1 点，待用被接续技能消耗时扣 1 点；没写 `Skill.MaxCharges` 时既没有充能上限，也没有充能可扣。右键生产按钮按当前进度撤销一步：读条中或缺资金暂停时转成手动暂停，有排队订单时取消该技能最新的一条排队订单，手动暂停中时取消这一单并退回已付资金，有待用时取消一件待用并退回该件全额资金。

左键点生产按钮的优先级是：有手动暂停时先把该按钮下的暂停全部恢复，本次不再下单；否则优先消耗待用（`Building` 进放置、待用接续进下一技能的指向选择），本次同样不再下单；两者都没有才下单。`Skill.SelectCaster=All` 时每个可用施法者各下一单；`Skill.SelectCaster=Nearest` 时只让该队列剩余生产时间最少的施法者接单，剩余生产时间等于在制订单的剩余帧数加上该队列里所有排队订单的满时长，并排除该队列已有暂停订单（手动暂停或缺资金暂停）的施法者。按住 Shift 左键一次下 5 单，`Nearest` 下 5 单都给剩余生产时间最少的那个施法者，`All` 下每个施法者各 5 单。

提示音只在自己单位的按钮上播：开工播 EVA_Building（该技能此前没有在制、排队与待用时才播），读完播 EVA_ConstructionComplete（Factory 类型不播它，改为在单位生成时播 EVA_UnitReady），手动暂停播 EVA_OnHold，取消订单与取消待用播 EVA_Canceled；下单被拒与放置失败没有提示音。

### 5.15 Factory

`Skill.Type=Factory` 的技能挂在工厂建筑上：读条沿用 `Skill.Production.Duration`、`Skill.Production.BuildTimeMultiplier`、`Skill.Production.Payment`、`Skill.QueueName`、成本与订单上限，读条完成不出待用、不处理 `Skill.Next`、也不做放置，而是在工厂旁生成 `Skill.Factory.UnitType` 并把单位送出厂。`Skill.Production.Mode` 不参与生成，`Skill.Production.BuildingType` 只在 `Duration=GLOBAL` 时用来换算帧数。

```ini
Skill.Factory.UnitType= ; 读条完成后要生成并送出的单位类型；空=这一单作废，不生成单位；其他可用值：任一非建筑类型名=生成该单位；建筑类型名=这一单作废，不生成单位
Skill.Factory.SpawnCell=0,0 ; 生成格，相对工厂左上角格的偏移（格）；其他可用值：任意 X,Y 整数偏移=在该格生成
Skill.Factory.ExitFLH=0,0,0 ; 出厂终点，相对生成单位当时坐标的 FLH（lepton）；其他可用值：任意 F,L,H 整数三元组=以该点为出厂终点；0,0,0=原地出厂
Skill.Factory.MoveTime=0 ; 出厂运动总帧数；其他可用值：0=不插值，下一帧直接到点；1=下一帧直接到点；2 及以上=按该帧数逐帧插值移动
Skill.Factory.SpawnInitialDelay=0 ; 读条完成后延迟多少帧才真正生成单位；其他可用值：0=读条完成当帧生成；正整数=延迟该帧数后生成（1 表示下一帧生成），延迟期间读条槽已经释放
Skill.Factory.SpawnFacing=E ; 生成时设置的朝向；其他可用值：N=北；NE=东北；E=东；SE=东南；S=南；SW=西南；W=西；NW=西北；NORTH、NORTHEAST 等全称=对应朝向；0-255 数字=按该朝向值设置，大于 255 按 255，负数视为不修改；NONE=不修改朝向；DEFAULT=不修改朝向；-1=不修改朝向；其他非关键字=按数字解析，解析不出来按 0（北）
Skill.Factory.MoveToExit=Yes ; 是否由出厂流程逐帧把单位从生成点送到出厂终点；其他可用值：Yes=逐帧插值移动并按 ArcHeight 叠加弧高；No=不移动，只计时，位置交给附加效果自己接管
Skill.Factory.ArcHeight=0 ; 出厂弧线高度（lepton）；其他可用值：0=直线出厂；正整数=向上拱起；负整数=向下拱起
Skill.Factory.ArcPeakPercent=50 ; 弧线最高点所在的出厂进度（百分比）；其他可用值：大于 0 且小于 100=按该百分比取最高点；0 与负数=按 50 处理；100 及以上=按 50 处理
Skill.Factory.DoorTime=1 ; 门动画持续帧数；其他可用值：正整数=按该帧数持续，最少 1 帧；0=按 1 帧处理；负数=按 1 帧处理
Skill.Factory.Door=Auto ; 门动画取哪一组；其他可用值：Auto=使用 Ground.* 一组地面门动画；Ground=使用 Ground.* 一组地面门动画；Air=使用 Air.* 一组空中门动画
Skill.Factory.HideIdleAnim=No ; 门动画期间是否隐藏工厂的 Idle 动画；其他可用值：Yes=隐藏，门动画结束后恢复；No=不隐藏
Skill.Factory.AttachEffects= ; 生成单位上要附加的效果；空=不附加；其他可用值：逗号分隔的效果名列表=按顺序附加，效果来源是工厂建筑
Skill.Factory.CreateAtRally=No ; 是否直接在工厂集结点生成；其他可用值：Yes=在集结点生成并跳过出厂运动；No=在 SpawnCell 生成后走出厂运动
Skill.Factory.CreatePointAnim= ; 读条完成当帧在 SpawnCell 播一次的动画；空=不播；其他可用值：任一已注册的动画类型名=播一次该动画
Skill.Factory.RallyPointAnim= ; 在集结点播一次的动画；空=不播；其他可用值：任一已注册的动画类型名=播一次该动画
Skill.Factory.Ground.Under.Anim= ; 地面组门下动画；空=不创建；其他可用值：任一已注册的动画类型名=创建该动画
Skill.Factory.Ground.Under.AnimDamaged= ; 地面组门下受损动画；空=引用 Skill.Factory.Ground.Under.Anim（同一组的正常动画）；其他可用值：任一已注册的动画类型名=工厂非绿血时优先创建它
Skill.Factory.Ground.Under.ZAdjust=0 ; 地面组门下动画的 Z 偏移（lepton）；其他可用值：0=不偏移；正整数=Z 坐标向上偏移该值；负整数=Z 坐标向下偏移该值
Skill.Factory.Ground.Under.YSort=0 ; 地面组门下动画的 Y 排序偏移；其他可用值：0=不偏移；正整数=在绘制排序上加该值；负整数=在绘制排序上减该值
Skill.Factory.Ground.Over.Anim= ; 地面组门上动画；空=不创建；其他可用值：任一已注册的动画类型名=创建该动画
Skill.Factory.Ground.Over.AnimDamaged= ; 地面组门上受损动画；空=引用 Skill.Factory.Ground.Over.Anim（同一组的正常动画）；其他可用值：任一已注册的动画类型名=工厂非绿血时优先创建它
Skill.Factory.Ground.Over.ZAdjust=0 ; 地面组门上动画的 Z 偏移（lepton）；其他可用值：0=不偏移；正整数=Z 坐标向上偏移该值；负整数=Z 坐标向下偏移该值
Skill.Factory.Ground.Over.YSort=0 ; 地面组门上动画的 Y 排序偏移；其他可用值：0=不偏移；正整数=在绘制排序上加该值；负整数=在绘制排序上减该值
Skill.Factory.Air.Under.Anim= ; 空中组门下动画；空=不创建；其他可用值：任一已注册的动画类型名=创建该动画
Skill.Factory.Air.Under.AnimDamaged= ; 空中组门下受损动画；空=引用 Skill.Factory.Air.Under.Anim（同一组的正常动画）；其他可用值：任一已注册的动画类型名=工厂非绿血时优先创建它
Skill.Factory.Air.Under.ZAdjust=0 ; 空中组门下动画的 Z 偏移（lepton）；其他可用值：0=不偏移；正整数=Z 坐标向上偏移该值；负整数=Z 坐标向下偏移该值
Skill.Factory.Air.Under.YSort=0 ; 空中组门下动画的 Y 排序偏移；其他可用值：0=不偏移；正整数=在绘制排序上加该值；负整数=在绘制排序上减该值
Skill.Factory.Air.Over.Anim= ; 空中组门上动画；空=不创建；其他可用值：任一已注册的动画类型名=创建该动画
Skill.Factory.Air.Over.AnimDamaged= ; 空中组门上受损动画；空=引用 Skill.Factory.Air.Over.Anim（同一组的正常动画）；其他可用值：任一已注册的动画类型名=工厂非绿血时优先创建它
Skill.Factory.Air.Over.ZAdjust=0 ; 空中组门上动画的 Z 偏移（lepton）；其他可用值：0=不偏移；正整数=Z 坐标向上偏移该值；负整数=Z 坐标向下偏移该值
Skill.Factory.Air.Over.YSort=0 ; 空中组门上动画的 Y 排序偏移；其他可用值：0=不偏移；正整数=在绘制排序上加该值；负整数=在绘制排序上减该值
```

`MoveToExit=Yes` 的出厂流程：单位生成到 SpawnCell，随即取消占格并停止当前移动；之后每帧从生成点向出厂终点插值移动，Z 再按弧高曲线抬高；`MoveTime` 到点精确落在出厂终点，恢复占格；有集结点就设焦点、起移动任务，并在集结点播一次 `RallyPointAnim`。

`MoveToExit=No` 时生成阶段同样取消占格、停止移动，但出厂流程不改单位位置，只负责计时；`MoveTime` 到点按单位当前位置恢复占格，有集结点同样设焦点、起移动任务并播 `RallyPointAnim`。这个模式用于让附加效果（例如位移类效果）完全接管出厂运动；`MoveToExit=Yes` 时不要再用会持续改位置的附加效果，两套控制器会互相抢位置。

`SpawnInitialDelay` 是延迟生成，不是生成后延迟移动：读条完成只登记一次待生成，此时地图上没有单位，`CreatePointAnim` 已经播过；延迟帧数到点，且工厂仍存活、不在进出场状态才生成；延迟期间队列不等它，读条完成当帧就取下一条订单。

`CreateAtRally=Yes` 时解析工厂集结点，直接在集结点生成并把单位焦点设到集结点，跳过从 SpawnCell 到出厂终点的整段运动，`MoveToExit`、`MoveTime`、`ExitFLH` 与弧高都不参与；生成时机不变，`SpawnInitialDelay` 仍然先生效；门动画、`RallyPointAnim` 与单位就绪提示照常；没有有效集结点时回退到 SpawnCell 出厂。

`CreatePointAnim` 与 `RallyPointAnim` 都只创建动画，并跟随工厂所属方绘制所属色。`CreatePointAnim` 在读条完成那一帧于 SpawnCell 播一次，不等 `SpawnInitialDelay`，也不改到集结点。`RallyPointAnim` 在 `CreateAtRally=Yes` 时随集结点生成播一次，在 `CreateAtRally=No` 时于出厂结束、设好集结点后播一次，没有集结点就不播。次数、循环与时长由动画类型自身的设置决定。

门动画在单位真正生成时触发，按 `Door` 选组：`Auto` 与 `Ground` 都取地面组，只有 `Air` 取空中组。地面组与空中组各有门下（Under）与门上（Over）两个动画，两者都创建在工厂渲染坐标上，压盖关系由各自的 `ZAdjust` 与 `YSort` 决定，颜色跟随工厂所属方。工厂非绿血且填了受损动画时优先用受损动画，否则用正常动画。`DoorTime` 帧后销毁这组动画，动画自身帧数不参与计时。`HideIdleAnim=Yes` 时门动画期间隐藏工厂的 Idle 动画，门动画结束时恢复。同一座工厂再次出厂会先销毁上一组门动画再重建；工厂消失或进入进出场状态时门动画立即销毁。

`SpawnFacing` 在生成当帧设置，有炮塔的单位同时设置炮塔朝向。N、NE、E、SE、S、SW、W、NW 与全称都接受，也接受 0-255 的数字；数字会夹到 -1..255，负数一律视为不修改；非关键字按数字解析，解析不出来按 0（北）。不写时为东。

Factory 的边界：SpawnCell 是相对工厂左上角格的偏移，ExitFLH 是相对生成单位当时坐标的 FLH；`MoveTime` 写 0 与 1 等价，都是下一帧到点；`MoveToExit=No` 且没有附加效果接管时，单位会停在 SpawnCell；出厂流程不等待附加效果结束；施法者不是建筑、`UnitType` 为空、找不到或写成建筑类型时，这一单直接作废，不生成单位；`SpawnInitialDelay` 期间地图上没有单位，工厂死亡或进出场会让这次生成作废；单位或工厂在出厂途中消失时，这次出厂直接丢弃，不再恢复占格；Factory 不产生待用、不消耗充能，订单上限仍按当前充能数量算；读条完成不播完成提示，单位真正生成时播单位就绪提示 EVA_UnitReady。

## 六、AE：Skill 效果器

写在 AE 段的 Skill 效果器里，键名统一加 `Skill.` 前缀，作用对象是 AE 的宿主（被附着的单位，下同）。本节所有操作都在效果启动（AE 生效）那一刻结算一次，不随 AE 持续期间反复执行；本节所有键都留空时效果器判定为空，整段不启用。

结算顺序固定为：冷却 → 充能 → 授予技能 → 授予面板 → 授予 Tech → 移除 Tech → 打断引导 → 移除技能 → 强制施法。

冷却与充能（即时写入宿主已有的技能，AE 结束不回滚）：

```ini
Skill.Cooldown.Target<X>= ; 第 X 组要改冷却的技能段名，X=1..63；空=这一组整组跳过，段名不存在同样跳过；其他可用值：技能段名=效果启动时按同组 Mode/Num 立刻改写该技能的剩余冷却
Skill.Cooldown.Mode<X>=SET ; 第 X 组的改写方式，只认第一个字母；其他可用值：S=把剩余冷却直接设为 Num；A=在当前剩余冷却上加 Num；U 或 D=在当前剩余冷却上减 Num；其它任何写法=按 SET 处理
Skill.Cooldown.Num<X>=0 ; 第 X 组的冷却数值，单位帧；其他可用值：任意整数=按 Mode 参与运算，最终剩余冷却夹到 0 以上
Skill.Charge.Target<X>= ; 第 X 组要改充能的技能段名，X=1..63；空=这一组整组跳过，段名不存在同样跳过；其他可用值：技能段名=效果启动时按同组 Mode/Num 立刻改写该技能的当前充能
Skill.Charge.Mode<X>=SET ; 第 X 组的改写方式，只认第一个字母；其他可用值：S=把充能直接设为 Num；A=在当前充能上加 Num；U 或 D=在当前充能上减 Num；其它任何写法=按 SET 处理
Skill.Charge.Num<X>=0 ; 第 X 组参与运算的充能数；其他可用值：任意整数=按 Mode 参与运算，最终充能夹到 0..MaxCharges（引用目标技能自己的 MaxCharges）
```

规则：

```text
编号 X 取 1..63，每组只认自己的 Target / Mode / Num，缺 Target 整组不算
不带编号的写法按第 1 组读：Skill.Cooldown.Target / Mode / Num 与 Skill.Charge.Target / Mode / Num
  只有 Target1 为空时才读不带编号的 Target，此时 Mode / Num 也只读不带编号的那一份
  Target1 有值时，不带编号的那一份完全不参与
Mode 只看第一个字母：S=SET，A=ADD，U 或 D=SUB，其它任何值（含留空）=SET
  减法只能写 U 或 D；写 SUB 会被当成 SET，因为首字母是 S
SET 直接覆盖，不读当前值；ADD / SUB 以当前值为起点
只写 Target 不写 Mode / Num 时按 SET 0 处理：冷却组把剩余冷却清零，充能组把当前充能清零
同一技能被多组命中时按编号从小到大依次结算；SET 后写覆盖先写，ADD / SUB 逐组累加
冷却结果的单位是帧，逐帧递减，没有上限，只有 0 下限
充能结果夹到 0..MaxCharges；目标技能的 MaxCharges 为 0 时充能没有意义，改写结果恒为 0
充能改写后的起表规则：
  结果小于 MaxCharges 且当前没有回复计时 -> 按目标技能自己的 ChargeTime 起表
  结果等于 MaxCharges -> 清掉回复计时
  已经有回复计时时不重置，继续走原计时
  ChargeTime 小于等于 0 时不会自然回复
改写对象必须是宿主当前已经拥有的技能（单位类型 Skills= 里写的，或已经被授予的）
  宿主没有这个技能的运行时状态时，这一组什么也不做，也不报错
冷却与充能先于授予结算：同一效果里刚授予的技能，本效果改不到它的冷却与充能
数值有变化时会立刻刷新按钮上的冷却与充能显示
```

授予与移除（持续效果栈，AE 结束按新栈顶重算）：

```ini
Skill.Grant= ; 效果启动时给宿主加上的技能段名，逗号分隔；空=不授予任何技能；其他可用值：技能段名=带本实例与触发顺序入栈，栈顶是授予时该技能存在
Skill.CommandSetGrant= ; 效果启动时给宿主加上的面板段名，逗号分隔；空=不授予任何面板；其他可用值：面板段名=单位自己没有这个面板时加入，并按面板的 UI.Group 并入同组或另开一组
Skill.Remove= ; 效果启动时从宿主身上撤掉的技能段名，逗号分隔；空=不撤掉任何技能；其他可用值：技能段名=入同一套栈，栈顶是移除时该技能不存在
Skill.GrantTech= ; 效果启动时永久给宿主所属阵营追加 Tech，与 AE 持续时间无关，结束不回滚；空=不追加；其他可用值：Tech 名列表=已有不重复加，只加不减
Skill.RemoveTech= ; 效果启动时永久移除宿主所属阵营的 Tech，与 AE 持续时间无关，结束不回滚；空=不移除；其他可用值：Tech 名列表=逐个移除
```

规则：

```text
授予与移除共用一套持续效果栈，每一项记着本 AE 实例与触发顺序
  栈顶是授予 -> 该技能存在；栈顶是移除 -> 该技能不存在
  效果结束只摘掉本实例的项，再按新的栈顶重算，别的 AE 的项原样保留
  多个 AE 交叠时，结束任意一个都不会误删另一个的授予
第一次授予时按该技能自己的 InitialCooldown 与 InitialCharges 初始化
授予宿主本来就有的技能不会重置它的冷却与充能
撤掉写在单位类型 Skills= 上的技能会把它从面板上移除，本效果结束后按基础列表恢复
  恢复出来的是新状态：按 InitialCooldown 与 InitialCharges 重新初始化，原来的冷却与充能不再保留
  撤掉技能会连带作废它正在进行的施法、生产进度与排队订单
面板授予只加单位自己没有的面板：单位 UI.CommandSets= 里已经有的不重复加，效果结束也不会删
  最后一项撤掉时整块面板一起撤下；面板段名不存在时不会显示任何按钮
技能段名不存在时该项直接跳过
```

强制施法（效果启动时各施放一次，不受费用与冷却约束）：

```ini
Skill.ForceCastToSource= ; 让 AE 来源对 AE 附着对象强制施放一次指定技能；空=不施放；其他可用值：技能段名=效果启动时由 AE 来源释放，只对 Skill.Type=Target 的段生效
Skill.ForceCastToVictim= ; 让 AE 附着对象对 AE 来源强制施放一次指定技能；空=不施放；其他可用值：技能段名=效果启动时由附着对象释放，只对 Skill.Type=Target 的段生效
Skill.ForceCastToTarget=No ; 是否让 AE 附着对象用施加本 AE 的那个技能打自己的当前攻击目标；其他可用值：Yes=效果启动时立刻对宿主现有引擎攻击目标强制施放一次；No=不施放
```

规则：

```text
三个键在效果启动时各结算一次，顺序是 ToSource -> ToVictim -> ToTarget
施法者不需要拥有被施放的技能，也不占它的费用、冷却与充能
  不检查费用、冷却、充能、射程，不等转向，失败也没有提示音
  被施放的技能必须是 Skill.Type=Target；不写 Type 时默认 Self，Self / Production / Factory 的段整条忽略
目标仍按被施放技能自己的规则判定：目标过滤、护甲、地形与地块、引导者 / 抑制者 / 邻接基地
  判定不过就放弃这一次施法，不影响同一效果里的其它键
ToSource / ToVictim 直接走 Cast 阶段：跳过 Windup 与 Channel，把 Cast 的武器、附加 AE、生成、建筑效果、归属转移整套结算一次
  ToSource 的施法者是 AE 来源；AE 没有来源（例如地形或触发施加）时放弃
  ToVictim 的施法者是附着对象
  任一端的单位不存在、已死或已进 Limbo 时放弃
ToTarget 施放的是施加本 AE 的那个技能，这一行不填段名
  AE 不是由技能施加的（没有来源技能）时放弃
  宿主当时必须有引擎攻击目标，没有就放弃
  会就地新建一次指向该目标的施法，覆盖宿主正在进行的施法，跳过 Windup 直接从 Cast 阶段开始
  Cast 有读条时照常逐帧走完
```

打断引导（只作用于宿主自己正在引导的施法）：

```ini
Skill.KillChanneling.AffectTypes= ; 允许被打断的技能名单，逗号分隔；空=这一维度不限制；其他可用值：技能段名或 Skill.Name=这些技能正在引导时会被打断，不区分大小写，命中任意一个即可
Skill.KillChanneling.NotAffectTypes= ; 不许被打断的技能名单，逗号分隔，优先于 AffectTypes；空=不排除任何技能；其他可用值：技能段名或 Skill.Name=这些技能不会被这次打断
Skill.KillChanneling.AffectMarks= ; 允许被打断的技能标签名单，逗号分隔；空=这一维度不限制；其他可用值：标签名=被引导的技能带其中任意一个 Skill.Marks 就会被这次打断，不区分大小写
Skill.KillChanneling.NotAffectMarks= ; 不许被打断的技能标签名单，逗号分隔，优先于 AffectMarks；空=不排除任何标签；其他可用值：标签名=带这些 Skill.Marks 的技能不会被这次打断
Skill.KillChanneling.KillAll=No ; 是否无视前面四个名单（类型与标签）；其他可用值：Yes=打断宿主当前任何引导中的施法；No=按名单过滤
Skill.KillChanneling= ; 按技能名打断的简写；空=不启用；其他可用值：技能段名或 Skill.Name=只在 AffectTypes 为空时填进类型名单，AffectTypes 有值时这一行整条忽略
Skill.KillChannelingMarks= ; 按标签打断的简写；空=不启用；其他可用值：标签名=只在 AffectMarks 为空时填进标签名单，AffectMarks 有值时这一行整条忽略
```

规则：

```text
只打断宿主自己正在引导（Channel 阶段）的那次施法，Windup / Cast 阶段不受影响
效果启动时结算一次，不持续监听
类型名单按被引导技能的段名或 Skill.Name 匹配，标签名单按它的 Skill.Marks 匹配，都不区分大小写
名单为空表示这一维度不限制；只写排除名单等于“除这些之外全部打断”
NotAffect* 优先：命中排除名单就不打断，不再看允许名单
打断方式是直接取消这次施法：不播提示音，不退已经付出的费用与充能，已经开始走的冷却照常走
被取消的引导不会再进入 Cast 阶段
```




