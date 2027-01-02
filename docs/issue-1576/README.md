# PocketNT 0.6.5 · PUKEY GODDESS SHOT TRICK on Mali-G925

[Upstream issue #1576](https://github.com/everettjf/PocketNT/issues/1576) · [Modified 0.5.7 source excerpts and file list](source-0.5.7.md) · [v0.6.5 diagnostic patch](core-robustness.patch)

The system driver repeatedly reports fatal GPU group errors and queue recovery. The modified 0.5.7 build retains advertised buffer robustness and checks resource accesses before executing them. The first suggested comparison changes only core buffer robustness on stock v0.6.5. This patch passed `git apply --check` against v0.6.5 but has not been built or tested on a phone. The failing access has not been identified.

## 调查记录

我对比了原版 [0.5.7](https://github.com/everettjf/PocketNT/tree/662fec6d1768db3073ad02ad5cdc4cf6ec3629cb)、我能正常游玩的二次修改版 0.5.7 和原版 [0.6.5](https://github.com/everettjf/PocketNT/tree/e030b4b3ea4328b6d4c7272efcda9c33606b5336)。**建议先单独验证核心 `robustBufferAccess`，再检查 DXBC 对 buffer 和图像的访问前检查。** 我之前的 [PR #1000](https://github.com/everettjf/PocketNT/pull/1000) 已有对应代码。下面给出匹配本地修改版的函数和行号，可以单独取用。

**现场**　OnePlus PLC110，MT6991，Mali-G925-Immortalis MC12，Android 15，Windows 26H2 zh，系统 `libvulkan.so`，Vulkan 1.3.278，驱动 `0x0c401000`。原版 0.6.5 本次进入场景后出现异常彩色，声音仍在，之前也遇到过黑屏。PanVK 画面正常但慢。同机同游戏、同一系统驱动，二次修改版 0.5.7 能玩，帧率偏低。原版 0.5.7 仅作源码基线，没做同场景运行对照。

**为什么优先查 GPU 资源访问**

- 原报告日志中，Win64-Shipping 启动了独立 GPU 进程。只统计该 GPU 进程的带时间戳 logcat 段，14:11:08.210–14:11:27.004 有 **230 次** `GROUP_ERROR_FATAL`、230 次 `broadcast_queues_reinitialize by wait_for_fences` 和 230 次重建队列成功。没有把前面 stderr 尾段重复计入。队列重建后仍反复出错。230 个 status 的低 24 位均为 `0x0002c1`。若厂商沿用 Arm CSF 布局，低 8 位 `0xc1` 与 [CS 异常类型字段](https://codebrowser.dev/linux/linux/drivers/gpu/drm/panthor/panthor_fw.h.html#113) 和 [TRANSLATION_FAULT_1](https://codebrowser.dev/linux/linux/drivers/gpu/drm/panthor/panthor_device.h.html#361) 相符。这只是地址转换故障的线索，尚不能定位资源或 shader，`MALI_ERROR_BARRIER_DEBUG` 也不足以证明缺了某个 Vulkan barrier。
- [server.cpp L329–377](https://github.com/everettjf/PocketNT/blob/v0.6.5/driver/gpu/server.cpp#L329-L377) 中有两个条件。驱动主版本 49 命中 `old_mali`，所以 `g_old=true`，日志写 “as for Vulkan 1.1”。但 API 仍是 1.3，`new_api=true`，不会走 `if (!new_api)` 里的 `dxbc::check_buffers()`。随后 [L425–445](https://github.com/everettjf/PocketNT/blob/v0.6.5/driver/gpu/server.cpp#L425-L445) 在创建设备前将两项 buffer robustness 清零。本机没有 `VK_EXT_robustness2`，可单独试核心 `robustBufferAccess`。原版 0.5.7 和[我核对的 main](https://github.com/everettjf/PocketNT/blob/3a442aa113010bdfbb53b03e1a49b8b5c0160dd6/driver/gpu/server.cpp#L425-L426) 也有这两行，不能据此归因于 0.6.5 新增的内存回收。
- 修改版与[公开版 server.cpp](https://github.com/2590648904/PocketNT/blob/aaf97fd4f92f6dc8c623437670139ea24a54778f/driver/gpu/server.cpp#L420-L425) 都保留了驱动查询到的支持值。下面是针对 0.6.5 的**单项诊断 diff**，只保留核心能力，第二项仍关闭。此 diff 已通过 `git apply --check`，尚未编译或运行验证。

```diff
diff --git a/driver/gpu/server.cpp b/driver/gpu/server.cpp
--- a/driver/gpu/server.cpp
+++ b/driver/gpu/server.cpp
@@ -422,7 +422,8 @@
         g_list_formats = want("VK_KHR_image_format_list") || g_props.apiVersion >= VK_API_VERSION_1_2;
     const bool tell = g_probe || g_verbose;  // not into the output of every program
     if (tell && (g_old || !g_null)) log("[gpu] %s, null descriptors %u", g_old ? "as for Vulkan 1.1" : "dynamic rendering", g_null);
-    f.features.robustBufferAccess = VK_FALSE;  // the arenas are the process's own memory
+    // Diagnostic: retain the queried core feature only.
+    log("[gpu] core robustBufferAccess %u", f.features.robustBufferAccess);
     robust.robustBufferAccess2 = VK_FALSE;
     f.features.pipelineStatisticsQuery = VK_FALSE;
     if (lacks("clip")) f.features.shaderClipDistance = f.features.shaderCullDistance = VK_FALSE;
```

**另一轮同机现场采样**（与上述 logcat 分开，不能按时间逐帧关联）

本次我手动切换到了非全屏。2028 × 1140 为非全屏采样值，全屏路径以及先前日志中的实际呈现尺寸未确认。现场确认出现异常彩色后，只读观察 [Header 和命令环](https://github.com/everettjf/PocketNT/blob/v0.6.5/driver/common/protocol.hpp#L40-L64)。三次观察到命令环写入位置超过 450 ms 没变，均为 `head == tail, sleeping=1, waiting=1, lost=0, ready=1`，随后又有进展。表中按 UMD 的 Flush 序号列出部分命令。

| completed / submitted | 第一个尚未报告完成的 Flush | 下一个 Flush |
|---|---|---|
| 15033 / 15035 | 15034 · 13 Dispatch，134 DrawIndexed，9 DrawIndirect，1 ImageReadback | 15035 · 3 DrawIndexed，1 Present |
| 15193 / 15195 | 15194 · 13 Dispatch，136 DrawIndexed，9 DrawIndirect，1 ImageReadback | 15195 · 3 DrawIndexed，1 Present |
| 29862 / 29864 | 29863 · 13 Dispatch，274 DrawIndexed，9 DrawIndirect，1 ImageReadback | 29864 · 3 DrawIndexed，1 Present |

[submitted 由 UMD 发布](https://github.com/everettjf/PocketNT/blob/v0.6.5/driver/umd/client.cpp#L117-L125)，[completed 要等 fence、回读同步和查询处理后才写入](https://github.com/everettjf/PocketNT/blob/v0.6.5/driver/gpu/server.cpp#L1315-L1335)。能看到完成进度暂时落后，不能定位到某条 draw，也不能从 `lost=0` 推断每帧正常。

- 约 6 秒的窗口里，普通 `Present` 和 `ImageReadback` 各 120 次，都是 **2028 × 1140**，未采到 `DirectPresent`。另有 120 次 `Dispatch(254,143,1)`。若对应 8×8 线程组且操作同尺寸资源，覆盖区会多出 4 列、4 行，可检查边缘访问。组大小与资源对应关系尚未确认。非索引 `DrawIndirect` 参数偏移 0、16、32 各 360 次。
- 从启动起的一段采样里，191 条 CreateShader 中 83 条含 `LD_STRUCTURED`、11 条含 `STORE_STRUCTURED`、45 条含 `LD`、17 条含 `STORE_UAV_TYPED`，类别可以重叠。计数只说明指令存在，不能证明越界。

**修改版中最相关的代码**　以下链接固定到我的 `aaf97fd`。本地二次修改包与该提交不是整树相同，已按片段对照。

1. **结构化和 raw buffer。** [0.6.5 的 word_pointer / memory](https://github.com/everettjf/PocketNT/blob/v0.6.5/driver/gpu/dxbc.cpp#L1908-L1945) 限制了组共享内存的下标，普通 StorageBuffer 仍可直接形成地址。对照我的 [guarded](https://github.com/2590648904/PocketNT/blob/aaf97fd4f92f6dc8c623437670139ea24a54778f/driver/gpu/dxbc.cpp#L1752-L1765)、[buffer_count / access_words / memory](https://github.com/2590648904/PocketNT/blob/aaf97fd4f92f6dc8c623437670139ea24a54778f/driver/gpu/dxbc.cpp#L2128-L2234) 和 [spirv.hpp](https://github.com/2590648904/PocketNT/blob/aaf97fd4f92f6dc8c623437670139ea24a54778f/driver/gpu/spirv.hpp#L144-L145)。修改版用 `OpArrayLength` 取得视图长度，raw 逐字检查，structured 在乘 stride 前校验元素及最后一个字段。先分支再访存，非法读返回零，非法写跳过。下面是修改版的关键几行，`step` 以 32 位字为单位。

```cpp
u32 valid = m_.op(OpULessThan, m_.bool_(), {element, n});
u32 fits = m_.op(OpULessThan, m_.bool_(), {last, step});
return guarded(m_.op(OpLogicalAnd, m_.bool_(), {valid, fits}), read ? m_.uint(u32(lanes.size())) : 0, [&] {
    u32 base = m_.op(OpIMul, m_.uint(), {element, step});
    return access(m_.op(OpIAdd, m_.uint(), {base, field}));
});
```

2. **typed buffer 与图像。** [0.6.5 LD/LD_MS](https://github.com/everettjf/PocketNT/blob/v0.6.5/driver/gpu/dxbc.cpp#L1778-L1827) 对 Buffer 先生成 `OpImageFetch`，之后才可能 `OpSelect` 清零。单独打开 `check_buffers()` 仍不能阻止那次访问。对照我的 [Buffer 先判断再 fetch](https://github.com/2590648904/PocketNT/blob/aaf97fd4f92f6dc8c623437670139ea24a54778f/driver/gpu/dxbc.cpp#L1989-L2009)、[valid_mip / in_image / load_image](https://github.com/2590648904/PocketNT/blob/aaf97fd4f92f6dc8c623437670139ea24a54778f/driver/gpu/dxbc.cpp#L1838-L1905)、[UAV](https://github.com/2590648904/PocketNT/blob/aaf97fd4f92f6dc8c623437670139ea24a54778f/driver/gpu/dxbc.cpp#L2020-L2038)、[dxbc.hpp](https://github.com/2590648904/PocketNT/blob/aaf97fd4f92f6dc8c623437670139ea24a54778f/driver/gpu/dxbc.hpp) 和 [server.cpp 能力传递](https://github.com/2590648904/PocketNT/blob/aaf97fd4f92f6dc8c623437670139ea24a54778f/driver/gpu/server.cpp#L482)。0.6.5 已传入 LOD，差异在于检查指定 mip 是否有效、对应尺寸、坐标、样本和分量。迁移时保留 0.6.5 已有的 `within()` 和 `any_image()`，不要整体覆盖翻译器。
3. **常量窗口单独验证。** [0.6.5 UMD](https://github.com/everettjf/PocketNT/blob/v0.6.5/driver/umd/main.cpp#L992-L1020) 没把 `count[i]` 的长度传到 [GPU 端](https://github.com/everettjf/PocketNT/blob/v0.6.5/driver/gpu/server.cpp#L2698-L2705)，非空绑定仍给 64 KiB。我的 [driver/umd/main.cpp](https://github.com/2590648904/PocketNT/blob/aaf97fd4f92f6dc8c623437670139ea24a54778f/driver/umd/main.cpp#L1022-L1062) 用 [driver/common/protocol.hpp 的 parts=2](https://github.com/2590648904/PocketNT/blob/aaf97fd4f92f6dc8c623437670139ea24a54778f/driver/common/protocol.hpp#L139-L142) 传递长度并在 UMD 缓存，[server.cpp 接收](https://github.com/2590648904/PocketNT/blob/aaf97fd4f92f6dc8c623437670139ea24a54778f/driver/gpu/server.cpp#L4349-L4359) 后按声明、窗口、资源和 arena 剩余范围[裁剪并补零](https://github.com/2590648904/PocketNT/blob/aaf97fd4f92f6dc8c623437670139ea24a54778f/driver/gpu/server.cpp#L2684-L2734)。上述 6 秒里 30,000 个 Constants 包均为 `parts=0`，看不到非零偏移，不能据此排除零偏移短窗口。若 descriptor 本身过宽，核心 robustness 也不认识 D3D 子范围。
4. **呈现与资源寿命。** [0.6.5 gpu_direct_read](https://github.com/everettjf/PocketNT/blob/v0.6.5/kernel/src/win32k/gpu.cpp#L327-L343) 已调用 `gpu_wait(f.serial)`，本地版将等待改为可报告失败，并用 `if (!gpu_wait(f.serial)) return false;` 阻止失败后继续发布。本地 `driver/umd/client.cpp` 也改了按完成序号、分 Upload/Readback 池复用。非全屏的普通 Present 样本中优先看 [ImageReadback](https://github.com/everettjf/PocketNT/blob/v0.6.5/driver/gpu/server.cpp#L4195-L4237) 和 [present](https://github.com/everettjf/PocketNT/blob/v0.6.5/driver/gpu/server.cpp#L3949-L3982) 的源图像、目标范围及回收时机。不能把本次问题直接归到 direct read。

**建议分开验证**　固定驱动、场景和窗口模式，分别比较原版、仅保留核心 robustness、仅加 shader 访问前检查，再按结果检查常量窗口和资源寿命。记录首个 fatal 前后的提交号、fence 返回值、实际绑定的 view 范围和图像尺寸。可用项目现有的 [POCKETNT_GPU_STEPS](https://github.com/everettjf/PocketNT/blob/v0.6.5/driver/gpu/server.cpp#L4570-L4576) 在开发环境缩小到 draw/dispatch，注意逐条等待会改变时序。回归可参考 [DXBC_BOUNDS_TEST](https://github.com/2590648904/PocketNT/blob/aaf97fd4f92f6dc8c623437670139ea24a54778f/driver/gpu/dxbc.cpp#L2866) 和本地 `driver/umd/tests/bindings_test.cpp` 的常量窗口用例。验收同时看场景颜色、操作、黑屏、队列重建次数和帧时间。

这次有原版运行采样和完整修改版的使用对照，尚未在 0.6.5 上逐项移植、编译和回测，不能把某一行认定为唯一修复。
