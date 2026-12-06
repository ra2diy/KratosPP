# Kratos 技能系统 + UI 全标签说明书

> **基底**：`docs/技能系统+UI-标签清单.ini`。本文件保留它的分节、键名与键顺序，在每条标签行尾就地补注释：
> `键=默认值 ; 作用 | 作用域`。
> 清单里没有、但源码实际支持的键，就地插在相关位置并标 `[补]`；未实现/预留的键不写进配置示例，行尾用【未实现】标注并统一汇总到「附B」。
>
> **核对源码**：`SkillTypeData.cpp`（`ReadSkill`/`ReadAvailability`/`ReadStageEffects`/`ReadStageSettings`/`ReadActionAnim`/`ReadStagePreview`）、`CommandUI.cpp`、`SkillStatus.cpp`、`SkillUI.cpp`、`EffectType/Effect/SkillData.h`、`ObjectType/FilterData.h`。
>
> **作用域图例**
> `元数据` 只影响名字/说明/分类 ｜ `执行` 只影响判定与效果 ｜ `UI` 只影响按钮/面板/光标/圈 ｜ `两者` 同时影响 ｜ `[补]` 清单未列但已实现 ｜ 默认值一律取自源码字段初值或 `Read*` 的缺省参数。

---

## 单位类型绑定（清单未列，入口）

```ini
; [TechnoType] 段，步兵/载具/建筑/飞机通用
Skills=              ; 该类型拥有的技能段名列表；引用即注册 | 执行
UI.CommandSets=      ; 该类型的顶层命令面板；可多个，按 UI.Priority 竞争 | UI
```

## 技能基础

```ini
Skill.Name=<Section>          ; 技能显示名；未写用段名。同时用于 KillChanneling 按名匹配 | 元数据
Skill.Description=            ; 说明文本；当前不参与任何绘制（Tooltip 用 UI.UIName/UI.Text） | 元数据
Skill.Marks=                  ; 技能自身分类标签；只被 KillChanneling.AffectMarks/NotAffectMarks 匹配 | 执行
Skill.Type=Self               ; Self 自身 / Target 需目标 / Production 生产读条；Ground、Object 并入 Target（旧 Ground 时 AllowGround 默认 Yes） | 两者
Skill.SelectCaster=All        ; All 全部 / Nearest 离目标最近一个。普通释放=全体或最近；Production 下单=全体或最近(Shift 强制全体)；Ready→指向=随机或最近 | 执行
Skill.Range=0                 ; 施法距离(格)；GLOBAL=全图(内部 Range=0+GlobalRange)；任何 <=0 都不比较距离，-1/-10 与 0 等价 | 两者
Skill.MinRange=0              ; 最小距离(格)；小于它不能放，太近会先后退再施法 | 两者
Skill.ApproachTarget=No       ; 超出射程时：Yes 直接移动到目标格 / No 走引擎 ApproachTarget | 执行
Skill.OpportunityFire=No      ; 仅引擎接近路径：Yes 未进射程也先放 / No 到位才放 | 执行
```

## 目标过滤

仅 `Skill.Type=Target` 时用于手动选目标；`Skill.AutoCast` 有独立一套同构键（见 AutoCast 节）。

```ini
Skill.Target.AllowGround=No   ; 允许点空地/地面格；旧 Type=Ground 时默认 Yes | 两者
Skill.Target.AllowAir=Yes     ; 允许以空中单位为单体目标 | 执行
Skill.Target.AllowGroundTarget=Yes ; 允许以地面单位为单体目标 | 执行
Skill.UseOnSelf=No            ; [补] 指向时点到施法者自己：No 判失败并播失败反馈 / Yes 以自己为目标 | 两者
Skill.Target.AffectTypes=     ; TechnoType 白名单（空=不限） | 执行
Skill.Target.NotAffectTypes=  ; TechnoType 黑名单（优先于白名单） | 执行
Skill.Target.OnlyAffectMarks= ; 目标必须带的 AE mark（全部命中） | 执行
Skill.Target.NotAffectMarks=  ; 目标不能带的 AE mark | 执行
Skill.Target.AffectsOwner=Yes ; 是否可影响自己 | 执行
Skill.Target.AffectsAllies=Yes ; 是否可影响友军；会连带把 AffectsOwner 设成同值 | 执行
Skill.Target.AffectsEnemies=Yes ; 是否可影响敌军 | 执行
Skill.Target.AffectsCivilian=Yes ; 是否可影响平民 | 执行

; [补] 同一套 FilterData 还支持下列键（技能选目标基本用不到，写错不会报错）
Skill.Target.AffectTechno=Yes      ; 总开关：建筑/步兵/载具/飞机全关时自动变 No | 执行
Skill.Target.AffectBuilding=Yes    ; 分类开关 | 执行
Skill.Target.AffectInfantry=Yes    ; 分类开关 | 执行
Skill.Target.AffectUnit=Yes        ; 分类开关 | 执行
Skill.Target.AffectAircraft=Yes    ; 分类开关 | 执行
Skill.Target.AffectBullet=Yes      ; 弹体分类（技能路径不查） | 执行
Skill.Target.AffectMissile=Yes     ; 同上 | 执行
Skill.Target.AffectTorpedo=Yes     ; 同上 | 执行
Skill.Target.AffectCannon=Yes      ; 同上 | 执行
Skill.Target.AffectBomb=Yes        ; 同上 | 执行
Skill.Target.AffectStand=No        ; 站立目标 | 执行
Skill.Target.AffectSelf=No         ; 自身 | 执行
Skill.Target.AffectInAir=Yes       ; 空中 | 执行
Skill.Target.SortBy=None           ; 取用顺序 None/Nearest/Farthest/Random | 执行
Skill.Target.AuxBuildings=         ; 建筑附加表 | 执行
Skill.Target.NegBuildings=         ; 建筑排除表 | 执行
Skill.Target.OnlyAffectMyBullet=No ; 弹体专用 | 执行
Skill.Target.OnlyAffectBulletShooter=No ; 弹体专用 | 执行
Skill.Target.OnlyAffectSpawnOwner=No    ; 弹体专用 | 执行
```

## 护甲过滤

```ini
Skill.Versus=1,1,1,1,1,1,1,1,1,1,1 ; 11 个原版护甲开关（None,Flak,Plate,Light,Medium,Heavy,Wood,Steel,Concrete,Special_1,Special_2）；0=该护甲目标不可选，非 0=可选 | 执行
Skill.Versus.<AresArmor>=1          ; Ares 自定义护甲开关；只查 [ArmorTypes] 里声明过的护甲（索引>=11）。原版 11 种必须用上一行的列表 | 执行
```

## 技能链

```ini
Skill.Next=               ; 本段结束后接续的技能段名 | 执行
Skill.Next.Count=1        ; 接续次数上限；只对 Next 指向自己（A→A）的自链生效，A→B→A 环不受约束 | 执行
Skill.Next.Delay=0        ; 接续前等待帧数 | 执行
Skill.Next.Mode=Auto      ; Auto 立即接续 / Ready 读完条进入 Ready 等点击；Ready 只对 Production 生效，其它类型等同 Auto | UI+执行
Skill.Next.Target=Keep    ; Keep 沿用目标 / Retarget 重选 / Self 以自己为目标（Target 类型仍需自身通过过滤） | 执行
```

## 冷却与充能

```ini
Skill.InitialCooldown=0   ; 单位创建时的初始冷却帧 | 两者
Skill.Cooldown=0          ; 每次释放后的冷却帧，每帧减 1 | 两者
Skill.MaxCharges=0        ; 最大充能；0=不使用充能机制，同时是 Production 的订单上限 | 两者
Skill.InitialCharges=0    ; 初始充能；未写时取 MaxCharges，写入被夹到 0..MaxCharges | 两者
Skill.ChargeTime=0        ; 每回 1 点充能所需帧数；0=永不自动回复 | 两者
; 普通技能释放时扣 1 点；Production 在放下成功时扣，读条期间不扣
```

## 花费

```ini
Skill.Cost.Money=0        ; 资金；正数扣款，负数加钱；普通技能 Windup 结束时结算，Production 按 Payment | 执行
Skill.Cost.Health=0       ; 生命；正数扣血且要求当前生命严格大于该值，负数回血并封顶最大生命 | 执行
Skill.Cost.Ammo=0         ; 弹药；扣完触发装填 | 执行
Skill.Cost.Counter=       ; AE Counter 名；仅在没写 CounterMark 时作为唯一门槛 | 执行
Skill.Cost.CounterMark=   ; AE Counter 名列表；与 Counter 同时写时列表优先 | 执行
Skill.Cost.CounterGate=AND ; AND 全部够才扣 / OR 任一够即可（只扣满足的第一个） | 执行
Skill.Cost.CounterAmount=1 ; 每个 Mark 需的数量，逗号分隔按 CounterMark 顺序；少写时复用第一项 | 执行
```

## 阶段

**真实执行顺序：`Windup -> Channel -> Cast`**（旧文档写的 Cast→Channel 是错的）。

```ini
Skill.Windup.Duration=0   ; 前摇帧数 | 执行
Skill.Channel.Duration=0  ; 引导帧数 | 执行
Skill.Cast.Duration=0     ; 释放帧数 | 执行
; 0 时长不是"跳过"：Cast=立即结算本段效果；Channel=仍跑一遍开始/结束效果；只有 Windup 整段跳过（连 Start/End 效果都不跑）

; ---- 阶段动画 ----
Skill.Windup.Seq=         ; 步兵动作帧段：起始帧,帧数,朝向倍数（只解析 3 段，第 4 段起被忽略） | 执行
Skill.Windup.StartFrame=0 ; 载具动作起始帧（必须>0 且 FramesPerFacing>0 才生效） | 执行
Skill.Windup.FramesPerFacing=0 ; 载具每个朝向的帧数 | 执行
Skill.Windup.Facings=0    ; 朝向数；0=用类型自身 Facings（再退 8） | 执行
Skill.Windup.FrameRate=1  ; 每帧停留帧数（>=1，越大越慢） | 执行
Skill.Windup.Loop=No      ; 是否循环 | 执行
Skill.Windup.LoopInterval=0 ; 循环间隔；0=帧数×FrameRate | 执行

Skill.Channel.Seq=        ; 同上（步兵：起始帧,帧数,朝向倍数） | 执行
Skill.Channel.StartFrame=0 ; 同上（载具） | 执行
Skill.Channel.FramesPerFacing=0 ; 同上 | 执行
Skill.Channel.Facings=0   ; 同上 | 执行
Skill.Channel.FrameRate=1 ; 同上 | 执行
Skill.Channel.Loop=No     ; 同上 | 执行
Skill.Channel.LoopInterval=0 ; 同上 | 执行

Skill.Cast.Seq=           ; 同上（步兵） | 执行
Skill.Cast.StartFrame=0   ; 同上（载具） | 执行
Skill.Cast.FramesPerFacing=0 ; 同上 | 执行
Skill.Cast.Facings=0      ; 同上 | 执行
Skill.Cast.FrameRate=1    ; 同上 | 执行
Skill.Cast.Loop=No        ; 同上 | 执行
Skill.Cast.LoopInterval=0 ; 同上 | 执行
; 建筑/飞机没有动画分支，写动画不生效
```

## 阶段效果

`<Stage>` = `Windup` / `Channel` / `Cast`，三段各读自己的键。

```ini
Skill.Windup.StartWeapons=        ; 阶段开始时各发射 1 次的武器列表 | 执行
Skill.Windup.StartAttachEffects=  ; 阶段开始时附加的 AE 列表 | 执行
Skill.Windup.EndWeapons=          ; 阶段结束时各发射 1 次的武器列表 | 执行
Skill.Windup.EndAttachEffects=    ; 阶段结束时附加的 AE 列表 | 执行
Skill.Windup.Weapons=             ; 阶段内武器列表 | 执行
Skill.Windup.WeaponIntervals=0    ; 与 Weapons 对齐的间隔帧（缺省 0） | 执行
Skill.Windup.AttachEffects=       ; 阶段内附加的 AE 列表 | 执行
Skill.Windup.AttachEffectIntervals=0 ; 与 AttachEffects 对齐的间隔帧 | 执行
Skill.Windup.RemoveEffects=       ; 阶段内移除的 AE 列表 | 执行
Skill.Windup.RemoveEffectIntervals=0 ; 与 RemoveEffects 对齐的间隔帧 | 执行
Skill.Windup.SpawnTypes=          ; 阶段内生成的单位（TechnoType） | 执行
Skill.Windup.SpawnIntervals=0     ; 与 SpawnTypes 对齐的间隔帧 | 执行
Skill.Windup.SpawnAttachEffects=  ; 附加到本段每个生成物上的 AE（整段共用一份） | 执行
Skill.Windup.SpawnForceMissions=  ; 与 SpawnTypes 对齐的 Mission | 执行
Skill.Windup.Spawn.ForceMission=None ; 没有逐项 SpawnForceMissions 时的默认 Mission | 执行
Skill.Windup.GrantTech=           ; 阶段结束时给施法者所属 House 增加的 Tech 列表（只能加） | 执行
Skill.Windup.TeleportDistance=-1  ; 阶段开始时传送：-1 直接到点击格 / 0 不移动 / 正数最多 N 格（沿连线截断）/ -2 及以下=关闭；不写=不传送 | 执行

Skill.Channel.StartWeapons=       ; 同 Windup | 执行
Skill.Channel.StartAttachEffects= ; 同上 | 执行
Skill.Channel.EndWeapons=         ; 同上 | 执行
Skill.Channel.EndAttachEffects=   ; 同上 | 执行
Skill.Channel.Weapons=            ; 同上 | 执行
Skill.Channel.WeaponIntervals=0   ; 同上 | 执行
Skill.Channel.AttachEffects=      ; 同上 | 执行
Skill.Channel.AttachEffectIntervals=0 ; 同上 | 执行
Skill.Channel.RemoveEffects=      ; 同上 | 执行
Skill.Channel.RemoveEffectIntervals=0 ; 同上 | 执行
Skill.Channel.SpawnTypes=         ; 同上 | 执行
Skill.Channel.SpawnIntervals=0    ; 同上 | 执行
Skill.Channel.SpawnAttachEffects= ; 同上 | 执行
Skill.Channel.SpawnForceMissions= ; 同上 | 执行
Skill.Channel.Spawn.ForceMission=None ; 同上 | 执行
Skill.Channel.GrantTech=          ; 同上 | 执行
Skill.Channel.TeleportDistance=-1 ; 同上 | 执行

Skill.Cast.StartWeapons=          ; 同上 | 执行
Skill.Cast.StartAttachEffects=    ; 同上 | 执行
Skill.Cast.EndWeapons=            ; 同上 | 执行
Skill.Cast.EndAttachEffects=      ; 同上 | 执行
Skill.Cast.Weapons=               ; 同上 | 执行
Skill.Cast.WeaponIntervals=0      ; 同上 | 执行
Skill.Cast.AttachEffects=         ; 同上 | 执行
Skill.Cast.AttachEffectIntervals=0 ; 同上 | 执行
Skill.Cast.RemoveEffects=         ; 同上 | 执行
Skill.Cast.RemoveEffectIntervals=0 ; 同上 | 执行
Skill.Cast.SpawnTypes=            ; 同上 | 执行
Skill.Cast.SpawnIntervals=0       ; 同上 | 执行
Skill.Cast.SpawnAttachEffects=    ; 同上 | 执行
Skill.Cast.SpawnForceMissions=    ; 同上 | 执行
Skill.Cast.Spawn.ForceMission=None ; 同上 | 执行
Skill.Cast.GrantTech=             ; 同上 | 执行
Skill.Cast.TeleportDistance=-1    ; 同上；Cast 段的 Interval<=0 生成在 Cast 结束时结算并消耗对应生产技能的 Ready | 执行

; ---- 旧写法（兼容） ----
Skill.Cast.SpawnType=             ; 单数旧写法；仅当 Cast.SpawnTypes 为空时生效，等价 Cast.SpawnTypes=该项 + SpawnIntervals=0；点击前的占地预检查也只看它 | 执行
Skill.Cast.SpawnAttachEffects=    ; 旧写法：这批生成物的 AE（与上面 Cast 段的同名键是同一个键） | 执行
```

**`Interval` 的真实语义**（旧文档写反了）

| 列表 | `Interval <= 0` | `Interval > 0` |
|---|---|---|
| `Weapons` | 阶段开始立即打 1 次 | 每 N 帧 1 次（第 N 帧首次） |
| `AttachEffects` | 阶段开始立即附 1 次 | 每 N 帧 1 次 |
| `RemoveEffects` | 阶段结束移除 1 次 | 阶段内每 N 帧（结束不再额外移除） |
| `SpawnTypes` | 阶段结束生成 1 次 | 阶段内每 N 帧（结束不再额外生成） |

## 阶段效果设置

```ini
Skill.Windup.WeaponTargetType=Auto  ; Auto/Target 打解析出的目标（Target 类型=目标单位或地面格，Self/Production=自己）/ Self 打自己 | 执行
Skill.Windup.Weapon.IsOnTurret=No   ; 武器是否从炮塔 FLH 发射 | 执行
Skill.Windup.Weapon.OmniFire=No     ; 全向开火；Yes 时跳过转向瞄准（IsAimingReady 恒真） | 执行
Skill.Windup.Weapon.FireFLH=0,0,0   ; 发射 FLH | 执行
Skill.Windup.Weapon.TargetFLH=0,0,0 ; 非空时在"目标坐标+FLH"造一个假目标再开火 | 执行
Skill.Windup.Weapon.FireToTarget=No ; Yes 强制打施法者当前引擎目标（无目标则不开火），覆盖上面的解析 | 执行
Skill.Windup.AttachEffectTargetType=Auto ; Auto 按类型（Self/Production 给自己，Target 给目标）/ Self 只给自己 / Target 只给目标 | 执行

Skill.Channel.WeaponTargetType=Auto ; 同上 | 执行
Skill.Channel.Weapon.IsOnTurret=No  ; 同上 | 执行
Skill.Channel.Weapon.OmniFire=No    ; 同上 | 执行
Skill.Channel.Weapon.FireFLH=0,0,0  ; 同上 | 执行
Skill.Channel.Weapon.TargetFLH=0,0,0 ; 同上 | 执行
Skill.Channel.Weapon.FireToTarget=No ; 同上 | 执行
Skill.Channel.AttachEffectTargetType=Auto ; 同上 | 执行

Skill.Cast.WeaponTargetType=Auto    ; 同上 | 执行
Skill.Cast.Weapon.IsOnTurret=No     ; 同上 | 执行
Skill.Cast.Weapon.OmniFire=No       ; 同上 | 执行
Skill.Cast.Weapon.FireFLH=0,0,0     ; 同上 | 执行
Skill.Cast.Weapon.TargetFLH=0,0,0   ; 同上 | 执行
Skill.Cast.Weapon.FireToTarget=No   ; 同上 | 执行
Skill.Cast.AttachEffectTargetType=Auto ; 同上 | 执行

; ---- [补] 生成/放置预览（三阶段通用，清单未列） ----
Skill.Windup.SpawnUnitPreviewSHP=      ; 放置/指向时跟随鼠标的预览 SHP | UI
Skill.Windup.SpawnUnitPreviewPalette=  ; 预览调色板；空=目标类型所属阵营颜色 | UI
Skill.Windup.PreviewHigh=0             ; 预览动画最大帧（夹到 [PreviewLow, 帧数-1]） | UI
Skill.Windup.PreviewLow=0              ; 预览动画最小帧 | UI
Skill.Windup.AnimRate=1                ; 预览动画每换一帧所需帧数（越大越慢） | UI
; Channel / Cast 段同样各有这五个键；取值优先级 Cast > Channel > Windup（取第一个写了 SHP 的段）
; 三阶段都没写 SpawnUnitPreviewSHP 时该预览路径会解引用空指针（源码缺陷，见附A-11）
```

## Production

```ini
Skill.Production.Duration=0        ; 读条总帧数；GLOBAL 按目标建筑的全局造价公式算 | 两者
Skill.Production.BuildTimeMultiplier=1 ; 全局公式时长倍率（0 或负数=不乘） | 两者
Skill.Production.Mode=Effect       ; Effect 完成时对本技能自身放一次阶段效果 / Building 完成时进入 Ready 等点击放置 | 两者
Skill.Production.Payment=Upfront   ; Upfront 开始一次付清 / PerStep 资金按进度分步扣（其它成本仍在开始付） | 两者
Skill.Production.BuildingType=     ; Building 模式要放置的建筑类型 | 两者
Skill.QueueName=<Section>          ; 队列名；同名技能共享 FIFO，不同名互不影响 | 执行
Skill.Production.AttachEffects=    ; 放置出的建筑上附加的 AE | 执行
; 完成时优先级：有 Next → Next.Mode=Ready 则 Ready+1，否则立刻接续；无 Next → Mode=Building 进 Ready，Mode=Effect 对自己 StartCast
; 订单上限（仅 MaxCharges>0）：outstanding = Ready 数 + 队列订单数 + 在读条(0/1)，>= 剩余充能则拒绝
; 拒绝播 EVA_UnableToComply（AutoCast 触发时静默）；开始读条 EVA_Building；完成 EVA_ConstructionComplete；放不下 EVA_CannotDeployHere
```

## AutoCast

```ini
Skill.AutoCast=No              ; 是否允许自动释放；No 时右键也不能开 | 执行
Skill.AutoCast.DefaultEnabled=Yes ; 单位创建时自动释放是否已开启 | 两者
Skill.AutoCast.Range=0         ; 索敌半径；0=用 Skill.Range；负数=全图扫描；正数=格数 | 执行
Skill.AutoCast.Interval=15     ; 尝试间隔帧 | 执行
Skill.AutoCast.AffectsOwner=No ; 是否选自己 | 执行
Skill.AutoCast.AffectsAllies=No ; 是否选友军 | 执行
Skill.AutoCast.AffectsEnemies=Yes ; 是否选敌军 | 执行
Skill.AutoCast.AffectsCivilian=No ; 是否选平民 | 执行
Skill.AutoCast.AffectTypes=    ; 单位类型白名单 | 执行
Skill.AutoCast.NotAffectTypes= ; 单位类型黑名单 | 执行
Skill.AutoCast.OnlyAffectMarks= ; 目标必须带的 AE mark | 执行
Skill.AutoCast.NotAffectMarks= ; 目标不能带的 AE mark | 执行
; 索敌：AutoCast 过滤 + Skill.Target.* 过滤都要通过，再取最近；MinRange 太近跳过
; Skill.Range=GLOBAL 的技能不会自动索敌；要全图请用 AutoCast.Range=-1
; [补] AutoCast 也复用整套 FilterData 键（AffectTechno/分类/SortBy/AuxBuildings 等）
```

## 连发与光标

```ini
Skill.Repeat=No                ; No 只有按 Shift 才在释放后保持指向 / Yes 不按 Shift 也保持；无可用施法者时不会自动退出指向，只判本次失败 | UI
Skill.Cursor.InRange=Attack    ; 射程内光标 | UI
Skill.Cursor.OutOfRange=AttackOutOfRange ; 射程外光标 | UI
Skill.Cursor.NoCast=NoMove     ; 非法目标/太近/无格时的光标。可用值：Attack/AttackOutOfRange/Default/Move/NoMove/Select/Enter/NoEnter、数字索引、[MouseCursors] 自定义名 | UI
Skill.PreviewRange=0           ; 指向时额外画的黄色圆半径（格）；0=不画 | UI
Skill.RangeCircle=No           ; 选中施法者时画红色射程圈；要求 Range>0 且非 Self、非 GLOBAL | UI

; ---- [补] 失败反馈（清单未列） ----
Skill.FailSound=               ; 释放失败音效名（VocClass） | UI/反馈
Skill.FailEva=                 ; 释放失败 EVA 语音名（VoxClass），优先级高于 FailSound | UI/反馈
```

## 可用性

```ini
Skill.Default=Available        ; Available/Disable/Hide：没有任何 Hide/Disable 条件命中时的状态。写 Hide 可做"满足才出现"，写 Disable 可做"满足才可用" | UI
Skill.RequireAE=               ; 施法者必须具备的 AE 列表 | UI
Skill.RequireMark=             ; 施法者必须具备的 AE mark 列表 | UI
Skill.RequireMode=All          ; All 全部满足 / Any 任一满足 | UI
Skill.OnFail=Hide              ; 前置不过时 Hide 按钮不出现 / Disable 出现但变灰 | UI

; ---- 隐藏条件（命中即隐藏，优先级高于 Disable） ----
Skill.Hide.WithTech=               ; House 的 Tech 全部具备 | UI
Skill.Hide.WithoutTech=            ; House 的 Tech 一个都没有 | UI
Skill.Hide.WithPrerequisite=       ; House 当前拥有这些类型（CountOwnedNow，含不在场/在建） | UI
Skill.Hide.WithoutPrerequisite=    ; House 当前不拥有这些类型 | UI
Skill.Hide.WithOwnedTypes=         ; 这些类型在场数量（CountOwnedAndPresent）分别达到阈值 | UI
Skill.Hide.WithOwnedTypesNums=     ; 一一对应的阈值，如 5,5；缺省每项 1 | UI
Skill.Hide.WithoutOwnedTypes=      ; 这些类型在场数量分别低于阈值 | UI
Skill.Hide.WithoutOwnedTypesNums=  ; 对应阈值；缺省每项 1 | UI
Skill.Hide.WithAttachEffects=      ; 施法者身上全部具备这些 AE | UI
Skill.Hide.WithoutAttachEffects=   ; 施法者身上一个都没有这些 AE | UI
Skill.Hide.WithMarks=              ; 施法者身上全部具备这些 AE mark | UI
Skill.Hide.WithoutMarks=           ; 施法者身上一个都没有这些 AE mark | UI
Skill.Hide.BelowVeteran=No         ; 设计意图是"低于老兵时隐藏"，但当前实现写成 rank > Veteran（只在精英命中），见附A-4 | UI
Skill.Hide.BelowElite=No           ; 设计意图是"低于精英时隐藏"，当前实现 rank > Elite，正常等级永不命中 | UI

; ---- 变灰条件（命中且未被 Hide 优先） ----
Skill.Disable.WithTech=            ; 同上（命中则变灰） | UI
Skill.Disable.WithoutTech=         ; 同上 | UI
Skill.Disable.WithPrerequisite=    ; 同上 | UI
Skill.Disable.WithoutPrerequisite= ; 同上 | UI
Skill.Disable.WithOwnedTypes=      ; 同上 | UI
Skill.Disable.WithOwnedTypesNums=  ; 同上 | UI
Skill.Disable.WithoutOwnedTypes=   ; 同上 | UI
Skill.Disable.WithoutOwnedTypesNums= ; 同上 | UI
Skill.Disable.WithAttachEffects=   ; 同上 | UI
Skill.Disable.WithoutAttachEffects= ; 同上 | UI
Skill.Disable.WithMarks=           ; 同上 | UI
Skill.Disable.WithoutMarks=        ; 同上 | UI
Skill.Disable.BelowVeteran=No      ; 同上（当前实现与命名相反） | UI
Skill.Disable.BelowElite=No        ; 同上（当前实现永不命中） | UI
; 判定顺序：Hide 命中 -> Hide；否则 Disable 命中 -> Disable；否则 Skill.Default
; 同一集合内"不同条件类型之间是 OR"，同一类型内多值是 AND（With* 需全部具备、Without* 需全部不具备）
```

## UI CommandSet

```ini
UI.Scope=Unit              ; Unit 才会被当单位面板用 / Global / Inherit（非 Unit 会被单位面板、扩展面板、Combine 跳过；全局面板只看 UI.IsGlobal） | UI
UI.IsGlobal=No             ; Yes=作为全局面板：全图扫描绑定该 Set 的己方单位，有匹配单位就显示（最多同时 8 个） | UI
UI.Priority=0              ; 同类型多面板竞争，大者优先；全局面板也按它降序 | UI
UI.Anchor=Screen           ; Screen 屏幕 / Unit 跟随施法单位 / Parent 相对父面板（无父面板时回落 Screen） | UI
UI.ScreenAnchor=BottomRight ; 只实现 TopLeft/TopRight/BottomLeft/BottomRight；写 Top、TopCenter 等会导致面板不显示并打 not implemented yet | UI
UI.X=-8                    ; 水平偏移（像素） | UI
UI.Y=-8                    ; 垂直偏移（像素） | UI
UI.Layout=Grid             ; Horizontal 单行 / Vertical 单列 / Grid 网格 | UI
UI.Columns=0               ; 列数；0=自动。与 Rows 同时 >0 时变成"固定 X×Y 个物理格位" | UI
UI.Rows=0                  ; 行数；0=自动 | UI
UI.ButtonWidth=60          ; 按钮宽（夹到 16..128） | UI
UI.ButtonHeight=48         ; 按钮高（夹到 16..128） | UI
UI.Spacing=4               ; 间距（夹到 0..32） | UI
UI.Background=             ; 面板背景 SHP（第 0 帧）；空=纯色深灰底+灰边 | UI
UI.Palette=                ; 背景 SHP 调色板；空=默认 PALETTE.PAL | UI
UI.Cloak=gclock2.shp       ; 充能/冷却表盘 SHP；按钮只取左上角按钮尺寸 | UI
UI.Darken=darken.shp       ; 标灰 SHP；按钮只取左上角按钮尺寸 | UI
UI.VisibleSelection=Single ; Single 只在恰好选中 1 个单位时显示 / 其它值=任意选择数（只作用于单位面板） | UI
UI.Combine=No              ; Yes 把"其它选中单位类型"的按钮补进本面板（只补空槽、不覆盖；只在顶层面板生效） | UI
UI.Buttons=                ; 顺序按钮列表（占 0..N-1 槽）；写了任意 UI.SlotN 后整个被忽略 | UI
UI.Slot1=                  ; 第 1 槽候选（可写多个，逗号分隔，按顺序挑第一个可用） | UI
UI.Slot2=                  ; 同上 | UI
UI.Slot3=                  ; 同上 | UI
UI.Slot4=                  ; 同上 | UI
UI.Slot5=                  ; 同上 | UI
UI.Slot6=                  ; 同上 | UI
UI.Slot7=                  ; 同上 | UI
UI.Slot8=                  ; 同上 | UI
UI.Slot9=                  ; 同上 | UI
UI.Slot10=                 ; 同上 | UI
UI.Slot11=                 ; 同上 | UI
UI.Slot12=                 ; 同上 | UI
UI.Slot13=                 ; 同上 | UI
UI.Slot14=                 ; 同上 | UI
UI.Slot15=                 ; 同上 | UI
UI.Slot16=                 ; 同上 | UI
UI.Slot17=                 ; 同上 | UI
UI.Slot18=                 ; 同上 | UI
UI.Slot19=                 ; 同上 | UI
UI.Slot20=                 ; 同上 | UI
UI.Slot21=                 ; 同上 | UI
UI.Slot22=                 ; 同上 | UI
UI.Slot23=                 ; 同上 | UI
UI.Slot24=                 ; 同上 | UI
UI.Slot25=                 ; 同上 | UI
UI.Slot26=                 ; 同上 | UI
UI.Slot27=                 ; 同上 | UI
UI.Slot28=                 ; 同上 | UI
UI.Slot29=                 ; 同上 | UI
UI.Slot30=                 ; 同上 | UI
UI.Slot31=                 ; 同上 | UI
UI.Slot32=                 ; 同上 | UI
; 槽位规则：号=显示位置+1，中间空槽保留为空位（写 Slot5 前面空 4 格）
;   候选里跳过：按钮不可见 / 技能可用性=Hide；可用性=Disable 记为 fallback；找到 Available 立即用；都没有则用 fallback（变灰）
;   全局/扩展面板的槽位会紧凑排列，单位面板保留空洞
UI.RequireAE=              ; 面板显示所需 AE（目前只在单位面板生效；全局/扩展面板不检查面板级条件） | UI
UI.RequireMark=            ; 面板显示所需 AE mark（同上） | UI
UI.RequireMode=All         ; All/Any（同上） | UI
; 注册探测：段里必须至少有一条 UI.Buttons / UI.Slot1 / UI.Layout / UI.Scope，否则整段不注册
```

## UI CommandButton

```ini
UI.Action=CastSkill        ; CastSkill / OpenSet / Back / Cancel / Nothing（只显示图标+Tooltip）/ ChannelTogglePause【未实现】/ ChannelCancel【未实现】 | UI
UI.Skill=                  ; CastSkill 绑定的技能段名；注册按钮时即注册该技能 | UI
UI.CommandSet=             ; OpenSet 打开的子面板 ID | UI
UI.Icon=                   ; SHP 图标（固定 CAMEO_PAL） | UI
UI.IconFrame=0             ; SHP 帧号 | UI
UI.IconPCX=                ; PCX 图标；只在没有 SHP 图标时使用 | UI
UI.UIName=                 ; CSF 字符串名（Tooltip 文案） | UI
UI.Text=                   ; 直接文本（没有 UIName 时用） | UI
UI.Description=            ; 说明文本；当前不绘制 | 元数据
UI.Hotkey=                 ; A-Z / 0-9 / F1-F12 / Space / Tab / Enter / Esc；按下沿触发，不检查按钮是否因条件变灰 | UI
UI.RequireAE=              ; 按钮显示所需 AE | UI
UI.RequireMark=            ; 按钮显示所需 AE mark | UI
UI.RequireMode=All         ; All/Any | UI
UI.OnFail=Hide             ; 条件不满足时 Hide 不显示 / Disable 变灰 | UI
; 注册探测：段里必须至少有一条 UI.Action / UI.Skill / UI.Icon / UI.IconPCX / UI.UIName / UI.Text
; 按钮没有 UI.Palette（旧文档写错）；按钮调色板固定
```

## AE：Skill 效果器

写在带 Skill 效果器的 AE 段里，解析在 `EffectType/Effect/SkillData.h`。

```ini
Skill.Cooldown.Target1=    ; 第 1 个冷却目标（技能段名） | 执行
Skill.Cooldown.Mode1=SET   ; SET/ADD/SUB（也接受以 S/A/U/D 开头） | 执行
Skill.Cooldown.Num1=0      ; 冷却数值 | 执行
Skill.Cooldown.Target2=    ; 同上（[补] 索引实际支持 1..63，清单只列到 4） | 执行
Skill.Cooldown.Mode2=SET   ; 同上 | 执行
Skill.Cooldown.Num2=0      ; 同上 | 执行
Skill.Cooldown.Target3=    ; 同上 | 执行
Skill.Cooldown.Mode3=SET   ; 同上 | 执行
Skill.Cooldown.Num3=0      ; 同上 | 执行
Skill.Cooldown.Target4=    ; 同上 | 执行
Skill.Cooldown.Mode4=SET   ; 同上 | 执行
Skill.Cooldown.Num4=0      ; 同上 | 执行

Skill.Charge.Target1=      ; 第 1 个充能目标（技能段名） | 执行
Skill.Charge.Mode1=SET     ; SET/ADD/SUB | 执行
Skill.Charge.Num1=0        ; 充能数值；最终夹到 0..MaxCharges | 执行
Skill.Charge.Target2=      ; 同上（[补] 索引 1..63） | 执行
Skill.Charge.Mode2=SET     ; 同上 | 执行
Skill.Charge.Num2=0        ; 同上 | 执行
Skill.Charge.Target3=      ; 同上 | 执行
Skill.Charge.Mode3=SET     ; 同上 | 执行
Skill.Charge.Num3=0        ; 同上 | 执行
Skill.Charge.Target4=      ; 同上 | 执行
Skill.Charge.Mode4=SET     ; 同上 | 执行
Skill.Charge.Num4=0        ; 同上 | 执行

Skill.Grant=               ; 授予技能列表（AE 结束时恢复原状态） | 执行
Skill.CommandSetGrant=     ; 授予额外单位面板列表；显示在单位面板旁的扩展面板（AE 结束时撤销） | UI
Skill.Remove=              ; 移除技能列表（AE 结束时恢复） | 执行
Skill.GrantTech=           ; 给宿主 House 加 Tech【未实现：解析但不执行】 | —
Skill.RemoveTech=          ; 给宿主 House 移除 Tech【未实现：解析但不执行】 | —

Skill.KillChanneling.AffectTypes=    ; 允许被打断的技能名列表 | 执行
Skill.KillChanneling.NotAffectTypes= ; 禁止被打断（优先） | 执行
Skill.KillChanneling.AffectMarks=    ; 允许被打断的技能 Mark（匹配 Skill.Marks） | 执行
Skill.KillChanneling.NotAffectMarks= ; 禁止被打断（优先） | 执行
Skill.KillChanneling.KillAll=No      ; Yes 无视过滤打断所有引导 | 执行
Skill.KillChanneling=                ; 兼容旧字段：按技能名打断（作为 AffectTypes 的隐式填充） | 执行
Skill.KillChannelingMarks=           ; 兼容旧字段：按技能标签打断（作为 AffectMarks 的隐式填充） | 执行
```

## [SkillUI] 全局设置（清单未列）

```ini
; 注意：这是全局段，不是某个 CommandSet 上的键
UI.ButtonWidth=60          ; 全局按钮宽默认值 | UI
UI.ButtonHeight=48         ; 全局按钮高默认值 | UI
UI.Spacing=4               ; 全局间距默认值 | UI
UI.GroupSwitchKey=0xC0     ; 多选不同兵种时切换显示哪一组的按键（VK 码，夹到 1..255；0xC0=~） | UI
```

---

## 附A 关键语义与旧文档勘误

1. **阶段顺序**：`Windup -> Channel -> Cast`（旧文档 `Windup -> Cast -> Channel` 错误）。
2. **阶段=0 不是跳过**：`Cast` 立即结算本段效果；`Channel` 仍跑开始/结束一次性效果；只有 `Windup` 整段跳过（连 Start/End 都不跑）。
3. **`Interval<=0`**：`Weapons`/`AttachEffects` 是"阶段开始立即执行一次"；`RemoveEffects`/`SpawnTypes` 是"阶段结束执行一次"。旧文档"<=0 不触发"错误。
4. **`BelowVeteran`/`BelowElite`** 比较方向与命名相反（`rank > Veteran` / `rank > Elite`）：前者只在精英命中，后者正常等级永不命中。属已解析、语义异常，不要依赖。
5. **Hide/Disable 条件集内部是 OR**：不同条件类型同时写会互相放宽，无法当"与"用；要"与"请把同类条件写进同一列表。
6. **`AffectsAllies` 会连带改写 `AffectsOwner`**。
7. **`Skill.Range` 任何 <=0 都不比较距离**，`-1`/`-10`/`0` 等价（旧注释"0.. / -10=接触"不准）。
8. **`Skill.Range=GLOBAL` 会让 AutoCast 直接跳过索敌**；AutoCast 全图要用 `AutoCast.Range=-1`。
9. **`Next.Mode=Ready` 只对 Production 生效**；**`Next.Count` 只约束自链**。
10. **Production 右键没有"开启 AutoCast"的可达路径**（暂停/取消分支后直接 return，后面的开启代码是死代码），只能靠 `AutoCast.DefaultEnabled`。
11. **放置预览空指针**：三阶段都没写 `SpawnUnitPreviewSHP` 时 `DrawPlacementPreview` 仍解引用空的"预览阶段"，源码现状属缺陷；用到预览的技能务必写一条。
12. **技能段/面板段/按钮段都有注册探测**：段里只有一条不被探测的键会导致整段不注册（技能段建议永远写 `Skill.Name`）。
13. **`Skill.Hide.*` 在 `UI.Buttons` 下只是不画按钮、位置留空**；要"条件替换按钮"只能用 `UI.Slot*`。
14. **面板级 `UI.Require*` 只在单位面板生效**；按钮级 `UI.Require*` 各面板都有效。
15. **旧文档记过但源码没有的键**：`UI.MaxRows`、`UI.MaxColumns`、`UI.CasterSelection`、按钮 `UI.Palette`、`Skill.<Stage>.Sequence`、`Skill.Production.ForceMission`。写了不会报错，但也不会生效。

## 附B 未实现 / 预留（不要写进正式配置）

| 项 | 现状 | 替代 |
|---|---|---|
| `UI.Group` | **未解析，待实现**（只有全局 `[SkillUI] UI.GroupSwitchKey`，与它无关） | 用 `UI.GroupSwitchKey` 做分组切换 |
| `UI.CasterSelection` | 旧文档写过（默认 `NearestReady`），parser 未解析，**未实现/待确认** | 用 `Skill.SelectCaster` |
| `UI.MaxRows` / `UI.MaxColumns` | 未解析 | `UI.Columns` / `UI.Rows` |
| 按钮 `UI.Palette` | 未解析（`UI.Palette` 只属于 CommandSet，只作用于背景） | 不可替代 |
| `Skill.<Stage>.Sequence` | 未解析 | `Skill.<Stage>.Seq` |
| `Skill.Production.ForceMission` | 未解析 | `Skill.Cast.Spawn.ForceMission` / `SpawnForceMissions` |
| `Skill.RangeCircleCombine` | 结构体字段存在，但没有任何 INI 键读取它 | 射程圈总是逐个画 |
| `UI.Action=ChannelTogglePause` | 能解析成枚举，无处理分支 | 不可替代 |
| `UI.Action=ChannelCancel` | 同上 | 不可替代 |
| AE `Skill.GrantTech` / `Skill.RemoveTech` | 解析但不执行 | 阶段级 `Skill.<Stage>.GrantTech` |
| `UI.ScreenAnchor=Top` / `TopCenter` | 不支持 | 用四角值 |

## 附C 回填清单（源码已支持、INI 尚未收录的键）

`Skills=`、`UI.CommandSets=`、`Skill.UseOnSelf`、`Skill.Target.AffectTechno`/`AffectBuilding`/`AffectInfantry`/`AffectUnit`/`AffectAircraft`/`AffectBullet`/`AffectMissile`/`AffectTorpedo`/`AffectCannon`/`AffectBomb`/`AffectStand`/`AffectSelf`/`AffectInAir`/`SortBy`/`AuxBuildings`/`NegBuildings`/`OnlyAffectMyBullet`/`OnlyAffectBulletShooter`/`OnlyAffectSpawnOwner`、`Skill.<Stage>.SpawnUnitPreviewSHP`/`SpawnUnitPreviewPalette`/`PreviewHigh`/`PreviewLow`/`AnimRate`、`Skill.FailSound`/`Skill.FailEva`、`[SkillUI] UI.ButtonWidth`/`UI.ButtonHeight`/`UI.Spacing`/`UI.GroupSwitchKey`、AE `Skill.Cooldown.*`/`Skill.Charge.*` 的 5..63 号索引。
