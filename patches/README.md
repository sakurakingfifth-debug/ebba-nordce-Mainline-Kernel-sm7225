# patches — 最终补丁链（v64/v65 达成 `boot_completed=1`）

所有补丁都通过 helper `boot/adbfix_real_v65.sh` 在测试启动的**重启 zygote 之前**以 `mount --bind` 方式覆盖到目标路径；
原文件在文件系统里不被修改（只读/erofs），重启即恢复。

## 1. composer — null-display activeMode 1080 → 1088

- 目标（stock vendor）：`/vendor/bin/hw/vendor.qti.hardware.display.composer-service`（763,920 B，AArch64 PIE）
- 修改：文件偏移/VA **0x27288**：`38 04 00 00`（1080）→ `40 04 00 00`（1088），只改 1 个 `.rodata` u32。
  同块 `.rodata`：0x27280=60fps、0x27284=16600000ns、0x2728c=1920；`sdm::DisplayNull` 的默认 `DisplayConfigVariableInfo`。
- 作用：让 null display 的 activeMode 报 **1088x1920** → SF 分配 client target 为 1088 宽 → QTI 给 stride 1088（已 64B 对齐）。
  `vendor.display.fb_width/fb_height` 只在 `HWCDisplayBuiltIn::Create` 里 `SetFrameBufferResolution`，不会改 activeMode。
- 产物：
  - `composer-service.pad1088` — sha256 `4d18c5e6e167f5921c833a8bdf67a77bb74e856777381d36cfd4b8dbd7803dae`
  - `pad1088.py` — 生成/校验脚本（原文件需自备 stock vendor 的 composer-service；脚本读原文件写输出）
  - `composer-pad.md` — 分析报告

helper bind：`mount --bind persist/hwc/composer.pad1088 /vendor/bin/hw/vendor.qti.hardware.display.composer-service`

## 2. allocator — libgrallocutils.align64.so（v2，10 words）

- 目标（stock vendor）：`/vendor/lib64/libgrallocutils.so`（68,160 B）
- 修改（VA=file offset，u32 小端）：
  - width（5 words）：0x0b584 `add w8,w1,#0x1f`→`#0x3f`；0x0b590 `and w8,w8,#~0x1f`→`#~0x3f`；
    0x0b620 `mov w0,w21`→`ldr w0,[x19]`；0x0bb70 `mov w23,w2`→`add w23,w2,#0x3f`；
    0x0bb84 `mov w1,w23`→`and w1,w23,#~0x3f`
  - height/size v2（5 words）：0x0b58c `#0x1f`→`#0x03`（height 预对齐 32→4）；0x0b5a4 `and w9,w10,#~0x1f`→`and w9,w10,#~0x03`；
    0x0b624 `mov w0,w22`?→`ldr w0,[x19]`（传 aligned_h）；0x0bb6c `mov w23,w2`→`add w23,w2,#0x03`；
    0x0bb88 `mov w1,w23`→`and w1,w23,#~0x03`。
    （精确字节见 `patch_grallocutils.py` 内注释，脚本用 --verify 校验。）
- 作用：**width 对齐到 64 像素**（bpp 4 → 256B；64B pitch 粒度满足 freedreno）→ 1080→1088、314→320、…
  **height 对齐到 4**（freedreno `fdl6_layout` 对最后一层 `align(h,4)`）→ 314x99 的 size 128000 不再 `invalid size`。
- 产物：
  - `libgrallocutils.align64.so` — sha256 `ca8707026a107b7d663020efacd89566a1620b84adc5678c2faa2bd5feba3564`（v1 旧 sha 2c6b9bd6… 已废）
  - `patch_grallocutils.py` — 读原库输出 patched；`--verify FILE`
  - `allocator-align.md` — 分析报告（含 v1/v2 说明）
- helper bind：`mount --bind persist/hwc/libgrallocutils.align64.so /vendor/lib64/libgrallocutils.so`

## 3. libmeminfo — no-ret（abortOnMismatch → ret）

- 目标（system）：`/system/lib64/libmeminfo.so`（161,880 B）
- 修改：**文件偏移 0x188c8**（`abortOnMismatch` 函数首指令，.text VA==offset）：`ff 43 05 d1` → `c0 03 5f d6`（AArch64 `ret`）。
- 作用：Android 17 `ReadProcessGpuUsageKb` 读 GPU 内存 BPF map 时 mainline 没有 kgsl 统计 → `BpfMapRO<unsigned long,unsigned long>::abortOnMismatch` abort；
  改成 ret 后直接返回（函数返回 void 语义），不再 SIGABRT。system_server 的 ActivityManager 线程由死循环重启变稳定。
- 产物：
  - `libmeminfo.noret.so` — sha256 `c37704bd2d8dfd8c10c336171eadea021c06dbccf221361b8e9d7a0532c356a6`
  - `make_libmeminfo_noret.py` — 从原版 libmeminfo.so 生成（校验原 4 字节后 patch）
- helper bind：`mount --bind persist/hwc/libmeminfo.noret.so /system/lib64/libmeminfo.so`

## 4. lineage-platform — getAIDLService → return null

- 目标（system）：`/system/framework/org.lineageos.platform.jar`（2,719,176 B；内 `classes.dex` 574,836 B）
- 修改：dex 中类 `Llineageos/hardware/LineageHardwareManager;` 的方法 `getAIDLService(I)Landroid/os/IBinder;`
  code_item **0x3109c**，insns_size=458：前两单元 → `const/4 v0,0`（0x0012）+ `return-object v0`（0x0011），后续 nop；
  更新 DEX 头 SHA1（0x0c..0x1f，对 0x20.. 之后）与 adler32（0x08，对 0x0c.. 之后）；重新 zip 打包。
- 作用：`LineageHardwareManager.isSupportedAIDL` → false；`LiveDisplayService.onBootPhase(PHASE_BOOT_COMPLETED)` 里
  `OutdoorModeController.<init>` → `isSupported(FEATURE_SUNLIGHT_ENHANCEMENT)` → `getAIDLService` → `ServiceManager.waitForDeclaredService(...)`
  **无限等待不存在的 Lineage AIDL HAL** 的路径被切断 → `finishBooting()` 能执行到 `sys.boot_completed=1`（AMS :5991）。
- 产物：
  - `lineage-platform.patched.jar` — sha256 `1dd279b2602527fcbb66bb2a8455afb6637c937719e33c3409da81e75ae57b45`
  - `dexdump_aidl.py` / `dexlist_hm.py` — dex 定位/调试工具（读 `classes.dex`）
  - `patch_lineage_jar.py` — 完整生成脚本（输入原 jar 路径在脚本里，默认 `out/v63_lineage-platform.jar`，可改）
- helper bind：`mount --bind persist/h/lineage-platform.patched.jar /system/framework/org.lineageos.platform.jar`
- 备注：helper v63 每 boot 还会把原始 jar 拷到 persist 做备份（不覆盖 patched）。

## 5. keyrel — evdev KEY_VOLUMEDOWN release（非文件 patch）

- 源码：`keyrel.c`（open `/dev/input/event0`，写 `struct input_event ev[2]`：EV_KEY/KEY_VOLUMEDOWN/value 0 + EV_SYN/SYN_REPORT/0）
- 二进制：`keyrel`（aarch64 PIE，NDK clang 编译）
- 作用：mainline gpio-keys 把 volume-down 报成一直按下 → `WMS.detectSafeMode()` 的 `volumeDownState>0` 判 safe mode 并置 `ro.sys.safemode=1`。
  helper 启动时 + j≤30 每 4j 执行 keyrel，把 InputReader 里按下的 key 状态清掉 → **`mSafeMode=false`、`ro.sys.safemode=[]`**。
- 存放：`persist/h/keyrel`（stage_v34 复制）

## 6. 相关分析文档（非补丁）

- `mesa/mesa-stride.md`：freedreno 拒绝 stride 未对齐的原因（`fdl6_layout_image` pitchalign=6，`align(4320,64)≠4320`；硬件 pitch 粒度 64B，所以不能 patch Mesa 接受）。
- `sf/sf-pad.md`：SurfaceFlinger client target 宽度链路分析 + 备用 SF 1088 patch（未采用；composer 一字节更简单）。
- `allocator/allocator-align.md`、`composer/composer-pad.md`：上面各补丁的完整寄存器/反汇编级分析。

## 7. 其它设置/属性（helper 内、非文件）

`ro.hw_timeout_multiplier=10`（在重启 zygote 前设，新一轮 system_server 生效）、`ro.config.avoid_gfx_accel=true`、
`persist.sys.disable_rescue=true`、`debug.renderengine.backend=skiagl`、`debug.sf.nobootanimation=1`、`debug.sf.boot_animation=false`、
`debug.sf.prime_shader_cache* false`、`debug.sf.enable_layer_caching false`、`persist.graphics.egl=mesa`、
`vendor.display.enable_null_display=1`、`vendor.display.fb_width=1088`、`vendor.display.fb_height=1920`、`vendor.gralloc.disable_ubwc=false` 等。

## 8. 哈希一览

| 文件 | sha256 |
|---|---|
| composer-service.pad1088 | `4d18c5e6e167f5921c833a8bdf67a77bb74e856777381d36cfd4b8dbd7803dae` |
| libgrallocutils.align64.so | `ca8707026a107b7d663020efacd89566a1620b84adc5678c2faa2bd5feba3564` |
| libmeminfo.noret.so | `c37704bd2d8dfd8c10c336171eadea021c06dbccf221361b8e9d7a0532c356a6` |
| lineage-platform.patched.jar | `1dd279b2602527fcbb66bb2a8455afb6637c937719e33c3409da81e75ae57b45` |
| boot/gkstub | `194ca9573d3b32fecbd889aa597b30bc3adbbde46301dbbfd1c60f252572c5b1` |
| boot/hwservicemanager.patched | `00e08f017010d5da31cdc7e4dc9b7c2c61357b87da5f5e742862aa40b9fdfb6e` |
| boot/adbfix_real_v65.sh | `d21a57224b4369ac2f5d763ec65bc91ee8813ae3a37bec4f4a0ecfe5c74127cf` |
