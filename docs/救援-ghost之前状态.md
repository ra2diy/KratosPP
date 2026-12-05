# 救援记录：Ghost 引入之前的状态

## 定位方法

会话记录：

```text
C:\Users\HYMOD\.dsh\sessions\--I-KratosAI--\session-065da158-f90e-4828-9e14-09a90ede3075\session.v4.jsonl.zstd
```

解压后按 `tool/call` 顺序定位：

```text
turn 462, step 8, seq 44628
```

这是第一次写入 `PlacementGhost` 的调用。  
该调用之前的状态，就是本记录保存的状态。

参考基线：

```text
d80ea6c feat(skill): teleport, spawn mission and hover polish
```

## 恢复内容

保留：

- Ares 风格建筑传送
- 单位 `TryGetLandingPoint` + `TryPutTechno`
- 三阶段 `TeleportDistance`
  - `Skill.Windup.TeleportDistance`
  - `Skill.Channel.TeleportDistance`
  - `Skill.Cast.TeleportDistance`
- 阶段设置统一
  - `GetAimStage`
  - `GetAimSettings`
  - Windup/Channel 瞄准与 OmniFire
- `Windup.StartWeapons` / `StartAttachEffects` 在 Windup 开始执行
- 光标默认值兜底
- 建筑 foundation 红色预览

不包含：

- `PlacementGhost`
- 固定 ghost 绘制
- ghost footprint 重叠检查
- ghost 生命周期清理
- ghost 取消/死亡/新指令清理

## foundation 预览

这个版本使用当时“难看”的四角包围盒：

- `GetFoundationCells`
- `IsHardBlockedCell`
- `DrawFoundationBlockers`
- 四角投影 `±128`
- `FillRectTrans(..., 80)`

后续的 60×30 菱形版本不在这个存档里。

## 恢复方式

直接回退到本次 commit 即可：

```powershell
git reset --hard <pre-ghost-commit>
```

不要使用 `I:\temp\skill-broken.patch`。  
那个 patch 包含 ghost 和菱形预览，是崩溃前状态，不是这个存档。

## 重新引入 ghost 的建议

不要一次合并全部 ghost 改动。按以下顺序：

1. 只加 `PlacementGhost` 数据结构和空 registry，确认 `SkillStatus` 能正常构造
2. 只加跟随鼠标预览，不占位
3. 加固定 ghost 绘制
4. 加 footprint 重叠检查
5. 最后加取消/死亡/新指令清理

每一步都要先确认 UI 按钮正常。
