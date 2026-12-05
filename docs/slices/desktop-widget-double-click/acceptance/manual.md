# 验收用例

## A1 构建

```
pwsh -ExecutionPolicy Bypass -File tools/build.ps1
```

通过判据：退出码 0，`dist/Atrium/Atrium.exe` 存在且时间戳新于本次改动。

## A2 单元测试

```
cmake --build native/build/local --target atrium_unit_tests
native/build/local/tests/atrium_unit_tests.exe
```

通过判据：退出码 0，283 个用例全过。

## A3 空白处双击隐藏 / 恢复（人工，可执行步骤）

前置：设置中开启桌面小组件；桌面有至少一个小组件；桌面上有可见图标。

1. 在桌面空白处双击左键。
   期望：小组件立即消失；日志 `widgets: desktop double-click -> hidden`。
2. 原地再双击。
   期望：小组件立即按原位置淡入；日志 `widgets: desktop double-click -> shown`。

## A4 图标不触发

1. 双击桌面上的应用图标（如“此电脑”）。
   期望：应用照常打开；小组件可能瞬间隐藏，但在应用抢到前台后自动恢复；日志 `widgets: desktop double-click ignored (foreground CabinetWClass)`。

## A5 Coodesker 桌面层

前置：Coodesker（小智桌面）接管桌面图标。

1. 空白处双击：同 A3。
2. 图标处双击：同 A4。
   说明：该层自绘图标，没有可查询的逐点命中，靠 450ms 内的前台变化区分。

## A6 设置开关

1. 设置 → 小组件 → 右侧“桌面”区，关闭“双击桌面隐藏”。
   期望：开关状态写入 `settings.json` 的 `widgetDoubleClickHide`；此后空白双击不再切换，若当时处于隐藏则立即恢复显示。
2. 重新打开开关。
   期望：手势恢复。

## A7 隐藏期间的状态

1. 隐藏后切换分辨率或拔插显示器：组件仍隐藏。
2. 隐藏期间关闭再开启小组件模块：重新开启后显示（状态不持久化）。
3. 双击图标导致应用启动：不隐藏。
