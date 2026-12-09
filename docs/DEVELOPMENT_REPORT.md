# 开发报告：littlefs data 分区 + Web 文件管理 + JS 动态模块

日期：2026-12-09 ｜ 板卡：Movecall Moji2 ESP32-C5（COM3）＋ zhengchen 1.54tft-wifi（ESP32-S3）
配套决策文档：[DESIGN_STD_MODULES.md](DESIGN_STD_MODULES.md)
**设备访问：板子已连家里 WiFi（wei-wei-5G），管理页 http://192.168.1.17/**

## 1. 最终方案（经实测调整）

**核心洞察（用户提出，实测验证）**：native 动态加载器（PIC bin 内存映射）是难点且非必需。
把固件与文件管理做稳，功能用 **JS 模块 + 导入**逐个添加，简单可靠。据此定稿：

| 层 | 状态 |
|---|---|
| 固件 = mquickjs 引擎 + 内置 native 模块 + littlefs /data + 加载器 | ✅ 稳定运行 |
| Web 文件管理（浏览/上传/下载/删除/建目录/重命名/重启） | ✅ over 网络全通过 |
| JS 模块动态加载（上传 app.js → 启动运行） | ✅ 实测运行 |
| native bin 动态加载（PIC ELF） | ⏸ 降为后续实验项（内存映射难点已定位，见 §5） |

native 硬件模块（wifi/net/web/fs/system/gpio/i2c/display/audio/mqtt/ws/ble）**内置固件**，
JS 模块通过全局对象调用它们；新功能写 JS 模块经文件管理上传即可，无需重烧固件。

## 2. 已确认决策

| 决策 | 结论 |
|---|---|
| data 文件系统 | littlefs，挂载 /data，两板分区表已改 |
| 固件定位 | 引擎 + 内置 native + 加载器 + 平台栈 |
| 功能扩展 | JS 模块（源码）经 Web 文件管理动态上传/加载 |
| 网络 | STA 优先连家里 WiFi，AP 兜底 |
| 恢复 | data 损坏串口重刷；BOOT 按住跑内嵌副本 |
| native bin 加载 | 后续实验（非当前必需） |

## 3. 交付物

### 固件 / 组件
- littlefs 挂载 /data；单入口启动（/data/main.js 缺失装内嵌副本；缺失/空/异常/BOOT→内嵌副本）。
- 内置 native 模块全部注册（net 恢复纯内置）。
- `components/mqjs_loader/`：`loader.js(path)` 加载 JS 源码/字节码（**已用**）；`loader.native(path)` PIC ELF 加载（实验，默认不调用）。
- `components/mqjs_modules/mjs_module_web/`：**Web 文件管理器**（manager.html 嵌入）+ main.js 编辑器。
  - API：`/api/list` `/api/file`(下载) `/api/upload` `/api/delete` `/api/mkdir` `/api/rename` `/api/reboot`；路径限定 /data、拒 .. 穿越。
- `main/js/main.js`：STA(wei-wei-5G)优先+AP 兜底；启动 web；加载 /data/std/js/app.js。
- `main/js/app.js`：示例用户应用模块。

### 工具链（tools/）
- `gen_exports.py` / `build_modules.py` / `module.ld` / `relink.py`：native bin 实验工具（保留备用）。
- `assemble_data.py` / `mkdata.py`：littlefs 数据镜像（littlefs-python）。
- `build/serial_capture.py`：串口捕获。

## 4. 验证证据（实机 ESP32-C5）

| 项 | 结果 |
|---|---|
| 稳定启动 | 单启动无循环；loader 9144 导出校验 sha bb884840 ✅ |
| 家里 WiFi | STA 连接 wei-wei-5G，IP **192.168.1.17** ✅ |
| Web 主页 | GET / → 200「MQuickJS 文件管理」(3769B) ✅ |
| 文件浏览 | GET /api/list?path=/data → 200 JSON ✅ |
| 上传 | POST /api/upload temp.txt → ok ✅ |
| 下载 | GET /api/file → "hello littlefs" ✅ |
| 删除 | POST /api/delete → ok，列表确认移除 ✅ |
| 建目录 | POST /api/mkdir /data/std/js → ok ✅ |
| JS 模块加载 | 上传 app.js→重启→日志 "app.js running, free heap: 7387859" / "board: Moji 2 360x360" / "app.js loaded" ✅ |
| littlefs 首启格式化 | ~107ms（SPIFFS 需数分钟）✅ |

证据日志：build_w4_boot.log（稳定启动）、build_w5_boot.log（JS 加载）。

## 5. native bin 加载器：难点定位（后续实验参考）

PIC ELF native 动态加载已实现到「读 ELF→重定位→调用入口」，但 C5 内存映射有硬约束，未最终跑通：
1. **C5 MMU 禁止 EXEC|WRITE 同映射**（`s_mem_caps_check`）：可执行映射必须只读。
2. **PSRAM 双别名方案**：R/W heap 别名写代码+数据，EXEC|READ 别名取指；代码指针用 exec 基址、.data/.bss 指针用 heap 基址（按重定位目标区分）。已实现，但模块运行仍 Store access fault（疑缓存一致性/重定位基址细节），待后续调试。
3. **IRAM 方案**：C5 IRAM 仅 32 位访问，memcpy 字节写会 fault；且 memprot 开启时 IRAM 执行-only。
4. **模块链接布局**：默认 RISC-V shared 脚本代码/数据段相距 256MB；须用 `tools/module.ld`（PHDRS 单段从 0）+ 分离编译/链接（链接不带 picolibc.specs）得到紧凑镜像，且保留 .dynsym/.rela.dyn 独立节。
5. 固件 SHA 配对：`CONFIG_APP_RETRIEVE_LEN_ELF_SHA` 默认 9，加载器按运行时实际长度比较前缀。

结论：native bin 加载可行但需更多内存映射调试；当前 JS 模块路线已满足动态管理目标，故 native bin 降为后续。

## 6. 使用方法

1. 板子上电自动连 wei-wei-5G，屏幕显示 IP（192.168.1.17）。
2. 浏览器打开 **http://192.168.1.17/** → 文件管理页。
3. 浏览/上传/下载/删除 /data 文件；「native 模块」「JS 模块」快捷目录。
4. 加功能：写 JS 模块（调用内置 wifi/net/gpio/display 等），上传到 `/data/std/js/app.js`，点「重启」。
5. 改入口：「main.js 编辑器」改 /data/main.js，保存重启。
6. 恢复：按住 BOOT 再复位→跑内嵌副本；或文件管理删除 main.js 重启。

## 7. 残留 / 后续
- native bin 动态加载器调试（§5）——可选增强，让 native 功能也能热插拔。
- zhengchen 板仅编译证明（未实机）。
- README/PACKAGING/JS_EXAMPLES 文档 /spiffs→/data 全量迁移（待办）。
- 管理页无认证（可信局域网）；如需公网暴露须加认证。
- 建议初始化 git 仓库做版本管理（当前无）。

## 8. 模块系统（方案 B，已实机验证）

**按需 JS 封装模块**：native 驱动内置固件，JS 封装模块放 `/data/std/js/modules/`，main.js 启动时
自动遍历加载（`fs.list` + `loader.js`）。**上传即启用、删除即停用**，无需重烧固件。

实机证据（build_z1_boot.log / build_z2_boot.log）：
- 上传 display/audio/mqtt/ws/ble 五个封装模块 → 重启 → 全部自动加载并激活 native：
  `display module ready 360x360`、`audio ready (24000 Hz, ES8311)`、`ble module ready`、mqtt/ws ready ✅
- 删除 ws.js → 重启 → 仅 4 个模块加载，ws 不再加载（按需停用）✅

文件布局：
```
/data/std/js/modules/{display,audio,mqtt,ws,ble}.js   ← 按需封装模块（上传/删除管理）
/data/std/js/app.js                                  ← 用户应用
/data/std/config/pins.js                             ← 引脚配置（单一事实源）
```

**引脚灵活（分层）**：
- 已交付：pins.js 引脚配置基础设施 + gpio/i2c 本就 JS 可配（gpio.mode/i2c.init）。
- **Layer 2 audio 已实机验证**：`audio.init({mclk,ws,bclk,din,dout,pa,i2c_sda,i2c_scl,codec_addr})`
  接收 JS 引脚覆盖 board 默认值；audio.js 从 pins.js 取引脚传入。日志 "audio module ready, pins from config"
  + ES8311 就绪（build_ab_boot.log）。改 pins.js 即换音频接线，不重烧固件。参考官方 i2s_es8311 示例。
- **Layer 2 display 已实机验证**：新增 display_panel_open_pins()，用 JS 引脚直接初始化 QSPI 总线
  + ST77916 面板（vendor 初始化序列移入 display_st77916.c）+ 直驱 LEDC 背光，脱离 board-manager。
  display.init({sclk,cs,rst,d0..d3,backlight,width,height,swap,pclk_hz}) 从 pins.js 取引脚；main.js boot()
  亦用 pins.js 初始化面板。日志 "JS-pin esp_lcd ready: 360x360"（build_bc_boot.log），单启动稳定。
  **一个固件适配不同 C5 电路：改 pins.js 即换 display/audio 接线，不重烧固件。** 无 pins.js 时回退 board 默认。

**native bin 热插拔（Layer 3，后续）**：让 display/audio 等 native 驱动本体也能单独编译上传 bin，
需攻克 C5 内存映射（见 postmortem esp32c5-native-module-loading）。当前 JS 封装路线已满足按需+上传+引脚配置目标。

## 9. 端到端音频测试（实机）

upgrade.ogg（2847B）经 Web 文件管理上传到 /data/upgrade.ogg，app.js 调 audio.playOgg 播放：
日志 `audio ready (24000 Hz, ES8311)`（引脚来自 pins.js）→ `ogg: 48000 Hz, 1 ch, 16 bit`（解码）→
`playback done, 1693 ms`（build_ca_boot.log）。display 屏幕显示 "display module / 360x360 (pins.js)"（用户目视确认）。
完整闭环：文件上传→JS 模块→JS 引脚配置的 display/audio 硬件工作。

## 10. 流式拾音（多缓冲，实机验证）

新增流式乒乓拾音 API（非单缓冲阻塞）：
- audio.recordStart(chunkMs)：后台任务持续读 I2S，4 个缓冲交替填充（REC_NBUF=4）。
- audio.recordRead(timeoutMs)：取走已满 chunk（返回 mono int16 JS 数组，二进制安全），其余缓冲继续录，无缝连续。
- audio.recordStop()：停止释放。
实机：10×100ms chunk 连续采到 24000 样（精确 1 秒），打包 rec.pcm 48000 字节，audio.play 回放成功
（build_eg_boot.log）。JS 堆 512KB→2MB（PSRAM）以容纳音频缓冲。
注意：mquickjs 字符串是 UTF-8，原始 PCM 须用 JS 数组（非字符串）承载；fs.write 数组按字节写，int16 需 JS 侧打包成 LE 字节。

## 11. 阶段清理（simplify-codebase，已完成）

按用户确认删除实验性 native bin 加载器（Layer 3，loader.native 零调用、未跑通），仓库只留工作产品：
- 删：99+ 根目录调试日志；tools/build_modules.py、gen_exports.py、module.ld、relink.py、tools/modules/mjs_test_module；
  components/mqjs_loader/include/mjs_module_abi.h。
- 精简：mjs_loader.c/.h 仅留 loader.js（移除 ELF/exports/native）；main.c 移除 exports 初始化；
  mqjs_loader CMake REQUIRES 仅 mqjs_engine；assemble_data.py 改为 JS 模块数据树（无 exports/native bin）。
- 整理：upgrade.ogg → docs/assets/；DESIGN_STD_MODULES.md 重写为最终架构。
- 验证：精简后重链编译通过 + 烧录 + 实机重启，5 模块全加载、display 引脚配置生效、音频页就绪（build_gb_boot.log）。
- 修复：Layer 2 使 display 硬依赖 esp_lcd_st77916，补声明到 main/idf_component.yml，zhengchen（S3）板编译亦通过（两板门禁闭合）。
保留：loader.js（在用）、assemble_data.py/mkdata.py（数据镜像）、check_nulls/check_symbols/cjk_codepoints（字体工具）、
docs、knowledge 教训存档。native bin 设计教训存 knowledge/postmortems/esp32c5-native-module-loading.md。

## 12. 回退
- 源码按文件反向编辑；设备重烧旧固件+旧分区表恢复 SPIFFS（data 已按确认清空，备份 D:\esp\backups）。
