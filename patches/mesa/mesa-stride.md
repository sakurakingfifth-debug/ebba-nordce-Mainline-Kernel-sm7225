# Mesa/freedreno 拒绝未 64B 对齐 stride 的精确位置、可 patch 性评估（Waydroid Mesa 26.0.8 / FD619）

> 子任务：mesa-stride（Round 63 后）。只做本机源码/二进制静态分析；未操作手机，未运行 adb/fastboot，未改 `work\gfx` 原件。
> 目标二进制：`D:\ebba-kernel\work\gfx\waydroid\lib64_libgallium_dri.so`
> 大小 33,558,200 B；sha256 `325467fb91331c89528c9d369400595e4b40733310c28c741121dcf021ce1233`
> 源码比对基线：Mesa **26.0.8**（GitLab tag `mesa-26.0.8`，与日志 `Mesa 26.0.8` 完全一致）＋ Debian Mesa 26.3.2（`sources.debian.org` / orig tar）作交叉验证。

---

## 0. 结论（先看这里）

1. **拒绝点不在 `fd_resource_from_handle` 的 `pitch0 != handle->stride` 那句**（那句对于 a6xx 永远相等，不会失败），也不在 `fd_bo_from_dmabuf` / `drmPrimeFDToHandle`（BO 导入完全不看 stride）。
   真正的检查是 a6xx 的 `layout_resource_for_handle()` → `fdl6_layout_image()` 里对 **explicit layout pitch** 的对齐验证：

   ```c
   // src/freedreno/fdl/fd6_layout.c:212-218 (26.0.8)
   fdl_set_pitchalign(layout, layout->pitchalign + 6);   // explicit linear RGBA8888: 0 + 6 = 6 -> 64 B
   if (explicit_layout) {
      offset = explicit_layout->offset;
      layout->pitch0 = explicit_layout->pitch;            // = handle->stride (bytes)
      if (align(layout->pitch0, 1 << layout->pitchalign) != layout->pitch0)
         return false;
   }
   ```
   - a619：`cpp=4`（RGBA8888）→ `cpp_shift=2`；a6xx `gmem_align_w=16`（`freedreno_devices.py` 中 `A6xxGPUInfo.__init__` 固定 16）；explicit-layout 线性路径 `pitchalign = 0 + 6 = 6` → **64 字节**。
   - 1080 宽 RGBA8888 的 **字节 pitch = 1080×4 = 4320**（`AHardwareBuffer_Desc.stride` 是像素 1080）。`align(4320, 64) = 4352 ≠ 4320` → `fdl6_layout_image` 返回 false → `layout_resource_for_handle` 返回 false → `fd_resource_from_handle` 失败 → `dri_create_image_from_winsys` 返回 NULL → `__DRI_IMAGE_ERROR_BAD_ALLOC` → EGL_BAD_ALLOC 0x3003。与日志逐项吻合。
   - 1088 宽 → 4352 B = 64×68 → 通过。314×99 → 1256 B，`align(1256,64)=1280≠1256` → 同样拒绝（和 Round 63 的 `Failed to create a valid texture [314,99]` 一致）。
2. **二进制 patch 的可行性**：能把“导入被拒”patch 掉（见 §5 的 A/B/C 变体，给出确切 offset/指令），但**无法让 GPU 正确使用 4320 B 的 linear pitch 去做渲染/清除/blit/resolve**：
   - a6xx 的 `RB_MRT_PITCH`、`RB_A2D_DEST_BUFFER_PITCH`、`TPL1_A2D_SRC_TEXTURE_PITCH`、`RB_RESOLVE_SYSTEM_BUFFER_PITCH` 等寄存器字段全部 `shr="6"`（`gen_header.py` 生成的宏直接 `value >> 6`，并 `assert(!(value & 0x3f))`）→ 硬件只能表示 **64 B 粒度**的 pitch。4320>>6 = 67 → 实际编码 67×64 = **4288**，不是 4320；真按 4352（对齐后值）编程又比真实行距多 32 B/行。
   - 唯一能以“字节”表示 pitch 的是 **采样器 TEX 描述符** `PITCH`（bits 7..28，字节；无 shr）。`PITCHALIGN` 只是“mipmap 的最低 pitch，log2(pitchalign/64)”。所以理论上“只采样、不渲染/blit、单 level”的 linear 纹理有可能绕过；但 Mesa 全链路用的是 `fdl_pitch()`（对齐后的值 4352），要让它自洽还得改 pitchalign 之类的多处语义，且 `PITCHALIGN = (uint8_t)(pitchalign-6)` 会回绕成 13/15。**这是未验证的实验，不是一个可交付的修复**。
   - 更关键：SF 的 RenderEngine 虽然主要采样 layer，但**应用窗口 buffer 是作为渲染目标（EGL window surface/RT）由同一个驱动导入的**；`RB_MRT_PITCH` 的 64 B 粒度决定了 1080 宽的应用窗口一样不能渲染。所以“Mesa 端放宽检查”解决不了整条链路。
   - **kernel 不拒绝**：`drivers/gpu/drm/msm/msm_gem_prime.c` 只做 sg_table 导入，`msm_gem_submit` 只用 BO iova；`drmPrimeFDToHandle` 成功是必然。限制完全来自 GPU 寄存器编码（用户态驱动）。
   - **建议**：Mesa patch 路线判定为**不推荐/对 RT 不可行**；正解仍是让 QTI allocator 对所有 GPU 线性 buffer 返回 64 B 对齐的 stride（1080→1088，314→320……）——即 allocator-align 子任务的方向。附带若想验证，只能做只读采样探针（C3/C5 变体）。
3. **⚠️ 顺带发现的探针 bug**：`tools/ahbsweep_probe.c` / `ahbdmabuf_probe.c` 把 `AHardwareBuffer_Desc.stride`（**像素**，1080/1088）直接塞进了 `EGL_DMA_BUF_PLANE0_PITCH_EXT 0x3274`（EGL 规范是**字节**）。所以 v36 里 DMA_BUF 的 “1088 OK” 是假阳性：真的 pitch 应传 1088×4=4352。幸运的是 1088/1024/1280/512 的字节 pitch 也都 64 对齐，**结论方向没变**；但旧 v36 的 EGLImage 是用 1/4 的错误 pitch 建的（`pitch0=1088` < `width*cpp=4352`，fdl6_layout_image 26.0.8 不检查 pitch>=width*cpp，所以能建成功但采样必然错位）。native 路径走 u_gralloc 的 `strideInBytes`（=4352）是正确单位，`native=OK for 1088 / FAIL for 1080` 是真凭据。**以后 EGL_DMA_BUF 探针请传 `desc.stride*4`。** 详见 §8。

---

## 1. 失败链路（源码级）

Waydroid 的 26.0.8 与 Debian 26.3.2 这两段逻辑完全一致（已逐行对比）。

```
Skia/RenderEngine  eglCreateImageKHR(EGL_LINUX_DMA_BUF_EXT) 或 EGL_NATIVE_BUFFER_ANDROID
  → egl_dri2.c:dri2_create_image_dma_buf()                （dri2_from_dma_bufs 传 pitches[]）
    → dri2.c:dri2_from_dma_bufs()                          (frontend/dri/dri2.c:1396 in 26.0.8)
       winsys_handle { type=FD, handle=fd, stride=strides[i], offset, format, modifier }
       → dri_create_image_from_winsys()                    (dri2.c:685)
           format_and_modifier_supported(... RENDER_TARGET/SAMPLER ...) → tex_usage
           templ.bind = tex_usage | bind;  templ.width0/height0; templ.last_level=0
           → pscreen->resource_from_handle()               (dri2.c:858/880)
             = fd_resource_from_handle()                   (bin: 0x1a0c62c)
                → fd_screen_bo_from_handle() → fd_bo_from_dmabuf() → drmPrimeFDToHandle()
                  + fd_bo_from_dmabuf_drm(): lseek(fd,SEEK_END) 得到 dmabuf size，无 stride 检查
                → rsc->internal_format = tmpl->format 等（0xb0 处）
                → screen->layout_resource_for_handle(rsc, handle)   // bin: ldr x8,[x20,#0xdb8]; blr x8 @0x1a0c718
                  = fd6_layout_resource_for_handle()       (bin: 0x1a680a4)
                     switch(handle->modifier) { LINEAR/INVALID → layout_resource_for_handle(rsc,handle,ubwc=false,TILE6_LINEAR) }
                     = layout_resource_for_handle()        (bin: 0x1a682d0，static helper，由 wrapper 在 0x1a68194 bl 调用)
                        fdl_explicit_layout { offset=handle->offset, pitch=handle->stride }
                        → fdl6_layout_image(layout, info, params, &explicit_layout)   // bin: 0x1b52074
                            …… fdl_set_pitchalign(layout, pitchalign+6) → pitchalign=6
                            …… layout->pitch0 = explicit->pitch
                            if (align(pitch0, 1<<pitchalign) != pitch0) return false;  ← **就是这里**
                        → 若成功：if (layout.size > fd_bo_size(bo)) 报 invalid size 并 false
                → 回到 fd_resource_from_handle：
                   if (rsc->layout.pitch0 != handle->stride) → “invalid pitch” → fail
                      （a6xx 路径 pitch0 就是 handle->stride，这句永远通过，不是失败点）
                   if (screen->ro) …；rsc->valid=true；return prsc
  → 任何一处 false ⇒ dri_create_image_from_winsys 返回 NULL ⇒ __DRI_IMAGE_ERROR_BAD_ALLOC(0x3003)
```

### 1.1 源码位置（26.0.8）

- `src/gallium/drivers/freedreno/a6xx/fd6_resource.cc:276-309` `layout_resource_for_handle()`；`:294` 调 `fdl6_layout_image(...,&l)`；`:311-338` `fd6_layout_resource_for_handle()`；`:367` `screen->layout_resource_for_handle = fd6_layout_resource_for_handle;`
- `src/freedreno/fdl/fd6_layout.c:180-219`：linear 分支 `pitchalign=0`（explicit 时不再置 `cpp_shift`，见 `:198-199`）→ `:212 fdl_set_pitchalign(layout, layout->pitchalign + 6)` → `:217` 对齐判断。
- `src/freedreno/fdl/freedreno_layout.h` `fdl_pitch() = align(u_minify(layout->pitch0, level), 1 << layout->pitchalign)`；`fdl_create_image...` 里 `fdl_set_pitchalign()` 会 `pitch0 = align(nblocksx*cpp, 1<<pitchalign)`。
- `src/gallium/drivers/freedreno/freedreno_resource.c:1495-1556` `fd_resource_from_handle()`：`:1527-1531` 调 layout 并报 `layout failed for`（只在 `FD_DBG(LAYOUT)` 时 `mesa_loge`），`:1533-1538` `invalid pitch` 检查；`:1776-1802` `fd_resource_screen_init()` 设置 `resource_from_handle` 与（非 a6xx 用的）默认 `layout_resource_for_handle`。
- 另有一个**通用/老代**的 `fd_layout_resource_for_handle()`（`freedreno_resource.c:1647-1695`，就是有 `invalid pitch`、`pitchalign = fdl_cpp_shift + util_logbase2(gmem_align_w)`、`MAX2(...,6/5)`、`fd_resource_pitch != pitch0` 的那个）。**a619 上它不会被调用**（a6xx 的 `fd6_screen_init` 把指针覆盖成了 `fd6_layout_resource_for_handle`）。它里面的公式 `2 + log2(16) = 6` 与我们实测的 64 B 一致，但失败日志（`layout failed for`）来自 a6xx 的 `layout_resource_for_handle` → `fdl6_layout_image`，不是这里。
- `src/freedreno/common/freedreno_devices.py`：`GPUId(619)` 属 `A6xxGPUInfo`，其 `__init__` 硬编码 `gmem_align_w = 16, gmem_align_h = 4`（a6xx 全系）；`fd_dev_info.gmem_align_w` 因此=16 → `log2=4`，`cpp_shift=2` → max(6, 2+4)=6 → 64 B。

### 1.2 数值推演（与日志对照）

| 缓冲区 | AHardwareBuffer stride(px) | **字节 pitch** | pitchalign | align( pitch, 64 ) | 结果 |
|---|---:|---:|---:|---:|---|
| client target 1088×1920 RGBA8888 | 1088 | 4352 = 64×68 | 6 | 4352 | 通过；layout.size=1920×4352=8,355,840 = BO size |
| QTI 1080×1920 RGBA8888 | 1080 | **4320** = 64×67.5 | 6 | **4352 ≠ 4320** | `layout_resource_for_handle` false → BAD_ALLOC |
| 314×99 RGBA8888 layer | 314 | **1256** = 8×157 | 6 | **1280 ≠ 1256** | 同上（SF `Failed to create a valid texture [314,99]`） |
| 1024×1920 / 1280×720 / 1024×768 / 512×512 | 1024/1280/512 | 4096/5120/4096/2048 | 6 | 自身 | 全通过（都是 64 的倍数） |

`295` 行那个 `AHardwareBuffer_Desc.stride` 的单位问题见 §8；以上“字节 pitch”是 native 路径（u_gralloc `strideInBytes`）的真实值，也是 EGL_DMA_BUF 探针**本应**传的值。

### 1.3 若跳过对齐检查，紧接着还会失败：size 检查

`fdl6_layout_image` 在算 `layout->size` 时用的是 `fdl_pitch(layout,level) = align(pitch0,64)`：

- 1080：`slice[0].size0 = 1920 × 4352 = 8,355,840`；而 dmabuf/BO size（QTI private handle 的 size 字段日志里是 `8294400 = 1080×1920×4`，4096 对齐正好整除）→ **8,355,840 > 8,294,400**（多 61,440 B）→ `layout_resource_for_handle` 里的 `if (rsc->layout.size > fd_bo_size(rsc->bo))` 失败（日志 `invalid size (8355840 vs 8294400)`）。
- 314×99：`nblocksy=99` 会被 `align(nblocksy,4)=100`（`fd6_layout.c:276-277` 的 16×4 过取保护）→ `size = 100 × 1280 = 128,000`；BO≈`ceil(1256×99/4096)×4096 = 126,976` → 也会 `invalid size`。
- 1088：`1920 × 4352 = 8,355,840` = BO size（`4352×1920`）→ 相等，通过。

即：单 patch 对齐检查，**1080 仍会因 size 检查失败**（除非 QTI BO 恰好有 ≥61,440 B 余量；从 handle 的 size 字段看没有——`8294400` 应即 buffer size，dmabuf 的 `lseek(SEEK_END)` 值需真机/日志核实；patch A 后用 `FD_MESA_DEBUG=layout` 看 `invalid size (8355840 vs ?)` 即可拿到确数）。

---

## 2. 二进制定位（Waydroid Mesa 26.0.8 `lib64_libgallium_dri.so`, AArch64）

该 `.so` **只有 `.dynsym`、没有 `.symtab`/`.gnu_debugdata`**（ELF64，27 个 section，`.text` 0xc79000–0x1eb5e84），所以靠字符串 xref、`.eh_frame` FDE、调用/指针引用定位。文件偏移==虚拟地址（`.rodata`/`.text` 均如此；`.data` 差 0x1000）。

| 符号/角色（自命名） | 地址范围 | 定位依据 |
|---|---|---|
| `fd_resource_from_handle` | **0x1a0c62c–0x1a0c9e0** | FDE `01a0c62c...01a0c9e0`；引用 `handle import failed`(0x11d7b5→add@0x1a0c8ec)、`layout failed`(0x86edf→0x1a0c9bc)、`invalid pitch`(0x9fb75→0x1a0c938) |
| `fd6_layout_resource_for_handle` | **0x1a680a4–0x1a68274** | 读 `handle->modifier`(0x28) 分 4 支；`bl 0x1a682d0` @0x1a68194；被 3 个 init 片段把地址写入 `[x0+0xdb8]`（0x1a67c4c..0x1a67c64、0x1a67c74..、0x1a67c9c..；同时写 `[x0+0xda8]`、`[x0+0xdc0]`） |
| `layout_resource_for_handle`（a6xx static） | **0x1a682d0–0x1a685c8** | FDE；0x1a6839c `bl 0x1b52074`；引用 `layout failed for`(0x86edf→0x1a684dc)、`invalid size`(0xd2005→0x1a68564)、`cannot do ubwc`(0x3288e→0x1a684fc) |
| `fdl6_layout_image` | **0x1b52074–0x1b52a64** | FDE `01b52074...01b52a64`；被 `layout_resource_for_handle` 调；内部实现与 26.0.8 `fd6_layout.c` 逐句对应 |
| `dri2_from_dma_bufs`（导出符号） | **0xc7f5dc**（size 4076） | `.dynsym` GLOBAL FUNC；最终经 `pscreen->resource_from_handle` 间接调到上面 |

### 2.1 `fd_resource_from_handle` 的关键指令（0x1a0c62c）

```
1a0c654  bl 0x1a0da30           ; alloc_resource_struct(pscreen, tmpl) → x19 = rsc
...
1a0c690  mov x0,x20; mov x1,x22; bl 0x1a01adc   ; fd_screen_bo_from_handle(pscreen, handle)
1a0c6ec.. (失败→"handle import failed")
1a0c6d4  ldrb w8,[x21,#0x4e]   ; tmpl->target == PIPE_BUFFER ? 
1a0c6d8  cbnz w8,0x1a0c718     ; 非 buffer（纹理）→ 调 layout_resource_for_handle
1a0c718  ldr x8,[x20,#0xdb8]   ; screen->layout_resource_for_handle  == 0x1a680a4
1a0c724  blr x8
1a0c728  tbz w0,#0,0x1a0c79c   ; 返回 false → 走 "layout failed for" 日志 → destroy → NULL
1a0c72c  ldr w23,[x19,#0x1a8]  ; rsc->layout.pitch0 (layout@rsc+0xb8, pitch0@+0xf0)
1a0c730  ldr w22,[x22,#0x10]   ; handle->stride
1a0c734  cmp w23,w22
1a0c738  b.ne 0x1a0c770       ; "invalid pitch (%u vs %u)" → fail（a6xx 路径不会走到）
...  0x1a0c754  rsc->valid = true; 0x1a0c7b4 return x19
```

### 2.2 `layout_resource_for_handle`（a6xx）的 size 检查（0x1a682d0）

```
1a68300  ldr w8,[x1,#0x1c]      ; handle->offset? (显式布局的 offset)
1a68304  ldr w9,[x1,#0x10]      ; handle->stride
1a6830c  stp w8,w9,[x29,#-0x10] ; 栈上 fdl_explicit_layout { offset, pitch }
...
1a68398  bl 0x1b52074           ; fdl6_layout_image(layout, screen->info, &params, &explicit_layout)
1a683a0  tbz w0,#0,0x1a683fc    ; false → "layout failed for" → return false
1a683a4  ldr x0,[x19,#0xa8]     ; rsc->bo
1a683a8  ldr x20,[x19,#0x1e8]   ; rsc->layout.size  (layout@0xb8 + size@0x130)
1a683ac  bl 0x14215ac           ; fd_bo_size(bo) → w0 (lseek 得到的 dmabuf size)
1a683b0  cmp x20,w0,uxtw
1a683b4  b.ls 0x1a6846c         ; layout.size <= bo_size → return true（w0=1）
1a683b8..                       ; 否则走 "invalid size (%lu vs %u)" 日志 → return false
```

### 2.3 `fdl6_layout_image` 的 explicit pitch 检查（0x1b52074 内，0x1b52530 起）

```
1b524b8  mov w8,wzr                     ; cpp<5 分支（RGBA8888 cpp=4 → 这里）
1b524bc  cbnz x25,0x1b5246c             ; explicit_layout != NULL → w19=1  (w19=w27 分组参数)
1b524c0  ...                            ; (explicit_layout==NULL 时 pitchalign=cpp_shift)
1b524cc  and w22,w8,#0xff               ; w22 = 0
1b524d0  mov x8,x20
1b524d4  ldr w0,[x20,#0x128]            ; layout->format
1b524d8  add w20,w22,#0x6               ; ★ w20 = pitchalign = 0+6 = 6   (编码 0x11001ad4)
1b524dc ...
1b52514  ldrb w9,[x1,#0x109]            ; layout->cpp (=4)
1b52518  strb w20,[x1,#0x13c]           ; layout->pitchalign = 6
...
1b5252c  str w8,[x1,#0xf0]              ; 先按 fdl_set_pitchalign 算出 pitch0 = align(1080*4,64)=4352
1b52530  cbz x25,0x1b52568              ; explicit_layout == NULL 跳过
1b52534  ldp w11,w8,[x25]               ; w11=explicit_layout->offset, w8=explicit_layout->pitch (=4320)
1b52538  mov w9,#1
1b52540  lsl w9,w9,w20                  ; 1 << 6 = 64
1b52544  add w10,w9,w8                  ; +4320+64
1b52548  neg w9,w9
1b5254c  sub w10,w10,#1
1b52550  stur w11,[x29,#-0x1c]
1b52554  and w9,w10,w9                  ; align(4320,64) = 4352
1b52558  str w8,[x1,#0xf0]              ; layout->pitch0 = 4320  ← 覆盖
1b5255c  cmp w9,w8                      ; 4352 vs 4320
1b52560  b.eq 0x1b5256c                 ; ★ 0x54000060：相等才通过（1080：不相等，不跳）
1b52564  b    0x1b52a30                 ; ★ 0x14000133 → 函数尾声（w0 保持 0）→ return false
1b52568  stur wzr,[x29,#-0x1c]          ; 通过后继续算 size（用 fdl_pitch=4352 → 8,355,840）
...
1b52a24  mov w0,#1                      ; 成功路径
1b52a30  ... epilogue ... ret
```

原始指令字（用于 patch 校验）：`0x1b52560=0x54000060`、`0x1b52564=0x14000133`、`0x1b5255c=0x6b08013f`、`0x1b524d8=0x11001ad4`、`0x1a683b0=0xeb20429f`、`0x1a683b4=0x540005c9`、`0x1a6846c=0x52800020`（mov w0,#1）。

### 2.4 旁证（`FD_MESA_DEBUG=layout` 可让日志自己说出失败点）

`freedreno_util.h:95` `#define FD_DBG(category) (fd_mesa_debug & FD_DBG_##category)`，`FD_DBG_LAYOUT=BIT(26)`；`freedreno_screen.c:89` 用 `DEBUG_GET_ONCE_FLAGS_OPTION(fd_mesa_debug,"FD_MESA_DEBUG",fd_debug_options,0)` 解析，`fd_debug_options` 里有 `{"layout",FD_DBG_LAYOUT,"Dump resource layouts"}`。**在探针环境里 `export FD_MESA_DEBUG=layout` 再复跑**，logcat（tag MESA）会出现：
- 未 patch、native 1080：`layout failed for: %p: target=..., format=..., 1080x1920x1, ...`
- 只 patch A 后：`invalid size (8355840 vs 8294400) for: ...`
这可以实测确认上述推演（不需要改任何二进制）。

---

## 3. 硬件/内核约束证据：为什么不能真的“接受 4320 B pitch”

### 3.1 渲染/Blit 的 pitch 寄存器是 64 B 粒度（`shr=6`）

26.0.8 的 `src/freedreno/registers/adreno/a6xx.xml`（与 26.3.2 相同）：

| 行 | 定义 | 用途 |
|---:|---|---|
| 2412 | `<reg32 offset="0x3" name="PITCH" shr="6" high="15" .../>`（`RB_MRT[8]` 数组内，offset 0x8820+8i） | 颜色渲染目标行 pitch |
| 2413 | `<reg32 offset="0x4" name="ARRAY_PITCH" shr="6" high="28" .../>` | 层间距 |
| 2785 | `<reg32 offset="0x8c1a" name="RB_A2D_DEST_BUFFER_PITCH" low="0" high="15" shr="6" .../>` | A2D blit 目标 pitch |
| 2788 | `RB_A2D_DEST_BUFFER_PITCH_1 ... shr="6"` | 第 2 plane |
| 4471 | `TPL1_A2D_SRC_TEXTURE_PITCH variants="A6XX"`（其中 `PITCH ... low="9" high="23" shr="6"`） | A2D blit 源 pitch |
| 4494 | `TPL1_A2D_SRC_TEXTURE_PITCH_1 ... shr="6"` | 第 2 plane |
| 还有 | `RB_RESOLVE_SYSTEM_BUFFER_PITCH`、`RB_DEPTH_BUFFER_PITCH`、`RB_STENCIL_BUFFER_PITCH`、`GRAS_LRZ_BUFFER_PITCH` 等 | resolve/depth/LRZ（均 shr=6） |

`src/freedreno/registers/gen_header.py`：字段 `shr>0` 时生成 `val = "(val >> shr)"` 且 `assert(!(val & ((1<<shr)-1)))`，再 `(val << SHIFT) & MASK`。即：
- `RB_MRT_PITCH(i, 4320)` 在 release（无 assert）会编码 `4320>>6=67` → 硬件读到 67×64=**4288**（每行错 32 B）；有 assert 的构建会直接命中 `assert(!(val & 0x3f))`。
- 若喂 4352（对齐后）：67→68 → 4352 —— 但真实 buffer 行距是 4320，于是每行多 32 B，越界。

Mesa 真正下发这些寄存器的地方（26.0.8）：
- `fd6_gmem.cc:79` `stride = fd_resource_pitch(rsc, psurf->level);` → `:97 crb.add(A6XX_RB_MRT_PITCH(i, stride));`（还有 depth/stencil/resolve 的 `RB_*_PITCH`，如 `:137,:1486`）
- `fd6_blitter.cc:584 ncrb.add(A6XX_RB_A2D_DEST_BUFFER_PITCH(pitch));`、`:636 ncrb.add(TPL1_A2D_SRC_TEXTURE_PITCH(CHIP, .pitch = pitch));`（pitch 均来自 `fd_resource_pitch()`，见 `:554/:612` 附近）
- 另有 `fd_resource_from_handle` 里的 `pitch0 != handle->stride`（不会到）。

→ **结论**：1080 宽线性 RGBA8888 的 buffer 不可能作为 a6xx **渲染目标 / blit 源或目标 / resolve 目标 / depth-stencil / LRZ** 使用，跟 Mesa 检不检查无关，是寄存器字段编码的硬限制。（也解释了 Android 侧为什么通常要求 GPU buffer 64B 对齐 stride。）

### 3.2 采样器描述符：唯一字节粒度的 PITCH（但只是“可能”）

`src/freedreno/registers/adreno/a6xx_descriptors.xml`（26.0.8）：
```
84: <!-- minimum pitch (for mipmap levels): log2(pitchalign / 64) -->
85: <bitfield name="PITCHALIGN" low="0" high="3" type="uint"/>
87: <bitfield name="PITCH" low="7" high="28" type="uint"/>    <!-- "Pitch in bytes (so actually stride)"，无 shr -->
```
`fd6_view.cc:199 uint32_t pitch = fdl_pitch(layout, args->base_miplevel);` → `:255 A6XX_TEX_CONST_2_PITCHALIGN(layout->pitchalign - 6) | :256 A6XX_TEX_CONST_2_PITCH(pitch) | ...`

- 若 pitch0=4320 且 pitchalign=5（32 B）→ `fdl_pitch()=4320`，`PITCH` 字段=4320 可编码，单 level 的采样**或许**可用（PITCHALIGN 的语义是 mip 最低 pitch；0 即 64 B）。
- 但 `A6XX_TEX_CONST_2_PITCHALIGN(layout->pitchalign - 6)` 在 `pitchalign=5` 时是 `(uint8_t)5 - 6`→int −1→`(uint32_t)(−1) & 0xf = 15`；`pitchalign=3` → `(−3)&0xf=13`。这个回绕值是否会伤到 LOD0 未知（若 HW 将其当作最低 pitch 限制/用于 mip 计算，可能直接错误）。
- Mesa 没有任何“只采样、不渲染”的导入语义；`dri_create_image_from_winsys` 对线性 AB24 会同时把 `PIPE_BIND_RENDER_TARGET | PIPE_BIND_SAMPLER_VIEW` 放进 `templ.bind`（`format_and_modifier_supported` 两者都 true），所以即使我们想声明“sample-only”，上层也把它当 RT 可用。
- 另外即使采样能跑，**应用窗口的 EGL window surface 同样要当 RT 用**（`eglCreateWindowSurface`→`droid_create_image_from_native_buffer`→`dri2_from_dma_bufs`→同一检查；就算 C 变体让导入成功，渲染时 `RB_MRT_PITCH` 仍是 64B 粒度 → 错行）。所以采样-only hack 只够验证“SF 能不能把 314×99 layer 当纹理贴出来”，不能完成启动。

### 3.3 内核/PRIME 不限制

本地 `D:\ebba-kernel\src\linux-6.12.121\drivers\gpu\drm\msm\msm_gem_prime.c`：`msm_gem_prime_import_sg_table()` 只把 dma-buf 的 sg_table 包成 `msm_gem_object`；`drivers/gpu/drm/msm/msm_gem.c`/`msm_gem_submit.c` 没有 stride/pitch 检查（只有 fbdev 的 `msm_fb.c` 用 pitch，与本路径无关）。GPU 页表按 4KB 页映射，行跨页完全合法；mmap/submit 不会拒绝。**限制在用户态 GPU 寄存器编码**（与 `drmPrimeFDToHandle` 成功一致）。

### 3.4 旁证（上游意图）

- Mesa commit `freedreno/a5xx+a6xx: fix LRZ pitch alignment`（fa52ff85）："Both RB_2D_DST_SIZE.PITCH (a6xx) and RB_MRT[n].PITCH (a5xx) need alignment to 64."（[链接](https://gitlab.freedesktop.org/panfrost/mesa/-/commit/fa52ff856dd055307489428d3e4405b293be3de2)）
- Mesa commit `freedreno/a6xx: FETCHSIZE is PITCHALIGN`（3a9ab3b6）："FETCHSIZE is actually a 'minimum pitch' or 'pitchalign' value that's relevant for mipmaps. The 0 value means 64-bytes. … will make it possible to use less alignment on linear formats."（说明 sample 侧 PITCH 是字节、PITCHALIGN 只关 mip；[链接](https://chromium.journaldev.googlesource.com/chromiumos/third_party/mesa/+/3a9ab3b6e96ee37a89a99dc6a825022cdd4b7c35)）
- 类比 Panfrost commit `panfrost: Require 64-byte alignment on imports`（57e8d21f）：未对齐 stride 以前能导入但 "resulted in an imprecise fault from the GPU" —— 说明“放宽导入检查”在硬件吃不下时是 latent fault。

---

## 4. 二进制 patch 方案（已生成文件，仅供隔离实验）

脚本：`D:\ebba-kernel\work\ahb\mesa\patch_mesa_stride.py`
输出：`D:\ebba-kernel\work\ahb\mesa\out\lib64_libgallium_dri.<variant>.so`
原文件校验：size 33,558,200 / sha256 `325467fb…1233`（脚本会校验原指令字再改）。

| 变体 | offset: 原→新（u32） | 效果与预期 |
|---|---|---|
| **A** `skip-align-check` | `0x1b52560: 0x54000060 → 0x14000003`（`b.eq 0x1b5256c`→`b 0x1b5256c`） | 强制通过 `align(pitch0,64)==pitch0`。pitch0=4320、pitchalign=6。**接下来会在 size 检查失败**（`layout.size=8,355,840 > BO 8,294,400`→`invalid size`）→ 仍是 BAD_ALLOC。用 `FD_MESA_DEBUG=layout` 可看到日志确认。**用途：证实推演 / 排除“只是对齐检查”的误解。** sha256 `ac6696e2…66c4` |
| **B** `force` = A + `force-size-pass` | 再 `0x1a683b4: 0x540005c9 → 0x1400002e`（`b.ls 0x1a6846c`→`b 0x1a6846c`） | 导入会“成功”返回资源，但 layout pitch 仍 4352（`fdl_pitch`），真实行距 4320 → 采样错行；渲染按 4352 写（每行多 32 B，最多越界 61,440 B / 15 页）→ 花屏、GPU fault/踩邻近 buffer。**危险，别接 SF/长期跑。** sha256 `24b222da…6e03` |
| **C5** `pitchalign-5` | `0x1b524d8: 0x11001ad4 → 0x110016d4`（`add w20,w22,#6`→`#5`） | 对 explicit-layout 导入统一把 pitchalign 从 6 降到 5（32 B）。4320 过对齐检查、`fdl_pitch`=4320、`layout.size=4320×1920=8,294,400`=BO → **无需 A/B 即可导入**。PITCHALIGN 变成 15（见 §3.2）。只对 pitch%32==0 的（如 1080）有效；314→1256 不行。sha256 `2cb1b7aa…4eeb` |
| **C3** `pitchalign-3` | `0x1b524d8: 0x11001ad4 → 0x11000ed4`（`add w20,w22,#6`→`#3`） | pitchalign=3（8 B）。4320 与 1256 都过对齐检查；`fdl_pitch`=原 pitch；size=raw stride×h（314×99 时 100×1256=125,600 是否 ≤ BO(≈126,976) 待真机确认）→ 可能让 1080/314 的 EGLImage 创建成功。**仅采样实验；RT/blit pitch 被截断/错行，PITCHALIGN 回绕=13。** sha256 `bd16eea9…d027` |

变体对应代码语义（26.0.8 源码）：
- A = 把 `fd6_layout.c:217-218` 的 `return false` 去掉（等价于“总是接受”）；不动 `pitchalign=6`。
- B = 再删 `fd6_resource.cc:300-303` 的 `if (rsc->layout.size > fd_bo_size(rsc->bo)) return false`。
- C5/C3 = 把 `fd6_layout.c:212` 的 `layout->pitchalign + 6` 改成 `+5`/`+3`（对**所有** explicit-layout 导入生效，包括原本正常的 1088 client target；其 pitch 4352 在两种 patch 下 `fdl_pitch` 仍=4352，layout.size 不变，但 PITCHALIGN 从 0 变 15/13 —— **有把原本 OK 的路径也弄坏的风险**）。

**如何安全试用 C3（可选，仅探针）**：
1. 先 `FD_MESA_DEBUG=layout` 跑原版确认 log 是 `layout failed for ... 1080x1920 ...`（和 `314x99` 的同类 log）。
2. bind-mount 替换 `libgallium_dri.so` 前先备份；只跑一个 **只读采样** 的探针（EGLImage+glTexImage/采样/readPixels），不要起 SF/system_server。
3. 检查：1080 图能创建 EGLImage；采样 readPixels 是否与 CPU 参照一致（验证 PITCH=4320 真被硬件接受）；注意 readPixels/clear 等 GL 操作可能触发 blit/RT 路径而出错。
4. 无论结果如何：应用窗口 RT 路径仍不可用（RB_MRT_PITCH 64B 语义），**不要把它当作启动修复**。

建议：**不采用 Mesa patch**；把它作为最后手段/科学验证。真正修复应来自 allocator（qti gralloc 对 linear 输出 64B 对齐 stride，或让 width 对齐 32/64 px、或启用 UBWC/tiled）——见 `work/ahb/allocator-align.md`。

---

## 5. 其它“导入方式”逐项评估（均不可绕过）

| 路线 | 结论 |
|---|---|
| `__DRI_IMAGE_PRIME_LINEAR_BUFFER` → `PIPE_BIND_PRIME_BLIT_DST` | `dri2.c:1336-1337` 会把它变成 bind flag；但全 Mesa 只有 iris/radeonsi 用这个 flag（grep 结果）——**freedreno 完全不看 bind**，仍走同一 layout 检查。且 `eglCreateImageKHR(EGL_LINUX_DMA_BUF_EXT)` 这条 EGL 路径根本不传 dri_flags（`dri2_create_image_dma_buf` 的 flags 只有 0/`__DRI_IMAGE_PROTECTED_CONTENT_FLAG`，见 `egl_dri2.c:2484-2494`）；只有 DRI3 loader（`loader_dri3_helper.c:1621`）等 DRI 客户端会传。Skia 无法传。**无效**。 |
| 换 `DRM_FORMAT_MOD_QCOM_TILED3` / `QCOM_COMPRESSED`(UBWC) | 数据本身是 linear，按 tiled 解释是错的；且显式 tiled 的 pitchalign 是 `cpp_shift+6`（4bpp→8=256 B，26.0.8 `fd6_layout.c:78-92`），4320 连 256 都不对齐；UBWC 还查 `can_do_ubwc`/format。**无效**。 |
| `DRM_FORMAT_MOD_INVALID`（no modifier） | `fd6_layout_resource_for_handle` 先 `fd_bo_get_metadata` 取 modifier，取不到仍是 INVALID → 同样走 linear + 同一检查。**无效**。 |
| 换 fourcc（R8/RGBA16F/…）以改变 cpp/对齐要求 | `pitchalign ≥ 6`（64 B）对所有 cpp≤4；cpp=8 时 `3+4=7`→128 B；4320 都不是 64/128 的倍数。**无效**。 |
| `fd_bo_from_dmabuf` / `fd_screen_bo_from_handle` 直接包 BO | 只是 `fd_screen_bo_from_handle` 的底层（`fd_bo_from_dmabuf` 仅 `drmPrimeFDToHandle`+`lseek`+`import_bo_from_handle`，无 stride 语义）。Mesa 没有对外“raw BO 包装成 pipe_resource”的接口；`resource_from_handle` 是唯一入口且必走 layout 检查。**无效**。 |
| `GL_EXT_memory_object` / `fd_resource_from_memobj` / `fd_memobj_create_from_handle` | memobj import 之后仍要 `fd_resource_from_memobj`：按 `fd_resource_allocate_and_resolve` 新分配**对齐后的** layout（`modifiers` 取自 BO metadata 或 `PIPE_BIND_LINEAR`），并检查 `bo_size >= size`。它不是把任意 stride 的 BO 直接当纹理。且 AHB 无法走这条 EGL 入口。**无效**。 |
| `PIPE_BIND_PRIME_BLIT_DST` + “PRIME blit” 语义（先用 blit 拷到对齐纹理再采样） | freedreno 没有实现这类“import 成 blit-only 目标、驱动内部拷贝”的逻辑（只有 iris/radeonsi 有）。没有可用的绕过。**需自行加代码，不是 patch**。 |
| 让应用/Skia 不用 GPU 直接导入：CPU 读回后 `glTexImage2D` 上传（`GL_UNPACK_ROW_LENGTH=px stride`）或软件合成 | 数据模型上可行（绕过 GPU 对源 buffer 的 pitch 要求）；但需要改 SF/RenderEngine/HWUI 行为，性能/改动大。**不是 Mesa 一行 patch**。 |
| 修改 QTI allocator，让 linear buffer 的 stride 对齐 64 B（width 1080→stride 1088 / 314→320），或让它用 UBWC/tiled 布局 | **正解，推荐**。见 allocator-align 子智能报告。1088 的 native/DMA_BUF 导入已实测成功（前提：DMA_BUF 探针要传字节 pitch 4352）。 |

---

## 6. 给 lead 的建议（按优先级）

1. **主攻 allocator**：把 1080/314 等 linear GPU buffer 的 stride 变成 64B 对齐（最省事是让 `GetAlignedWidthAndHeight`/gralloc 的 linear 路径也 `ALIGN(width, 32)` 或 64）。一旦 stride=1088/320，Mesa 原样通过。若可行，这是完整修复（bit 级不用碰 Mesa）。
2. 若要看 Mesa 侧证据：`FD_MESA_DEBUG=layout` 复跑 `ahbsweep`（先修 pitch 单位），期待 `layout failed for: ... 1080x1920 ...`。这条日志就能确证我给的失败点。
3. 修 `tools/ahbsweep_probe.c` / `ahbdmabuf_probe.c`：`0x3274` 传 `(int)(desc.stride * 4)`（AB24 4 字节/px；其他 fourcc 按 bpp；可用 `desc.format` 判定）。重跑 1080/1088/314×99。预期：1088→4352 通过；1080→4320 仍 BAD_ALLOC；314→1256 仍 BAD_ALLOC。（旧 `native=OK 1088 / FAIL 1080` 结论不变。）
4. 可选的验证实验：只在探针里试 C3（或 C5 只测 1080），确认“采样-only 能不能工作”。不要把它接入 SF/system_server；`B` 变体不做任何超出一次性 import 测试的用途。
5. 结论：**不建议继续投入 Mesa patch 让它接受 1080 linear-stride**；即使导入成功，RT/blit 的硬件 64 B pitch 编码决定了无法正常合成/渲染。请把精力放在 allocator（或让 framework 以 1088 等对齐宽度分配）。

---

## 7. 复现分析与文件清单（均在 `D:\ebba-kernel\work\ahb\` 下）

| 路径 | 内容 |
|---|---|
| `mesa-stride.md` | 本报告 |
| `mesa\patch_mesa_stride.py` | patch 脚本（A/B/C5/C3；校验原 sha256/原指令字；`list` / `apply`） |
| `mesa\out\lib64_libgallium_dri.A_skipalign.so` | 变体 A，sha256 `ac6696e2f2f6664c25b5292a1253abf2cbb4d67ffba43289fc84ba78fefb66c4` |
| `mesa\out\lib64_libgallium_dri.B_force.so` | 变体 B，sha256 `24b222da38725584e4d5deca42a0748696de27f72474bbbb8ebd98f8cd146e03` |
| `mesa\out\lib64_libgallium_dri.C5_pitchalign5.so` | 变体 C5，sha256 `2cb1b7aaa759767a0e1a25b4c5cbc63086e996134299fa728ee36759079a4eeb` |
| `mesa\out\lib64_libgallium_dri.C3_pitchalign3.so` | 变体 C3，sha256 `bd16eea9c7ed03a70701fa9121028dd1579c08454df1ce7f68f96d3555b4d027` |
| `mesa\find_xrefs.py` | 扫 `.text` 的 ADRP+ADD，找 `invalid pitch`(0x9fb75)、`layout failed`(0x86edf)、`handle import failed`(0x11d7b5) 的 xref（→ 0x1a0c938 / 0x1a0c9bc+0x1a684dc / 0x1a0c8ec） |
| `mesa\find_callers.py` | 扫 BL 调用者（layout_resource_for_handle←0x1a68194；fdl6_layout_image←…） |
| `mesa\find_ptr_ref.py` | 找 `fd6_layout_resource_for_handle`(0x1a680a4) 的 adrp/add 引用 → 0x1a67c4c/74/9c（写入 `[x0+0xdb8]` 的 screen init 片段） |
| `mesa\scan_db8*.py`、`raw*.py`、`dump_more.py`、`chkstr*.py` | 结构体偏移/指令字探查辅助 |
| `mesa\eh_frame.txt` | `llvm-dwarfdump --eh-frame` 全量（34 MB，用于 FDE 函数范围） |
| `mesa\full_disasm.txt` | `llvm-objdump -d` 全量（~400 MB；可删） |
| `mesa\src2608\*` | **Mesa 26.0.8** 源码（GitLab API `projects/mesa%2Fmesa/repository/files/.../raw?ref=mesa-26.0.8`）：`freedreno_resource.c/h`、`fd6_resource.cc`、`fd6_layout.c`、`fd6_view.cc`、`fd6_gmem.cc`、`fd6_blitter.cc`、`fd6_texture.cc`、`dri2.c`、`freedreno_layout.c/h`、`freedreno_devices.py`、`a6xx.xml`、`a6xx_descriptors.xml` 等 |
| `mesa\src\*` | Debian 26.3.2 的 freedreno 源码（对照用） |
| `mesa\mesa-26.3.2\` | 解压的 Debian orig 源码树（部分点文件因 Windows 路径失败，不影响 `src/`） |
| `mesa\mesa_26.3.2.orig.tar.xz` | 91.7 MB 原包（可删） |
| `work\ahb\egl_dri2.c`、`mesa_platform_android.c`、`src_util_u_gralloc_u_gralloc_imapper4_api.cpp` | 之前已有的 EGL/u_gralloc 源码（本报告引用了 2484-2494、u_gralloc `strideInBytes`） |

工具：NDK 29 `llvm-objdump/llvm-readelf/llvm-dwarfdump`、`llvm-objdump --no-show-raw-insn -d`、自写 Python（ELF section/FDE 解析、ADRP xref）。

---

## 8. 附：探针 EGL_DMA_BUF pitch 单位 bug（重要更正）

- `AHardwareBuffer_Desc.stride` 文档（NDK `hardware_buffer.h:379`）：`Row stride in pixels`。日志 `stride=1080`/`1088` 都是**像素**。
- `EGL_DMA_BUF_PLANE0_PITCH_EXT (0x3274)` 按 EGL_EXT_image_dma_buf_import 是 **bytes**；Mesa `egl_dri2.c:2470` 原样填进 `winsys_handle.stride`，freedreno 直接拿它和 `layout->pitch0`（字节）比（`fd_resource_from_handle`: `pitch0 != handle->stride`；`fdl6_layout_image` explicit pitch=handle->stride）。
- 因此 v36/v37 的 `ahbsweep_probe.c` 传 `desc.stride`（1080/1088）是 **错误的 1/4 值**：对 1088 来说 1088 正好也是 64 倍数所以“碰巧过”；但建的 EGLImage `pitch0=1088 B`、`width*cpp=4352 B`——26.0.8 的 `fdl6_layout_image` **没有** `pitch0 >= width*cpp` 检查（那检查只在通用 `fd_layout_resource_for_handle` 里），所以创建成功，若真拿去采样会是 4 行压缩成一行的乱图。**之前只验证了“返回非 NULL”，没验证采样正确性，所以没暴露。**
- 正确的调用：`EGL_DMA_BUF_PLANE0_PITCH_EXT = desc.stride * bytes_per_pixel`（RGBA8888/AB24=4 → 1088×4=4352）。修复后预期结果：
  - 1088 → 4352（64×68）→ 过；
  - 1024 → 4096、1280→5120、512→2048 → 过；
  - 1080 → 4320 → 不过（`align=4352`）；
  - 314×99 → 1256 → 不过（`align=1280`）。
  与 v36 的结论方向一致，但这才真正证明“对齐的字节 pitch 能导入”。
- **native 路径不受影响**：`droid_create_image_from_native_buffer` → `u_gralloc_get_buffer_basic_info` → IMapper4 `getFormatLayout` 的 `strideInBytes`（`src_util_u_gralloc_u_gralloc_imapper4_api.cpp:174: out->strides[i] = layouts[i].strideInBytes;`）本来就是字节 → v37 `native=OK 1088 / FAIL 1080` 是真结果。
- 也正因如此，**1088 native 导入成功** + 1080 失败这两条才是“对齐检查 hypothesis”的干净实验证据；v36 的 DMA_BUF “OK/FAIL” 是巧合下的同向结果。

---

## 9. 复现命令（只读；不涉及设备）

```powershell
$py = 'C:\Users\sakur\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe'
cd D:\ebba-kernel\work\ahb\mesa
& $py patch_mesa_stride.py list
$src = 'D:\ebba-kernel\work\gfx\waydroid\lib64_libgallium_dri.so'
& $py patch_mesa_stride.py apply --in $src --out out\lib64_libgallium_dri.C3_pitchalign3.so --variant C3

# 反汇编验证（NDK）
$env:PATH = 'C:\Users\sakur\AppData\Local\Android\Sdk\ndk\29.0.14206865\toolchains\llvm\prebuilt\windows-x86_64\bin;' + $env:PATH
llvm-objdump.exe -d --no-show-raw-insn --start-address=0x1b52530 --stop-address=0x1b5256c $src
llvm-objdump.exe -d --no-show-raw-insn --start-address=0x1a6839c --stop-address=0x1a683c0 $src
```
真机端（lead 做）：`export FD_MESA_DEBUG=layout; ./ahbsweep_probe` 后看 logcat tag MESA 的 `layout failed for:` / `invalid size (...)`。
