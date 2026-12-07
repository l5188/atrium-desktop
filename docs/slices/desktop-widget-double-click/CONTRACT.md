# CONTRACT

## 触发判定

输入：`WH_MOUSE_LL` 的 `WM_LBUTTONDOWN`，屏幕坐标 `pt`，时间 `t = GetTickCount64()`。

1. **桌面表面**（`AtDesktopSurface(pt)`）：`WindowFromPoint(pt)` 的类名为 `Progman`、`WorkerW`、`SysListView32`、`SHELLDLL_DefView`；或 `_cls_desk_` 且窗口所属进程的可执行文件名以 `coodesker` 开头。其它窗口（含 Atrium 自己的窗口）一律不算。不再跨进程调用 `LVM_HITTEST`（实测 `SendMessageTimeout` 直接失败）。
2. **双击**：第一次按下落在桌面表面；第二次按下与它间隔 `<= GetDoubleClickTime()`，且 `|dx| <= SM_CXDOUBLECLK/2`、`|dy| <= SM_CYDOUBLECLK/2`。第二次按下的窗口不再要求是桌面表面（第一次点击可能弹出提示或选中浮层）。
   - 中间任何一次不落在桌面表面的左键按下清零计时。
   - 双击成立后清零，避免第三次点击再次触发。
   - 任何新的左键按下都取消上一次尚未完成的判定。

## 空白与图标的区分

桌面图标管理器（Coodesker）整层自绘，但系统自己的桌面 ListView 仍保有全部图标的位置。双击成立时，直接问它：

1. 找到 `Progman/WorkerW → SHELLDLL_DefView → SysListView32`。
2. ListView 不可见（桌面图标被隐藏）→ 视为空白。
3. `AccessibleObjectFromWindow(OBJID_CLIENT, IID_IAccessible)` 后 `accHitTest(x, y)` 返回子项（`VT_I4 > 0` 或 `VT_DISPATCH`）→ 图标；`CHILDID_SELF` → 空白。
4. 图标 → 不切换；空白 → 立即切换。
5. 取不到 ListView 或 hit test 失败（`Unknown`）→ 立即切换，并启用旧的 2 秒观察：应用抢到前台或出现新的应用窗口就撤回。

已知限制：Coodesker 自绘的图标位置若与系统 ListView 不一致，会按系统位置判断；图标被隐藏时一律按空白处理。

## 显隐

- 状态 `desktopHidden_`（进程内，不持久化），默认 `false`。
- 触发时取反，然后：
  - 隐藏：对每个小组件 `Surface::Hide(false)`。
  - 恢复：对每个小组件 `Place(w, false)`（原有淡入/弹出动画保留）。
- 隐藏期间 `Place()` 不得把窗口显示出来；新加、换显示器、重排都保持隐藏。
- 没有小组件时双击不切换、不记录状态。

## 设置项

- 键名 `widgetDoubleClickHide`，默认 `true`。
- 关闭时：移除鼠标监听、取消待定判定、若当前处于隐藏则立即恢复显示。
- 设置界面：小组件页右侧面板「桌面」区，桌面小组件开关下方的独立开关。

## 生命周期

- 监听器在 `SetEnabled(true)` 且设置为开时注册，任一条件不满足时注销；消息发往 `DesktopWidgets` 的宿主窗口。
- 每次切换写一行日志：`widgets: desktop double-click -> hidden/shown`。

## 边界

- 不调用 `SetForegroundWindow`，不改变焦点。
- 不吞掉桌面原本的单击/双击（监听只读，低层钩子返回 `CallNextHookEx`）。
