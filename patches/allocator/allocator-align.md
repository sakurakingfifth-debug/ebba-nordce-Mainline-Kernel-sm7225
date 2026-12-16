# QTI allocator 分析：linear RGBA stride 为何是 1080，怎么把它变成 64B 对齐

分析日期：2026-12-16　范围：只读静态分析（binutils/objdump + 反汇编 + 对照开源 QCOM gralloc 源码）。
未操作手机、未运行 adb/fastboot；未修改 `D:\ebba-kernel\work\gfx\libs` 原件。
产物目录：`D:\ebba-kernel\work\ahb\allocator\`。

分析对象（全部来自 `D:\ebba-kernel\work\gfx\libs\`）：

| 文件 | 大小 | sha256 | 作用 |
|---|---:|---|---|
| `libgrallocutils.so` | 68160 | `99861adc34421834f04c027c6793251cd9b5f01c32c762e6c5e527bf192d7d9c` | **对齐/尺寸/plane 计算的真正实现** |
| `libgralloccore.so` | 81648 | — | BufferManager::AllocateBuffer，写 private_handle_t |
| `vendor.qti.hardware.display.allocator-service` | 40088 | — | IAllocator(HIDL V3/V4) 入口，读属性 |
| `android.hardware.graphics.mapper@4.0-impl-qti-display.so` | 84984 | — | mapper 入口 + getWidth/getHeight 等扩展 |
| `libadreno_utils.so` | 81376 | — | Adreno 的 compute_*_aligned_width_and_height / adreno_init_memory_layout |

---

## 0. 结论（TL;DR）

1. **根因**：`gralloc::GetAlignedWidthAndHeight()` 对 uncompressed RGB 调
   `AdrenoMemInfo::AlignUnCompressedRGB()` → `compute_fmt_aligned_width_and_height()`；
   这个 Adreno 函数把函数开头用 32 像素对齐算出的 `ALIGN(width,32)` **覆盖掉**，返回给
   1080 宽 RGBA_8888 的 aligned width 就是 **1080**（Adreno 对线性 RGBA 的行对齐只到
   16/32 字节量级，不等于 Mesa/freedreno 要求的 64B）。这个 1080 同时决定：
   - `private_handle_t` 的 stride 字段（handle+0x1c，单位=像素）；
   - gralloc4 `PlaneLayouts` 的 `strideInBytes`（= alignedW × bpp = 4320）；
   - `AllocationSize` / plane size（Adreno size API：1080×1920×4 = 8,294,400）。
   所以只改其中一个字段会造成不一致，必须在 `GetAlignedWidthAndHeight` 的源头 + 尺寸
   计算处一起改。

2. **成功把握最大的修复（无需属性）**：给 `libgrallocutils.so` 打 **10 条指令**的 patch
   （v2，见 §2），让 `AlignUnCompressedRGB()` 先把 width 按 **64 像素**、height 按 **4 行**
   向上对齐，再把对齐后的 w/h 喂给 Adreno 的 aligner；同时让 `AdrenoInitMemoryLayout()`
   用同一 64px 宽度、4 行高度算 metadata/size。产物：`libgrallocutils.align64.so`
   （v2 sha256 `ca8707026a107b7d663020efacd89566a1620b84adc5678c2faa2bd5feba3564`），脚本
   `patch_grallocutils.py`，验证日志 `patch-verify.txt`。
   - **v1（只改 width，5 words）已实机生效**：1080×1920 → stride 1088 px / 4352 B，
     native 导入 OK；size 8,355,840。
   - **v1 的遗留问题（v47 实机）**：314×99（alignedW→320）时 freedreno 期望
     `aligned_height=align(99,4)=100` → layout size 128000，而 QTI 的 size 还是按原始
     height=99 算出的 126976 → `MESA: invalid size (128000 vs 126976)`。
   - **v2 修正**：height 也按 4 向上对齐（alignedH=100、size=ALIGN(320×100×4,4096)=131072
     ≥128000）。1080×1920 的 height 1920 已 4 对齐，不受影响。
   **不改 ELF header/phdr/shdr、文件大小不变、动态符号/重定位不变。**

3. **属性无解**：三个库的字符串里没有任何 stride/align 属性；`vendor.gralloc.disable_ubwc`
   只是"禁止 UBWC"的 veto（默认已是 0/不禁止），设 `false` 不可能让 stride 变 64 对齐。

4. **UBWC 不是首选**：
   - `IsUBwcEnabled()` 还要求 usage 中带 **bit12 / bit28 / bit49** 之一
     （bit12 = `BufferUsage::COMPOSER_CLIENT_TARGET`（0x1000）；
     bit28 = `AHARDWAREBUFFER_USAGE_VENDOR_0`(0x10000000)，即
     `GRALLOC_USAGE_PRIVATE_ALLOC_UBWC`（不是 0x2000000！）；
     bit49 = `VENDOR_5`(0x2000000000000)，应为 `GRALLOC_USAGE_PRIVATE_ALLOC_UBWC_PI`）。
     AHB usage 0x300 三个都没有；`GPU_DATA_BUFFER`(bit24)/`GPU_CUBE_MAP`(bit25)/
     `COMPOSER_OVERLAY`(bit11) 都不是触发位。v41 试的 0xB00/0xB33/0x333/GPU_DATA/CUBE
     全不命中；带 CPU bit（usage&0xff≠0）还会被额外一票否决。
   - 即便用 vendor bit 把 RGBA_8888 弄成 UBWC，**本 bin 的 `GetDRMFormat()` 对
     format=1 (RGBA_8888) 不写 `DRM_FORMAT_MOD_QCOM_COMPRESSED`（只写 fourcc AB24 后
     直接 return），而 RGBX_8888 等格式才会在 `PRIV_FLAGS_UBWC_ALIGNED` 时写
     0x0500000000000001**。这样 mapper 告诉 Mesa 的 modifier 是 0(linear)，但内存实际
     是 UBWC 压缩布局 → 语义不一致。除非再 patch GetDRMFormat，否则不建议走 UBWC。
   - 结论：先走 §2 的线性 width+height patch；UBWC 只作为以后单独实验的选项（§3）。

---

## 1. 证据链（全部为 libgrallocutils / libgralloccore 的精确地址）

### 1.1 分配入口：AHB → allocator-service → BufferManager::AllocateBuffer

- `vendor.qti.hardware.display.allocator-service`：
  - V4 `QtiAllocator::allocate` @ FILE 0x553c；V3 @ 0x5040。
  - 全服务只有 3 个 property：`vendor.gralloc.disable_ubwc`、
    `vendor.gralloc.disable_ahardware_buffer`、`vendor.gralloc.use_system_heap_for_sensors`
    （0x54d0–0x5538 的 3 次 property_get_bool；文件字符串里没有第二个对齐属性），
    外加 `vendor.gralloc.secure_preview_buffer_format`（在 libgrallocutils 里）。
  - 0x58a8 调 `BufferManager::AllocateBuffer(desc, &handle, 0, false)`（HIDL V4 的
    普通分配路径；bool=false）。
- `libgralloccore.so` `gralloc::BufferManager::AllocateBuffer` @ **0xb1c0**：
  - 0xb2b4 调 `GetBufferSizeAndDimensions(info, size*, width*, height*, meta*)`，
    这里 `info` 是 0xb28c–0xb2b0 在栈上拼的 `BufferInfo`：
    width/height 来自 BufferDescriptor 的 **原始 1080×1920**，format=GetImplDefinedFormat，
    layer_count=[desc+0x24]（=1），usage=[desc+0x28]。
  - 0xb44c `new(0x70)` 分配 **112 字节** private_handle_t。
  - 写字段（与原 v29 实测的 native_handle ints 完全对得上）：
    - 0x08 numInts = 0x17 (23)；0x0c/0x10 是两个 fd；**0x14 magic=0x676d736d**
    - 0x18 flags（b48c，来源 GetHandleFlags|…；v29=0x100288）
    - **0x1c = alignedWidth（b48c 的后半个 stp，值来自 GetBufferSizeAndDimensions 的
      width 输出）**；**0x20 = alignedHeight（b4a0）**
    - **0x24 = 原始 width；0x28 = 原始 height（b480，取自 descriptor）**
    - 0x2c format；0x30 buffer_type；0x34 layer_count；0x40 usage(64-bit)；**0x48 size（b4a8）**
    - 结果：v29 实测 ints[2]=1080, [3]=1920, [4]=1080, [5]=1920, [6]=1, [11]=0x300,
      [13]=8294400 —— 即 1080 同时是 "stride/alignedWidth"，而 1080 也是原始 width。
- `gralloc::GetBufferLayout(private_handle_t*, …)` @ **0xa5bc**：
  `0xa63c ldr w8,[x19,#0x1c]; bl GetBppForUncompressedRGB(format); umull x8,w8,w0`
  → **stride_bytes = handle[0x1c] × bpp**。所以 handle+0x1c 就是"以像素为单位的 stride"。
- mapper 扩展的 getWidth /**getWidth @0xff54：读 handle[0x1c]（对齐后的宽度）**；
  getHeight **0xfffc：读 handle[0x20]**；`getUnalignedWidth/Height` 才是 0x24/0x28。
  （u_gralloc IMapper4 不用 getWidth；它用 `get(PlaneLayouts)`，见 1.2。）

### 1.2 stride 的源头：GetAlignedWidthAndHeight → AlignUnCompressedRGB → Adreno

`libgrallocutils.so`：

- `gralloc::GetAlignedWidthAndHeight(const BufferInfo&, uint*, uint*)` @ **0x8278**
  - BufferInfo 布局（由代码推得）：`+0x0 width, +0x4 height, +0x8 format, +0xc layer_count,
    +0x10 usage(64-bit)`。
  - 0x82b4 调 `IsUBwcEnabled(format, usage)`；0x83d4 调 `IsUncompressedRGBFormat(format)`；
    对 uncompressed RGB：0x83f8 起把 (width,height,format,isUBWC, &alignedw,&alignedh)
    尾调用 `AdrenoMemInfo::AlignUnCompressedRGB` @ **0xb56c**（0x8428 `b 0xde70`）。
- `gralloc::AdrenoMemInfo::AlignUnCompressedRGB` @ **0xb56c**（源文件 gr_adreno_info.cpp）：
  ```
  b584  add w8, w1, #0x1f        ; ALIGN(width,32)
  b590  and w8, w8, #0xffffffe0
  b5b8  str w8, [x5]             ; *aligned_w = 32px-aligned width  (临时值)
  b58c  add w10, w2, #0x1f       ; ALIGN(height,32)
  b5a4  and w9, w10, #0xffffffe0
  b5c8  str w8, [x6]             ; *aligned_h = 32px-aligned height (临时值)
  ...
  b60c..b630: 准备调用参数
        w0 = w21 = 原始 width
        w1 = w23 = 原始 height
        w2 = 0 (plane_id)
        w3 = GetGpuPixelFormat(format)   ; RGBA_8888→0x1c，见 b784/b940 跳表
        w4 = 1 (num_samples)
        w5 = w20 = isUBWC (w25)
        w6 = 0 (raster_mode)
        w7 = 0x200 (padding_threshold=512)
        stack [sp]=&aligned_w, [sp+8]=&aligned_h
  b638  blr x24            ; x24 = AdrenoMemInfo+0x10
                            ; = dlsym(libadreno_utils.so,"compute_fmt_aligned_width_and_height")
  b63c  ... epilogue; 返回值不再做任何对齐
  ```
  - 构造函数 0xb3e4–0xb4ac 依次 dlsym 了
    compute_aligned_width_and_height(+0x8)、**compute_fmt_aligned_width_and_height(+0x10)**、
    compute_surface_padding(+0)、compute_compressedfmt_…(+0x18)、isUBWCSupportedByGpu(+0x20)、
    get_gpu_pixel_alignment(+0x28)、adreno_get_metadata_blob_size(+0x30)、
    adreno_init_memory_layout(+0x38)、adreno_get_aligned_gpu_buffer_size(+0x40)。
    （`libadreno_utils.so` 存在，全部 dlsym 成功 → 实际走 x24 这条路径；0xb660/0xb69c 的
    两个 fallback 不会用。）
  - 即：**b584–b590 算的 32px 预对齐刚写入 *aligned_w，就被 b638 的 Adreno 调用覆盖**；
    1080 是 8 的倍数，Adreno 返回 1080（实测 v29/v35：stride=1080）；314 同理会被
    覆盖成非 64 对齐值（其 AHB desc.stride 尚未直接量过，见 §4 验证项）。
- **mapper 的 PlaneLayouts 在另一条路径上重新计算**，不直接读 handle+0x1c：
  - `libgralloccore.so` 的 `BufferManager::GetMetadata`（0xbfcc）里内联的
    `getFormatLayout` @ **0xc79c**：
    - 0xc7d4 用 `ldur d0,[x0,#0x24]` 取 **handle 0x24/0x28 = 原始 1080×1920**；
      0xc7d8 取 format=handle[0x2c]；0xc7dc 取 usage=handle[0x40]；
      0xc7ec `sp+0x58=format`, `sp+0x5c=1`（layer_count）。
    - 0xc85c 取 w2=handle[0x1c], w3=handle[0x20] 后调 `GetRGBPlaneInfo` @ **0xc874**。
  - `gralloc::GetRGBPlaneInfo` @ **0xae1c**：
    - 0xaefc 调 `GetBufferSizeAndDimensions(info, size*, width*, height*, meta*)`
      （**用原始 width/height 重算 alignedW/alignedH/size**——所以只改 handle 字段没用）；
    - 0xaf00 `GetBppForUncompressedRGB(format)`；0xaf18 `IsUBwcEnabled(format,usage)`；
    - 线性分支（0xaf64 起）写 `PlaneLayoutInfo`：
      `+0x10=bpp, +0x14=width(=alignedW), +0x18=width×bpp, +0x1c=height, +0x20=size`。
      其中 **+0x18 就是随后 gralloc4 `PlaneLayouts.strideInBytes` 的来源**。
  - 0xc30c–0xc330 是 `PixelFormatModifier`：`GetDRMFormat(handle[0x2c], handle[0x18] flags)`
    然后 encode；`GetDRMFormat` @ **0xb000**（format=1 的跳表项 → 0xb06c，只写 fourcc，
    **不写 modifier**；RGBX_8888 等才在 b214 写 0x0500000000000001）。
  - 因此 **必须改 AlignUnCompressedRGB / GetAlignedWidthAndHeight 这条共用算法**，
    handle 的 0x1c、mapper 的 strideInBytes、size 才会一起变。

### 1.3 size 的源头（为什么还要 patch AdrenoInitMemoryLayout）

`GetBufferSizeAndDimensions`（5 参数版）@ **0x8060**：

```
808c IsYuvFormat → 是则走 plain
8098 AdrenoMemInfo::GetInstance
80a0 AdrenoSizeAPIAvaliable
80a8 tbz usage,#14 -> 80f8 (Adreno path)
80b0 tst usage, 0x80020000 -> 0 则 80f8 (Adreno path)
80b8 plain: GetAlignedWidthAndHeight(info,&w,&h); GetSize(info,w,h); *size=...
80f8 Adreno path: b GetGpuResourceSizeAndDimensions(info,size,width,height,meta)
```

- 属性如何决定是否走 Adreno size API（由 allocator-service 0x54d0–0x5538 + libgrallocutils
  `AdrenoMemInfo::AdrenoSetProperties` @0xb560 得出）：
  - `w20 = property_get_bool("vendor.gralloc.use_system_heap_for_sensors", 1)` → props bit0
  - `w21 = property_get_bool("vendor.gralloc.disable_ubwc", 0)` → props bit8（置 1 表示 disable）
  - `w22 = property_get_bool("vendor.gralloc.disable_ahardware_buffer", 0)` → props **bit16**
  - `AdrenoSetProperties`: `ubfx w8,w1,#16,#1; strb w8,[x0,#0x51]`（只消费 bit16）
  - `AdrenoSizeAPIAvaliable` @0xbbf0：`ldrb w9,[x0,#0x51]; tbz w9,#0,0xbc00`
    → [0x51]!=0 立即返回 0；否则要求 [0x30]/[0x38]/[0x40] 三个函数指针非空。
  - **默认（三个属性都不设）**：w20=1,w21=0,w22=0 ⇒ props=0x1 ⇒ [0x51]=0 ⇒ Adreno size API
    **可用** ⇒ usage=0x300 走 `GetGpuResourceSizeAndDimensions`。
    设 `vendor.gralloc.disable_ubwc false` 仍是 0，完全没变。
    （注：若有人把 `disable_ahardware_buffer` 设成 true，则 [0x51]=1，退化到 plain 路径：
      `GetSize(info, alignedW, alignedH)` 用**新** alignedW 直接算，结果同样是
      1088×1920×4=8,355,840——所以下面的 patch 覆盖两种模式。）
- `GetGpuResourceSizeAndDimensions` @ **0x8190**：
  - 0x81bc `GetAlignedWidthAndHeight(info, width*, height*)` → 得 alignedW（patch 后 1088）
  - 0x81ec `ldp w2,w3,[x22]` → **w2=info.width 原始 1080**、w3=info.height 1920；
    0x81f0 format=info.format；0x81e8 isUBWC…；0x8214 `AdrenoInitMemoryLayout(this, meta,
    w2=1080(original!), w3=1920, info.layer_count, format, 1, isUBWC, adreno_usage, 1)`
  - 0x8250 `AdrenoGetAlignedGpuBufferSize(meta)` → `*size`（1080 时实测 = 8,294,400）
  - **问题：AdrenoInitMemoryLayout 用的是 info.width=1080（不是对齐后的 1088），
    所以 size/metadata 不会跟着 alignedW 变。** 必须也 patch（§2 的 bb70/bb84）。
- `AdrenoMemInfo::AdrenoInitMemoryLayout` @ **0xbb2c**：把 (w2=width,w3=height,w4=depth,
  format,…) 转成 `adreno_init_memory_layout`（[this+0x38]）的参数，函数入口
  `bb70 mov w23,w2` 保存 width，`bb84 mov w1,w23` 是最终传给 Adreno 的 width。
- plain 路径的 `GetSize` @ 0x6f28：uncompressed RGB 分支 0x70d0–0x70ec：
  `size = alignedw * alignedh * GetBppForUncompressedRGB(format)`；0x7154 起按
  `GetDataAlignment(format,usage)`（usage=0x300 时=4096）向上取整；最后 ×info.layer_count。
  alignedW=1088 → 1088×1920×4=8,355,840（已 4096 对齐）。

### 1.4 为什么 v29 的数值对得上

v29 native_handle ints（跳过 2 个 fd 之后）：
`magic, flags, 1080, 1920, 1080, 1920, 1, 0, 1, 5, 0, 0x300, 0, 8294400`
↔ `0x14 magic, 0x18 flags, 0x1c alignedW=1080, 0x20 alignedH=1920,
   0x24 width=1080, 0x28 height=1920, 0x2c format=1(RGBA_8888), 0x30 buffer_type=0,
   0x34 layer_count=1, 0x38 …=5, 0x40 usage=0x300, 0x48 size=8294400`。完全一致。

---

## 2. 首选修复 v2：patch `libgrallocutils.so`（10 个字，全部在 .text，VA==file offset）

**从 v1 到 v2（v47 实机日志 → 高度对齐修正）**

v1（仅 5 个 width word）上线后已证实：1080×1920 → alignedW 1088 / stride 4352 B，native 导入 OK。
但 314×99（width 314→alignedW 320）仍失败：

```
MESA: invalid size (128000 vs 126976) for: target=2d, format=r8g8b8a8_unorm, 320x99x1,
      aligned_height=100, ... linear
```

原因：freedreno 的 `fdl6_layout()` 在最后一层对 height 做 `nblocksy = align(nblocksy, 4)`
（99→100、98→100；1080p 的 1920 已对齐），所以它要求的 layout size =
`pitch(320×4) × aligned_height(100) = 128000`。而 QTI 的尺寸链是
`GetGpuResourceSizeAndDimensions → AdrenoInitMemoryLayout(meta, info.width, info.height, …)`
——**传进去的是原始 height=99**（`libgralloccore.so` 0x81ec `ldp w2,w3,[x22]`，w3=info.height），
Adreno size API 给出 320×99×4=126720 → 4096 对齐 = **126976 < 128000**，差 1024B。
v1 只改 width 时，`AdrenoInitMemoryLayout` 里的 height 仍为 99；plain 路径的 `GetSize` 则用
`GetAlignedWidthAndHeight` 的 alignedH（若它当时是 100 也不会出现 126976，说明 Adreno aligner
返回的 alignedH 是 99，或 size 走的是 Adreno path）。两种情形都由 v2 覆盖。

**v2 改动（在 v1 的 5 个 width word 之上再加 5 个 height word）**

语义：把 `AlignUnCompressedRGB()` 的"预对齐 + 传给 Adreno"改成 **width→`ALIGN(w,64)`、
height→`ALIGN(h,4)`**；`AdrenoInitMemoryLayout()` 把原始 width 取整 64、原始 height 取整 4。
等价源码级：
`ALIGN(width,64)` / `ALIGN(height,4)`；`compute_fmt_aligned_width_and_height` 的 w0/w1
传 `*aligned_w` / `*aligned_h`；`adreno_init_memory_layout` 的 width/height 传
`ALIGN(width,64)` / `ALIGN(height,4)`。

| # | 文件偏移 | 原 u32 (LE bytes) | 新 u32 (LE bytes) | 语义 |
|---:|---|---|---|---|
| 1 | **0x0b584** | `0x11007c28` (`28 7c 00 11`) | `0x1100fc28` (`28 fc 00 11`) | v1 `add w8,w1,#0x1f` → `add w8,w1,#0x3f`（width 预对齐 64） |
| 2 | **0x0b58c** | `0x11007c4a` (`4a 7c 00 11`) | `0x11000c4a` (`4a 0c 00 11`) | v2 `add w10,w2,#0x1f` → `add w10,w2,#0x3`（height 预对齐 4） |
| 3 | **0x0b590** | `0x121b6908` (`08 69 1b 12`) | `0x121a6508` (`08 65 1a 12`) | v1 `and w8,w8,#0xffffffe0` → `and w8,w8,#0xffffffc0` |
| 4 | **0x0b5a4** | `0x121b6949` (`49 69 1b 12`) | `0x121e7549` (`49 75 1e 12`) | v2 `and w9,w10,#0xffffffe0` → `and w9,w10,#0xfffffffc` |
| 5 | **0x0b620** | `0x2a1503e0` (`e0 03 15 2a`) | `0xb9400260` (`60 02 40 b9`) | v1 `mov w0,w21` → `ldr w0,[x19]`（把 64px 对齐的 `*aligned_w` 传给 Adreno aligner） |
| 6 | **0x0b624** | `0x2a1703e1` (`e1 03 17 2a`) | `0xb94002c1` (`c1 02 40 b9`) | v2 `mov w1,w23` → `ldr w1,[x22]`（把 4px 对齐的 `*aligned_h` 传给 Adreno aligner） |
| 7 | **0x0bb6c** | `0x2a0303f6` (`f6 03 03 2a`) | `0x11000c76` (`76 0c 00 11`) | v2 `mov w22,w3` → `add w22,w3,#0x3`（size 路径 height 预对齐 4） |
| 8 | **0x0bb70** | `0x2a0203f7` (`f7 03 02 2a`) | `0x1100fc57` (`57 fc 00 11`) | v1 `mov w23,w2` → `add w23,w2,#0x3f`（size 路径 width 预对齐 64） |
| 9 | **0x0bb84** | `0x2a1703e1` (`e1 03 17 2a`) | `0x121a66e1` (`e1 66 1a 12`) | v1 `mov w1,w23` → `and w1,w23,#0xffffffc0` |
| 10 | **0x0bb88** | `0x2a1603e2` (`e2 03 16 2a`) | `0x121e76c2` (`c2 76 1e 12`) | v2 `mov w2,w22` → `and w2,w22,#0xfffffffc` |

（第 1/3/5/8/9 行就是 v1 原来的 5 个 width word，字节未变；新增 2/4/6/7/10 五个
height/size word。）

为什么这么改是自洽的：

- #1/#3 把 `ALIGN(width,32)` 变成 `ALIGN(width,64)`，结果存进 `*aligned_w`（b5b8）。
- #5 让 Adreno 的 `compute_fmt_aligned_width_and_height(w0=round64(w), …)` 从 64px 对齐值
  起算；它只会上取整（其线性对齐 ≤64px），对 UBWC 的更大对齐也是幂等的：
  `round_up(round_up(w,64), A) == round_up(w,A)`（A 为 64 的倍数）。
- #2/#4/#6：同理把 `*aligned_h` 预对齐从 32 改为 4（b5c8 写入），并把 `w1=*aligned_h`
  传给 Adreno aligner。它只会上取整（UBWC 的 16/32 行对齐也幂等），所以
  **GetAlignedWidthAndHeight 返回 alignedH ≥ round_up(h,4)**（99→100、98→100）。
  → handle+0x20、`GetRGBPlaneInfo` 的 scanlines(100)/size、plain 路径 GetSize 都用 100。
- #7/#10：`AdrenoInitMemoryLayout` 入口 `w22=w3+3`，传参前 `w2=w22&~3`，让
  `adreno_init_memory_layout(width=round64(w), height=round4(h), …)` 生成 metadata。
  **这是 v2 最关键的两条**（没有它，Adreno size API 仍按 h=99 算 126976）。
- #8/#9：同 v1，让 `adreno_init_memory_layout` 的 width 也取整 64（pitch 4352 / 1280）。
- 64 像素对 bpp ∈ {1,2,3,4,8} 都保证 `64×bpp` 是 64 的整数倍；
  freedreno 线性 layout 的高度对齐规则是 `align(height,4)`。
- 不引入新指令/新段/不改变跳转：只在原指令位置替换 10 个 word。
  都落在 `.text`（VA 0x6000..0xdc28），文件偏移==VA（PT_LOAD p2 off=va=0x6000）。

### 2.1 关键数值对照（v2）

| 场景 | v1（只有 width） | v2（width+height，预期） |
|---|---|---|
| 1080×1920 RGBA_8888 | alignedW 1088 / alignedH 1920 / stride 4352 / size 8,355,840（**实机 OK**） | 不变（1920 已 4 对齐） |
| 314×99 RGBA_8888 | alignedW 320 / alignedH 99（Adreno 结果）/ BO 126976 → freedreno 要 128000 **FAIL** | alignedW **320** / alignedH **100** / stride 1280 / raw size **128000** → 4K 对齐 BO **131072** ≥128000 |
| 313/315/320×99、320×98 | 同 v1，alignedW 320、BO 126976 或 320×98=125440→126976 **FAIL** | alignedW 320 / alignedH 100 / BO 131072 **PASS** |
| 512×99 | alignedW 512 / BO 204800 / freedreno 需 512×4×100=204800（恰好相等，实机已 PASS） | 不变：alignedH 100，size 204800 |
| 128×99、100×99(→128) | alignedW 128 / BO 53248 / freedreno 需 51200（实机已 PASS） | 不变：alignedH 100，size 53248 |
| width 1024 / 1280 / 512 / 1088 | 已是 64 的倍数（width 不变） | 不变 |
| width 720（4bpp） | v1 已改 768，stride 3072 | 不变 |
| RGBA_FP16 (bpp=8) | width 64px 对齐，字节 stride 为 64×8=512 的倍数 | 同上，另 height 4 对齐 |

> v2 后 320×100 的 raw size 是 128000（正好是 freedreno 期望值）；按 QTI size API 的
> 4096 对齐（v47 的 126976=ALIGN(126720,4096) 已证明）预计 BO 为 131072；**BO ≥ expected
> 即可**（320×100 高 100 的现有 buffer 的 BO 就是这么大的并且实机通过）。若实测 size API
> 返回正好 128000 也满足。
>
> 若 v2 后仍有个别尺寸失败，请把该尺寸的 `desc.stride`、native_handle ints[3](0x20 alignedH)、
> ints[13](0x48 size) 以及 freedreno `aligned_height` 发我；但现在 314×99/98 数学上已闭合。

### 2.2 已生成文件（`D:\ebba-kernel\work\ahb\allocator\`）

- `patch_grallocutils.py`：v2 脚本（10 个 word），读
  `D:\ebba-kernel\work\gfx\libs\libgrallocutils.so`（只读），校验原文件大小/sha256 后写
  `libgrallocutils.align64.so`；`--verify FILE` 复验。
- `libgrallocutils.align64.so`：**v2**，68160 字节，sha256
  **`ca8707026a107b7d663020efacd89566a1620b84adc5678c2faa2bd5feba3564`**
  （v1 的旧 hash `2c6b9bd6…37efd0` 已作废，请重新拷贝/挂载并重启进程）。
- `patch-verify.txt`：v2 校验输出（10 个 word 原/新值、只有 29 个字节变化、ELF 结构不变）。
- 辅助文件：`extract_debugdata.py`、`dis_*.txt`、`findsection.py`、`pltscan.py`、
  `strings.py`、`new_insns.s/.o`。

校验断言（已实际跑过）：① `len==68160`；② ELF header 关键字段不变；③ 全部 program header
原样；④ 全部 section header 原样；⑤ 全文件逐字节 diff 只有上述 10 个 word 内的 29 个字节
（其余字节含原/新相同字节不动）→ 这正是 10 条指令替换。

### 2.3 建议的主代理操作（不要在本静态任务里执行；供 helper 集成）

```sh
# 1) 推到设备（假定 helper 已有 adb / 或走 busybox）
adb push libgrallocutils.align64.so /data/local/tmp/libgrallocutils.align64.so
adb shell sha256sum /data/local/tmp/libgrallocutils.align64.so
#    应等于 ca8707026a107b7d663020efacd89566a1620b84adc5678c2faa2bd5feba3564
#    并确认原 /vendor/lib64/libgrallocutils.so 的 sha256 == 99861adc...（否则 offsets 不适用）

# 2) bind-mount 覆盖原路径（与 composer pad1088 同一套路；重启后要重新挂，或放 early-boot 脚本）
adb shell su -c 'mount --bind /data/local/tmp/libgrallocutils.align64.so /vendor/lib64/libgrallocutils.so'

# 3) 重启所有已映射旧 libgrallocutils.so 的进程 / 整个 framework：
#    - vendor.qti.hardware.display.allocator-service
#    - 4.0 mapper 服务（rc/进程名未在材料中，见 §5）
#    - surfaceflinger（system_server 里的 SF 也会走 mapper 服务；最稳是 stop/start framework 或重启并 early mount）
#    例：setprop ctl.restart vendor.qti.hardware.display.allocator
#        setprop ctl.restart surfaceflinger
#    再确认 getprop init.svc.* 跑起。
```

验证（设备上）：
1. `grep libgrallocutils /proc/<allocator 或 mapper pid>/maps` 或读回 sha 确认 overlay 生效；
2. 用已有 `ahbsweep` 再跑 `1080x1920 usage=0x300 RGBA_8888`：
   `AHardwareBuffer_Desc.stride` 应为 **1088**；若探针打印 native_handle ints：
   `[2]=0x1c=1088`、`[4]=0x24=1080`（逻辑宽不变）、`[11]=0x40=0x300`、
   `[13]=0x48=8,355,840`（十进制）。
   **v2 新增检查**：再跑 314×99（和 320×98）→ `desc.stride` 应为 **320**；
   native_handle ints `[3]=0x20=100`（alignedH）、`[4]=0x24=314`、`[5]=0x28=99`、
   `[13]=0x48=131072`（=ALIGN(320×100×4,4096)；若 size API 返回 128000 也 ≥ freedreno 需求）。
   512×99 应仍为 alignedH 100、size 204800。
3. 再走 `eglCreateImageKHR(EGL_NATIVE_BUFFER_ANDROID)` / native import 与 SF；预期
   `GaneshBackendTexture` 不再 fatal。若 SF 仍失败，先按 §4 打印 `[314,99]` 的
   desc/plane 数据确认是同一个问题而不是第二个原因。
4. 额外 sanity：`1024/1280/512` 应与以前一致 success（说明未破坏其它 buffer）。

回滚：重启（不挂 bind）即可；原件未改。

---

## 3. UBWC 评估（为什么 `disable_ubwc=false` 没用，AHB usage 能做什么）

### 3.1 `IsUBwcEnabled(int format, uint64_t usage)` @ libgrallocutils 0x75cc（反汇编精确逻辑）

```
75cc  cmp w0,#0x124 ; ... ==0x7fa30c06 / 0x7fa30c09 → return 1   // 显式 UBWC 格式
7600-ish  mov x8,#0x1000; movk x8,#0x1000,lsl16; movk x8,#0x2,lsl48
          tst x1,x8                     // mask = 0x0002_0000_1000_1000
7608      b.eq 0x76b0 → return 0        // 三个 bit 都没有 → linear
760c..7668 格式白名单（0x1c 等枚举，RGBA_8888=1 在白名单里）
766c      stp ...; tst x1,#0x300        // GPU_SAMPLED_IMAGE|GPU_FRAMEBUFFER?
767c      b.eq 0x76bc
7684..    IsUBWCSupportedByGPU(format)  // 内部再查 [this+0x50] disable 标志
769c      tst x20,#0xff
76a0      b.ne 0x76c4 → return 0        // 任何 CPU_READ/WRITE bit → UBWC 禁用
76a4      tbz w0,#0,0x76c4
76a8      return 1
76bc      tst x20,#0xff; b.eq 76a8      // 无 GPU 位时：只要没有 CPU bit 也返回 1（不查 GPU 支持）
```

也就是三项硬条件：
1. usage 必须命中 **bit12 | bit28 | bit49**（来自 mask 0x0002_0000_1000_1000）；
   - bit12 = **0x0000_1000** = `BufferUsage::COMPOSER_CLIENT_TARGET`（AOSP
     hardware/interfaces 的 BufferUsage.aidl；NDK AHardwareBuffer 头没有直接给，但值就是 1<<12）
   - bit28 = **0x1000_0000** = `AHARDWAREBUFFER_USAGE_VENDOR_0`，即
     **`GRALLOC_USAGE_PRIVATE_ALLOC_UBWC`**（不是 0x2000000；0x2000000=bit25=GPU_CUBE_MAP）
   - bit49 = **0x0002_0000_0000_0000** = `AHARDWAREBUFFER_USAGE_VENDOR_5`，对应
     `GRALLOC_USAGE_PRIVATE_ALLOC_UBWC_PI`
   （与 LineageOS 开源版 `gr_utils.cpp::IsUBwcEnabled` 的三个条件完全同构：
    `GRALLOC_USAGE_PRIVATE_ALLOC_UBWC || GRALLOC_USAGE_PRIVATE_ALLOC_UBWC_PI ||
     BufferUsage::COMPOSER_CLIENT_TARGET`。）
2. 格式在 `IsUBwcSupported` 白名单：BGR_565、**RGBA_8888**、RGBX_8888、RGBA_1010102、
   RGBX_1010102、NV12 等。
3. `usage & 0xff == 0`（不能有 CPU_READ_MASK/CPU_WRITE_MASK 任一 bit；0x300 满足），
   若 usage 有 GPU bit(0x300)，还要 `IsUBWCSupportedByGPU(format)==true`（即
   `[this+0x50]==0`、libadreno_utils 的 `isUBWCSupportedByGpu` 返回真）。

**`vendor.gralloc.disable_ubwc` 的含义**：`AdrenoMemInfo` 构造时直接 property_get
（0xb4d0–0xb528），只有值为 `"1"` 或 `"true"` 才把 `[this+0x50]` 置 1；
`IsUBWCSupportedByGPU` 开头 `ldrb w8,[x0,#0x50]; tbnz → return false`。
allocator-service 的 GrallocProperties bit8 也来自它（disable==true 才置位），但
`AdrenoSetProperties` 只消费 bit16，bit8 在此路径无用。
所以 **`disable_ubwc=false`/属性为空只是"没有禁止"**，默认就允许；它不会强制
选择 UBWC。要选择 UBWC 必须满足 §3.1 的 usage 门槛。设置 `disable_ubwc=true` 反而
只会关掉 UBWC，且 stride 仍是 1080，不是修复。

**AHB usage 映射**：AHB 的 64-bit usage 一路原样传到 `BufferDescriptor`/`BufferInfo`
（实测 handle[0x40]=0x300）。所以 AHB 调用者可以自己带 vendor bits：
- `usage = 0x10000300`（加 VENDOR_0 / ALLOC_UBWC）或
  `usage = 0x0002_0000_0000_0300`（加 VENDOR_5 / UBWC_PI）或 `0x1300`（加 bit12）；
  必须保持低 8 位 CPU 位为 0（不要加 0x33/0x303 等，否则 `usage&0xff!=0` 直接拒绝）。
- 之前 v41 试的 0xB00=COMPOSER_OVERLAY(bit11)+0x300、0xB33、0x333、GPU_DATA_BUFFER(bit24)、
  GPU_CUBE_MAP(bit25) **都没有 bit12/28/49**；带 CPU bits 的还会被 CPU 门挡掉，
  GPU_CUBE_MAP 被 IsGPUFlagSupported 判不支持，所以那些结果不能说明 UBWC 不可用。
- 可做一次**零 patch**的小实验：ahbsweep 里用 `usage=0x10000300`（或 0x1300 /
  0x20000000300）看 desc.stride 是否变 1088+ 及 native/DMA_BUF 导入是否成功。
  但要清醒：见下条，RGBA_8888 的 modifier 元数据并不支持。
- **重要不一致**：`GetDRMFormat` @0xb000 对 format=1 (RGBA_8888)：跳表→0xb06c 设
  fourcc=`0x34324241`("AB24") 然后 b2b4 store，**没有**检查 flags bit27
  (`PRIV_FLAGS_UBWC_ALIGNED`) 写 modifier 的代码；只有其它一些格式（例如 RGBX_8888
  的 b120 路径）在 `tbnz w1,#0x1b → b214` 时写 `0x0500_0000_0000_0001`
  (DRM_FORMAT_MOD_QCOM_COMPRESSED)。而 `BufferManager::GetMetadata` 的
  `PixelFormatModifier` 分支 0xc30c 是 `sp+0x30=0` 后调 `GetDRMFormat`，所以
  RGBA_8888 即便真分到 UBWC，Mesa 收到的 modifier 仍是 0(linear) → 与真实压缩布局矛盾，
  UBWC 路线对 RGBA_8888 不是"打开就完事"。
- 因而：**不要首选 UBWC**。若以后要试，需要同时给 GetDRMFormat 的 RGBA_8888 分支补上
  compressed modifier，并验证 freedreno 是否接受 QCOM UBWC，工作量/风险都比 §2 大。
- 作为参考，若只是想在**实验**里强行跳过 usage 门槛：`IsUBwcEnabled` 0x7608
  `b.eq 0x76b0` 原 word `0x54000540` → NOP `0xd503201f`（仅 1 word）可让所有通过格式
  白名单且 CPU 位为 0 的 usage（含 0x300）走 UBWC 分支。**不作为推荐 patch**：上文
  modifier 不一致 + 所有 RGBA 图层都会变 UBWC 的不可控影响，先别用。本次未生成该脚本。

---

## 4. 方案排序（exact offset/bytes 汇总）

| 优先级 | 方案 | 需要改动 | 备注 |
|---:|---|---|---|
| **1** | **libgrallocutils align64 v2（10 words：width 5 + height/size 5）+ bind-mount** | **width（v1）**：`0x0b584 11007c28→1100fc28`；`0x0b590 121b6908→121a6508`；`0x0b620 2a1503e0→b9400260`；`0x0bb70 2a0203f7→1100fc57`；`0x0bb84 2a1703e1→121a66e1`　**height/size（v2 新增）**：`0x0b58c 11007c4a→11000c4a`；`0x0b5a4 121b6949→121e7549`；`0x0b624 2a1703e1→b94002c1`；`0x0bb6c 2a0303f6→11000c76`；`0x0bb88 2a1603e2→121e76c2` | v2 已生成并校验（sha256 `ca870702…feba3564`）。v1 已实机解 1080；v2 修复 314×99/320×98 的 freedreno aligned_height=100 尺寸差（126976→≥128000） |
| 2 | AHB usage 快速试验（可选，诊断 UBWC 是否支持） | usage 加 `0x10000000` / `0x2000000000000` / `0x1000`（保 CPU 位=0）；例 0x10000300 | 不改文件即可验证；但 RGBA_8888 modifier 不写 compressed，成功了也会颜色/布局错；仅作为 UBWC 能力探测 |
| 3 | 强行 UBWC（不推荐） | `IsUBwcEnabled` 0x7608 word `54000540`→`d503201f`，再加 GetDRMFormat RGBA 修正（需另设计 code） | 风险大，不建议在第一轮用 |
| — | 属性 | 无任何 stride/align 属性；`vendor.gralloc.disable_ubwc=false` 是 no-op | 已排除 |

其它已排除项：`u_gralloc IMapper4`（实测 1088 的 AHB 从 mapper 拿到的 metadata 能导入）、
内核 PRIME、QTI ION、AdrenoMemInfo 的 dlsym —— 用户 v32–v37 已实锤，本分析一致。

**尚需主代理在设备上核实/补拉的**：

- 无需任何新 vendor 文件即可应用 §2 patch（`libgrallocutils.so` 原件已有）。
- 为了确定要重启哪些进程/工具方便，建议补拉（可选）：
  - `/vendor/bin/hw/` 里名字含 mapper 的服务二进制及 `/vendor/etc/init/` 对应 `.rc`
    （材料里只有 allocator-service.rc 和 composer-service.rc；没有看到 mapper 的 rc/进程名。
    可先 `ls /vendor/bin/hw | grep -i mapper`、`ps -A | grep -i mapper`）；
  - `/vendor/lib64/libgralloctypes.so`、`/vendor/lib64/libion.so`（libgralloccore 的 NEEDED，
    仅静态复核完整依赖链时有用，本 patch 不需要）；
  - 若设备上的 `/vendor/lib64/libgrallocutils.so` sha256 不是
    `99861adc…d7d9c`，请拉回实际文件，按新文件重新定位（本脚本会拒绝不匹配原件）。
- 设备端验证数据建议回传：1080×1920 usage=0x300 的 AHB desc.stride、native_handle ints
  （尤其 0x1c/0x20/0x24/0x48），以及 314×99 同样两项；这样可确认 stride 与 size 同时变化。

### 若 §2 后仍有问题的检查顺序

1. 确认 overlay 生效（sha256）且所有相关进程重建（老的 allocator-service/mapper 进程
   还映射旧 inode 时，只有新进程会用新库）。
2. 若 1080 → desc.stride 已是 1088 但仍导入失败：打印 mapper `PlaneLayouts`（strideInBytes
   应为 4352、size 8,355,840）和 `AllocationSize`；确认 `libgrallocutils` 是同一份被 mapper
   进程加载（mapper 有自己进程，需重启）。
3. 若 314×99 仍失败：取它的 AHB desc（width=314,height=99,stride=?）与 usage，以及
   native_handle ints 的 [3]/[13]（v2 后应为 alignedH 100、size 131072）：
   确认 overlay 是新 v2（sha256 ca870702…）且进程已重启。它若是 **per-layer** 通过不同
   进程/不同 allocator 实例分配也应命中相同 patch。同时确认错误信息是否还是
   GaneshBackendTexture 同一个（而非别的尺寸格式问题）。
4. 若某类 buffer 是 YUV（NV12 等）而不是 RGB：本 patch 只动 `AlignUnCompressedRGB`
   路径（uncompressed RGB），YUV 线性 stride 需另改 `GetYuvSPPlaneInfo`/`GetRawPlaneInfo`
   的 stride 计算（本次未改，报告中注明）。

---

## 5. 关键证据汇总表

| 事实 | 地址 | 依据 |
|---|---|---|
| BufferManager::AllocateBuffer 建 handle、填 0x1c alignedW / 0x20 alignedH / 0x24 原宽 / 0x48 size | libgralloccore 0xb1c0, b468..b4a8 | 反汇编 |
| stride_bytes = handle[0x1c] × bpp | libgrallocutils 0xa63c (`GetBufferLayout`) | 反汇编 |
| getWidth 扩展读 handle[0x1c]、getHeight 读 0x20 | mapper@4.0 0xff54, 0xfffc | 反汇编 |
| uncompressed RGB → AlignUnCompressedRGB（尾调用） | libgrallocutils 0x83d4–0x8428 | 反汇编 |
| 预对齐 ALIGN(w,32)/ALIGN(h,32) 写到 *aligned_w/*aligned_h，随后被 b638 Adreno 调用覆盖 | 0xb584/b58c/b590/b5a4/b5b8, 0xb638 | 反汇编 |
| Adreno call 参数：w0=w21(原宽)、w1=w23(原高)、w3=gpuFmt、w5=isUBWC、w7=0x200、栈=&w/&h | 0xb60c–0xb638 | 反汇编 |
| RGBA_8888 的 GPU 像素格式=0x1c | GetGpuPixelFormat 0xb784→0xb940 | 反汇编/跳表 |
| GetRGBPlaneInfo 重新调 GetBufferSizeAndDimensions，再写 stride=width×bpp 到 PlaneLayoutInfo+0x18 | 0xae1c, 0xaefc, 0xaf64 | 反汇编 |
| getFormatLayout 用 handle[0x24]/[0x28] 原尺寸构造 BufferInfo | libgralloccore 0xc7d4, 0xc7ec | 反汇编 |
| AdrenoInitMemoryLayout 收的是 info.width/info.height（原始未对齐值，如 320×99） | libgralloccore 0x81ec→0x8214 | 反汇编 |
| freedreno 线性 layout 最后一层 height=`align(height,4)`（99→100，320×99 需 pitch×100=128000） | Mesa `src/freedreno/fdl/fd6_layout.c` fdl6_layout_image()（`nblocksy = align(nblocksy, 4)`） | v47 实机日志 + Mesa 源码 |
| Adreno size API 默认可用（properties bit16 未被置位） | allocator-service 0x54d0–0x5538; libgrallocutils 0xbbf0 | 反汇编 |
| IsUBwcEnabled 需要 usage bits {12,28,49} 且无 CPU bits | 0x75f8–0x76d4 | 反汇编 |
| GetDRMFormat 对 RGBA_8888 不写 QCOM_COMPRESSED modifier | 0xb06c→0xb2b4；对比 0xb120→0xb214 | 反汇编 |
| 开源同构源码（供对照） | LineageOS sm8150 gr_utils.cpp / gr_adreno_info.cpp / BufferUsage.aidl | 见下 |

开源对照（外部资料，供理解；实际 offset/行为一律以本机 libgrallocutils.so 反汇编为准）：

- <https://raw.githubusercontent.com/LineageOS/android_hardware_qcom_sm8150_display/lineage-23.2/gralloc/gr_utils.cpp>
  （GetAlignedWidthAndHeight / IsUBwcEnabled / GetGpuResourceSizeAndDimensions）
- <https://raw.githubusercontent.com/LineageOS/android_hardware_qcom_sm8150_display/lineage-23.2/gralloc/gr_adreno_info.cpp>
  （AlignUnCompressedRGB 先写 ALIGN(w,32)，再用 Adreno 返回值覆盖）
- <https://raw.githubusercontent.com/LineageOS/android_hardware_qcom_sm8150_display/lineage-23.2/gralloc/gr_allocator.cpp>
- <https://raw.githubusercontent.com/LineageOS/android_hardware_interfaces/lineage-23.0/graphics/common/aidl/android/hardware/graphics/common/BufferUsage.aidl>
  （COMPOSER_CLIENT_TARGET = 1<<12）

（本机二进制与 sm8150 源码版本略有差异：例如 binary 的 GetRGBPlaneInfo 内部会重新调用
GetBufferSizeAndDimensions，而该源码版本直接用传入 width/height；所以不要把源码的行号当
本机地址。）
