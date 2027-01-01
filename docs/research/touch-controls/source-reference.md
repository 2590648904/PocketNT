# 屏幕控件源码参考附录

这些是固定提交的原始短节选，不是可直接应用的补丁，也不构成完整模块。FCL 片段归原项目及相应作者所有，按其 GPL-3.0 许可提供；PocketNT 片段遵循 PocketNT 原有许可。原始文件链接和仓库 LICENSE 见各节。节选未改写代码，说明文字另列。

[FCL LICENSE](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/LICENSE) · [PocketNT LICENSE](https://github.com/everettjf/PocketNT/blob/fcddedbc0fc291c025c62d3351d3055778133850/LICENSE)

## 设计索引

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

## PocketNT：当前固定不透明度

[ScreenKeys.java L24–27](https://github.com/everettjf/PocketNT/blob/fcddedbc0fc291c025c62d3351d3055778133850/app/src/com/pocketnt/app/ScreenKeys.java#L24-L27)

~~~java
final class ScreenKeys {
    private static final int[] SIZES = {48, 60, 76};
    private static final float SEE_THROUGH = .65f;
    private static final int REPEAT_AFTER_MS = 500, REPEAT_MS = 40;
~~~

这是 View 整体不透明度；不是背景颜色的全部有效 Alpha。

## PocketNT：普通键外观回写点

[ScreenKeys.java L285–293](https://github.com/everettjf/PocketNT/blob/fcddedbc0fc291c025c62d3351d3055778133850/app/src/com/pocketnt/app/ScreenKeys.java#L285-L293)

~~~java
        void color() {
            GradientDrawable back = new GradientDrawable();
            back.setColor(down ? 0xFF3B82F6 : getContext().getColor(R.color.dock));
            back.setStroke(dp(moving ? 2 : 1), moving ? 0xFF3B82F6 : getContext().getColor(R.color.dock_line));
            back.setCornerRadius(dp(12));
            setBackground(back);
            setTextColor(down ? 0xFFFFFFFF : getContext().getColor(R.color.dock_ink));
            setAlpha(moving || down ? 1 : SEE_THROUGH);
        }
~~~

背景、边框、文字与 View Alpha 都在这里设置。新增设置后要确保 color() 不覆盖用户选择。

## PocketNT：手柄 Alpha 回写点

[VirtualGamepad.java L133–149](https://github.com/everettjf/PocketNT/blob/fcddedbc0fc291c025c62d3351d3055778133850/app/src/com/pocketnt/app/VirtualGamepad.java#L133-L149)

~~~java
    void color() {
        for (Cluster c : clusters) {
            c.setAlpha(moving || c.active() ? 1f : IDLE_ALPHA);
            c.invalidate();
        }
    }

    void match(boolean show, boolean moving, boolean keepConnected) {
        this.moving = moving;
        if (!show || moving) release();
        setConnected(keepConnected);
        for (Cluster c : clusters) {
            c.setVisibility(show ? View.VISIBLE : View.GONE);
            c.setAlpha(moving || c.active() ? 1f : IDLE_ALPHA);
            c.invalidate();
        }
    }
~~~

color/match 以外，release 和 Cluster.onTouchEvent 也回写 Alpha（165、286 行），需要一起收拢。

## FCL：全局 opacity 控件

[LeftMenuAdapter.kt L71–79](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/LeftMenuAdapter.kt#L71-L79)

~~~kotlin
            Row.SwitchRow(R.string.menu_controls_edit_mode, { gameMenu.isEditMode }, LeftMenuTag.EDIT_MODE),
            Row.SwitchRow(R.string.menu_controls_show_boundary, { gameMenu.isShowViewBoundaries }, LeftMenuTag.SHOW_BOUNDARY),
            Row.SeekBarRow(R.string.menu_settings_controls_opacity, 100, 10,
                { gameMenu.menuSetting.controlsOpacity }, LeftMenuTag.CONTROLS_OPACITY, "%"),
            Row.SwitchRow(R.string.menu_controls_hide_all, { gameMenu.isHideAllViews }, LeftMenuTag.HIDE_ALL),
            Row.SwitchRow(R.string.menu_controls_auto_fit, { gameMenu.menuSetting.isAutoFit }, LeftMenuTag.AUTO_FIT),
            Row.SeekBarRow(R.string.menu_controls_auto_fit_dist, 10, 0,
                { gameMenu.menuSetting.autoFitDist }, LeftMenuTag.AUTO_FIT_DIST, "dp"),
            Row.SwitchRow(R.string.menu_controls_snap_adjacent, { gameMenu.menuSetting.isSnapAdjacentOnly }, LeftMenuTag.SNAP_ADJACENT_ONLY)
~~~

这一版本滑块下限 10%。PocketNT 的 0% 支持是提案扩展，需要独立的编辑可见性方案。

## FCL：设置即时刷新

[GameMenu.java L1226–1233](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/GameMenu.java#L1226-L1233)

~~~java
    private void handleLeftSeekBarChange(LeftMenuTag tag, int progress) {
        if (tag == LeftMenuTag.AUTO_FIT_DIST) {
            menuSetting.setAutoFitDist(progress);
        } else if (tag == LeftMenuTag.CONTROLS_OPACITY) {
            menuSetting.setControlsOpacity(progress);
            viewManager.applyControlsOpacity();
        }
    }
~~~

让设置驱动刷新现有控件，而不是重启游戏或重建整个输入层。

## FCL：全局 Alpha 与参考组/隐藏

[ViewManager.java L659–676](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/view/ViewManager.java#L659-L676)

~~~java
    /** 计算控件合成透明度：一键隐藏 > 参考组 > 全局不透明度 */
    public float resolveAlpha(CustomView view) {
        if (gameMenu.isHideAllViews()) {
            return 0f;
        }
        float base = view.isGhost() ? CustomView.GHOST_ALPHA : 1f;
        return base * gameMenu.getMenuSetting().getControlsOpacity() / 100f;
    }

    /** 全局不透明度变化时刷新全部控件 */
    public void applyControlsOpacity() {
        for (int i = 0; i < gameMenu.getBaseLayout().getChildCount(); i++) {
            View view = gameMenu.getBaseLayout().getChildAt(i);
            if (view instanceof CustomView) {
                view.setAlpha(resolveAlpha((CustomView) view));
            }
        }
    }
~~~

global View Alpha 再与绘制颜色的 Alpha 合成。隐藏用 Alpha 0 不等于保证触摸穿透，不能照搬为 PocketNT 的隐藏语义。

## FCL：背景默认透明的关键字段

[ControlButtonStyle.java L136–150](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/data/ControlButtonStyle.java#L136-L150)

~~~java
    /**
     * Button fill color
     */
    private final IntegerProperty fillColorProperty = new SimpleIntegerProperty(this, "fillColor", Color.TRANSPARENT);

    public IntegerProperty fillColorProperty() {
        return fillColorProperty;
    }

    public void setFillColor(int fillColor) {
        fillColorProperty.set(fillColor);
    }

    public int getFillColor() {
        return fillColorProperty.get();
~~~

普通 fill 是独立 ARGB 属性且默认 Color.TRANSPARENT；文字和边框无需同时透明。

## FCL：普通/按下绘制分别配置

[ControlButton.java L268–295](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/view/ControlButton.java#L268-L295)

~~~java
    private void refreshStyle(ControlButtonData data) {
        drawableNormal = new GradientDrawable();
        drawableNormal.setCornerRadius(ConvertUtils.dip2px(getContext(), data.getStyle().getCornerRadius() / 10f));
        drawableNormal.setStroke(ConvertUtils.dip2px(getContext(), data.getStyle().getStrokeWidth() / 10f), data.getStyle().getStrokeColor());
        drawableNormal.setColor(data.getStyle().getFillColor());
        drawablePressed = new GradientDrawable();
        drawablePressed.setCornerRadius(ConvertUtils.dip2px(getContext(), data.getStyle().getCornerRadiusPressed() / 10f));
        drawablePressed.setStroke(ConvertUtils.dip2px(getContext(), data.getStyle().getStrokeWidthPressed() / 10f), data.getStyle().getStrokeColorPressed());
        drawablePressed.setColor(data.getStyle().getFillColorPressed());
        setGravity(Gravity.CENTER);
        setPadding(0, 0, 0, 0);
        setAllCaps(false);
        setTextSize(data.getStyle().getTextSize());
        setTextColor(data.getStyle().getTextColor());
        setBackground(drawableNormal);
    }

    private void setNormalStyle() {
        setTextSize(getData().getStyle().getTextSize());
        setTextColor(getData().getStyle().getTextColor());
        setBackground(drawableNormal);
    }

    private void setPressedStyle() {
        setTextSize(getData().getStyle().getTextSizePressed());
        setTextColor(getData().getStyle().getTextColorPressed());
        setBackground(drawablePressed);
    }
~~~

两份 drawable 加两套文字属性。按下状态改变样式，不要求一律变为完全不透明。

## FCL：几何布局序列化

[BaseInfoData.java L225–240](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/data/BaseInfoData.java#L225-L240)

~~~java
    public static class Serializer implements JsonSerializer<BaseInfoData>, JsonDeserializer<BaseInfoData> {
        @Override
        public JsonElement serialize(BaseInfoData src, Type typeOfSrc, JsonSerializationContext context) {
            if (src == null) return JsonNull.INSTANCE;
            JsonObject obj = new JsonObject();

            obj.addProperty("visibilityType", src.getVisibilityType().toString());
            obj.addProperty("xPosition", src.getXPosition());
            obj.addProperty("yPosition", src.getYPosition());
            obj.addProperty("sizeType", src.getSizeType().toString());
            obj.addProperty("absoluteWidth", src.getAbsoluteWidth());
            obj.addProperty("absoluteHeight", src.getAbsoluteHeight());
            obj.add("percentageWidth", new PercentageSize.Serializer().serialize(src.getPercentageWidth(), null, null));
            obj.add("percentageHeight", new PercentageSize.Serializer().serialize(src.getPercentageHeight(), null, null));

            return obj;
~~~

分离位置、宽高、尺寸类型及百分比参考。适配 PocketNT 时保留其剩余可移动空间的归一化语义。

## FCL：多输出键是列表

[ButtonEventData.java L374–385](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/control/data/ButtonEventData.java#L374-L385)

~~~java
         * Output keycodes
         */
        private final ObservableList<Integer> outputKeycodesList = FXCollections.observableList(new ArrayList<>());

        public ObservableList<Integer> outputKeycodesList() {
            return outputKeycodesList;
        }

        public void setOutputKeycodes(ObservableList<Integer> outputKeycodes) {
            outputKeycodesList.setAll(outputKeycodes);
        }

~~~

列表数据不自动提供正确的 Windows 组合键所有权。按序按下/逆序释放及同键来源合并仍需 PocketNT 自己实现。

## FCL：持久化字段

[MenuSetting.kt L492–503](https://github.com/FCL-Team/FoldCraftLauncher/blob/37b9b1a9e50e21b5442c512d3578d0f9c2981f5f/FCL/src/main/java/com/tungsten/fcl/setting/MenuSetting.kt#L492-L503)

~~~kotlin
                ms.itemBarWidth = json["itemBarWidth"]?.asInt ?: 0
                ms.itemBarHeight = json["itemBarHeight"]?.asInt ?: 0
                ms.windowScale = json["windowScale"]?.asDouble ?: 1.0
                ms.cursorOffset = json["cursorOffset"]?.asDouble ?: 0.0
                ms.isForceResolution = json["forceResolution"]?.asBoolean ?: false
                ms.forceResolutionWidth = json["forceResolutionWidth"]?.asInt ?: 1920
                ms.forceResolutionHeight = json["forceResolutionHeight"]?.asInt ?: 1080
                ms.gamepadDeadzone = json["gamepadDeadzone"]?.asDouble ?: 0.2
                ms.controlsOpacity = json["controlsOpacity"]?.asInt ?: 100
                ms.isSnapAdjacentOnly = json["snapAdjacentOnly"]?.asBoolean ?: false
                ms.capturePointerKey = json["capturePointerKey"]?.asInt ?: FCLKeycodes.KEY_F8
                ms.capturePointerModifier = json["capturePointerModifier"]?.asInt ?: HOTKEY_MOD_NONE
~~~

读取缺少 controlsOpacity 的老配置时取默认值；PocketNT 可同样给新字段定义兼容默认值。
