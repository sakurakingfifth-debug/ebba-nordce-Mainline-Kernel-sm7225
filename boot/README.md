# boot/ — 测试启动 helper、staging 与恢复脚本

> ⚠️ **仅用于研究/测试机**。会修改 super（10 个 vendor 窗口补丁）、vendor/dtbo/boot 槽位与 persist。
> 请先完整备份（super 原窗口 + boot_a/boot_b/dtbo_a/dtbo_b + 原厂 super 备份等），并确认知道如何恢复 stock（见 §4）。

## 文件

| 文件 | 说明 |
|---|---|
| `adbfix_real_v65.sh` | 测试启动时由 boot 镜像的 init hook 运行的 helper（最终版，v65）。会做 bind-mount 补丁、Mesa 覆盖、USB/adb、gkstub、hwservicemanager patch、keyrel、重启 zygote 等 |
| `adbfix_real.sh` | 同上（当前版本副本） |
| `stage_v34.sh` | stock 上执行的 staging 脚本：把 `/data/local/tmp` 下文件复制到 `/mnt/vendor/persist/h` 与 `h/hwc` 并 chmod |
| `gkstub` | gatekeeper/authsecret binder stub（1,697,312 B） |
| `hwservicemanager.patched` | patched hwservicemanager（99,912 B；helper bind 到 `/system/system_ext/bin/hwservicemanager`） |
| `locksettings_seed.db` | locksettings.db 种子（只有 2 条 migration 记录，无凭据） |
| `stock_apply_super.sh` | stock 上给 super 打 10 个窗口补丁（原文件 `vendor_fstab_orig_block.bin` 等不在此仓库） |
| `correct_restore.sh` | recovery 中恢复 10 个 super 窗口的脚本（需把备份 push 到 `/tmp/`，见 §4） |
| `stock_cleanup_persist.sh` | stock 恢复后清理 persist 测试目录 |
| `rec_write_mesa_opluslog.sh` | recovery 中把 `/tmp/mesa_libs2.tar.gz`（74MB，不在此仓库）写到 `/dev/block/sda7` 然后回 bootloader |
| `rec_chk_v14n.sh` / `rec_deploy_h56.sh` / `rec_deploy_h64.sh` | recovery 里挂 persist、拉取/部署文件的辅助脚本（历史；用于迭代） |
| `hwc/hwc_probe.sh` | boot 完成后 helper 自动运行的「真实面板输出」探针：fb0 彩条 / DRM card1 彩条 / screencap / mirror |
| `hwc/probe_v65.out` | v65 的探针原始输出（fb0 short write、DRM no usable connector、screencap 缺库） |

## 1. 从 stock 部署到测试启动（实测流程）

前置：root 的 stock OOS（slot **b** 正常启动）、adb/fastboot 可用；本仓库之外还要有：
- 测试 boot 镜像 `ebba-qsee-diag.img`（mainline 6.12.121 + init hook 启动 persist helper）
- `ebba-min.dtbo_img`
- Mesa 26.0.8 库 tar：`mesa_libs2.tar.gz`（Waydroid 提取，74,183,581 B）
- super 原窗口备份（`stock_apply_super.sh` / `correct_restore.sh` 依赖，在 `out/` 目录）：`vendor_fstab_orig_block.bin`、`ckwin_0.bin`、`ckwin_1.bin`、`voldwin_orig.bin`、`kwin_orig.bin`、`netdwin_0.bin`、`netdwin_1.bin`、`sfwin.bin`、`prodwin_orig0.bin`、`prodwin_orig1.bin`
- fastboot/adb 工具（本机 `tools/pt/platform-tools`）

stock 上（root shell；`ADB="adb -s <serial>"`）：

```sh
# 1) 推送（注意 /data/local/tmp 下的目标文件名要与 stage_v34.sh 的引用一致）
adb push boot/adbfix_real_v65.sh        /data/local/tmp/adbfix_real.sh
adb push boot/gkstub                    /data/local/tmp/gkstub
adb push boot/hwservicemanager.patched  /data/local/tmp/hwservicemanager.patched
adb push boot/locksettings_seed.db      /data/local/tmp/locksettings.db
adb push patches/composer/composer-service.pad1088      /data/local/tmp/composer.pad1088
adb push patches/allocator/libgrallocutils.align64.so   /data/local/tmp/libgrallocutils.align64.so
adb push patches/libmeminfo/libmeminfo.noret.so         /data/local/tmp/libmeminfo.noret.so
adb push patches/keyrel/keyrel                          /data/local/tmp/keyrel
adb push patches/lineage-platform/lineage-platform.patched.jar /data/local/tmp/lineage-platform.patched.jar
# 探针（stage 会拷到 persist/h；可选但 helper 的 ahb 探针段会调用）
adb push tools/probes/ahbsweep_probe   /data/local/tmp/ahbsweep_probe
adb push tools/probes/eglwrap_probe    /data/local/tmp/eglwrap_probe
adb push tools/probes/ahbdmabuf_probe  /data/local/tmp/ahbdmabuf_probe
adb push tools/probes/eglprobe32       /data/local/tmp/eglprobe32
adb push tools/probes/eglprobe64       /data/local/tmp/eglprobe64
adb push tools/probes/drmtest          /data/local/tmp/drmtest
adb push boot/stage_v34.sh              /data/local/tmp/stage_v34.sh
adb push boot/stock_apply_super.sh      /data/local/tmp/stock_apply_super.sh
# 原窗口备份（stock_apply_super.sh 需要；不在仓库）
adb push out/vendor_fstab_orig_block.bin /data/local/tmp/...   # 按脚本内实际路径/文件名

# 2) staging → super 窗口补丁
adb shell "su -c 'sh /data/local/tmp/stage_v34.sh'"       # 输出末尾 grep 是旧的 'start v49'，打印 0 属正常
adb shell "su -c 'sh /data/local/tmp/stock_apply_super.sh'"

# 3) recovery：写 Mesa tar 到 sda7
adb reboot recovery ; # 等待 recovery adb
adb push mesa_libs2.tar.gz /tmp/mesa_libs2.tar.gz
adb push boot/rec_write_mesa_opluslog.sh /tmp/
adb shell sh /tmp/rec_write_mesa_opluslog.sh             # 结束会 reboot bootloader

# 4) 刷测试启动镜像
fastboot flash boot_a ebba-qsee-diag.img
fastboot flash dtbo_b ebba-min.dtbo_img
fastboot erase dtbo_a
fastboot --set-active=a
fastboot reboot
```

启动后（约 1.5–2 分钟）helper 日志（`/mnt/vendor/persist/h/helper.log`，可用 recovery 读取）应出现：
`bootwait: j=… boot=1`。这就是达成 `sys.boot_completed=1`。

> ready 之后 helper 还会跑 `hwc_probe.sh` 与旧的 bounded-dumps 段（会 `dd` 写 `/dev/block/sda10`，seek 26624/28672）。
> 这段是历史遗留（boot 从未完成前不会执行），**后续应删除/改掉**；恢复 stock 前无需担心（本机 stock 恢复后 boot 正常）。

## 2. helper 的 bind-mount 清单（核心）

| 目标 | 来源（persist） |
|---|---|
| `/vendor/lib64/libgrallocutils.so` | `h/hwc/libgrallocutils.align64.so` |
| `/system/lib64/libmeminfo.so` | `h/hwc/libmeminfo.noret.so` |
| `/system/framework/org.lineageos.platform.jar` | `h/lineage-platform.patched.jar` |
| `/vendor/bin/hw/vendor.qti.hardware.display.composer-service` | `h/hwc/composer.pad1088` |
| `/system/system_ext/bin/hwservicemanager` | `h/hwc/hwservicemanager.patched` |
| `/vendor/lib64/egl/*`, `/vendor/lib/egl/*`, `/vendor/lib64/libdrm.so` 等 | Mesa tar 解到 `/mnt/mesa` 后复制到 tmpfs overlay（见 helper 中段） |

以及：`keyrel`（evdev volume-down release，启动时 + j≤30 每 4j）、`adb_keys`/USB ffs 修复、zygote 重启、`ro.hw_timeout_multiplier=10` 等属性。

## 3. helper 的输出文件（persist/h）

`helper.log`、`boot_state.txt`、`watch.log`、`crash_tail.log`、`ahbsweep.log`、`state_*.txt`、`proto_live.txt`、`trace_00.txt`、`screen.png`(失败为 0)、
`hwc/probe.out`、`hwc/shot.raw`、`hwc/mirror`、`screencap.stderr` 等。

## 4. 恢复 stock（每次测试结束必须做）

recovery 中：

```sh
# push 10 个原窗口备份到 /tmp（名称要匹配 correct_restore.sh）：
#   out/vendor_fstab_orig_block.bin → /tmp/orig_block.bin
#   out/ckwin_0.bin → /tmp/ckwin_0.bin ; ckwin_1.bin → /tmp/ckwin_1.bin
#   out/voldwin_orig.bin → /tmp/voldwin_orig.bin ; out/kwin_orig.bin → /tmp/kwin_orig.bin
#   out/netdwin_0.bin → /tmp/netdwin_0.bin ; out/netdwin_1.bin → /tmp/netdwin_1.bin
#   out/sfwin.bin → /tmp/sfwin.bin ; out/prodwin_orig0.bin → /tmp/prodwin_orig0.bin ; out/prodwin_orig1.bin → /tmp/prodwin_orig1.bin
adb push boot/correct_restore.sh /tmp/correct_restore.sh
adb shell sh /tmp/correct_restore.sh          # 应打印 CORRECT_RESTORE_DONE 且 10 窗 md5 OK
adb shell "sync; reboot bootloader"
fastboot flash boot_a backup/boot_a.img
fastboot flash boot_b backup/boot_b.img
fastboot flash dtbo_a backup/dtbo_a.img
fastboot flash dtbo_b backup/dtbo_b.img
fastboot --set-active=b
fastboot reboot
# stock 启动后：
adb push boot/stock_cleanup_persist.sh /data/local/tmp/
adb shell "su -c 'sh /data/local/tmp/stock_cleanup_persist.sh'"
adb shell "getprop sys.boot_completed; getprop ro.boot.slot_suffix; uname -r"
# 预期：1 / _b / 4.19.325-cip136-st20-perf-gb68189c31d15
```

⚠️ 不要用早期 `tools/recovery_restore.sh` 写 rawdump 备份（会覆盖 rawdump）。`correct_restore.sh` 是唯一安全恢复方式。
