# ebba mainline 6.12 — SM7225 (OnePlus Nord CE 5G) bring-up snapshot

> GitHub: https://github.com/sakurakingfifth-debug/ebba-nordce-Mainline-Kernel-sm7225

> **里程碑（2026-12-16）：mainline Linux 6.12.121 + LineageOS 24（Android 17）用户空间 + 原厂 vendor，首次达成 `sys.boot_completed=1`。**
> SurfaceFlinger（Mesa 26.0.8 / freedreno FD619）与 system_server 全程稳定不再崩溃；
> SystemUI / SetupWizard / StatusBar / Taskbar 等真实 Android 窗口已创建，`mDisplayEnabled=true`，boot 完成。

本仓库是这次 bring-up 的**集成层成果快照**：让 mainline 6.12 走到 boot_completed 所需的二进制/DEX 补丁及其生成脚本、测试启动 helper 与 staging 脚本、探针工具、完整状态报告与内核 `.config`。
（内核源码树、Mesa 26.0.8 的 74MB tar、测试 boot 镜像、原厂分区备份因体积/版权未纳入本仓库。）

---

## 1. 最终结果（证据）

`work/boot/adbfix_real_v65.sh`（本仓库 `boot/adbfix_real_v65.sh`）在测试启动中的日志：

```
00:01:27 ADBFIX: start v65 real
00:01:27 ADBFIX: keyrel start rc=0
00:01:28 ADBFIX: lineage jar bind rc=0 sha=1dd279b26025
00:01:53 ADBFIX: adb secure=[1] persist=[0]
07:02:10 ADBFIX: safemode check j=40 ro=[]
07:02:36 ADBFIX: safemode check j=60 ro=[]
07:03:33 ADBFIX: bootwait: j=102 boot=1 sf=running composer=running zygote=running syspid=3492
```

此前（v62 ProtoLog）还记录到 WMS 的成功路径与真实 UI：

```
WindowManager: performEnableScreen: mDisplayEnabled=false mForceDisplayEnabled=false mShowingBootMessages=false mSystemBooted=true
WindowManager: ******** booted=true msg=false haveBoot=false haveApp=false haveWall=true wallEnabled=true haveKeyguard=true
WindowManager: performEnableScreen: Waited 109ms for all windows to be drawn
WindowManager: checkBootAnimationComplete: Animation complete!
SurfaceFlinger: Boot is finished (143053 ms)
WindowManager: ******************** ENABLING SCREEN!
WindowManager: enableScreenIfNeededLocked: mDisplayEnabled=true ...
```

`dumpsys window`：`mSafeMode=false`、焦点 `com.android.systemui/.usb.UsbDebuggingActivity`；
`dumpsys SurfaceFlinger`：`GLES: freedreno, FD619, OpenGL ES 3.2 Mesa 26.0.8`；activeMode `1088x1920`。

v65 用 `stage_v34.sh` **从 stock 重新 staging 后再次 boot_completed=1（j=102）**，成果可复现。

---

### 2026-12-17 更新（Round 69）

- **真实 UI 截图已拿到**（`nsenter -t <system_server> -m -- screencap`，103 KB，1088x1920）：见 `docs/screenshots/screen_1088x1920_v67.png`。
  画面是完整 Android UI：状态栏 7:03/电池、SetupWizard「Hi there」+ Start + Emergency call、
  「Allow USB debugging?」对话框（指纹 0F:D4:82:91:…）、底部导航。→ SF/Mesa/SystemUI 合成全部正确。
- **screencap 失败的原因只是 helper 的挂载命名空间**（早期 namespace 看不到后续 APEX 挂载）；nsenter 进 system_server 命名空间即可正常截图。
- **adb unauthorized 原因进一步锁定**：adbd 以 uid 2000 运行且确实加载了 `/data/misc/adb/adb_keys`（adbd_auth 日志），
  但 host 侧 5037 端口的 adb server 是**另一个账户**启动的，所用 key 指纹 `0FD48291…` ≠ 我们的 `3672B9B4…`（该 key 在
  `C:\Windows\SysWOW64\config\systemprofile\.android\adbkey.pub`，无权限读）。我们自起的 `adb -P 5038` server 用我们的 key；
  stock 恢复后 5038 已能授权。下一步：在 test boot 用 5038 server 试试（配合 helper 的 `chmod 644 adb_keys`）。
- **真实面板**：DRM `card1-DSI-1` 其实 `status=connected enabled=enabled modes=1080x2400`；fb0 `stride=4352 virtual_size=1080,2400`。
  mirror 的 `mirror info` 报 `connector 33: GETCONNECTOR failed: Bad address` → 是 mirror 工具的 ioctl/struct 问题，需要修它才能走 DRM bars。

### 2026-12-17 更新（Round 70）

- **live adb 授权成功**：用 `adb -P 5038`（用我们 `~/.android/adbkey` 的自起 server；5037 是另一账户 key 0FD48291…）→ 测试启动为 `device`，`adb shell` 可用（uid 2000）。之后无需强制 fastboot，可直接 pull/logcat/input/screencap。
- **内核版本截图**：设置 → 关于手机 → **Android version** 页：Android version 17 / LineageOS 24.0-20261207-NIGHTLY-ebba / **Kernel version `6.12.121-ebba` `#52 Tue Dec 15 11:51:53 UTC 2026`**。截图 `docs/screenshots/screen_kernel_version_6.12.121.png`。
- **mirror 修复**：`drm_get_connector` 第二次 ioctl 未设 `props_ptr` → 内核 `put_user(prop_id, NULL)` EFAULT；补分配 props/prop_values 后 `mirror info` 正常（connector 33 type=DSI status=connected modes=1，crtc 64 1080x2400@60）。代码 `boot/hwc/mirror.c`。

## 2. 硬件 / 软件栈

- 设备：OnePlus Nord CE 5G（代号 **ebba**），SoC **SM7225**（Snapdragon 750G，"lagoon"），GPU Adreno 619（freedreno **FD619**）
- 内核：mainline **Linux 6.12.121**（带 OnePlus 面板 / 外设移植；测试 boot 镜像 `ebba-qsee-diag.img` + `ebba-min.dtbo_img`，不在此仓库）
- 用户空间：**LineageOS 24（Android 17 base）** test system（super 内若干 windows 打了补丁），stock OOS vendor 分区
- 图形：Waydroid **Mesa 26.0.8**（freedreno GLES，64+32 位）覆盖 `/vendor/lib64/egl`、`/vendor/lib/egl`；
  HWC 用 QTI `vendor.qti.hardware.display.composer-service` 的 **null display** 配置（强制 GPU/client 合成，无实际 commit）
- 原厂 stock 内核（恢复 stock 后）：`4.19.325-cip136-st20-perf-gb68189c31d15`

---

## 3. 达成 `boot_completed=1` 的最终修复链

按时间/依赖顺序（详见 `patches/README.md` 与 `REPORT.md` Round 62–66）：

| # | 问题（症状） | 根因 | 修复 | 产物（本仓库） |
|---|---|---|---|---|
| 1 | SF 首帧 `Failed to create a valid texture [1080,1920]`；freedreno 导入失败 | QTI allocator 给 1080 宽线性 RGBA 分配 **stride=1080**（非 64B 对齐）；freedreno 要求 64B pitch（a619 `RB_MRT_PITCH` 等粒度为 64B） | `libgrallocutils.so` 的 `GetAlignedWidthAndHeight` / `AdrenoMemInfo` 补丁：width 预对齐 64px（5 words） | `patches/allocator/`（v1） |
| 2 | SF 过了 client target 后崩在图层 `[314,99]`（height 99） | allocator 的 size 未按 freedreno 的 `align(height,4)` 计算（期望 128000 vs 126976） | 再加 5 words：height 对齐 4、size/metadata 用对齐高度（**align64 v2**，10 words） | `patches/allocator/libgrallocutils.align64.so` |
| 3 | SF 全部图层通过后，system_server 在 ActivityManager 线程 SIGABRT | Android 17 读 GPU 内存 BPF map（`ReadProcessGpuUsageKb`），mainline 无 kgsl 统计 → `BpfMapRO::abortOnMismatch` abort | `libmeminfo.so` 0x188c8 首指令 → `ret`（`c0035fd6`） | `patches/libmeminfo/` |
| 4 | `mSafeMode=true`、`ro.sys.safemode=1`、焦点 FallbackHome | mainline `gpio-keys` 把 `KEY_VOLUMEDOWN` 报成**一直按下** → `WMS.detectSafeMode()` `volumeDownState>0` 判 safe mode | `keyrel` 向 `/dev/input/event0` 写 `EV_KEY KEY_VOLUMEDOWN 0` + `EV_SYN`，在 WMS detect 前清状态 | `patches/keyrel/`（helper 启动/j≤30 执行） |
| 5 | **system_server 卡在 `PHASE_BOOT_COMPLETED`**，`sys.boot_completed` 永不置 1 | `LiveDisplayService.onBootPhase` 创建 `OutdoorModeController` → `LineageHardwareManager.isSupported()` → `getAIDLService` → `ServiceManager.waitForDeclaredService(...)` **无限等不存在的 Lineage 硬件 AIDL HAL**（stock vendor 没有） | DEX patch `org.lineageos.platform.jar` 的 `LineageHardwareManager.getAIDLService(int)` → `const/4 v0,0; return-object v0`（code_off 0x3109c，DEAD 重算 SHA1/adler32） | `patches/lineage-platform/lineage-platform.patched.jar` |

另外（较早阶段，属于环境前提、不全部在本仓库）：composer-service null-display activeMode **1080→1088** 一字节 patch（`patches/composer/`）；
Mesa 26.0.8 替换/`persist.graphics.egl=mesa`；`ro.config.avoid_gfx_accel=true`；`ro.hw_timeout_multiplier=10`；`persist.sys.disable_rescue=true`；
`debug.renderengine.backend=skiagl`；`vendor.display.enable_null_display=1`；`debug.sf.nobootanimation=1`；
gatekeeper/authsecret binder stub（gkstub）、`hwservicemanager.patched`、locksettings seed 等。

> 附：第 5 项之前的 v48 状态是 SF 稳定、system_server 稳定，但 boot 停在 **`finishBooting()` → `SystemServiceManager.startBootPhase(PHASE_BOOT_COMPLETED)`**；由 `kill -3 system_server` 的 `/data/anr/trace_00` 中 `android.display` 线程栈定位。

---

## 4. 仓库结构

```
README.md                         本文件
REPORT.md                         完整 bring-up 状态报告（Round 1–67，255KB）
configs/linux-6.12.121.config     内核 .config（参考）
patches/
  README.md                       各补丁哈希/来源/应用方式/验证
  composer/                        null-display activeMode 1080→1088（1 字节）+ pad1088.py + 分析
  allocator/                       libgrallocutils align64 v2（.so + patch 脚本 + 分析）
  libmeminfo/                      libmeminfo.noret.so + 生成脚本 + 说明
  lineage-platform/                lineage-platform.patched.jar + dex 定位/patch 脚本
  mesa/                            freedreno stride 拒绝点分析（不 patch Mesa 的理由）
  sf/                              SurfaceFlinger client-target 1088 备用方案分析
  keyrel/                          keyrel.c / keyrel 二进制（evdev volume-down release）
boot/
  README.md                        测试启动流程与恢复 stock 步骤
  adbfix_real_v65.sh               实际在测试启动中运行的 helper（v65）
  stage_v34.sh                     从 stock 部署到 persist 的 staging 脚本
  gkstub / hwservicemanager.patched / locksettings_seed.db
  stock_apply_super.sh / correct_restore.sh / rec_*.sh / stock_cleanup_persist.sh
  hwc/hwc_probe.sh, hwc_daemon.sh, probe_v65.out（真实面板输出探针）
tools/probes/                      EGL/AHB/DRM 探针源码与二进制（eglwrap_probe、ahbsweep_probe 等）
```

---

## 5. 复现流程（高层；仅测试机，会改 super/vendor/dtbo，请先完整备份）

> ⚠️ 这是破坏性测试流程，需要 root 的 stock OOS（slot b）、已解锁 bootloader、fastboot/adb 工具、原厂分区备份、以及本仓库之外的
> 测试 boot 镜像（`ebba-qsee-diag.img`）、`ebba-min.dtbo_img`、Mesa 26.0.8 tar（`mesa_libs2.tar.gz`，74MB）与测试 super 的 10 个原窗口备份。

1. **stock 上 staging**（`boot/README.md` 有逐条命令）：
   - push `boot/` 里文件与 `tools/probes/` 的探针到 `/data/local/tmp`（注意 stage 脚本里的文件名，例如 `adbfix_real.sh`、`composer.pad1088`、`libgrallocutils.align64.so`、`libmeminfo.noret.so`、`keyrel`、`lineage-platform.patched.jar`、`gkstub`、`hwservicemanager.patched`、`locksettings.db` 等）；
   - `su -c 'sh /data/local/tmp/stage_v34.sh'`（复制到 `/mnt/vendor/persist/h`、`h/hwc`）
   - `su -c 'sh /data/local/tmp/stock_apply_super.sh'`（super 窗口补丁）
   - `adb reboot recovery` → push Mesa tar 到 `/tmp` → `sh /tmp/rec_write_mesa_opluslog.sh`（把 tar 写到 `/dev/block/sda7` 并回 bootloader）
2. **刷入测试启动**：`fastboot flash boot_a <ebba-qsee-diag.img>`、`fastboot flash dtbo_b <ebba-min.dtbo_img>`、`fastboot erase dtbo_a`、`fastboot --set-active=a`、`fastboot reboot`。
3. **helper 自动运行**（测试 boot 镜像的 init hook 启动 `/mnt/vendor/persist/h/adbfix_real.sh`）：在 **重启 zygote 之前** 做 bind-mount：
   - `/vendor/lib64/libgrallocutils.so`   ← `persist/hwc/libgrallocutils.align64.so`
   - `/system/lib64/libmeminfo.so`        ← `persist/hwc/libmeminfo.noret.so`
   - `/system/framework/org.lineageos.platform.jar` ← `persist/h/lineage-platform.patched.jar`
   - `/vendor/bin/hw/vendor.qti.hardware.display.composer-service` ← `persist/hwc/composer.pad1088`
   - `/system/system_ext/bin/hwservicemanager` ← `persist/hwc/hwservicemanager.patched`
   - 并把 `/mnt/mesa`（从 sda7 解出）里的 Mesa 库复制进 `/vendor/lib64/egl`、`/vendor/lib/egl` 等（tmpfs overlay）
   同时 `keyrel` 清 volume-down 状态、写 adb_keys、修 USB ffs、重启 zygote、可选启动 gkstub。
4. **验证**：helper 日志 `/mnt/vendor/persist/h/helper.log` 出现 `bootwait: j=… boot=1`；
   或 stock 恢复后看 `getprop sys.boot_completed`。
5. **恢复 stock**：recovery 中 push 10 个原窗口备份到 `/tmp` → `sh /tmp/correct_restore.sh` → `reboot bootloader` →
   `fastboot flash boot_a/boot_b/dtbo_a/dtbo_b`（原厂备份）→ `fastboot --set-active=b` → `fastboot reboot`；
   stock 起后 `su -c 'sh /data/local/tmp/stock_cleanup_persist.sh'` 清 persist 测试文件。

> 注意：`correct_restore.sh` 依赖的 10 个原窗口备份（`out/vendor_fstab_orig_block.bin`、`ckwin_0/1.bin` 等）不在此仓库，来自本机完整备份。
> 没有这些备份不要运行 restore 脚本，也不要用早期 `tools/recovery_restore.sh`（会写 rawdump）。

---

## 6. 已知限制 / 尚未完成

- **物理屏幕输出还没打通**：目前 HWC 是 QTI composer 的 **null display**（假显示，GPU 合成到 client target，但不 commit 到面板）。
  `boot/hwc/probe_v65.out` 记录：fb0（`msmdrmfb` 1080x2400）每帧 `short write 10367952/10444800`；DRM `/dev/dri/card1` 有 `crtcs=2 connectors=1 encoders=2` 但 `no usable connector found (want DSI with modes)`。
  「可见 UI」需另做 minimal HWC / fbdev / DRM mirror。
- **adb 仍 unauthorized**：`ro.adb.secure=1`、`ro.debuggable=0`（user build 只读）；先设 `persist.adb.secure 0` 无效；`adb_keys` 写入的 host 公钥与 host 一致但仍未被接受（待查）。
- **`screencap` 跑不起来**：测试 system 的 `/apex` 未挂载 `com.android.tethering`，`libandroid.so` 需要的 `libcom.android.tethering.connectivity_native.so` 缺失（helper 里 find 也找不到）。所以没法简单截屏验证。
- **不是可直接刷入的内核发布**：当前成果是测试 boot 镜像 init hook 启动 helper、persist 上的运行时 bind-mount 补丁层（+ 测试 super windows）。
  要变成「可刷入的第三方内核」，还需把这些改动固化进 boot 镜像/vendor ramdisk/系统分区，并去掉调试诊断逻辑。
- helper v64/v65 在 boot 完成后还会跑旧的 bounded-dumps 段（`dd` 写到 `/dev/block/sda10`，seek 26624/28672）——从未 boot 完成时不会执行，现在会跑；后续应删除/改写为仅写 `/data/local/tmp`。
- 其它未验证项：SetupWizard 完成、解锁、触摸、蜂窝/WiFi、日常稳定性。

---

## 7. 证据与详细文档

- `REPORT.md`：完整逐轮状态报告（Round 1–67，含日志摘录、失败尝试、哈希）。
- `patches/*/*.md`：composer-pad、allocator-align、mesa-stride、sf-pad 的二进制分析报告。
- `boot/hwc/probe_v65.out`：v65 面板/截图探针原始输出。
- `patches/lineage-platform/` 内脚本可重新从原始 jar 复现 patched jar（见 `patches/README.md`）。

---

## 8. 声明

- 仅用于个人设备研究/移植（bring-up）。所修改的 vendor 二进制（composer-service、libgrallocutils、libmeminfo）及 Lineage jar 的版权归各自权利人所有；补丁仅为兼容性研究目的。
- 不提供任何担保；按本仓库操作导致数据丢失/设备损坏风险自负。
- 本仓库不包含任何 token、密钥或私有凭据。
