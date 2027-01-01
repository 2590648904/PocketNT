# What should it do, and what would you use it for?

**最高优先级：让屏幕按键的透明度真正可自定义，尤其是“背景透明，但文字和边框仍清楚可见”。** 目前浅色实体按键在游戏、桌面软件和全屏内容上容易遮挡画面。希望在 PocketNT 现有屏幕按键和虚拟手柄基础上，逐步增强透明度、样式、编辑与配置能力。

**English summary for maintainers:** Please make on-screen control opacity configurable first: a quick global opacity slider, independent fill/text/border alpha, configurable idle/pressed appearance, and an editor that remains usable even for invisible controls. Then improve independent width/height, duplication, key/mouse bindings, groups and named/importable layouts. FoldCraftLauncher (FCL) is a reference for selected implementation ideas; this proposal is about adapting useful ideas to PocketNT's existing ScreenKeys / VirtualGamepad / Windows input architecture. It does not ask for an FCL UI clone or its Minecraft backend. The source map, migration plan, acceptance criteria and screenshots below are intended to make the work easy to split into small changes.

## 1. 调研范围与现有基础

阅读了两个项目的 README、相关 Android 实现，并结合实际界面截图核对交互。源码基线固定如下，下面的源码链接均指向固定提交，便于后续代码变化后继续定位：

| 项目 | 阅读基线 | 项目定位 |
| --- | --- | --- |
| PocketNT | [fcddedbc0fc291c025c62d3351d3055778133850](https://github.com/everettjf/PocketNT/tree/fcddedbc0fc291c025c62d3351d3055778133850) | Android 上的用户态 NT 内核及 Windows 程序宿主；当前请求主要针对 Android Java 控件层 |
| FCL | [37b9b1a9e50e21b5442c512d3578d0f9c2981f5f](https://github.com/FCL-Team/FoldCraftLauncher/tree/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f) | Minecraft Java 启动器；借鉴其触屏布局编辑、样式与配置分层 |

PocketNT **已经具备**：选择键盘按键、拖拽位置、点击轮换三档大小、多键同时按住、按键重复、布局持久化、隐藏时释放输入、可摆放的 XInput 虚拟手柄。这些都应保留并继续扩展。本 issue 的主要缺口是“用户可以控制到什么程度”，不能把已有的半透明、多点触控或虚拟手柄写成完全没有。

相关已有工作：

- #1169：作者已记录按键尺寸超过 76 dp / 拖动角落自由缩放的需求，本提案的尺寸部分可并入该项。
- #1010：虚拟手柄多布局、命名、导入导出。
- #1130：每款游戏保存和加载独立按键配置。
- #737：方向轮 / 摇杆相关历史需求，已关闭；当前已有 VirtualGamepad，不应重复要求“从零添加手柄”。键盘映射方向轮和 XInput 摇杆是不同输出类型，应明确区分。

## 2. 截图：当前使用体验与参考交互

### 2.1 PocketNT 当前的按键选择与运行状态

![PocketNT：按键勾选入口](https://raw.githubusercontent.com/2590648904/PocketNT/docs/touch-controls-reference-20270101/docs/research/touch-controls/screenshots/01-pocketnt-key-picker.jpg)

*PocketNT：按键勾选入口*

![PocketNT：按键摆放模式](https://raw.githubusercontent.com/2590648904/PocketNT/docs/touch-controls-reference-20270101/docs/research/touch-controls/screenshots/02-pocketnt-edit-layout.jpg)

*PocketNT：按键摆放模式*

![PocketNT：退出编辑后的按键外观](https://raw.githubusercontent.com/2590648904/PocketNT/docs/touch-controls-reference-20270101/docs/research/touch-controls/screenshots/03-pocketnt-runtime.jpg)

*PocketNT：退出编辑后的按键外观*

当前交互简单，适合快速添加少数键；但大量按键同时出现时，浅色填充仍遮挡内容。这里的问题不是“没有透明度”，而是**只有固定整体 Alpha，无法把背景单独调淡、保留文字辨识度，也无法针对不同游戏保存不同透明度和外观**。

### 2.2 参考项目：减少遮挡且可就地编辑

![FCL 参考：透明填充、轮廓与标签组成的屏幕按键](https://raw.githubusercontent.com/2590648904/PocketNT/docs/touch-controls-reference-20270101/docs/research/touch-controls/screenshots/04-fcl-runtime.jpg)

*FCL 参考：透明填充、轮廓与标签组成的屏幕按键*

![FCL 参考：全局控件不透明度、编辑模式和控件边缘入口](https://raw.githubusercontent.com/2590648904/PocketNT/docs/touch-controls-reference-20270101/docs/research/touch-controls/screenshots/05-fcl-opacity-menu.jpg)

*FCL 参考：全局控件不透明度、编辑模式和控件边缘入口*

这里可以看到“控件不透明度”入口。**截图中数值为 100%，这只证明入口存在，不代表这里演示了调节滑块，也不等于填充颜色本身不透明**；颜色自身的 Alpha 与全局控件 Alpha 是两层。FCL 当前菜单滑块范围是 10–100%，下文建议 PocketNT 的 0–100% 是本提案的扩展，不能混为已有能力。普通/按下样式的具体可配置字段由下面的源码确认。

![FCL 参考：选中控件后可设置、复制和删除](https://raw.githubusercontent.com/2590648904/PocketNT/docs/touch-controls-reference-20270101/docs/research/touch-controls/screenshots/06-fcl-context-actions.jpg)

*FCL 参考：选中控件后可设置、复制和删除*

![FCL 参考：精确坐标与独立宽高](https://raw.githubusercontent.com/2590648904/PocketNT/docs/touch-controls-reference-20270101/docs/research/touch-controls/screenshots/07-fcl-position-size.jpg)

*FCL 参考：精确坐标与独立宽高*

![FCL 参考：百分比尺寸、参考对象及样式选择入口](https://raw.githubusercontent.com/2590648904/PocketNT/docs/touch-controls-reference-20270101/docs/research/touch-controls/screenshots/08-fcl-style-selector.jpg)

*FCL 参考：百分比尺寸、参考对象及样式选择入口*

![FCL 参考：指针跟随、可移动、滑动联动及多种触发方式](https://raw.githubusercontent.com/2590648904/PocketNT/docs/touch-controls-reference-20270101/docs/research/touch-controls/screenshots/09-fcl-trigger-options.jpg)

*FCL 参考：指针跟随、可移动、滑动联动及多种触发方式*

![FCL 参考：按压、长按、点击、双击，以及自动保持和自动点击选项](https://raw.githubusercontent.com/2590648904/PocketNT/docs/touch-controls-reference-20270101/docs/research/touch-controls/screenshots/13-fcl-hold-repeat.jpg)

*FCL 参考：按压、长按、点击、双击，以及自动保持和自动点击选项*

![FCL 参考：可视化键盘和鼠标绑定选择器](https://raw.githubusercontent.com/2590648904/PocketNT/docs/touch-controls-reference-20270101/docs/research/touch-controls/screenshots/10-fcl-key-mouse-picker.jpg)

*FCL 参考：可视化键盘和鼠标绑定选择器*

![FCL 参考：控件组可见性目标](https://raw.githubusercontent.com/2590648904/PocketNT/docs/touch-controls-reference-20270101/docs/research/touch-controls/screenshots/11-fcl-group-selector.jpg)

*FCL 参考：控件组可见性目标*

![FCL 参考：呼出输入法、快捷输入、输出键值和组可见性动作](https://raw.githubusercontent.com/2590648904/PocketNT/docs/touch-controls-reference-20270101/docs/research/touch-controls/screenshots/14-fcl-action-settings.jpg)

*FCL 参考：呼出输入法、快捷输入、输出键值和组可见性动作*

![FCL 参考：坐标数值及加减微调](https://raw.githubusercontent.com/2590648904/PocketNT/docs/touch-controls-reference-20270101/docs/research/touch-controls/screenshots/12-fcl-precise-position.jpg)

*FCL 参考：坐标数值及加减微调*

以上截图说明交互入口与外观，不能证明所有输入功能已经逐项运行验证。样式编辑器的全部内容、撤销恢复、导入导出等补充能力来自当前源码阅读，下面另行说明。

## 3. P0：透明度和样式，是最希望优先落地的部分

### 3.1 可交付的最小版本

1. “屏幕上的按键”入口增加全局 **不透明度 0–100%** 滑块，拖动立即预览，显示百分比，支持加减微调和重置。
2. 设置名称使用“不透明度 / Opacity”，0% 为完全透明、100% 为不透明，避免“透明度 100%”的反向歧义。
3. 提供“空心 / 仅文字与轮廓”样式：背景 Alpha 为 0，文字和边框仍可独立保留。单纯降低整个 TextView 的 Alpha 会把字一起淡掉，不能完整解决遮挡问题。
4. 普通状态、按下状态都尊重用户设置。可以提供“按下时增强显示”开关或独立数值，避免用户选择低遮挡后，一按键就无条件变成实心 100%。
5. 编辑模式始终画出可识别的轮廓、选中框和缩放手柄，**编辑可见性不写回运行态样式**。即使运行时设成全透明，也能从固定入口重新进入编辑和恢复默认。
6. 键盘按键和虚拟手柄共用同一套不透明度语义。暂时只实现全局滑块也很有价值，不需要等待完整布局编辑器做完。
7. 退出界面、重启应用后设置保持；旧用户升级保留原有布局与默认观感。

### 3.2 推荐的完整样式模型

| 属性 | 建议能力 | 实际用途 |
| --- | --- | --- |
| 全局不透明度 | 整个布局的快速调整 | 进入游戏后用一个滑块减少遮挡 |
| 单控件不透明度 | 默认继承布局，允许单键覆盖 | 方向键常用，菜单键更淡 |
| 背景色及 Alpha | 含 0 Alpha | 做到真正“无底色”，仍保留键位轮廓 |
| 文字/图标颜色及 Alpha | 与背景分开 | 低遮挡同时可读 |
| 边框颜色及 Alpha、粗细 | 可关闭或细线 | 空心按键与浅深背景适配 |
| 圆角、字号 | dp / sp 明确 | 长条 Space、圆形或圆角功能键 |
| 普通/按下样式 | 独立颜色及 Alpha | 按下时可感知，但不强制实心遮挡 |
| 批量应用与预设 | 全部、当前组、选中项；保存为样式 | 不必逐键重复调整 |

优先支持文字标签；图标是后续可选扩展，不能据此声称当前 FCL 按钮样式模型已支持任意图标导入。可内置“当前默认”“空心细边框”“仅文字”“低不透明度”“高对比度”等 PocketNT 自己的预设，不必复制参考项目的界面。

### 3.3 Alpha 计算必须统一

建议以归一化数值 0…1 计算，颜色仍用 ARGB 保存。示意：

~~~text
运行态有效 Alpha（某绘制元素）
  = 布局 opacity × 控件 opacity × 当前状态该元素 ARGB 的 Alpha

例如：布局 0.50 × 控件 1.00 × 背景 0.20 = 背景有效 0.10
      布局 0.50 × 控件 1.00 × 文字 0.90 = 文字有效 0.45

编辑态：单独绘制辅助轮廓/手柄，运行态参数保持原值。
隐藏：通过可见性/输入路由规则处理，并释放已按下的输入。
~~~

这是给 PocketNT 的建议模型，不是声称 FCL 已有完全相同的“布局 + 单控件 + 元素”三级设置。FCL 当前可确认的是全局 View Alpha 与样式 ARGB 的分层，另有隐藏和编辑参考组规则。全局系数应在 View 合成层应用一次，颜色保留自身 Alpha；不能每个绘制元素先乘一次全局值，之后整个 View 再乘一次。公式描述单个图元的衰减，不代表文字、边框与填充重叠像素之间还要互乘。

需要明确：Alpha 为 0 **不自动等于触摸穿透**。用户可能需要不可见触控区域；“隐藏控件”和“透明控件”应有不同含义。隐藏时不再响应，并释放输入；纯视觉透明时可按明确策略继续响应。编辑工具栏、返回编辑入口和重置入口不得一起变得无法找回。对于透明区域是否拦截桌面触摸，应在产品里给清楚的选项或约定。

VirtualGamepad 中还有带 Alpha 的渐变填充、线条、文字。增加全局设置时，要清点已有颜色 Alpha，避免又乘固定 0.78 导致重复衰减、普通键与手柄亮度不一致。保留渐变也可以，但它需要服从统一的样式/不透明度计算。当前 ScreenKeys 的 0.65 也是 View Alpha，不等于所有像素恰好 65%：浅色 dock 填充自身为 #E6FFFFFF，单层有效填充约 0.65 × 230/255 ≈ 0.586；深色主题另有 Alpha。不可仅凭两个 View Alpha 数字相同就认定遮挡程度相同。

## 4. P1：布局编辑更准确、更少重复操作

| 参考中的优点 | 对 PocketNT 的建议 | 范围与优先级 |
| --- | --- | --- |
| 点击选中，出现设置/复制/删除 | 原有勾选入口保留，画布支持就地操作 | 高；调整一个键不用重新翻列表 |
| 拖动角落调整尺寸 | 自由宽高，拖拽时显示尺寸；可锁定宽高比 | 高；与 #1169 合并 |
| X/Y 数值、滑块与加减按钮 | 位置精确输入，dp 尺寸，必要时加百分比 | 高；便于对齐、复现和分享 |
| 宽高分离、相对屏幕尺寸 | Space 等可做长条；不再只能是三档正方形 | 高 |
| 可修改显示文本、绑定另设 | 显示“跳跃/背包/保存”不影响实际 Space/E/Ctrl+S | 高 |
| 复制控件 | 同一键允许多个独立实例，复制后偏移一点并选中 | 高；左右手都能放 Space |
| 显示控件边缘、选中框 | 编辑时准确知道可触范围；运行时可关闭 | 高；尤其适合透明按键 |
| 吸附与辅助线 | 可选对齐屏幕边缘、中心、相邻键；允许关闭 | 后续；不应强迫所有人吸附 |
| 撤销/恢复 | 一次拖动或缩放算一次历史；取消恢复编辑前状态 | 后续；先覆盖误拖动/误删 |
| 控件组、当前组和参考组 | WASD、快捷键、鼠标等分组编辑、批量样式、显示切换 | 后续；高级功能逐步展开 |

当前 PocketNT 的位置已经按可用空间归一化保存，应沿用这种适配思路。FCL 的位置同样以“屏幕减控件尺寸”的剩余空间为基准，内部使用 0–1000；其宽高百分比则以完整屏幕参考轴为基准，两者不能混淆。引入独立宽高后，PocketNT 继续用实际可用内容区域进行换算，处理刘海/系统栏/任务栏、横竖屏、外接显示和窗口尺寸变化。适配时明确零剩余空间与超大控件的边界，不能只复制数值公式。

## 5. P1/P2：绑定与触摸行为独立配置

1. **键位选择与显示文字分离**：现有列表可增加搜索/分类，也可提供可视化键盘选择器。扩展 Windows 常用键（如 Home/End/PageUp/PageDown/Insert、Win、数字小键盘等）时，明确 Windows VK / 扫描码及扩展键语义，不直接使用 FCL 的 GLFW/LWJGL 键码。
2. **组合键**：一个控件绑定 Ctrl+S、Alt+Enter 等，按下按序发送，释放逆序；短按动作和“按住组合键”的语义要分开。先做常用组合键即可。
3. **按住、点击切换保持、重复**：普通游戏键默认按住；“自动保持”适合持续移动或冲刺；重复开关和延迟/间隔可选。当前 PocketNT 已有键盘重复，需求是让行为可选，而不是重复实现一套。
4. **鼠标动作**：允许一个屏幕控件映射左/右/中键或滚轮。滚轮是离散增量，不是长按的 button down；鼠标组合和拖拽要沿用 PocketNT 当前的输入路由与来源标识。
5. **滑动联动 / 方向区**：手指在方向键间滑动时可切换方向；如做键盘 WASD 方向轮，应输出键盘事件；如做 XInput 摇杆，应输出轴值和死区。两类映射独立命名，不应指望任意 Windows 游戏都支持 XInput。
6. **应用动作**：显示键盘、隐藏一组按键、切换布局等可成为控件动作，优先复用 PocketNT 已有功能。FCL 的 Minecraft 调试、聊天、游戏专用行为不属于此请求。

截图可确认相关选项入口；组合键数据、多触发模式、滑动联动等实现由源码补充确认。并不要求第一批就实现全部高级动作。

## 6. P1：布局与样式保存，关联现有 issue

建议与 #1010 / #1130 统一考虑键盘按键和手柄，避免用户需要保存两份互不对应的配置：

- 命名布局：创建、复制、重命名、删除、切换、重置。
- 每款游戏/程序可手动选择布局；按程序自动关联作为后续增强，并提供全局默认和手动覆盖。
- 布局包含控件位置、宽高、绑定、组、样式、不透明度、必要的方向信息；不要只导出坐标而漏掉透明度。
- JSON 带 schemaVersion，稳定控件 ID、明确字段范围和默认值，允许增量迁移。
- 通过 Android 文件选择接口导入导出，不依赖存储目录写死；导入前预览名称和数量，失败时不覆盖现有配置。
- 限制文件大小、控件数量、文本长度、重复间隔及数值范围，拒绝 NaN/Infinity、非法 VK、重复 ID 等；支持本版本可读的向前兼容策略。
- FCL 控制配置格式及转换器仅是参考资料；这里不要求直接兼容其配置、接入其在线布局市场，或增加与本需求无关的依赖。

## 7. PocketNT 源码落点与建议改动

| 当前文件 / 位置 | 当前职责与限制 | 可在此接入的最小改动 |
| --- | --- | --- |
| [ScreenKeys.java L24–27](https://github.com/everettjf/PocketNT/blob/fcddedbc0fc291c025c62d3351d3055778133850/app/src/com/pocketnt/app/ScreenKeys.java#L24-L27) | SIZES 为 48/60/76；SEE_THROUGH 固定 0.65 | 改为可配置运行态 opacity；宽高自由化可另做 |
| [ScreenKeys.java L88–113](https://github.com/everettjf/PocketNT/blob/fcddedbc0fc291c025c62d3351d3055778133850/app/src/com/pocketnt/app/ScreenKeys.java#L88-L113) | 读取/保存 vk:x:y:size 的字符串；一套设置 | 第一阶段兼容增加独立透明度设置；后续迁移版本化模型 |
| [ScreenKeys.java L119–140](https://github.com/everettjf/PocketNT/blob/fcddedbc0fc291c025c62d3351d3055778133850/app/src/com/pocketnt/app/ScreenKeys.java#L119-L140) | 添加按键、与菜单/键盘显示状态协调 | 继续保留可见性协调和隐藏释放规则 |
| [ScreenKeys.java L174–217](https://github.com/everettjf/PocketNT/blob/fcddedbc0fc291c025c62d3351d3055778133850/app/src/com/pocketnt/app/ScreenKeys.java#L174-L217) | 按 VK 勾选，同 VK 只保留一键 | 后续稳定控件 ID，使重复映射成为多个实例 |
| [ScreenKeys.java L241–293](https://github.com/everettjf/PocketNT/blob/fcddedbc0fc291c025c62d3351d3055778133850/app/src/com/pocketnt/app/ScreenKeys.java#L241-L293) | 正方形尺寸、位置、背景/边框/文字/整体 Alpha | 分离宽高与普通/按下样式；透明填充保留文字边框 |
| [ScreenKeys.java L295–350](https://github.com/everettjf/PocketNT/blob/fcddedbc0fc291c025c62d3351d3055778133850/app/src/com/pocketnt/app/ScreenKeys.java#L295-L350) | 按住、重复、拖拽、点按切换尺寸 | 保留当前简单路径；加属性编辑器/角缩放，输入与编辑隔离 |
| [VirtualGamepad.java L27–57](https://github.com/everettjf/PocketNT/blob/fcddedbc0fc291c025c62d3351d3055778133850/app/src/com/pocketnt/app/VirtualGamepad.java#L27-L57) | 固定 0.78 Alpha、固定渐变和边框色 | 共用 opacity/style 规则，避免只修改普通键 |
| [VirtualGamepad.java L120–174](https://github.com/everettjf/PocketNT/blob/fcddedbc0fc291c025c62d3351d3055778133850/app/src/com/pocketnt/app/VirtualGamepad.java#L120-L174) | 布局保存、颜色刷新、显示和 release | 设置变化立即刷新；隐藏/编辑时继续清零状态 |
| [VirtualGamepad.java L244–347](https://github.com/everettjf/PocketNT/blob/fcddedbc0fc291c025c62d3351d3055778133850/app/src/com/pocketnt/app/VirtualGamepad.java#L244-L347) | 手柄控件组位置、尺寸、触摸分流 | 优先保留已有输入实现，逐步扩展样式/自由缩放 |
| [PanelActivity.java L233–260](https://github.com/everettjf/PocketNT/blob/fcddedbc0fc291c025c62d3351d3055778133850/app/src/com/pocketnt/app/PanelActivity.java#L233-L260) | onWindowFocusChanged 在失焦时释放输入；onStop 另有可见性路径 | 新的保持、重复、组合键和计时器接入统一清理；不要误认为 onStop 已直接调用 release |
| [PanelActivity.java L1351–1361](https://github.com/everettjf/PocketNT/blob/fcddedbc0fc291c025c62d3351d3055778133850/app/src/com/pocketnt/app/PanelActivity.java#L1351-L1361) | 按键显示条件与菜单入口 | 放快速不透明度入口和编辑入口；不能被自身隐藏 |
| [PanelView.java L2066–2100](https://github.com/everettjf/PocketNT/blob/fcddedbc0fc291c025c62d3351d3055778133850/app/src/com/pocketnt/app/PanelView.java#L2066-L2100) | screenKey、press、combo 到现有输入通道 | 复用 Windows 发送路径；多来源按住时在上层做所有权合并 |
| [Link.java L614–626](https://github.com/everettjf/PocketNT/blob/fcddedbc0fc291c025c62d3351d3055778133850/app/src/com/pocketnt/app/Link.java#L614-L626) | Windows key 发送 | 不把 GLFW/LWJGL 数字直接当成 VK |
| [Gamepads.java L47–98](https://github.com/everettjf/PocketNT/blob/fcddedbc0fc291c025c62d3351d3055778133850/app/src/com/pocketnt/app/Gamepads.java#L47-L98) | 虚拟控制器连接、状态与释放 | 现有 XInput 发送通道继续沿用 |

第一阶段甚至不需要更换现有布局字符串：可先增加布局级 opacity / pressedOpacity / 透明填充预设设置，缺省时保持目前 0.65 / 0.78 的外观。后续再引入统一数据模型与配置迁移，避免“必须重写整个编辑器才能让按键更透明”。

### 7.1 建议的数据组织示意（不是现有格式，也不是已实现补丁）

~~~json
{
  "schemaVersion": 1,
  "id": "layout-example",
  "name": "My game",
  "opacity": 0.65,
  "styles": {
    "outline": {
      "normal": {"fill": "#00000000", "text": "#E6FFFFFF", "stroke": "#66FFFFFF"},
      "pressed": {"fill": "#303B82F6", "text": "#FFFFFFFF", "stroke": "#CCFFFFFF"},
      "strokeWidthDp": 1,
      "cornerRadiusDp": 12,
      "textSizeSp": 16
    }
  },
  "controls": [
    {
      "id": "jump-left",
      "type": "button",
      "label": "Jump",
      "position": {"x": 0.08, "y": 0.8},
      "size": {"widthDp": 110, "heightDp": 60},
      "opacity": 1.0,
      "styleId": "outline",
      "action": {"type": "keyboard", "virtualKeys": [32], "mode": "hold"}
    }
  ]
}
~~~

示例中 x/y 仍表示“控件在剩余可移动空间中的比例”，与当前 ScreenKeys 的思路一致；不是直接用屏幕像素，也不是百分比控件中心。宽高与位置规则必须写进 schema。旧 size 索引映射回 48/60/76 dp 后再迁移；旧 gamepad v2 布局的组位置和缩放也应保留。首次迁移使用旧配置备份，成功写入和验证后再切换读取入口。

## 8. FCL 的关键实现索引：可抽取设计经验的部分

以下是阅读过的原始文件与核心职责。**可参考代码与设计，但应按 PocketNT 的数据模型、Windows 输入协议和生命周期重新接入**。两项目均声明 GPL-3.0；若实际复用片段，应逐文件保留其版权/许可声明及来源，不能仅凭仓库许可证就忽略子文件声明。本 issue 的建议并不依赖整套搬运参考项目。

| 参考能力 | 关键文件 | 可借鉴点与边界 |
| --- | --- | --- |
| 全局不透明度菜单与范围 | [LeftMenuAdapter.kt L64–79](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/LeftMenuAdapter.kt#L64-L79) | CONTROLS_OPACITY；UI 范围 10–100%，不是 0–100%。 |
| 设置刷新 | [GameMenu.java L1226–1233](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/GameMenu.java#L1226-L1233) | handleLeftSeekBarChange：更新设置后调用 applyControlsOpacity。 |
| 全局 Alpha 合成 | [ViewManager.java L659–676](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/view/ViewManager.java#L659-L676) | resolveAlpha / applyControlsOpacity：隐藏、参考组与全局 opacity；与样式 ARGB 分层。 |
| 透明度保存与默认值 | [MenuSetting.kt L316–322](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/setting/MenuSetting.kt#L316-L322) | controlsOpacity 默认 100；序列化见同文件 435、500 行；setter 未自行 clamp。 |
| 普通与按下样式数据 | [ControlButtonStyle.java L49–255](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/data/ControlButtonStyle.java#L49-L255) | 文字、边框、填充 ARGB；两种状态分别保存；普通 fill 默认透明。 |
| 实际样式绘制 | [ControlButton.java L268–295](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/view/ControlButton.java#L268-L295) | GradientDrawable 分别应用 fill/stroke 与文字色；按下/普通两份 drawable。 |
| 样式编辑与预览 | [AddButtonStyleDialog.java L57–83](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/AddButtonStyleDialog.java#L57-L83) | 先 clone 样式；普通/按下两套面板；属性变化刷新示例按钮。 |
| 颜色编辑 | [AddButtonStyleDialog.java L108–195](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/AddButtonStyleDialog.java#L108-L195) | 独立文字/边框/填充颜色编辑，pressed 面板在同文件后续。 |
| 预览与确认边界 | [AddButtonStyleDialog.java L315–377](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/AddButtonStyleDialog.java#L315-L377) | 普通/按下预览及草稿提交；不等于拖色盘就实时更新游戏内按钮。 |
| 坐标与独立宽高模型 | [BaseInfoData.java L225–260](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/data/BaseInfoData.java#L225-L260) | 位置、绝对/百分比尺寸、可见性序列化；不是只保存一个 size 档位。 |
| 编辑控件契约 | [CustomView.java L5–30](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/view/CustomView.java#L5-L30) | 接口定义 ghost、选中与组显隐；不是编辑基类，也不包含绘制实现。 |
| 选中、拖拽和角缩放 | [ControlButton.java L341–464](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/view/ControlButton.java#L341-L464) | 两角缩放手柄、独立宽高、写回和取消；具体边界需由 PocketNT 自行设计。 |
| 复制与删除 | [ViewManager.java L389–435](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/view/ViewManager.java#L389-L435) | 复制与删除实际归属组中的控件；ControlButtonData.clone 生成新 UUID。 |
| 吸附与辅助线 | [ViewManager.java L555–646](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/view/ViewManager.java#L555-L646) | 同边/邻接吸附与参考线；属于源码补充能力。 |
| 位置和尺寸精确编辑 | [EditViewDetails.kt L36–105](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/EditViewDetails.kt#L36-L105) | dp/百分比尺寸和参考轴；EditButtonDetails 55–56 行配置坐标精度。 |
| 按键属性编辑 | [EditButtonDetails.kt L44–73](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/EditButtonDetails.kt#L44-L73) | 显示文本、几何与样式选择；事件绑定在 115–139 行。 |
| 按压/长按/点击/双击 | [ButtonEventData.java L185–231](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/data/ButtonEventData.java#L185-L231) | 四类事件分别序列化；每类可有保持、重复、输出和组动作。 |
| 保持与自动点击 | [ButtonEventData.java L235–268](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/data/ButtonEventData.java#L235-L268) | autoKeep / autoClick；不能等同于一个通用 Windows 宏系统。 |
| 多键输出数据 | [ButtonEventData.java L374–397](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/data/ButtonEventData.java#L374-L397) | outputKeycodes 列表与组目标；适配时须转换到 Windows VK 与正确释放规则。 |
| 保持/重复实际执行 | [ControlButton.java L735–827](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/view/ControlButton.java#L735-L827) | 发送列表、20ms 连点、autoKeep 分支；不能直接作为 Windows 事件时序规范。 |
| 滑动联动 | [ControlButton.java L666–707](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/view/ControlButton.java#L666-L707) | 滑出旧键释放，命中新键再按下；PocketNT 自行处理 pointerId 和取消。 |
| 控件组动作 | [ControlButton.java L858–884](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/view/ControlButton.java#L858-L884) | 目标组切换/显示/隐藏；复制组时应重映射目标 ID。 |
| 可视化键位选择 | [SelectKeycodeDialog.kt L35–114](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/SelectKeycodeDialog.kt#L35-L114) | 键盘/鼠标选择、单选与多选；FCL 键码不能直接传给 PocketNT。 |
| 控件组数据 | [ControlViewGroup.java L155–211](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/data/ControlViewGroup.java#L155-L211) | 组内按钮/方向控件、组属性及持久化；PocketNT 可逐步引入。 |
| 编辑撤销恢复 | [EditHistory.kt L15–100](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/view/EditHistory.kt#L15-L100) | 按组快照；保留控件 ID 和共享样式引用，事件与几何数据拷贝。 |
| 布局持久化 | [Controller.java L471–511](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/setting/Controller.java#L471-L511) | saveToDisk / saveToDiskSync / writeToFile；布局保存与运行控件分离。 |
| 配置复制与编辑入口 | [ControllerManagePage.kt L163–198](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/ui/controller/ControllerManagePage.kt#L163-L198) | 完整加载后克隆；使用 controller ID 进入独立编辑器。 |
| JSON 导入 | [ControllerManagePage.kt L206–249](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/ui/controller/ControllerManagePage.kt#L206-L249) | 单文件导入并加入列表；不等于批量配置交换。 |
| 配置导出/分享 | [ControllerManagePage.kt L279–322](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/ui/controller/ControllerManagePage.kt#L279-L322) | 原始 JSON 或转换后的 JSON 分享；PocketNT 不需要接入该转换器。 |
| 颜色 Alpha 面板 | [dialog_color_picker.xml L21–28](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/res/layout/dialog_color_picker.xml#L21-L28) | cpv_alphaChannelVisible=true；证实颜色选择器开放透明度。 |

### 8.1 可借鉴但不应直接沿用的细节

- **样式预览**：FCL 有普通/按下预览，但颜色对话框的拖动回调并未实时更新游戏按钮，确认颜色后才写回样式草稿。建议 PocketNT 明确预览/确认/取消的边界，并在预览中叠加实际布局 opacity；不能把参考实现概括成全链路实时预览。
- **保持/重复**：FCL 的 autoKeep / autoClick 是每类事件的独立字段；实际连点循环为固定 20 ms。PocketNT 可参考状态机，但重复间隔建议可控，且必须接入自身 release 路径。
- **单击/双击**：FCL 的 press/click/doubleClick 可叠加，第二次短点可能先触发 click 再触发 doubleClick。PocketNT 应决定互斥或叠加策略，不能无意中发出多份快捷键。
- **可见性**：FCL 的 IN_GAME / MENU 主要依据光标捕获状态判断，不能直接等同于任意 Windows 程序的游戏内/菜单状态。PocketNT 优先做用户可理解的手动显示、分组和按程序布局选择。
- **撤销**：FCL 的按组快照主要覆盖按键级操作，样式是共享引用，历史为内存状态。不要因此承诺“所有组管理和全部样式变更都能撤销”。
- **复制和导入**：复制控件要换 ID；复制组时需重映射组事件目标；导入同 ID 的配置应明确新建/替换策略；立即导出前应等待保存完成。它们是 PocketNT 设计时应明确的边界，未在此宣称参考项目已经发生用户可见故障。

上述补充均为源码分析，不是截图中的逐项运行测试。

完整的短代码节选、字段关系与补充说明见[源码参考附录](https://github.com/2590648904/PocketNT/blob/docs/touch-controls-reference-20270101/docs/research/touch-controls/source-reference.md)，截图与调研资料见[资料目录](https://github.com/2590648904/PocketNT/blob/docs/touch-controls-reference-20270101/docs/research/touch-controls/README.md)。附录只选取与本需求直接有关的片段，不包含 Minecraft 启动后端。

## 9. 输入正确性：增加自由度时需要一起保住的行为

这里列的是实现验收点和新增能力的风险，不是断言当前版本存在这些故障：

- 两个控件映射同一键，或普通 W 与 Ctrl+W 同时持有 W，抬起其中一个不能过早发送 key-up。建议按输入来源记录所有权/引用计数，只在首个来源按下和最后来源释放时发事件。
- 组合键先按修饰键再按主键；释放逆序；不能释放真实键盘、别的触点或其他控件仍持有的修饰键。上层合并与当前 Link / PanelView 路径需要一致。
- 多触点按 pointerId 跟踪，区分 POINTER_UP 与最后的 UP；旋转、隐藏、切布局、编辑、失焦、关闭窗口、ACTION_CANCEL 时统一释放并停止重复计时器。
- 开始编辑前释放所有输入，拖拽、点击选中和缩放不向 Windows 发送键盘/鼠标事件。
- Alpha 更新只影响绘制，不应重建控件或误重置按住状态；滑块变化应不要求重启游戏。
- 滚轮不作为“永远按住”的按钮；重复行为有合理下限，避免无界任务和输入风暴。
- 主桌面与独立程序窗口、软键盘显示/隐藏、外接键盘/鼠标、虚拟手柄连接状态都需要保持当前协调规则。

## 10. 建议拆分顺序与验收清单

### 第一步：透明度快速增强（最重要，可独立完成）

- [ ] 快速全局不透明度滑块，0/25/50/65/100% 均可预览并持久化。
- [ ] 至少一个无背景/空心预设，文字与边框不随背景被清零。
- [ ] 按下状态透明度可配置或有明确策略，不再无条件恢复实心 100%。
- [ ] 普通按键和 VirtualGamepad 一并生效；旧渐变 Alpha 不被意外重复乘算。
- [ ] 完全透明后仍能从固定入口编辑、选中、重置；隐藏与透明的触摸策略明确。
- [ ] 浅色/深色画面均能辨认；按下反馈可见；触摸命中范围不因视觉透明变化。
- [ ] 老布局升级不丢失，旧默认可恢复；重开应用后透明度正确。

### 第二步：实用编辑增强

- [ ] 自由宽高、角缩放、坐标/尺寸数值、长条 Space，与 #1169 对齐。
- [ ] 就地设置/复制/删除、显示标签独立、同 VK 多实例。
- [ ] 基础普通/按下样式编辑与批量应用。
- [ ] 横竖屏、窗口缩放和键盘显示后仍能找回全部控件。

### 第三步：配置与进阶输入

- [ ] 命名、复制、切换、导入导出，与 #1010 / #1130 对齐；透明度随配置保存。
- [ ] 组合键、鼠标动作、保持/重复可选；多来源同键无粘键或过早释放。
- [ ] 可选控件组、吸附、撤销/恢复和方向滑动联动。
- [ ] 所有失焦/取消/切换路径停止计时器，释放键、鼠标和手柄状态。

实际验证建议使用真机：Windows 文本编辑器检查按下/释放和 Ctrl+S 等，键盘事件查看器检查顺序，支持与不支持 XInput 的程序分别检查两条输入通道；游戏中同时按住 W+Shift+Space 并用另一指操作视角，再测试取消、隐藏和切布局。源码审阅不能代替这些运行验证。

本次提交的是功能研究与实现建议，未修改应用代码、未构建 APK，也未宣称完成上述运行测试。截图只能反映其中的界面状态。**只先完成透明度和透明背景样式，就已经能显著改善体验。**

## PocketNT version and phone

截图没有展示“关于”页和完整设备信息，因此不推测安装版本或机型。源码审阅基于上面固定的 PocketNT main 提交（该提交 README 标注 0.6.1）；这不是对截图中已安装版本的认定。
