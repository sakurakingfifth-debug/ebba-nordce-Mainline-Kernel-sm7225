# ebba mainline 6.12 鈥?SM7225 (OnePlus Nord CE 5G) bring-up snapshot
> GitHub: https://github.com/sakurakingfifth-debug/ebba-nordce-Mainline-Kernel-sm7225


> **閲岀▼纰戯紙2026-12-16锛夛細mainline Linux 6.12.121 + LineageOS 24锛圓ndroid 17锛夌敤鎴风┖闂?+ 鍘熷巶 vendor锛岄娆¤揪鎴?`sys.boot_completed=1`銆?*
> SurfaceFlinger锛圡esa 26.0.8 / freedreno FD619锛変笌 system_server 鍏ㄧ▼绋冲畾涓嶅啀宕╂簝锛?> SystemUI / SetupWizard / StatusBar / Taskbar 绛夌湡瀹?Android 绐楀彛宸插垱寤猴紝`mDisplayEnabled=true`锛宐oot 瀹屾垚銆?
鏈粨搴撴槸杩欐 bring-up 鐨?*闆嗘垚灞傛垚鏋滃揩鐓?*锛氳 mainline 6.12 璧板埌 boot_completed 鎵€闇€鐨勪簩杩涘埗/DEX 琛ヤ竵鍙婂叾鐢熸垚鑴氭湰銆佹祴璇曞惎鍔?helper 涓?staging 鑴氭湰銆佹帰閽堝伐鍏枫€佸畬鏁寸姸鎬佹姤鍛婁笌鍐呮牳 `.config`銆?锛堝唴鏍告簮鐮佹爲銆丮esa 26.0.8 鐨?74MB tar銆佹祴璇?boot 闀滃儚銆佸師鍘傚垎鍖哄浠藉洜浣撶Н/鐗堟潈鏈撼鍏ユ湰浠撳簱銆傦級

---

## 1. 鏈€缁堢粨鏋滐紙璇佹嵁锛?
`work/boot/adbfix_real_v65.sh`锛堟湰浠撳簱 `boot/adbfix_real_v65.sh`锛夊湪娴嬭瘯鍚姩涓殑鏃ュ織锛?
```
00:01:27 ADBFIX: start v65 real
00:01:27 ADBFIX: keyrel start rc=0
00:01:28 ADBFIX: lineage jar bind rc=0 sha=1dd279b26025
00:01:53 ADBFIX: adb secure=[1] persist=[0]
07:02:10 ADBFIX: safemode check j=40 ro=[]
07:02:36 ADBFIX: safemode check j=60 ro=[]
07:03:33 ADBFIX: bootwait: j=102 boot=1 sf=running composer=running zygote=running syspid=3492
```

姝ゅ墠锛坴62 ProtoLog锛夎繕璁板綍鍒?WMS 鐨勬垚鍔熻矾寰勪笌鐪熷疄 UI锛?
```
WindowManager: performEnableScreen: mDisplayEnabled=false mForceDisplayEnabled=false mShowingBootMessages=false mSystemBooted=true
WindowManager: ******** booted=true msg=false haveBoot=false haveApp=false haveWall=true wallEnabled=true haveKeyguard=true
WindowManager: performEnableScreen: Waited 109ms for all windows to be drawn
WindowManager: checkBootAnimationComplete: Animation complete!
SurfaceFlinger: Boot is finished (143053 ms)
WindowManager: ******************** ENABLING SCREEN!
WindowManager: enableScreenIfNeededLocked: mDisplayEnabled=true ...
```

`dumpsys window`锛歚mSafeMode=false`銆佺劍鐐?`com.android.systemui/.usb.UsbDebuggingActivity`锛?`dumpsys SurfaceFlinger`锛歚GLES: freedreno, FD619, OpenGL ES 3.2 Mesa 26.0.8`锛沘ctiveMode `1088x1920`銆?
v65 鐢?`stage_v34.sh` **浠?stock 閲嶆柊 staging 鍚庡啀娆?boot_completed=1锛坖=102锛?*锛屾垚鏋滃彲澶嶇幇銆?
---

## 2. 纭欢 / 杞欢鏍?
- 璁惧锛歄nePlus Nord CE 5G锛堜唬鍙?**ebba**锛夛紝SoC **SM7225**锛圫napdragon 750G锛?lagoon"锛夛紝GPU Adreno 619锛坒reedreno **FD619**锛?- 鍐呮牳锛歮ainline **Linux 6.12.121**锛堝甫 OnePlus 闈㈡澘 / 澶栬绉绘锛涙祴璇?boot 闀滃儚 `ebba-qsee-diag.img` + `ebba-min.dtbo_img`锛屼笉鍦ㄦ浠撳簱锛?- 鐢ㄦ埛绌洪棿锛?*LineageOS 24锛圓ndroid 17 base锛?* test system锛坰uper 鍐呰嫢骞?windows 鎵撲簡琛ヤ竵锛夛紝stock OOS vendor 鍒嗗尯
- 鍥惧舰锛歐aydroid **Mesa 26.0.8**锛坒reedreno GLES锛?4+32 浣嶏級瑕嗙洊 `/vendor/lib64/egl`銆乣/vendor/lib/egl`锛?  HWC 鐢?QTI `vendor.qti.hardware.display.composer-service` 鐨?**null display** 閰嶇疆锛堝己鍒?GPU/client 鍚堟垚锛屾棤瀹為檯 commit锛?- 鍘熷巶 stock 鍐呮牳锛堟仮澶?stock 鍚庯級锛歚4.19.325-cip136-st20-perf-gb68189c31d15`

---

## 3. 杈炬垚 `boot_completed=1` 鐨勬渶缁堜慨澶嶉摼

鎸夋椂闂?渚濊禆椤哄簭锛堣瑙?`patches/README.md` 涓?`REPORT.md` Round 62鈥?6锛夛細

| # | 闂锛堢棁鐘讹級 | 鏍瑰洜 | 淇 | 浜х墿锛堟湰浠撳簱锛?|
|---|---|---|---|---|
| 1 | SF 棣栧抚 `Failed to create a valid texture [1080,1920]`锛沠reedreno 瀵煎叆澶辫触 | QTI allocator 缁?1080 瀹界嚎鎬?RGBA 鍒嗛厤 **stride=1080**锛堥潪 64B 瀵归綈锛夛紱freedreno 瑕佹眰 64B pitch锛坅619 `RB_MRT_PITCH` 绛夌矑搴︿负 64B锛?| `libgrallocutils.so` 鐨?`GetAlignedWidthAndHeight` / `AdrenoMemInfo` 琛ヤ竵锛歸idth 棰勫榻?64px锛? words锛?| `patches/allocator/`锛坴1锛?|
| 2 | SF 杩囦簡 client target 鍚庡穿鍦ㄥ浘灞?`[314,99]`锛坔eight 99锛?| allocator 鐨?size 鏈寜 freedreno 鐨?`align(height,4)` 璁＄畻锛堟湡鏈?128000 vs 126976锛?| 鍐嶅姞 5 words锛歨eight 瀵归綈 4銆乻ize/metadata 鐢ㄥ榻愰珮搴︼紙**align64 v2**锛?0 words锛?| `patches/allocator/libgrallocutils.align64.so` |
| 3 | SF 鍏ㄩ儴鍥惧眰閫氳繃鍚庯紝system_server 鍦?ActivityManager 绾跨▼ SIGABRT | Android 17 璇?GPU 鍐呭瓨 BPF map锛坄ReadProcessGpuUsageKb`锛夛紝mainline 鏃?kgsl 缁熻 鈫?`BpfMapRO::abortOnMismatch` abort | `libmeminfo.so` 0x188c8 棣栨寚浠?鈫?`ret`锛坄c0035fd6`锛?| `patches/libmeminfo/` |
| 4 | `mSafeMode=true`銆乣ro.sys.safemode=1`銆佺劍鐐?FallbackHome | mainline `gpio-keys` 鎶?`KEY_VOLUMEDOWN` 鎶ユ垚**涓€鐩存寜涓?* 鈫?`WMS.detectSafeMode()` `volumeDownState>0` 鍒?safe mode | `keyrel` 鍚?`/dev/input/event0` 鍐?`EV_KEY KEY_VOLUMEDOWN 0` + `EV_SYN`锛屽湪 WMS detect 鍓嶆竻鐘舵€?| `patches/keyrel/`锛坔elper 鍚姩/j鈮?0 鎵ц锛?|
| 5 | **system_server 鍗″湪 `PHASE_BOOT_COMPLETED`**锛宍sys.boot_completed` 姘镐笉缃?1 | `LiveDisplayService.onBootPhase` 鍒涘缓 `OutdoorModeController` 鈫?`LineageHardwareManager.isSupported()` 鈫?`getAIDLService` 鈫?`ServiceManager.waitForDeclaredService(...)` **鏃犻檺绛変笉瀛樺湪鐨?Lineage 纭欢 AIDL HAL**锛坰tock vendor 娌℃湁锛?| DEX patch `org.lineageos.platform.jar` 鐨?`LineageHardwareManager.getAIDLService(int)` 鈫?`const/4 v0,0; return-object v0`锛坈ode_off 0x3109c锛孌EAD 閲嶇畻 SHA1/adler32锛?| `patches/lineage-platform/lineage-platform.patched.jar` |

鍙﹀锛堣緝鏃╅樁娈碉紝灞炰簬鐜鍓嶆彁銆佷笉鍏ㄩ儴鍦ㄦ湰浠撳簱锛夛細composer-service null-display activeMode **1080鈫?088** 涓€瀛楄妭 patch锛坄patches/composer/`锛夛紱
Mesa 26.0.8 鏇挎崲/`persist.graphics.egl=mesa`锛沗ro.config.avoid_gfx_accel=true`锛沗ro.hw_timeout_multiplier=10`锛沗persist.sys.disable_rescue=true`锛?`debug.renderengine.backend=skiagl`锛沗vendor.display.enable_null_display=1`锛沗debug.sf.nobootanimation=1`锛?gatekeeper/authsecret binder stub锛坓kstub锛夈€乣hwservicemanager.patched`銆乴ocksettings seed 绛夈€?
> 闄勶細绗?5 椤逛箣鍓嶇殑 v48 鐘舵€佹槸 SF 绋冲畾銆乻ystem_server 绋冲畾锛屼絾 boot 鍋滃湪 **`finishBooting()` 鈫?`SystemServiceManager.startBootPhase(PHASE_BOOT_COMPLETED)`**锛涚敱 `kill -3 system_server` 鐨?`/data/anr/trace_00` 涓?`android.display` 绾跨▼鏍堝畾浣嶃€?
---

## 4. 浠撳簱缁撴瀯

```
README.md                         鏈枃浠?REPORT.md                         瀹屾暣 bring-up 鐘舵€佹姤鍛婏紙Round 1鈥?7锛?55KB锛?configs/linux-6.12.121.config     鍐呮牳 .config锛堝弬鑰冿級
patches/
  README.md                       鍚勮ˉ涓佸搱甯?鏉ユ簮/搴旂敤鏂瑰紡/楠岃瘉
  composer/                        null-display activeMode 1080鈫?088锛? 瀛楄妭锛? pad1088.py + 鍒嗘瀽
  allocator/                       libgrallocutils align64 v2锛?so + patch 鑴氭湰 + 鍒嗘瀽锛?  libmeminfo/                      libmeminfo.noret.so + 鐢熸垚鑴氭湰 + 璇存槑
  lineage-platform/                lineage-platform.patched.jar + dex 瀹氫綅/patch 鑴氭湰
  mesa/                            freedreno stride 鎷掔粷鐐瑰垎鏋愶紙涓?patch Mesa 鐨勭悊鐢憋級
  sf/                              SurfaceFlinger client-target 1088 澶囩敤鏂规鍒嗘瀽
  keyrel/                          keyrel.c / keyrel 浜岃繘鍒讹紙evdev volume-down release锛?boot/
  README.md                        娴嬭瘯鍚姩娴佺▼涓庢仮澶?stock 姝ラ
  adbfix_real_v65.sh               瀹為檯鍦ㄦ祴璇曞惎鍔ㄤ腑杩愯鐨?helper锛坴65锛?  stage_v34.sh                     浠?stock 閮ㄧ讲鍒?persist 鐨?staging 鑴氭湰
  gkstub / hwservicemanager.patched / locksettings_seed.db
  stock_apply_super.sh / correct_restore.sh / rec_*.sh / stock_cleanup_persist.sh
  hwc/hwc_probe.sh, hwc_daemon.sh, probe_v65.out锛堢湡瀹為潰鏉胯緭鍑烘帰閽堬級
tools/probes/                      EGL/AHB/DRM 鎺㈤拡婧愮爜涓庝簩杩涘埗锛坋glwrap_probe銆乤hbsweep_probe 绛夛級
```

---

## 5. 澶嶇幇娴佺▼锛堥珮灞傦紱浠呮祴璇曟満锛屼細鏀?super/vendor/dtbo锛岃鍏堝畬鏁村浠斤級

> 鈿狅笍 杩欐槸鐮村潖鎬ф祴璇曟祦绋嬶紝闇€瑕?root 鐨?stock OOS锛坰lot b锛夈€佸凡瑙ｉ攣 bootloader銆乫astboot/adb 宸ュ叿銆佸師鍘傚垎鍖哄浠姐€佷互鍙婃湰浠撳簱涔嬪鐨?> 娴嬭瘯 boot 闀滃儚锛坄ebba-qsee-diag.img`锛夈€乣ebba-min.dtbo_img`銆丮esa 26.0.8 tar锛坄mesa_libs2.tar.gz`锛?4MB锛変笌娴嬭瘯 super 鐨?10 涓師绐楀彛澶囦唤銆?
1. **stock 涓?staging**锛坄boot/README.md` 鏈夐€愭潯鍛戒护锛夛細
   - push `boot/` 閲屾枃浠朵笌 `tools/probes/` 鐨勬帰閽堝埌 `/data/local/tmp`锛堟敞鎰?stage 鑴氭湰閲岀殑鏂囦欢鍚嶏紝渚嬪 `adbfix_real.sh`銆乣composer.pad1088`銆乣libgrallocutils.align64.so`銆乣libmeminfo.noret.so`銆乣keyrel`銆乣lineage-platform.patched.jar`銆乣gkstub`銆乣hwservicemanager.patched`銆乣locksettings.db` 绛夛級锛?   - `su -c 'sh /data/local/tmp/stage_v34.sh'`锛堝鍒跺埌 `/mnt/vendor/persist/h`銆乣h/hwc`锛?   - `su -c 'sh /data/local/tmp/stock_apply_super.sh'`锛坰uper 绐楀彛琛ヤ竵锛?   - `adb reboot recovery` 鈫?push Mesa tar 鍒?`/tmp` 鈫?`sh /tmp/rec_write_mesa_opluslog.sh`锛堟妸 tar 鍐欏埌 `/dev/block/sda7` 骞跺洖 bootloader锛?2. **鍒峰叆娴嬭瘯鍚姩**锛歚fastboot flash boot_a <ebba-qsee-diag.img>`銆乣fastboot flash dtbo_b <ebba-min.dtbo_img>`銆乣fastboot erase dtbo_a`銆乣fastboot --set-active=a`銆乣fastboot reboot`銆?3. **helper 鑷姩杩愯**锛堟祴璇?boot 闀滃儚鐨?init hook 鍚姩 `/mnt/vendor/persist/h/adbfix_real.sh`锛夛細鍦?**閲嶅惎 zygote 涔嬪墠** 鍋?bind-mount锛?   - `/vendor/lib64/libgrallocutils.so`   鈫?`persist/hwc/libgrallocutils.align64.so`
   - `/system/lib64/libmeminfo.so`        鈫?`persist/hwc/libmeminfo.noret.so`
   - `/system/framework/org.lineageos.platform.jar` 鈫?`persist/h/lineage-platform.patched.jar`
   - `/vendor/bin/hw/vendor.qti.hardware.display.composer-service` 鈫?`persist/hwc/composer.pad1088`
   - `/system/system_ext/bin/hwservicemanager` 鈫?`persist/hwc/hwservicemanager.patched`
   - 骞舵妸 `/mnt/mesa`锛堜粠 sda7 瑙ｅ嚭锛夐噷鐨?Mesa 搴撳鍒惰繘 `/vendor/lib64/egl`銆乣/vendor/lib/egl` 绛夛紙tmpfs overlay锛?   鍚屾椂 `keyrel` 娓?volume-down 鐘舵€併€佸啓 adb_keys銆佷慨 USB ffs銆侀噸鍚?zygote銆佸彲閫夊惎鍔?gkstub銆?4. **楠岃瘉**锛歨elper 鏃ュ織 `/mnt/vendor/persist/h/helper.log` 鍑虹幇 `bootwait: j=鈥?boot=1`锛?   鎴?stock 鎭㈠鍚庣湅 `getprop sys.boot_completed`銆?5. **鎭㈠ stock**锛歳ecovery 涓?push 10 涓師绐楀彛澶囦唤鍒?`/tmp` 鈫?`sh /tmp/correct_restore.sh` 鈫?`reboot bootloader` 鈫?   `fastboot flash boot_a/boot_b/dtbo_a/dtbo_b`锛堝師鍘傚浠斤級鈫?`fastboot --set-active=b` 鈫?`fastboot reboot`锛?   stock 璧峰悗 `su -c 'sh /data/local/tmp/stock_cleanup_persist.sh'` 娓?persist 娴嬭瘯鏂囦欢銆?
> 娉ㄦ剰锛歚correct_restore.sh` 渚濊禆鐨?10 涓師绐楀彛澶囦唤锛坄out/vendor_fstab_orig_block.bin`銆乣ckwin_0/1.bin` 绛夛級涓嶅湪姝や粨搴擄紝鏉ヨ嚜鏈満瀹屾暣澶囦唤銆?> 娌℃湁杩欎簺澶囦唤涓嶈杩愯 restore 鑴氭湰锛屼篃涓嶈鐢ㄦ棭鏈?`tools/recovery_restore.sh`锛堜細鍐?rawdump锛夈€?
---

## 6. 宸茬煡闄愬埗 / 灏氭湭瀹屾垚

- **鐗╃悊灞忓箷杈撳嚭杩樻病鎵撻€?*锛氱洰鍓?HWC 鏄?QTI composer 鐨?**null display**锛堝亣鏄剧ず锛孏PU 鍚堟垚鍒?client target锛屼絾涓?commit 鍒伴潰鏉匡級銆?  `boot/hwc/probe_v65.out` 璁板綍锛歠b0锛坄msmdrmfb` 1080x2400锛夋瘡甯?`short write 10367952/10444800`锛汥RM `/dev/dri/card1` 鏈?`crtcs=2 connectors=1 encoders=2` 浣?`no usable connector found (want DSI with modes)`銆?  銆屽彲瑙?UI銆嶉渶鍙﹀仛 minimal HWC / fbdev / DRM mirror銆?- **adb 浠?unauthorized**锛歚ro.adb.secure=1`銆乣ro.debuggable=0`锛坲ser build 鍙锛夛紱鍏堣 `persist.adb.secure 0` 鏃犳晥锛沗adb_keys` 鍐欏叆鐨?host 鍏挜涓?host 涓€鑷翠絾浠嶆湭琚帴鍙楋紙寰呮煡锛夈€?- **`screencap` 璺戜笉璧锋潵**锛氭祴璇?system 鐨?`/apex` 鏈寕杞?`com.android.tethering`锛宍libandroid.so` 闇€瑕佺殑 `libcom.android.tethering.connectivity_native.so` 缂哄け锛坔elper 閲?find 涔熸壘涓嶅埌锛夈€傛墍浠ユ病娉曠畝鍗曟埅灞忛獙璇併€?- **涓嶆槸鍙洿鎺ュ埛鍏ョ殑鍐呮牳鍙戝竷**锛氬綋鍓嶆垚鏋滄槸娴嬭瘯 boot 闀滃儚 init hook 鍚姩 helper銆乸ersist 涓婄殑杩愯鏃?bind-mount 琛ヤ竵灞傦紙+ 娴嬭瘯 super windows锛夈€?  瑕佸彉鎴愩€屽彲鍒峰叆鐨勭涓夋柟鍐呮牳銆嶏紝杩橀渶鎶婅繖浜涙敼鍔ㄥ浐鍖栬繘 boot 闀滃儚/vendor ramdisk/绯荤粺鍒嗗尯锛屽苟鍘绘帀璋冭瘯璇婃柇閫昏緫銆?- helper v64/v65 鍦?boot 瀹屾垚鍚庤繕浼氳窇鏃х殑 bounded-dumps 娈碉紙`dd` 鍐欏埌 `/dev/block/sda10`锛宻eek 26624/28672锛夆€斺€斾粠鏈?boot 瀹屾垚鏃朵笉浼氭墽琛岋紝鐜板湪浼氳窇锛涘悗缁簲鍒犻櫎/鏀瑰啓涓轰粎鍐?`/data/local/tmp`銆?- 鍏跺畠鏈獙璇侀」锛歋etupWizard 瀹屾垚銆佽В閿併€佽Е鎽搞€佽渹绐?WiFi銆佹棩甯哥ǔ瀹氭€с€?
---

## 7. 璇佹嵁涓庤缁嗘枃妗?
- `REPORT.md`锛氬畬鏁撮€愯疆鐘舵€佹姤鍛婏紙Round 1鈥?7锛屽惈鏃ュ織鎽樺綍銆佸け璐ュ皾璇曘€佸搱甯岋級銆?- `patches/*/*.md`锛歝omposer-pad銆乤llocator-align銆乵esa-stride銆乻f-pad 鐨勪簩杩涘埗鍒嗘瀽鎶ュ憡銆?- `boot/hwc/probe_v65.out`锛歷65 闈㈡澘/鎴浘鎺㈤拡鍘熷杈撳嚭銆?- `patches/lineage-platform/` 鍐呰剼鏈彲閲嶆柊浠庡師濮?jar 澶嶇幇 patched jar锛堣 `patches/README.md`锛夈€?
---

## 8. 澹版槑

- 浠呯敤浜庝釜浜鸿澶囩爺绌?绉绘锛坆ring-up锛夈€傛墍淇敼鐨?vendor 浜岃繘鍒讹紙composer-service銆乴ibgrallocutils銆乴ibmeminfo锛夊強 Lineage jar 鐨勭増鏉冨綊鍚勮嚜鏉冨埄浜烘墍鏈夛紱琛ヤ竵浠呬负鍏煎鎬х爺绌剁洰鐨勩€?- 涓嶆彁渚涗换浣曟媴淇濓紱鎸夋湰浠撳簱鎿嶄綔瀵艰嚧鏁版嵁涓㈠け/璁惧鎹熷潖椋庨櫓鑷礋銆?- 鏈粨搴撲笉鍖呭惈浠讳綍 token銆佸瘑閽ユ垨绉佹湁鍑嵁銆?