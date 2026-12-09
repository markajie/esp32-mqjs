# 架构决策：littlefs data 分区 + Web 文件管理 + JS 动态模块

状态：**已实施并实机验证（ESP32-C5 Moji2）**。开发报告见 [DEVELOPMENT_REPORT.md](DEVELOPMENT_REPORT.md)。

## 1. 核心决策

| 决策 | 结论 |
|---|---|
| data 文件系统 | littlefs，挂载 /data（两板分区表 storage 子类型 0x83） |
| 固件定位 | mquickjs 引擎 + 内置 native 硬件模块 + JS 加载器 + Web 文件管理 |
| 功能扩展 | JS 模块（源码）经 Web 文件管理动态上传，main.js 按需加载 |
| 引脚配置 | 外置到 /data/std/config/pins.js，display/audio init 接收 JS 引脚 |
| 网络 | STA 优先（家里 WiFi），AP 兜底 |
| 恢复 | data 损坏串口重刷；BOOT 按住跑内嵌副本 |
| native bin 热插拔 | 已评估并放弃（C5 MMU 禁 EXEC|WRITE 同映射等硬约束）；native 驱动内置 |

## 2. 架构总览

```
固件（factory app 分区）
  mquickjs 上游（不修改）+ mqjs_engine（heap/定时器/事件/native dispatch）
  内置 native 模块: system fs gpio i2c display audio wifi net ble web mqtt ws
  mqjs_loader: loader.js（JS 源码/字节码加载）
  littlefs VFS /data + Web 文件管理（manager.html / audio.html）
  板级 bring-up（LED/按键/I2C 总线）

data 分区（littlefs /data）
  main.js                 入口：STA+AP、web、按引脚初始化 display、自动加载模块
  std/js/modules/*.js     按需外设封装模块（display/audio/mqtt/ws/ble）
  std/js/app.js           用户应用
  std/config/pins.js      引脚配置（display/audio，一固件多电路）
```

## 3. 关键契约

- **启动**：/data/main.js 缺失时安装内嵌副本；缺失/空/异常/BOOT→直接跑内嵌副本（不写 data）。
- **按需模块**：main.js 遍历 fs.list("/data/std/js/modules") + loader.js 逐个加载；上传即启用、删除即停用。
- **引脚灵活**：display.init(pins)/audio.init(pins) 从 pins.js 取引脚。display 用 display_panel_open_pins
  直建 QSPI ST77916 面板（vendor 序列在 display_st77916.c），脱离 board-manager；无 pins.js 回退 board 默认。
- **Web 文件管理**：/（manager.html）浏览/上传/下载/删除/建目录/重命名/重启；/audio 音频测试页；/editor main.js 编辑。
  API：/api/list /api/file /api/upload /api/delete /api/mkdir /api/rename /api/reboot。路径限定 /data、拒 ..、URL 解码。
- **流式拾音**：audio.recordStart(chunkMs)/recordRead(timeoutMs)/recordStop()，4 缓冲后台任务交替，
  recordRead 返回 mono int16 JS 数组（二进制安全）。audio.record(ms) 保留为阻塞单次。
- **JS 堆**：2MB（PSRAM），容纳音频缓冲。

## 4. 构建与烧录

```powershell
$env:IDF_TOOLS_PATH='D:\Espressif'; . 'D:\esp\v6.1\esp-idf\export.ps1'
idf.py -DBOARD=movecall/moji2-esp32c5 -B build/c5 build
idf.py -DBOARD=movecall/moji2-esp32c5 -B build/c5 -p COMx flash
# 数据镜像（可选，预置 JS 模块/引脚配置）：
python tools/assemble_data.py
python tools/mkdata.py --root build/data_root --size 0xAE0000 --out build/data.img
python -m esptool --chip esp32c5 -p COMx -b 460800 --before=default-reset --after=hard-reset write-flash --flash-mode dio --flash-freq 80m --flash-size 16MB 0x510000 build/data.img
```
两板构建必须串行（共享 components/gen_bmgr_codes）。受限沙箱下构建需完整权限（命名管道）。

## 5. 目录约定（git 上传范围）

跟踪：components/ main/ tools/ docs/ CMakeLists.txt dependencies.lock README.md PACKAGING.md sdkconfig.defaults .gitignore .gitmodules
忽略（.gitignore）：build/ *.log managed_components/ sdkconfig.* components/gen_bmgr_codes/ .dsh/ backups/ __pycache__/

## 6. 已放弃的方向（教训存档）

native bin 动态加载（PIC ELF）：C5 MMU 禁 EXEC|WRITE 同映射、IRAM 仅 32 位、默认链接脚本代码/数据段相距 256MB、
gp 松弛、缓存一致性等多重约束，未跑通。改用「native 内置 + JS 模块 + 引脚外置」满足动态管理目标。
详见 knowledge/postmortems/esp32c5-native-module-loading.md。
