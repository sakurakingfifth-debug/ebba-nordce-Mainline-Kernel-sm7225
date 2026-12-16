# QTI composer-service null-display 1080→1088 分析（Round 62 follow-up）

分析日期：2026-12-16。只做本机二进制静态分析；没有操作手机，没有运行 adb/fastboot；没有修改
`D:\ebba-kernel\work\gfx\libs` 下任何原件。所有输出在新目录 `D:\ebba-kernel\work\ahb\composer\`。

## TL;DR

1. **null display 的 active config 是 composer-service 自己内嵌的 `sdm::DisplayNull` 默认
   `DisplayConfigVariableInfo`，不是 libsdmcore/libsdedrm**：x_res=1080、y_res=1920 在 `.rodata`
   文件偏移 **0x27288 / 0x2728c**，fps=60、vsync_period=16600000 ns 在 **0x27280 / 0x27284**，
   dpi 是代码里的 300.0f×2。`0x27288` 是全文件唯一一个 u32==1080（也只有这一个 1920 和
   16600000），并且只被两处 `LDRD` 从同一块 rodata 读取（都在 null-display 的初始化里）。
2. **`vendor.display.fb_width` / `fb_height` 不可能改 activeMode**：这两个字符串在
   composer-service 里各只有 1 个 xref，都在 `HWCDisplayBuiltIn::Create` 中，读出来后只调用
   `HWCDisplay::SetFrameBufferResolution(w,h)`（vtable +0x70，0x72890）。该函数只改 HWCDisplay
   内部 / HWCLayer 的 frame-buffer 几何（并做一次 `gralloc::GetAlignedWidthAndHeight`），
   **不写** `HWCDisplay` 的 config map（this+0x1b0 / count +0x198），也不写 `DisplayNull` 的
   varinfo。`GetDisplayConfigs/GetDisplayAttribute` 只从那张 config map 读。→ 与 Round 62 的
   “设了属性但 dumpsys 仍 1080x1920”完全吻合。
3. 没找到现成的 property / config 文件 / HWC 接口能在**不 patch** 的情况下把 null display 的
   config 报成 1088x1920：null display 只有 1 个 config（`DisplayNull::GetNumVariableInfoConfigs`
   固定写 1），`SetActiveConfig` 无法换一个不存在的 config；composer-service 内没有
   `/vendor/etc/**`、`.xml`、`.conf` 之类的配置路径（只有 `libsdmcore` 有
   `/data/vendor/display/hw_recovery/`）。所有相关 property 见 §2.4。
4. **可行 patch（1 个字节）**：文件偏移/VA **0x27288**（`.rodata`，VA==file offset）：
   `38 04 00 00` (1080) → `40 04 00 00` (1088)。只需这一处；两个初始化点都从这块 rodata 读。
   输出 `composer-service.pad1088`，size 763920 不变，sha256
   `4d18c5e6e167f5921c833a8bdf67a77bb74e856777381d36cfd4b8dbd7803dae`。
   `llvm-readelf -h/-l/-S/-d/-r` 与 `llvm-objdump -d` 前后完全一致，仅 0x27288 一个字节不同。

---

## 1. 对象与工具

- 目标：`D:\ebba-kernel\work\gfx\libs\vendor.qti.hardware.display.composer-service`
  - 763,920 B，ELF64 LE AArch64 PIE（`e_type=DYN`，entry 0x33000），
    sha256 `d9ee8bb40f1345604d33402870764dbd6c75b9525531e31baca77b157e21262c`。
  - section 布局：.rodata @0x1c7a0 (0xb2fe, flags A/MS)，.text @0x33000 (0x79514)；
    LOAD#0 `off 0 vaddr 0` R，所以 .rodata 的 VA == file offset（已核对）。
  - 常规 `.symtab` 被 strip；但 `.gnu_debugdata`（22,308 B xz，解压 165,432 B）带 1,151 个
    局部函数符号（含 `sdm::HWCDisplay::Init`、`sdm::DisplayNull::*` 等）。解压后得到
    `composer\debugdata.elf` 和 `debugdata.syms.txt`，本报告的符号名全部来自它（地址为原
    ELF 的 VA，加载基址为 0）。
  - `llvm-nm` 给未 strip 前的 `.dynsym` 只有 610 条动态符号（大多是 HIDL stub），
    所以必须靠 `.gnu_debugdata` + 自己的 ADRP/LDRD 引用扫描（`findrefs.py`）来定位。
  - vtable 在 `.data.rel.ro` 中文件里是 0，槽值在 `.rela.dyn` 的 `R_AARCH64_RELATIVE`
    (type 1027) 里（`r_offset`→`r_addend`），脚本 `dumpvt*.py` 解析它来确认 vtable 身份。
- 依赖库里同样扫过：`libsdmcore.so`、`libsdedrm.so`、`libdrm.so`、`libqdutils.so`、
  `libqservice.so`、`libgrallocutils.so` 均**不含** u32 1080+1920 的相邻常量、不含
  16600000、没有 `DisplayNull` 字符串；`libsdmcore` 只有 `DisplayBase/DisplayBuiltIn/
  DisplayVirtual`，没有 DisplayNull 实现。**null display 类与常量全部在 composer-service 内**
  （`sdm::DisplayNull` 是 composer-service 自己的局部函数集合 0x978c4..0x97c70）。

## 2. 代码路径：null display 的 config 从哪里来

### 2.1 `vendor.display.enable_null_display=1` → `sdm::DisplayNull`（composer-service 内）

`HWCDisplay::Init` @ **0x711b4**。开头读取 `vendor.display.enable_null_display`（字符串
@0x25f0c）：

```
71210: adrp x1, 0x25000 ; add x1,#0xf0c  ; <- "vendor.display.enable_null_display"
71218: mov x0, x21                          ; &Debug obj
7121c: mov x2, x20                          ; x20 = this + 0x334 (HWCSession 的返回值?)
71220: blr x8                               ; GetProperty(...) -> [this+0x334]
71258: ldr w8, [x20]
71260: cbz w8, 0x714b0                      ; 0 = 正常(真屏)路径
```

非零时（0x71264–0x71354）在 `HWCDisplay::Init` 中**内联构造**了一个 0x60 字节的
`sdm::DisplayNull` 对象（vtable @0xaef90，该 vtable 的槽后面列出），关键指令：

```
71264: mov w0,#0x60 ; bl operator new
7126c..712a8: 清零 + vptr = 0xaef90 (= 0xae000+0xf80+0x10)        ; sdm::DisplayNull
712b0: mov w0,#0x80 ; bl operator new
712c0: add x9,#0x6d8 (page 0x27000) -> 0x276d8                    ; 128-byte EDID "Null Display"
712c8..712f4: 把 0x276d8 的 128 字节拷到新 0x80 buffer
712d0: stur d0,[x20,#0x14]       ; d0 = dup(0x43960000) = 300.0f,300.0f -> dpi x/y
712e8: ldr d3,[x9,#0x288]        ; <- 0x27288: (x_res=1080, y_res=1920)
712f0: ldr d2,[x8,#0x280]        ; <- 0x27280: (fps=60, vsync=16600000)
71304: str x0,[x20,#0x48]        ; +0x48..+0x58: EDID buffer (vector begin/end/cap)
71308: strb wzr,[x20,#0x1c]      ; is_smart_panel = false
7130c: stur d3,[x20,#0xc]        ; x_res @+0xc, y_res @+0x10   <-- 1080x1920 存进对象
71310: str d2,[x20,#0x20]        ; fps @+0x20, vsync_period @+0x24
71318: str x20,[x19,#0x48]       ; this->m_pDisplayIntf = DisplayNull
```

`sdm::DisplayNull::Init` @ **0x978c4** 是同一套默认值的另一份（可能被 vtable/别处调用）：

```
978c4: ldr d0,[x8,#0x288]   ; (1080,1920)
978c8: ldr d1,[x10,#0x280]  ; (60,16600000)
978d4: mov w9,#0x43960000; 978d8: dup v2.2s,w9   ; 300.0f x2
978dc: stur d2,[x0,#0x14]   ; dpi
978e0: stur d0,[x0,#0xc]    ; x_res,y_res
978e4: str  d1,[x0,#0x20]   ; fps,vsync
978e8: strb wzr,[x0,#0x1c]  ; smart_panel=false
```

也就是说 **两个初始化点读取的是同一块 rodata：0x27280 和 0x27288**。只要改 0x27288，
两边都会得到 1088。代码里没有 1080 的立即数参与这条 null-display config 路径。

`DisplayNull` 的方法（都在 composer-service 的 .text，来自 `.gnu_debugdata` 符号）：

| 地址 | 函数 | 行为（摘录） |
|---|---|---|
| 0x979cc | `DisplayNull::GetNumVariableInfoConfigs(uint*)` | *out = **1** |
| 0x97944 | `DisplayNull::GetConfig(uint idx, DisplayConfigVariableInfo*)` | 从 DisplayNull+0xc 拷贝 0x20 字节 varinfo（`ldur q0,[x8,#0x18]; ldur q1,[x8,#0xc]; stor...`） |
| 0x9796c | `DisplayNull::GetConfig(DisplayConfigFixedInfo*)` | 从 +0x28 拷贝 32 B（固定属性） |
| 0x979b4 | `DisplayNull::GetActiveConfig(uint*)` | *out = **0** |
| 0x978f4 | `DisplayNull::GetMixerResolution(uint*,uint*)` | 读 +0xc/+0x10（即 x_res,y_res） |
| 0x9791c | `DisplayNull::GetFrameBufferConfig(DisplayConfigVariableInfo*)` | 拷贝 +0xc 起 0x1c B（同一 varinfo） |
| 0x97994 | `DisplayNull::GetRefreshRateRange(uint*,uint*)` | 写 60, 60（`mov w8,#0x3c`；这是刷新率范围，不是宽度） |
| 0x97b28/0x97b48 | `DisplayNullExternal::Get/SetDisplayState` | 状态 |
| 0x97b54/0x97b6c | `DisplayNullExternal::Set/GetFrameBufferConfig` | 拷贝 +0x64 起另一份 varinfo（外部接口用） |
| 0x97a80 | `DisplayNullExternal::Commit` | 清 layer 状态 |

vtable @0xaef90（由 `.rela.dyn` 的 RELATIVE 重定位还原）关键槽：

```
+0x00 Prepare              +0x20 GetNumVariableInfoConfigs   +0x28 GetConfig(fixed)
+0x30 GetConfig(var)       +0x38 GetActiveConfig             +0x90 GetRefreshRateRange
+0x130 GetMixerResolution  +0x140 GetFrameBufferConfig
```

（其余槽是折叠到同一 0x39058 桩的纯虚函数/未实现。）

### 2.2 config map → HWC → SurfaceFlinger

`HWCDisplay::Init` 在 null 分支之后建立 `HWCDisplay` 的 config map（`this+0x1b0` 的
`std::map<uint32, HWDisplayInfo>`，count 在 `this+0x198`）：

- 0x71690：`ldr x8,[x23,#0x140]`，其中 `x23=[this]`（HWCDisplayBuiltIn vtable @0xafcf8 的
  +0x140 槽）= `HWCDisplay::GetDisplayAttributesForConfig(int, DisplayConfigVariableInfo*)`
  @0x74880。后者 tail-call `m_pDisplayIntf->vtable[0x30]` = `DisplayNull::GetConfig(var)`。
  取回的 varinfo（x_res@0, y_res@4, x_dpi@8, y_dpi@0xc, is_smart_panel@0x10, fps@0x14,
  vsync_period@0x18）在 0x716c4–0x71864 里被比较/去重，写入 map 节点（节点 +0x20 起）。
- 0x71990：`str w20,[x19,#0x198]`（config count）；0x719a8 打日志
  `HWCDisplay::%s: num_configs = %d smart_panel_config_ = %d`。
- `HWCSession::GetDisplayConfigs` @**0x64f64** → display 对象虚调用 → `HWCDisplay::GetDisplayConfigs`
  @**0x7680c**：读 `[this+0x198]`（count）、`[this+0x1b0]`（map 根），遍历树，把每个节点的
  key（节点 +0x1c）写到 out configs。**不读 frame-buffer 分辨率**。
- `HWCSession::GetDisplayAttribute` @**0x64dfc** → `HWCDisplay::GetDisplayAttribute` @**0x768fc**：
  在同一个 map 里按 key 找节点，节点 +0x20 (=varinfo.x_res) → WIDTH、+0x24 → HEIGHT、
  +0x28/+0x2c (float) → DPI_X/DPI_Y、+0x34 → FPS、+0x38 → VSYNC_PERIOD（0x76ae8:
  `ldr w8,[x8,#0x38]`）。**同样不读 frame-buffer 分辨率**。
- SF 的 `activeMode={id=0, hwcId=0, resolution=1080x1920, vsyncRate=60.24 Hz,
  dpi=300.00x300.00}` 正好是 DisplayNull varinfo 的
  x_res/y_res=1080/1920、x_dpi/y_dpi=300/300、fps=60、vsync=16600000 ns
  （1e9/16600000 = 60.24096 Hz），互相吻合。
- `HWCDisplay::GetActiveConfig` @0x75ac8（vtable +0x180）/ `DisplayNull::GetActiveConfig`
  返回 0，所以 only config id=0。

### 2.3 为什么 `vendor.display.fb_width`/`fb_height` 无效（Round 62 的谜底）

全文件字符串 xref：

- `vendor.display.fb_width` @0x241e2 → 只有 0x815e0（`HWCDisplayBuiltIn::Create` @0x81190 +0x450）
- `vendor.display.fb_height` @0x1f933 → 只有 0x81608（同函数 +0x478）

`HWCDisplayBuiltIn::Create` 里相关代码（`w21`=width, `w2`=height）：

```
8159c: vtable+0xb0 调用 GetMixerResolution(&w,&h)   ; HWCDisplayBuiltIn::GetMixerResolution @0x731a8
                                                     ;   tail-call m_pDisplayIntf vtable+0x130
                                                     ;   = DisplayNull::GetMixerResolution (读 +0xc/+0x10)
815b0..815d0: 取全局 Debug 对象
815d4..815f0: GetProperty("vendor.display.fb_width",  &local_w)
81600..81618: GetProperty("vendor.display.fb_height", &local_h)
8161c..81630: if (local_w >= 1 && local_h > 0) use them else use mixer defaults
81648..8167c: 调 vtable+0x70 = HWCDisplay::SetFrameBufferResolution(w,h)  @0x72890
   (返回值非 0 则失败退出；成功就返回)
```

`HWCDisplay::SetFrameBufferResolution` @**0x72890**：读 `vendor.gralloc.disable_ubwc` (@0x1e58a)、
构造 `gralloc::BufferInfo`、调 `gralloc::GetAlignedWidthAndHeight` @0x729d8，然后写到
`x24 = *([this+0x98])` 的一个对象（this+0x98 是 Init 0x71404/0x71420 用 `HWCLayer` 构造
0x93ce4 创建的一个 HWCLayer）：`[x24+8]=w, [x24+0xc]=h, [x24+0]=alignedW, [x24+4]=alignedH,
[x24+0x14]=..., [x24+0xba8]=5, [x24+0xc2c]=255`。
它**没有**写 `[this+0x1b0]` 的 map、`[this+0x198]` 的 count，也没有写 `DisplayNull+0xc`
的 varinfo（`this+0x48` 指向的对象）。而 `GetDisplayConfigs`/`GetDisplayAttribute` 只读 map。
→ 所以设 `fb_width=1088, fb_height=1920` 最多改变内部 frame-buffer 几何，**activeMode 仍是
1080x1920**，与 Round 62 实测一致。

### 2.4 非 patch 选项排查

- composer-service 的全部 `vendor.display.*` 字符串（strings 的十六进制偏移）：
  `enable_bw_limits` @1cbef、`disable_dynamic_fps` @1d150、`idle_time_inactive` @1d1ff、
  `disable_layer_stitch` @1d672、`external_action_safe_height` @1e5e2、
  `enable_perf_hint_large_comp_cycle` @1eb09、`enhance_idle_time` @1effa、
  `disable_gpu_color_convert` @1f1a5、**`fb_height` @1f933**、`disable_hotplug_bwcheck` @1ff31、
  `enable_async_vds_creation` @1ff58、`defer_fps_frame_count` @20dcd、`hwc_disable_hdr` @224eb、
  `disable_mask_layer_hint` @22ebd、`disable_skip_validate` @234a1、`disable_fast_path` @23540、
  `enable_optimize_refresh` @23d91、`enable_async_powermode` @241bc、**`fb_width` @241e2**、
  `enable_rounded_corner` @2457e、`disable_metadata_dynamic_fps` @24f7b、`perf_hint_window` @25024、
  `enable_null_display` @25f0c、`enable_poms_during_doze` @25f2f、`idle_time` @261a1、
  `external_action_safe_width` @25baa。和分辨率有关的只有 fb_width/fb_height，而它们只进
  `SetFrameBufferResolution`（见 2.3）。
- 没有 `/vendor/etc/**`、`.xml`、`.conf` 之类的路径字符串；composer 只有 dyn import `fopen`，
  `libsdmcore` 只有 `/data/vendor/display/hw_recovery/`；`libsdmcore`/`libsdedrm` 里也没有
  1080/1920/16600000 常量或 DisplayNull。`vendor.display.config`（libdisplayconfig.qti）是
  client-facing 的 DisplayConfig HAL（QDCM 之类），不是 HWC 的 mode 表。
- null display 只有 1 个 config（`GetNumVariableInfoConfigs` 写死 1；`GetActiveConfig` 写死 0；
  `DisplayNull::SetActiveConfig` 的符号落在 0x39058，被 ICF 折叠成 `mov w0,wzr; ret`，什么也不做，
  即不可切换）。所以 `setActiveConfig` 也没有另一个 config 可切。
- 结论：**没有现成的属性/配置文件/接口**。必须 patch 二进制（或改外层 SF 让 client target
  round 到 64，但那是另一个课题；composer 侧这一字节 patch 最直接）。

## 3. 常量表与引用位置（ARM64 小端）

`.rodata` @0x27280 起（16 进制字节：`3c000000 c04bfd00 38040000 80070000 01000000 ff000000`）：

| file offset = VA | u32 值 | 含义 | 被谁读 |
|---|---|---|---|
| 0x27280 | 60 | fps | 0x712f0 `LDRD d2,[x8,#0x280]`；0x978c8 `LDRD d1,[x10,#0x280]`（低 32 位） |
| 0x27284 | 16600000 | vsync_period_ns（1e9/16600000=60.24 Hz） | 同上（高 32 位） |
| **0x27288** | **1080** | **x_res（要改的就是它）** | 0x712e8 `LDRD d3,[x9,#0x288]`；0x978c4 `LDRD d0,[x8,#0x288]`（低 32 位） |
| 0x2728c | 1920 | y_res | 同上（高 32 位）；不改 |
| 0x27290 | 1 | （被 ToneMapper 用，和 null config 无关） | 0x97090 等（HWCToneMapper） |
| 0x27294 | 255 | （同上） | 0x97090 等 |

“全文件只有 1 个 u32 1080、1 个 1920、1 个 16600000”已用整文件 little-endian 扫描验证。
两个 `LDRD` 一次加载一对 (x_res,y_res) 和 (fps,vsync)，因此**无需改指令**；改 0x27288 后
两条初始化路径（0x712e8 的 HWCDisplay::Init 内联路径、0x978c4 的 DisplayNull::Init）
都读到 1088。

其他出现 1080 的立即数（**不要改**，与 null config 无关）：

- `HWCDisplay::SetActiveConfig` @0x75ba0：0x7601c / 0x7606c `cmp w8,#0x438`、0x760a0
  `mov w1,#0x438`（配合 1440/3168 的 0x5a0/0xc60）——只用于 OnPlus 的
  1440x3168(QHD) ↔ 1080x2376(FHD) 切换时调 `SetFrameBufferResolution(1080,2376)` 的特例。
  null display 不会走 mode 切换（只有 config 0）。
- `DisplayNull::GetRefreshRateRange` @0x979a4 `mov w8,#0x3c` → 60/60（刷新率范围，不是宽度）。
- 无 1920 的立即数。

可选（不需要）：若想连刷新率显示都变成正好 60.00 Hz，可把 0x27284 从 16600000 改成
16666667，但那只是显示值，和 stride 无关，不建议额外改。

## 4. Patch 方案与产物

### 4.1 唯一改动

- 文件：`...\vendor.qti.hardware.display.composer-service`
- 偏移/VA：**0x27288**（`.rodata`；file offset == VA，已由 program headers/section 确认）
- 原字节：`38 04 00 00` (=1080)
- 新字节：`40 04 00 00` (=1088)
- 等价：唯一改变的字节 0x27288 从 **0x38 → 0x40**。
- 不改 0x2728c（1920）、0x27280（60）、0x27284（16600000）、代码段、重定位、vtable。

如果坚持要“分别改 getDisplayConfigs / getDisplayAttributes / activeConfig / DisplayNull
的 config”这类多个位置：**不需要**。那些函数都读同一张由 `DisplayNull::GetConfig` 填充的
config map，而 `DisplayNull::GetConfig` 读的就是对象 +0xc 的 varinfo，该 varinfo 的值由
上述唯一的 rodata 初始化。所以只有一个位置。

### 4.2 脚本与输出

- 脚本：`D:\ebba-kernel\work\ahb\composer\pad1088.py`
  （默认读原件 → 写 `composer\composer-service.pad1088`；`--verify FILE` 可复核；
  可用 `--src/--out` 覆盖；会拒绝覆盖原件；写入前用纯 Python 校验 ELF 结构）。
- 输出：`D:\ebba-kernel\work\ahb\composer\composer-service.pad1088`
  - size 763,920（不变）
  - sha256 `4d18c5e6e167f5921c833a8bdf67a77bb74e856777381d36cfd4b8dbd7803dae`
  - 原件 sha256 `d9ee8bb40f1345604d33402870764dbd6c75b9525531e31baca77b157e21262c`
- 运行：`python pad1088.py`（本机 PATH 无 python，用的是
  `C:\Users\sakur\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe`）。

### 4.3 验证结果（`composer\verify.txt`, `verify2.py`）

```
llvm-readelf -h identical: True
llvm-readelf -l identical: True
llvm-readelf -S identical: True
llvm-readelf -d identical: True
llvm-readelf -r identical: True
llvm-objdump -d identical (扣除仅文件名不同的 file format 行): True
differing byte offsets: 0x27288
  values: 0x38 -> 0x40
u32 @0x27288: 1080 -> 1088
u32 @0x2728c (y_res) unchanged: 1920
```

（`llvm-objdump -d` 原始输出只因首行文件名 `...composer-service` vs `...pad1088` 不同；
去掉该行后逐字节一致。ELF program header/section header/动态段/重定位表全部未变。）

## 5. 部署与预期验证（给 lead）

- 用 helper 现有的“替换 /vendor 文件”机制把 `composer\composer-service.pad1088` 放到
  `/vendor/bin/hw/vendor.qti.hardware.display.composer-service`（名称、0755、SELinux context
  照旧；rc 文件里服务用的是这个路径）。**不要**覆盖 `work/gfx/libs` 原件。
- `vendor.display.enable_null_display=1` 保持；`vendor.display.fb_width/fb_height` 可留可清
  （patch 后默认 mixer/framebuffer 都是 1088x1920，清掉更干净）。重启 composer（rc 有
  `onrestart restart surfaceflinger`）。
- 预期：
  1. `dumpsys SurfaceFlinger` 的 `activeMode` → `resolution=1088x1920`，`vsyncRate=60.24 Hz`，
     `dpi=300.00x300.00`（`displayModes` 同）；(id 仍 0)
  2. SF 以 1088 宽分配 client-target → QTI allocator 返回 width 1088/stride 1088
     （Round 62 sweep 已证 1088 OK）→ Mesa freedreno `eglCreateImageKHR` 通过 →
     `GaneshBackendTexture` 不再 `Failed to create a valid texture`。
- 副作用：**逻辑显示宽度变成 1088**（比原来多 8px 右边缘 padding），帧缓冲/UI 布局按 1088
  宽；对 null/headless 测试可接受。`enable_null_display=0` 的正常真屏路径不使用这块
  DisplayNull 常量，不受影响。
- 若重启后 activeMode 仍为 1080x1920：先确认实际运行的 binary 确实是替换后的（pid 的
  `/proc/pid/exe` / md5），确认 composer 与 SF 都已重启（composer 的 rc 会连带重启 SF），
  再检查是否还有另一份 composer-service（如 /odm 或不同挂载）。从静态分析看，只要跑了
  补丁后的 `/vendor/bin/hw/...composer-service` 且 enable_null_display=1，路径不会再取到 1080。
- 通过后下一步：观察 SF 后续是否还报其他错误（如 `graphite_renderengine`/Vulkan 路径），
  以及 app HWUI 的 AHB import 是否也随 stride 修复（Round 62 的探测已支持）。

## 6. 本次产生的文件（全部在 `D:\ebba-kernel\work\ahb\composer\`）

| 文件 | 说明 |
|---|---|
| `composer-service.pad1088` | patch 后 ELF（763,920 B） |
| `pad1088.py` | patch 脚本（含 `--verify`） |
| `patch-info.json` | 机器可读 patch 元数据 |
| `verify.txt` / `verify2.py` | 验证日志/脚本 |
| `debugdata.xz` / `debugdata.elf` / `debugdata.syms.txt` | 从 `.gnu_debugdata` 抽出的 mini symtab |
| `null_syms.txt` | 筛选出的 Null/BuiltIn 符号 |
| `full_disasm.txt` | 全 `.text` 反汇编（14.4 MB） |
| `dis_displaynull.txt` | 0x978c4–0x97c70 DisplayNull 区 |
| `dis_builtin_create.txt` | 0x81190–0x81a20 HWCDisplayBuiltIn::Create |
| `dis_sfbres.txt` | 0x727e0–0x72d80 Set/GetFrameBufferResolution 区 |
| `findrefs.py` | ADRP+ADD/LDR/LDRD 引用扫描器 |
| `dumpvt*.py`, `wh*.py`, `findconst.py`, `scanlibs.py` | vtable/符号/常量/依赖库扫描辅助 |
