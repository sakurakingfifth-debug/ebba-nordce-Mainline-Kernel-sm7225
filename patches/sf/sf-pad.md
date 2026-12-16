# surfaceflinger client-target 宽度 1080→1088：源码链、可行性排序与 ARM64 二进制 patch

**范围**：本机静态分析 only。没有操作手机，没有运行 adb / fastboot。
**对象**：`D:\ebba-kernel\work\gfx\libs\surfaceflinger`（9,606,000 B，ARM64 PIE，Build ID `9b8c974f97296a0b767adf7e1408eb8b`，sha256 `33810bce573ed75d2fc63308a3f299cec573f3b4733a0ec6f70cb66c3124420e`）。
**源码基线**：`LineageOS/android_frameworks_native` branch `lineage-24.0` @ `2366c0f273df2d37a667e96c1c267d3459bf4568`（下载到 `work/ahb/sf/src/lineage-24/`）；WMS/display 侧参考 `LineageOS/android_frameworks_base` `lineage-24.0` @ `1688fd18778de2d521a1727e753e049745d70df4`（`work/ahb/sf/src/lineage-24/fwbase/`）。

## 0. 结论速览

1. **没有任何现成属性/命令能把 SF 的 client-target buffer 变宽。** `debug.sf.*` / `ro.surface_flinger.*` 里没有改显示分辨率或 framebuffer 宽度的开关；`wm size` **不会**改 SF 的 `DisplayMode`/client target 宽度（只改 WindowManager 的 logical size，见 §3）。`vendor.display.fb_width=1088` 同理无效（previous round 已实测，源码里 SF 根本不读它）。
2. **client target 宽度 = HWC active mode 的 resolution 宽度**。链路：HWC mode → `SurfaceFlinger::loadDisplayModes()` 构造 `DisplayMode`（`SurfaceFlinger.cpp:4200-4210`）→ `activeMode->getResolution()` → `FramebufferSurface` 的 `setDefaultBufferSize()` + `compositionengine::Display` 的 displaySpace → `ANativeWindow_getWidth()` → `RenderSurface::mSize` → `BufferQueueProducer::dequeueBuffer` 用 `mDefaultWidth` 作为 `GraphicBuffer` 的 width。
3. **推荐方案 A（已做成二进制 + 脚本）：** 在 `SurfaceFlinger::loadDisplayModes()` 唯一一处 `DisplayMode::Builder(...).setResolution({hwcMode.width, hwcMode.height})`（SF 内唯一构造 DisplayMode 的地方）前把 width 做 `(w + 63) & ~63` 的向上取整。**只改 2 处、20 字节（19 字节实际不同）**，SF 随后认为整个显示就是 **1088x1920**：activeMode/displayModes、DisplayInfo→DisplayManager/WMS logical size、displaySpace、framebufferSpace、FramebufferSurface/BufferQueue 默认 size、RenderSurface size 全部一致地变成 1088 宽，无需再 `wm size`。client target 分配成 1088x1920 → QTI stride 1088 → freedreno 可导入。
4. **方案 B（若 composer 侧能做到，则无需改 SF）**：让 HWC 枚出一个 1088x1920 的 config 并把它设为 active，SF 的全部逻辑会自动 follow（同一 `loadDisplayModes` 路径），效果 ≈ 方案 A。哪边更容易落地，由 composer agent 的结果决定；如果 QTI composer 会校验 client target 尺寸必须等于显示 config，则 B 更干净。
5. 风险提示：方案 A 下 SF 会把 1088x1920 的 client target 交给仍认为自己是 1080x1920 的 HWC（null-display 预期不校验）；另外**应用层的 1080 宽 buffer 之后仍可能以同样原因导入失败**（见 §7），A 的附带好处是 WMS logical size 也变 1088，全屏应用 buffer 会自然变 1088 宽。

产物：

| 文件 | 说明 |
|---|---|
| `work/ahb/sf/surfaceflinger.1088` | 打过补丁的 SF（9606000 B，sha256 `4ed7f8f71d9738634deed904cfbdc94474cd538fe9efa7573895832fabd7cbd7`，可执行位需在设备上 chmod） |
| `work/ahb/sf/patch_sf_width1088.py` | 补丁脚本（校验原 sha256/原始 20 字节，生成 1088 版；`--no-write` 试跑） |
| `work/ahb/sf/sfpad/` | 本报告的 disassembly、minidebug 符号、xrefs 脚本、源码等分析中间产物 |
| `work/ahb/sf/src/lineage-24/` | 下载的 LineageOS 24 源码（`services/surfaceflinger/**`、`libs/gui/*`、`fwbase/*`） |

---

## 1. client-target buffer 的分配链（源码证据）

### 1.1 宽度来源：HWC mode → DisplayMode → DisplayDeviceState

`SurfaceFlinger::loadDisplayModes(PhysicalDisplayId)` (`SurfaceFlinger.cpp:4079-4231`)：

- `hwcModes = getHwComposer().getModes(displayId, ...)`（`:4090`）→ `HWComposer::getModes`（`HWComposer.cpp:284-295`）：VRR 能力走 `getModesFromDisplayConfigurations()`（读 composer3 `DisplayConfiguration.width/height`，`:354-393`），否则 `getModesFromLegacyDisplayConfigs()`（`getAttribute(..., WIDTH/HEIGHT)`，`:395-426`）。
- 每个 `HWCDisplayMode` 变成 `DisplayMode`：`SurfaceFlinger.cpp:4196-4211`

  ```cpp
  DisplayMode::Builder(hwcMode.hwcId)
      .setId(id)
      .setPhysicalDisplayId(displayId)
      .setResolution({hwcMode.width, hwcMode.height})   // <-- 唯一构造点，line 4203
      .setVsyncPeriod(hwcMode.vsyncPeriod)
      ...
  ```

  这是整个 SF 里**唯一**的 `DisplayMode::Builder` 调用（grep 证实）。
- `activeMode` 也是这个表里的成员（`:4221-4224`）。`HWCDisplayMode` 布局（`HWComposer.h:109`）：`hwcId @0, width @4, height @8, vsyncPeriod @0x10, dpiX @0x18, dpiY @0x1c, configGroup @0x20, ...` —— 与下面反汇编里 `ldur x9,[x27,#4]` 一次取 `width|height<<32` 完全对上。
- `DisplayMode::getResolution()` 后续被：
  - `processDisplayAdded()`：`resolution = state.getPhysical().activeMode->getResolution()`（`SurfaceFlinger.cpp:4502`）；
  - `getDynamicDisplayInfoInternal()`（`:1262` 起）：把 `mode->getResolution()` 报给 DisplayManager（→ WMS 的 logical/物理尺寸）；
  - `updateDisplaySize()` 与 desired mode 比较（`:4776-4798`）。

### 1.2 宽度落地：processDisplayAdded → FramebufferSurface + DisplaySpace

`SurfaceFlinger::processDisplayAdded()` (`SurfaceFlinger.cpp:4492` 起)：

```cpp
resolution = state.getPhysical().activeMode->getResolution();        // :4502  -> 1080x1920 today
...
builder.setPixels(resolution);                                        // :4550  DisplaySpace bounds
...
const auto frameBufferSurface =
    sp<FramebufferSurface>::make(getHwComposer(), physical.id,
                                 physical.activeMode->getResolution(),  // :4583-4584  ← 同一 resolution
                                 ui::Size(maxGraphicsWidth, maxGraphicsHeight));
...
// 或 LegacyFramebufferSurface（由 aconfig flag wb_framebuffersurface2 决定哪个分支）
compositionSurface = frameBufferSurface->getSurface();               // :4587
...
auto display = setupNewDisplayDeviceInternal(...);                    // :4601
```

- `FramebufferSurface` 构造函数：`mRendererConsumer->setDefaultBufferSize(mLimitedSize.width, mLimitedSize.height)`（`FramebufferSurface.cpp:52-63`；`resizeBuffers()` 在 `:79-82` 再设一次）。`mLimitedSize = limitSize(size, maxSize)`；本例 maxGraphicsWidth 来自 `ro.surface_flinger.max_graphics_width`（默认值很大，1080 不被 limit）。
- `LegacyFramebufferSurface::initializeConsumer()`：`mConsumer->setDefaultBufferSize(mLimitedSize.width, mLimitedSize.height)`（`LegacyFramebufferSurface.cpp:70-77`），`resizeBuffers()` 同 `:84-87`。
- `setupNewDisplayDeviceInternal()` 里 `sp<ANativeWindow> nativeWindow = compositionSurface; creationArgs.nativeWindow = nativeWindow;`（`SurfaceFlinger.cpp:4434-4436`）。
- `DisplayDevice::DisplayDevice()`：
  ```cpp
  mCompositionDisplay->createRenderSurface(
      RenderSurfaceCreationArgsBuilder()
          .setDisplayWidth(ANativeWindow_getWidth(args.nativeWindow.get()))   // DisplayDevice.cpp:74
          .setDisplayHeight(ANativeWindow_getHeight(args.nativeWindow.get())) // :75
          ...
  ```
  `RenderSurface` 构造把这两个值存入 `mSize(args.displayWidth, args.displayHeight)`（`RenderSurface.cpp:61-70`），之后 `DisplayDevice::setDisplaySize()`（`DisplayDevice.cpp:226-228`）→ `Output::setDisplaySize()`（`Output.cpp:227-254`）→ `RenderSurface::setDisplaySize()`（`RenderSurface.cpp:100-103`）→ `mDisplaySurface->resizeBuffers(size)` → 上面的 `setDefaultBufferSize`。
- `DisplayDevice` ctor 最后 `mCompositionDisplay->getRenderSurface()->initialize()`（`DisplayDevice.cpp:102`）→ `native_window_api_connect` + `native_window_set_buffers_format(RGBA_8888)` + `set_usage(HW_RENDER|HW_TEXTURE)`（`RenderSurface.cpp:81-90`）。**它不调用 setBuffersDimensions**，所以 BufferQueue 的 `mDefaultWidth/Height` 始终是 FramebufferSurface 设的 `mLimitedSize`。

### 1.3 BufferQueue 如何把默认宽度变为 GraphicBuffer width

- `BufferQueueConsumer::setDefaultBufferSize(w,h)` → `mCore->mDefaultWidth = width; mCore->mDefaultHeight = height`（`libs/gui/BufferQueueConsumer.cpp:715-727`）。
- `ANativeWindow_getWidth()` → `Surface::query(NATIVE_WINDOW_WIDTH)` → `BufferQueueProducer::query`: `value = mCore->mDefaultWidth`（`libs/gui/BufferQueueProducer.cpp:1378-1380`）。
- `BufferQueueProducer::dequeueBuffer()` 在调用方没有指定宽高（RenderSurface 没有指定）时：`const bool useDefaultSize = !width && !height; if (useDefaultSize) { width = mCore->mDefaultWidth; height = mCore->mDefaultHeight; }`（`BufferQueueProducer.cpp:519-530`）→ 用该宽高向 `GraphicBufferAllocator` 申请 → QTI gralloc 计算 stride（linear RGBA：stride == width）。
- `RenderSurface::dequeueBuffer()`（`RenderSurface.cpp:150-199`）拿到 `ANativeWindowBuffer` 后 `GraphicBuffer::from(buffer)` → `ExternalTexture` → `Output::composeSurfaces()` → `renderEngine.drawLayers(clientCompositionDisplay, ..., tex, ...)`（`Output.cpp:1403-1522`）→ `SkiaRenderEngine::drawLayersInternal` 的 `getOrCreateBackendTexture(buffer->getBuffer(), true)`（本机 `work/boot/SkiaRenderEngine.cpp:744`）。**这就是 abort 的 output buffer。**
- `Output::setRenderSurface()` 把 framebufferSpace bounds 设成 RenderSurface 的 size（`Output.cpp:373-381`）；`Output::setProjection()` 用 `getScale(displaySpace.bounds, framebufferSpace.bounds)` 把 displaySpace.content 缩放到 framebuffer（`Output.cpp:204-211`）；`generateClientCompositionDisplaySettings()` 用 `framebufferSpace.getContent()` 作 `physicalDisplay`（`:1524-1563`）。这些量在本方案 A 里全部同为 1088，没有多余缩放。

**所以：只要让 `DisplayMode::resolution.width` 在构造时变成 1088，整条链会自动一致变成 1088。** `wb_framebuffersurface2` 开或不开（FramebufferSurface / LegacyFramebufferSurface 哪套在跑）都出自同一个 `activeMode->getResolution()`，方案 A 对两者都生效，不需要知道该 aconfig flag 的值。

---

## 2. 现成开关核查（为什么只能 patch / 找 composer）

- 对 `surfaceflinger` 二进制里所有 `debug.sf.*`（103 个）、`ro.surface_flinger.*`（5 个）、`ro.sf.*`（`ro.sf.lcd_density`）字符串做了全量枚举：**没有**任何改分辨率/显示尺寸/ framebuffer 宽度的属性。相关候选中 `debug.sf.display_command_modeset` 是 HWC command modeset 行为开关；`ro.surface_flinger.max_graphics_width/height` 只是 `limitSize()` 的上限；`debug.sf.ignore_hwc_physical_display_orientation` 只管 orientation。
- SF 里 `GetIntProperty/GetBoolProperty` 与 display 相关的只有 `vendor.display.vds_allow_hwc`、`debug.sf.ignore_hwc_physical_display_orientation`、`persist.sys.sf.*`（color mode）等，没有 size。
- **`wm size 1088x1920` 单独不够，也不会让 buffer 变宽**：
  - `wm size` → WMS `setForcedDisplaySize()` → `DisplayContent.mBaseDisplayWidth=1088` → `LogicalDisplay.configureDisplayLocked()`（`fwbase/LogicalDisplay.java:760-876`）。它计算：
    - `mTempLayerStackRect = (0,0,displayInfo.logicalWidth=1088,logicalHeight=1920)`（`:786`）；
    - `physWidth/physHeight = displayDeviceInfo.width/height`（`:802-803`），而 `LocalDisplayAdapter.DisplayDeviceInfo.width = mActiveSfDisplayMode.width`（`fwbase/LocalDisplayAdapter.java:775-776`）——这个值来自 SF 的 `DisplayMode::resolution`。**wm size 不改 SF 的 DisplayMode**，所以还是 1080；
    - 因为 logical 1088 > phys 1080：`displayRectWidth=physWidth=1080; displayRectHeight=1920*1080/1088=1905; displayRectTop=(1920-1905)/2=7`（`:834-852`），`t.setDisplayProjection(1080 宽, letterbox)`；随后 SF 的 `displaySpace.bounds` 仍是 activeMode 1080x1920，`framebufferSpace.bounds` 仍是 1080x1920 → **client target 依旧是 1080x1920**，只是 Skia 把 1088 的逻辑内容缩到 1080x1905 的 letterbox 里。所以 v38 实测 activeMode 仍 1080x1920 是符合源码的，不能靠它解决。
  - 反过来，如果先打方案 A 再 `wm size 1088x1920`：两者一致（1088 物理/1088 逻辑），无 letterbox，等于没设。如果之前设置过持久化的 `wm size`（例如 1080x1920），建议 `wm size reset`（或 `wm size 1088x1920`）让 logical 跟上 1088；否则会得到 4px pillarbox（`displayRect=(4,0,1084,1920)`，buffer 仍 1088 宽，只是左右各 4px 黑边），不影响导入。
- `setActiveModeFromBackdoor()`（SF 的 backdoor `onTransact` 代码）只能从 HWC 已报的 mode 列表中选，无法凭空造出 1088；且需要 graphics/system uid 或 `sAccessSurfaceFlinger` 权限，不适合当日常开关。

---

## 3. 方案 A（主推，已做成补丁）：`loadDisplayModes` 里把 DisplayMode 宽度 round-up 到 64

### 3.1 符号/地址定位

二进制没有 `.symtab`，但尾部有 **`.gnu_debugdata`**（xz 压缩的 mini ELF，`0x8943fa`，`0x94830` 字节）。解压得到含完整函数符号的 `.symtab`（放到 `work/ahb/sf/sfpad/minidebug.elf` / `minidebug.nm.txt`），所以地址可以精确到函数：

| 符号 | 地址 |
|---|---|
| `SurfaceFlinger::loadDisplayModes(PhysicalDisplayId) const` | `0x4b4294`（下一个符号 `0x4b4ca0`，函数体内含 `DisplayMode::Builder` 循环） |
| `DisplayDevice::DisplayDevice(DisplayDeviceCreationArgs&)` | `0x3d048c`，`ANativeWindow_getWidth@plt` 调用点 `0x3d0698` |
| `FramebufferSurface::FramebufferSurface(...)` | `0x436220`，`setDefaultBufferSize` 调用点 `0x436340` |
| `FramebufferSurface::resizeBuffers(ui::Size const&)` | `0x43648c` |
| `LegacyFramebufferSurface::initializeConsumer()` | `0x451f84`，虚调用 `setDefaultBufferSize` 的 `blr x8` 在 `0x451fd0-0x451fdc` |
| `LegacyFramebufferSurface::resizeBuffers(...)` | `0x452044`（`0x452084` 是 thunk；调 `limitSize` 的 `bl 0x436a38` 在 `0x4520a0`） |
| `compositionengine::impl::RenderSurface::RenderSurface(...)` | `0x3d6968` |
| `RenderSurface::dequeueBuffer` / `setDisplaySize` | `0x520e70` / `0x520cdc` |
| `Output::setDisplaySize` / `Output::setRenderSurface` | `0x405ee0` / `0x5069a4` |
| `SurfaceFlinger::processDisplayAdded` | `0x3b6e20` |
| `HWComposer::getModesFromLegacyDisplayConfigs` | `0x43e618` |
| `HWComposer::getModesFromDisplayConfigurations` | `0x43e2dc` |
| `HWComposer::getActiveMode` | `0x43ec24` |

`DisplayMode::Builder(...)` 循环在 `loadDisplayModes` 的后段（`0x4b4764`-`0x4b489c`），对应源码 `SurfaceFlinger.cpp:4196-4211`：

```
  4b478c:  ldr  w1, [x27, #-0x28]!        ; hwcId
  4b4790:  bl   0x4b4e08                  ; DisplayMode::Builder::Builder(hwcId)
  4b4794:  ldr  w9, [sp, #0x18]           ; id
  4b4798:  ldr  x8, [sp, #0x48]           ; builder/DisplayMode ptr
  4b479c:  str  w9, [x8, #0x4]
  4b47a0:  str  x20, [x8, #0x8]           ; physicalDisplayId
  4b47a4:  ldur x9, [x27, #0x4]           ; width (low32) | height (high32)   <-- PATCH SITE
  4b47a8:  str  x9, [x8, #0x10]           ; DisplayMode::mResolution
  4b47ac:  ldr  x9, [x27, #0x10]          ; vsyncPeriod
  4b47b0:  cmp  x9, #0x1
  ...
```

### 3.2 补丁内容（ARM64）

`HWCDisplayMode` 是 `{int32 hwcId @0, int32 width @4, int32 height @8, ...}`，`ldur x9,[x27,#4]` 读 8 字节正好是 `width | height<<32`。要 `(w+63)&~63` 需要 3 条 ALU/load 指令，比原来的 `ldur` 多出 1 条，所以用**同函数内一个冷代码块**放 trampoline。

选定的 cave：`loadDisplayModes` 里 `ALOGE("HWC failed to report an active mode ...")` 错误分支开头 `0x4b45f8` 起 4 条指令（该分支只在 3 次尝试都拿不到 active mode 时才会执行，正常路径永远走不到；我已用 capstone 扫描整个 `.text`，**没有任何 branch / adrp / adr 指向 `[0x4b45f8,0x4b4608)`**，也没有任何 `adrp x,0x4b4000` 引用这个区间）。

**改动（文件 offset == vaddr，因为 .text 的 LOAD vaddr==file offset）：**

| 文件 offset | 原始字节 | 替换字节 | 含义 |
|---|---|---|---|
| `0x4b47a4` | `69 43 40 f8` | `95 ff ff 17` | `ldur x9,[x27,#4]` → `b 0x4b45f8`（进 trampoline；原 `str` 留在 `0x4b47a8`） |
| `0x4b45f8` | `a8 03 57 38 a8 00 00 36 a8 03 57 f8 a0 03 58 f8` | `69 43 40 f8 29 fd 00 91 29 e5 7a 92 69 00 00 14` | 4 words：`ldur x9,[x27,#4]`；`add x9,x9,#0x3f`；`and x9,x9,#0xffffffffffffffc0`；`b 0x4b47a8` |

反汇编（`llvm-objdump -d`，打过补丁的 `surfaceflinger.1088` 实测）：

```
  4b45f8: f8404369  ldur x9, [x27, #0x4]
  4b45fc: 9100fd29  add  x9, x9, #0x3f
  4b4600: 927ae529  and  x9, x9, #0xffffffffffffffc0
  4b4604: 14000069  b    0x4b47a8
...
  4b47a4: 17ffff95  b    0x4b45f8
  4b47a8: f9000909  str  x9, [x8, #0x10]
```

数学：`(1080+63)=1143=0x477`；`0x477 & ~0x3f = 0x440 = 1088` ✓。`width` 在低 32 位，`add #63` 对现实宽度不会进位到高 32 位的 height；`and #~0x3f` 只清低 6 位。两条都不改条件标志（无 `S`），等价于原来只有 load 的 flag 行为（无影响）。之后 `0x4b47a8` 的 `str x9,[x8,#0x10]` 和 `0x4b47ac` 起的 vsyncPeriod/dpi 等完全照旧。

**对冷 cave 的代价**：如果真走到 `ALOGE` 错误路径（HWC 3 次都报不出有效 active mode —— 本来就已经是致命显示错误），会执行 trampoline 跳到 `0x4b47a8` 用错误路径残留的 x27/x8 做 store，大概率崩；正常 boot 不会进入这条分支。`0x4b4608` 起原来的 `and/bl operator delete` 仍留在原地但成了死代码（不影响其它任何路径）。

### 3.3 改动后预期行为

- `loadDisplayModes()` 返回的所有 `DisplayMode` 的 resolution 都变为 **1088x1920**（activeMode 也是同一批对象）。`dumpsys SurfaceFlinger` 的 `activeMode={... resolution=1088x1920 ...}`、`displayModes`、`layerStackSpace=...1088x1920`、`framebufferSpace=...1088x1920`、`displaySpace=...1088x1920` 应该一起变 1088。
- `processDisplayAdded()`：`resolution=1088x1920` → `builder.setPixels(1088x1920)` → `FramebufferSurface` 的 `mLimitedSize=1088x1920` → `BufferQueue.mDefaultWidth=1088`。
- `ANativeWindow_getWidth(nativeWindow)` 对 `Surface` 返回 `BufferQueueProducer::query(NATIVE_WINDOW_WIDTH) = mDefaultWidth = 1088` → `RenderSurface::mSize=1088x1920`。
- `DisplayDevice` 的 `displaySpace`/`framebufferSpace`、`Output::generateClientCompositionDisplaySettings()` 的 `physicalDisplay` 都是 1088x1920，Skia initCanvas 里的 `scaleX = 1088/1088 = 1`，不再有额外缩放。
- 第一次 client composition 时 `dequeueBuffer` 分配的 GraphicBuffer=**1088x1920**（RGBA_8888）→ QTI stride **1088**（probe 已证 1088 宽 stride=1088，freedreno native/ DMA_BUF 导入都 OK）→ `GaneshBackendTexture` 不再因 stride 1080 abort。
- `getDynamicDisplayInfoInternal()` 报 1088x1920 → DisplayManager/LocalDisplayAdapter：`DisplayDeviceInfo.width = mActiveSfDisplayMode.width = 1088`（`LocalDisplayAdapter.java:775`）→ `LogicalDisplay` 的 `physWidth=1088`、默认 `logicalWidth=1088`（若没有强制 `wm size`）→ WMS `mBaseDisplayWidth=1088`、layout/projection 也变成 1088 → 全屏应用窗口的 buffer 自然成为 1088 宽（多一层好处：这些 app layer buffer 也不再是 stride 1080）。`wm size` 未设时默认即可；设过 `wm size 1080x1920` 时用 `wm size reset` 或 `wm size 1088x1920`。

### 3.4 已验证（静态）与未验证

**已做（本机）**：
- 原始 sha256/大小/目标 20 字节与脚本期望完全一致；脚本成功生成 `surfaceflinger.1088`。
- 对补丁后文件 `llvm-objdump` 看到 §3.2 的指令序列，且 `0x4b47a4` 的 `b 0x4b45f8`、`0x4b4604` 的 `b 0x4b47a8` 目标正确。
- 全文件逐字节 diff：只有 `0x4b45f8-0x4b4607` 的 16 字节区与 `0x4b47a4-0x4b47a7` 的 4 字节区不同（19 个字节值不同，因为其中 1 个字节碰巧相同）；其余 9,605,980 字节不变。
- capstone 扫描全 `.text`：没有 branch/adrp/adr 引用 cave 区间（`scan_targets.py` 输出 `NO REFS`）。
- `.gnu_debugdata` 解压出的符号表确认 `loadDisplayModes` 函数边界与 builder 循环位置；源码行号与反汇编（width/height 打包 load、vsync dpi stores 等）逐项对得上。

**未做（按约束，需上机验证）**：没有 adb/fastboot、没有真机执行。这是静态补丁方案，动态结果待实测。

### 3.5 上机验证清单（建议）

1. 备份原 `/system/bin/surfaceflinger`（保留原件，不要覆盖本机 `work/gfx/libs/surfaceflinger`）。
2. 把 `work/ahb/sf/surfaceflinger.1088` 放到设备可执行路径（如 `/data/local/tmp/surfaceflinger.1088`，`chmod 755`；SELinux 在测试里是 permissive但仍建议 `chcon u:object_r:surfaceflinger_exec:s0`）。用 tmpfs/bind mount 覆盖 `/system/bin/surfaceflinger`（参考之前 Mesa 的 `/vendor/lib64/egl` tmpfs overlay 经验；注意 `/mnt` 是 noexec，之前 libdrm bind 失败过），或若 `/system` 可写则直接替换。
3. 重启/重启 `surfaceflinger`（`setprop ctl.restart surfaceflinger` 或整机），等 hotplug 重新走 `loadDisplayModes`。
4. `dumpsys SurfaceFlinger`：确认 **activeMode resolution=1088x1920**、displayModes 1088x1920、`layerStackSpace/framebufferSpace/displaySpace` bounds 1088x1920；如果 dump 里能看到 Composition RenderSurface State 的 `size` 也是 1088x1920。
5. `logcat -b crash` / main：`Failed to create a valid texture ... [1080,1920] ... isWriteable:1 format:1` 与 `GaneshBackendTexture -> makeBackendTexture -> SkiaRenderEngine::drawLayersInternal` 不应再出现（注意：若接下来变成 `[1080,1920] isWriteable:0` 之类的层导入失败，那是 app layer buffer，见 §7，不是本补丁没生效）。
6. 检查 SF 是否存活、RenderEngine 仍是 `GLES: freedreno, FD619, OpenGL ES 3.2 Mesa 26.0.8`；可再抓 `dumpsys display` 的逻辑尺寸应为 1088x1920（或 `wm size` 显示 Physical size: 1088x1920）。
7. 若日志显示 HWC validate/setClientTarget 拒绝 1088 尺寸/报错，需要 composer 侧同步成 1088 配置（方案 B）。

### 3.6 风险

- **HWC 对 client target 与 config 尺寸不一致的容忍度未知**。SF 传给 composer3 的 setClientTarget 只带 buffer handle / slot（`HWComposer::setClientTarget`），我们没在 SF 源码看到尺寸校验；null-display composer 预期不校验，但 vendor QTI composer-service 内部我们没逆向，若它校验/UB，需改走方案 B 或在 composer 侧同步 1088。
- cave 占用错误路径（见 §3.2），正常路径不会到，若 HWC 永远拿不到 active mode 则报错路径行为改变（本来就失败）。
- 二进制版本必须严格匹配（sha256 已校验）。LineageOS 再编译/OTA 后地址会变，需要用符号表重新定位。
- 该 patch 让 SF 认为物理显示宽 1088，从而系统的“物理显示宽度”读数是 1088 而不是真实 panel 的 1080；对当前 null-display 测试无影响，将来若接真 panel，需要 HWC/DRM 侧做 1088→1080 缩放（或接受 8px）。
- 只修 client-target 输出 buffer；其它 1080 宽的非全屏 layer buffer / 截图 AHB 仍可能 stride 1080 导入失败（§7）。

---

## 4. 方案 B：HWC 侧让 active display config 变 1088（另一 agent）

- SF **完全 follow HWC**：`HWComposer::getModes()` 返回的 `HWCDisplayMode` 宽度只要变成 1088（`getModesFromDisplayConfigurations()` 读 composer3 的 `DisplayConfiguration.width`；或 `getModesFromLegacyDisplayConfigs()` 的 `getAttribute(..., hal::Attribute::WIDTH)`），`loadDisplayModes()` 的 `DisplayMode::Builder.setResolution({1088,1920})` 自动生成 1088 的 DisplayMode；`getActiveMode()` 返回的 configId 被用来挑 activeMode，后面的整条链（§1）和方案 A 结果一模一样，**不需要改 SF**。
- 要做的事（composer 侧）：让 composer 的 config 表里报 1088x1920（改 `vendor.display.fb_width=1088` 无效，说明 null-display 不是从该 prop 取；可能得 patch composer-service 二进制 / 改其 config），并把该 config 设为 active（否则 SF 的 `getActiveMode()` 返回旧 config id → activeMode 仍是 1080）。同时要保证 composer 接受 1088 宽的 client-target buffer。
- 如果两种都能做：方案 B 让 HWC 与 SF 都认 1088，最一致；方案 A 不依赖 composer 改动、但要求 null-display 容忍 1088 的 target。建议先试 A（可独立快速验证）；如果 A 被 HWC 拒绝或想长期干净，走 B。
- 注意：HWC 侧若只把 config 报 1088 而 SF 中 activeMode 仍指向旧 config id（1080），`processDisplayAdded` 用 `state.getPhysical().activeMode->getResolution()` → 不会变。需要 active 也切到 1088 config。

---

## 5. 方案 C（备选，未实现为补丁）：只改 FramebufferSurface/BufferQueue 默认宽度

如果不想动 DisplayMode（让 WMS 保持 1080）：

- 只 PATCH 4 个 `setDefaultBufferSize` 调用点的宽度（`FramebufferSurface` ctor `0x436338-0x436340` 的 `ldp w1,w2,[x19,#8]` → round w1；`FramebufferSurface::resizeBuffers` `0x43648c`；`LegacyFramebufferSurface::initializeConsumer` 的 `ldp w1,w2,[x19,#0xc0]` `0x451fd0`；`Legacy...::resizeBuffers` `0x4520a0` 之后）让 `ANativeWindow_getWidth()` 返回 1088 → RenderSurface mSize 1088、buffer 1088。
- 后果：`displaySpace.bounds=1080x1920`（DisplayMode 未变）而 `framebufferSpace.bounds=1088x1920` → `Output::setProjection` 的 `getScale` = 1088/1080 → `physicalDisplay` 1088 宽，Skia `initCanvas` 的 `scaleX=1088/1080` → 内容横向拉伸 0.74% 填满 1088 buffer；WMS logical 仍是 1080，应用窗口 buffer 仍 1080 宽（client composition 时这些 layer 的 AHB 仍 stride 1080 → 仍会导入失败，除非另外让 app buffer 也 pad）。不推荐作为长期方案，但若只求 SF 输出 buffer 合法，可作为对照实验。
- 还有更下层的 `libgui` 级 patch（`BufferQueueConsumer::setDefaultBufferSize` 全局 round-up）会波及所有消费者/应用，不建议。

---

## 6. 与 `wm size` 的组合（实测建议）

- 只 `wm size 1088x1920`：**无效**（§2 数学：buffer 仍 1080x1920；内容 1088 逻辑被缩到 1080x1905 letterbox）。
- 打方案 A 后：默认 logical 1088x1920，无需 `wm size`；若之前 persist 了 `wm size 1080x1920`，执行 `wm size reset`（或 `wm size 1088x1920`）即可；强行留着 1080 也不影响 AHB 导入，只是 4px pillarbox（displayRect=(4,0,1084,1920)），buffer 仍 1088 宽。
- 打方案 C 后：`wm size 1088x1920` 会让 logical=1088、phys=1080 → displayRect 1080x1905 letterbox；由于 C 又让 framebuffer=1088，`getScale(displaySpace.bounds 1080, framebufferSpace.bounds 1088)=1088/1080`，`displaySpace.content`（1080 宽）再乘 scale → `framebufferSpace.content` 1088 宽，Skia `physicalDisplay=1088`、`clip=layerStackSpace.content=1088` → scaleX=1，buffer 1088 → 1080 的 letterbox 内容被拉满 1088；能工作是能工作，但很绕，不建议混用。

---

## 7. 修好 SF 之后还剩什么（下一步预期）

- 本补丁只保证 **SF 自己的 client target 输出 buffer** 是 1088 宽（stride 1088）。`SkiaRenderEngine::drawLayersInternal` 还会导入参与 client composition 的**每个 layer 的 buffer**（`getOrCreateBackendTexture(item.buffer, false)`）。HWC 是 null-display 时可能所有 layer 都被要求 client composition；若某个 app/SystemUI 的 window buffer 仍是 1080 宽（如非全屏 window、部分宽度的 surface、`wm size` 强制 1080 时），QTI 分配出 stride 1080 → freedreno 同样拒绝 → SF 仍会 abort（只是报错对象变成 `isWriteable:0` 的层 buffer）。
- 方案 A 使 WMS logical=1088，全屏 window 的 buffer 会按 1088 宽分配（`SurfaceFlinger`→`DisplayManager`→WMS 的 display width 全链路 1088），这会顺带避开一大批 layer buffer 的 stride=1080 问题；但任何非 1088 宽的 layer（对话框、inset、小窗、截图、虚拟显示等）仍可能触发。长期看仍需 minigbm/其他 gralloc 或让 app 侧 buffer stride 对齐，或者让 HWC 尽量 device-compose 这些层。
- `SurfaceFlinger` 自身还有其它 AHardwareBuffer 用法（screenshot、`ScreenCaptureRenderSurface` 等）；如果它们分配 1080 宽也会遇到同一问题，需分别验证。

---

## 8. 复现命令与文件

```powershell
# 生成补丁后的 SF（不写原文件）
python work\ahb\sf\patch_sf_width1088.py
#   -> 校验 input sha256 == 33810bce...、在 0x4b47a4/0x4b45f8 处原始字节匹配
#   -> 写 work\ahb\sf\surfaceflinger.1088

# 静态验证
llvm-objdump.exe -d --start-address=0x4b45f0 --stop-address=0x4b4618 work\ahb\sf\surfaceflinger.1088
llvm-objdump.exe -d --start-address=0x4b4798 --stop-address=0x4b47b8 work\ahb\sf\surfaceflinger.1088
#   期望：0x4b45f8 ldur/add/and/b 0x4b47a8；0x4b47a4 b 0x4b45f8

# 若不想传 9.6MB 补丁二进制，也可以在设备上对原文件原地打（busybox/toybox dd；先备份！）
#   printf '\x95\xff\xff\x17' | dd of=/system/bin/surfaceflinger bs=1 seek=$((0x4b47a4)) conv=notrunc
#   printf '\x69\x43\x40\xf8\x29\xfd\x00\x91\x29\xe5\x7a\x92\x69\x00\x00\x14' | \
#        dd of=/system/bin/surfaceflinger bs=1 seek=$((0x4b45f8)) conv=notrunc
# 打完后的 sha256 应为 4ed7f8f71d9738634deed904cfbdc94474cd538fe9efa7573895832fabd7cbd7
```

相关分析中间文件（`work/ahb/sf/sfpad/`）：
- `minidebug.elf` / `minidebug.nm.txt` — 从 `.gnu_debugdata`（xz）解压的符号表；`loadDisplayModes` 等函数地址由此得到。
- `dis_loadDisplayModes_full.txt` — `loadDisplayModes` 完整反汇编（0x4b4294-0x4b4ca0）。
- `dis_DisplayDevice_ctor.txt`、`dis_FramebufferSurface.txt` — DisplayDevice ctor / FramebufferSurface。
- `xrefs.py`、`scan_targets.py` — 字符串 ADRP/ADD xref 扫描、cave 引用扫描脚本（用 `pylibs/` 里 pip 安装的 capstone/pyelftools）。
- `src/lineage-24/services/surfaceflinger/...`、`src/lineage-24/libs/gui/...`、`src/lineage-24/fwbase/...` — 下载的 LineageOS 24 源码。
- `tree.json` — LineageOS `frameworks/native` lineage-24.0 的全量 git tree（用于定位文件）。
- `patch.instr.s` / `cave_test.o` — 用 NDK clang 汇编 trampoline 指令做编码验证的草稿。

### 关键证据一句话总结

> HWC active mode 的 width 1080 在 `SurfaceFlinger::loadDisplayModes()` 里被封装成唯一的 `DisplayMode::resolution`（`SurfaceFlinger.cpp:4203`）；该值同时决定 `DisplayDevice` 的 displaySpace 与 `FramebufferSurface` 的 BufferQueue 默认 size（`SurfaceFlinger.cpp:4502/4550/4584/4591`），再经 `ANativeWindow_getWidth()`→`RenderSurface::mSize`→`dequeueBuffer()` 变成 client-target `GraphicBuffer` 的 width。把 `DisplayMode::resolution.width` 在构造时 round-up 到 64（本补丁 2 处 20 字节）即可使全链路一致变为 1088x1920，从而 stride=1088，freedreno 可导入。
