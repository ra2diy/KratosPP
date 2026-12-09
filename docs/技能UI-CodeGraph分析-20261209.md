# 技能 UI CodeGraph 分析（2026-12-09）

> 工具：[colbymchenry/codegraph](https://github.com/colbymchenry/codegraph) v1.6.7
> 项目：`I:\kratos-skill+UI`
> 索引方式：`codegraph init --local-only -y`（`.codegraph/` 自忽略，不进 git）
> 运行状态：只读分析，未部署、未运行游戏

## 一、索引结果

```text
Files:  951
Nodes:  17,475
Edges:  40,668
DB:     38.39 MB
Backend: node:sqlite / WAL
```

语言分布：

```text
C++    800 files (799 with symbols)
Python 143 files
C        8 files
```

图覆盖了 `SkillUI` / `SkillStatus` / 资源效果器 / Hook 文件的主体结构，但有两类已知盲区：

```text
1. Hook 宏（DEFINE_HOOK）里的回调在图上是 file-level，不会连成函数节点；
2. 虚调用/事件分发（如 SkillStatus::OnUpdate）可能显示 0 callers。
```

因此图适合看“谁调用谁、影响面、循环依赖”，不适合替代反汇编或运行期验证。

## 二、循环依赖

```text
3 组，9 个文件：

Common.h <-> EventSystems/EventSystem.h
YRpp/BasicStructures.h <-> GeneralStructures.h <-> Matrix3D.h
YRpp/AITriggerTypeClass.h <-> GameClasses.h <-> LoadProgressManager.h <-> YRPP.h
```

技能 UI 自身没有循环依赖：

```text
SkillUI -> SkillStatus -> SkillUI
```

在图上没有形成强连通环；当前的分层（UI / runtime / effect / hook）是单向的。

## 三、资源事件 fan-in

### OnAmmoChanged

图上有 7 个调用点：

```text
SkillStatus.cpp:2050            OnAmmoChanged 本体
TechnoExtHook.cpp:1492          Fire 扣弹 hook
AmmoEffect.cpp:82               CalculateRemainingDamage
AmmoEffect.cpp:179              ModifyAmmo
AmmoTriggerEffect.cpp:115       Watch
AutoFireAreaWeapon.cpp:73       OnUpdate
SkillStatus.cpp:332             OnUpdate 变化检测
SkillStatus.cpp:2535            Pay
```

`impact OnAmmoChanged` 给出 15 个受影响符号，主要落在：

```text
Pay / ExecuteCast / StartProduction
AmmoEffect（4 个方法）
AmmoTriggerEffect（3 个方法）
AutoFireAreaWeapon
```

说明弹药报告已经覆盖“技能扣弹、效果器直接写、自动开火、装填变化”四类入口，和上一轮修补一致。

### OnHealthChanged

图上有 4 组调用者：

```text
TechnoExtHook.cpp:1463          伤害/自愈/维修 hook（file-level）
DamageSelfEffect.cpp:155        直接扣血
DamageControlState.cpp:284/306  免死置 1 / 负伤害治疗
SkillStatus.cpp:2518            Pay CostHealth
```

### OnMoneyChanged

图只显示：

```text
TechnoExtHook.cpp:1524          三个 HouseClass Balance hook（file-level）
```

金钱没有像弹药那样的直接写入口；这和“GiveMoney/TakeMoney 是集中入口”的反汇编结论一致。

## 四、报告过滤链

图上的实际调用链：

```text
ReportUiChange
  -> ShouldReport(unit, skillId)         // 生产者过滤
  -> EnqueueReport
       -> SkillUiEvents.push_back

FlushSkillUiEvents
  -> ShouldReport(unit, skillId)         // 消费端再检查
  -> OnSkillChanged
```

`EnqueueReport` 现在只有 `ReportUiChange` 一个调用者；E3 已删掉 `EnqueueReport` 内的第二次查找。
消费端 `FlushSkillUiEvents` 的检查必须保留：报告入队后、Flush 前订阅可能已经消失。

`RefreshCostAffordability` 的调用者：

```text
OnCounterChanged
OnHealthChanged
CheckCostReports
OnAmmoChanged
```

其中 `OnMoneyChanged -> CheckCostReports -> RefreshCostAffordability`，金钱变化最终会进入同一条 Cost 刷新链。

## 五、当前可继续优化的点

### P1 IsUnitReported 每 tick（已优化）

`SkillStatus` 增加本地 `Reported` 标志：

```text
UpdateCostWatchers 根据 Subscriptions 更新 Reported
OnUpdate 只读 Reported，不再每 tick 查 map
```

`Subscriptions` 仍是唯一所有权；`Reported` 只是缓存的布尔结果，不参与订阅判断。

### P1 ChooseCasterFromPool 逐候选中日志（已删除）

所有技能/UI 调试日志已删除，包含该 `[SkillPool]` 逐候选日志。

### P2 GetGlobalCarrierUnits 每次排序（已缓存）

```text
GlobalCarrierOrder + GlobalCarrierOrderDirty
```

`GlobalCarrierIndex` 的每次变更都会调用 `InvalidateGlobalCarrierOrder`；
`GetGlobalCarrierUnits` 只在 Dirty 时重建并排序，之后直接返回缓存。

### P2 LastKnownBalance（已删除）

无消费者的 `LastKnownBalance` 字段已移除。

## 六、结论

```text
[√] 技能 UI 无自身循环依赖
[√] 弹药/HP 报告 fan-in 已覆盖主要修改入口
[√] 金钱确认只有 Give/Take 集中入口
[√] 报告生产者/消费者过滤链清晰
[√] 每 tick 订阅查询 -> 本地 Reported 标志
[√] 逐候选/全部技能 UI 日志 -> 已删除
[√] GlobalCarrier 排序 -> Dirty 缓存
[√] LastKnownBalance -> 已删除
```

## 七、工具环境

```text
CLI: C:\Users\HYMOD\AppData\Local\codegraph\current\bin\codegraph.cmd
Version: 1.6.7
Index: I:\kratos-skill+UI\.codegraph
```

安装时提示 PATH 上已有一个 npm 版 `codegraph`；本次使用上面这个完整路径调用，
未覆盖/卸载旧版。索引使用 `--local-only`，不会出现在 git 状态里。
