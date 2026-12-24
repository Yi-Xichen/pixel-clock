# Pixel Clock Desktop 1.4.0

[项目首页](../README.md) · [固件说明](../software/pixel_clock/README.md)

从仓库运行时，请保留同级的 `software/pixel_clock/ap/`。下文的 `ap/` 均指该目录。桌面端直接读取其中的 `canvas.html`、`control.h` 和 `presets.h`，无需下载 SDK 或编译固件。

把固件里的「局域网控制中心 + 像素画板」做成一个 Windows 桌面软件：
Python 负责设备后端和窗口，**原样复用 `ap/canvas.html`**（不修改网页，也不改固件）。

支持两种后端：

| 模式 | 说明 |
|---|---|
| `simulator`（默认） | 纯 Python 模拟整台时钟：实现与固件相同的 `/draw` 协议、状态机、32×8 渲染、预设/自定义图案与动画、开机动画与出场效果、相册存取、每日定时、天气获取与缓存、配置持久化。没有 BK7258 板子也能开发和演示网页。 |
| `device` | 通过局域网连接真实时钟：本地仍然提供原始 `canvas.html`，把 `/draw` 请求改写成设备要求的 `Host`/`Origin` 后转发到设备的 80 端口。 |

软件是**单窗口**桌面应用（WebView2 / pywebview），界面按鼠标 / 键盘驱动控制软件的风格组织：左侧是设备状态卡和导航栏，右侧是内容区。

- **控制中心 / 像素画板**：内嵌原始 `canvas.html`（文件本身未改动）；灯板实时预览、显示设置、开机动画、定时、天气和画板都在其中。原始网页里重复的顶部「控制中心 / 像素画板」标签由桌面外壳在运行时隐藏，统一使用左侧导航切换，两个方向都能正常跳转。
- **设置**：自动搜索局域网真实时钟，或在模拟器 / 真实时钟之间即时切换，查看与测试设备地址。
- **设备信息**：软件与固件版本、控制对象、本地服务与数据文件位置。

左侧导航、设备状态卡和内容区共享同一视图状态。如果 pywebview 不可用，会自动退回系统浏览器打开该单页主界面（`/app`）。

界面主题为 iOS 26 风格液态玻璃：默认**白色主题**（白底浅色毛玻璃），左下角「☀ 白色 / ☾ 黑色」分段开关一键切换黑色主题；主题会同步到内嵌的原始控制中心页面并保存在本地（`data/webview`）。像素画板内部不使用玻璃效果，保持干净的实色操作界面。原始网页独立打开时右上角也有「切换白色 / 切换黑色」按钮。

## 1.3.1 修复

- Windows 音频线程先导入 SoundCard，再为当前线程初始化 COM。若加载仍失败，音乐页会显示原始异常类型和具体信息。请先完全退出旧版本，再从新目录启动，避免打开旧进程。
- 真机代理原样转发相册读取、保存、删除返回的 JSON 数组，不再用数组更新灯板状态缓存。无需更换固件。

## 音乐律动 · 桌面版 1.4.0

1. 完全退出旧版后启动新版。在「设置」选「真实时钟」，确认设备地址并保存，或选择「模拟器」。先在控制中心确认连接正常、屏幕已亮。真机使用已有 CLOCK8.3.2 的 /draw 协议，无需刷机。
2. 打开「音乐」，核对标题下的目标设备。第一次建议先选「节拍演示（无声）」并点「开始律动」，确认灯板随节拍变化。演示信号由电脑本地合成。
3. 播放歌曲，选择「跟随系统默认输出」或实际播放的耳机、扬声器。默认设备变化时会重新绑定。若没有律动，请检查播放器、混音器和输出设备是否静音，再刷新设备。系统声音通过 Windows WASAPI 输出回环采集，仅在本机分析，不打开物理麦克风，不保存录音。发给时钟的数据只有画面和控制命令。
4. 可选择标准频谱、镜像频谱或电平呼吸，配合经典或极光配色，灵敏度 25%～200%。模拟器目标为 10～30 FPS。支持 UDP 的新固件使用无确认实时帧通道，真机可设 5～30 FPS；旧固件或 UDP 不可用时自动回退到 HTTP，实际推送速率随网络情况下降或恢复。相同画面只需偶尔重发，所以静音或恒定信号下低帧率是正常现象。
5. 真机界面显示成功发送的帧数、最近一次往返耗时、失败次数和每秒确认的帧数。点阵预览依据设备已接收的帧在本地绘制，不能检测灯珠闪烁。连接中断时会按 0.4～4 秒的间隔重试相同地址。若设备 IP 改变，请先停止，再到设置重新连接。
6. 真机「停止后」默认返回时钟。选择「恢复原模式」可恢复时间、日期、天气、内置图案或动画预设及暂停状态。动画从头开始，固件无法回读的临时图案、临时动画和开机片头回到时钟。相册内容不变。模拟器保留原显示和播放状态。
7. 在桌面控制中心或画板发送操作会停止律动，单纯浏览、读状态或读相册不会停止。切换设备、退出程序、检测到设备熄屏时也会停止。不要同时用手机或实体按键抢占画面，固件无法识别每帧来源。若停止时设备离线，重新连接后可在控制中心手动选「时钟」。仅关闭浏览器标签页不会退出后台服务，请先停止律动。

音乐控制使用本机 127.0.0.1 或 localhost。GET `/api/music/devices`、`/api/music/status` 查询设备和状态。POST `/api/music/start`、`/api/music/settings`、`/api/music/stop` 使用 JSON。真机示例为 `{"source":"demo","style":"mirror","palette":"aurora","sensitivity":100,"fps":24,"previous":true}`。模拟器省略 `previous`。选项保留到本次后端会话结束。

## 一键启动

如果从旧版仓库迁移，先退出软件。如需沿用本地设置和模拟器相册，请在首次启动前将旧目录 `software/pixel_clock/desktop/data/` 备份，再复制到 `desktop/data/`。如果新目录已有数据，请先比对，避免覆盖。虚拟环境含旧路径，请用新目录的启动脚本重新创建，并重新创建桌面快捷方式。

需要 Python 3.10+（已在 Windows 10 + Python 3.14 验证）。不需要手工建环境：

1. 双击 **`启动像素时钟.bat`**。首次运行会自动创建 `.venv` 虚拟环境并安装依赖，然后直接打开软件主窗口（没有黑框控制台）；以后每次双击都是秒开。
2. 想要桌面图标，双击 **`创建桌面快捷方式.bat`**，会在桌面生成带时钟图标的「像素时钟」快捷方式，之后双击图标即可启动。
3. 软件已经在运行时再次启动，不会重复开服务或报端口占用，而是直接打开已运行实例的窗口。

启动失败（例如端口被其他程序占用）会弹出中文提示框，详细信息写入 `desktop/data/error.log`。

## 在软件里切换模式

设置会立即生效，不需要重启，主窗口会自动跟着切换过去：

- 左侧导航栏点击「设置」。
- 保存后模拟器 / 真实时钟立即切换：侧栏设备卡同步更新，内嵌的控制中心页面自动连接新后端，无需重启或刷新。
- 浏览器中也可直接访问 `http://127.0.0.1:8765/app`（主界面）、`/panel`、`/settings`。
- 设置内容：
  - **运行模式**：`模拟器`（无需硬件）/ `真实时钟`（局域网 BK7258）。
  - **真实时钟自动连接**：切换到「真实时钟」时，软件会自动扫描电脑所在局域网（本机 IPv4 的 /24 网段，探测 80 端口），发现 1 台时钟时直接自动连接；发现多台时列出 IP 和固件版本，点「连接」即可；随时可点「自动搜索局域网时钟」重新扫描。
  - **手动输入**：仍支持填写 `192.168.1.50` 或 `192.168.1.50:8080` 并「测试连接」（软件会向设备发一次 `state=1` 并显示版本号）。
  - 说明：手机网页之所以“直接连接”，是因为网页本身就由时钟提供（浏览器打开的就是时钟 IP），请求天然发回设备；桌面软件是在电脑本机提供同一份网页再把 `/draw` 转发给时钟，所以需要知道时钟在哪，自动搜索解决了这一点。
  - **模拟器选项**：是否保留模拟器状态（下次启动恢复）、是否在启动时播放开机动画。
- 所有运行数据都在软件目录的 `data/` 文件夹：`settings.json`（设置）、`device_state.json`（模拟器状态）、`error.log`（启动错误日志），不会写入 C 盘用户目录。下次启动沿用设置；命令行参数可临时覆盖。

## 手动安装与命令行运行

```powershell
cd desktop
python -m venv .venv
.venv\Scripts\Activate.ps1        # cmd 用 .venv\Scripts\activate.bat
pip install -r requirements.txt
```

```powershell
# 模拟器（默认，状态保存在 `desktop/data/device_state.json`）
python run.py

# 模拟器，不保存状态，每次都是出厂默认
python run.py --no-persist

# 只起本地服务，不开桌面窗口（配合浏览器或做后台服务）
python run.py --no-gui

# 监听所有网卡，让手机浏览器也能访问模拟器
python run.py --host 0.0.0.0 --port 8765

# 连接局域网里的真实时钟（设备需在 80 端口提供原固件的 /draw 接口）
python run.py --mode device --device 192.168.1.50
```

窗口关闭或 Ctrl+C 后服务自动停止，模拟器会把当前设置写回状态文件。

### 命令行参数

| 参数 | 默认 | 含义 |
|---|---|---|
| `--mode simulator\|device` | 设置页保存的值 | 后端类型（临时覆盖） |
| `--device IP[:PORT]` | 设置页保存的值 | 真实时钟地址 |
| `--host` | `127.0.0.1` | 本地监听地址；`0.0.0.0` 可供局域网手机访问 |
| `--port` | `8765` | 本地端口；`0` 自动选择 |
| `--settings-file PATH` | `desktop/data/settings.json` | 应用设置文件 |
| `--state-file PATH` | `desktop/data/device_state.json` | 模拟器持久化文件 |
| `--no-persist` | — | 模拟器不读写状态文件 |
| `--no-boot-intro` | — | 模拟器启动时不播放开机动画 |
| `--no-gui` | — | 不开窗口，仅提供 HTTP 服务 |

## 与原固件/网页的对应关系

原始网页 `ap/canvas.html` 除读取外没有任何改动，桌面版复刻了它依赖的后端：

- `GET /app` 返回桌面主界面外壳（左侧栏 + 顶部菜单 + 各视图），其中用 iframe 嵌入 `GET /` 的原始 `ap/canvas.html`。
- `GET /` 返回 `ap/canvas.html` 原始字节（带 `X-Frame-Options: SAMEORIGIN` 供主界面内嵌）；`GET /panel`、`/settings` 仍保留为独立页面，`GET /panel/frame` 返回灯板帧 JSON，`/api/settings`、`/api/test-device`、`/api/discover` 为设置与发现接口。
- `POST /draw` 接收 `application/x-www-form-urlencoded`，与 `ap/control.h`、`ap/canvas.h`、`ap/playback.h`、`ap/http_form.h` 相同的校验规则：
  - 命令：`font= tint= level= h12= blink= power= pause= next=0 mode=... boot= intro= schedule= store= erase= weather=`
  - 图案：`pixels=<256 位调色板索引>`（直接上屏，204）
  - 动画：`loop=<1|2|3><16 帧 × 256 位>`（204）
  - 查询：`state=1` 返回完整状态 JSON（含 768 位 RGB 预览 `rgb`），`album=1` 返回三格相册 JSON
- 状态字段、亮度上限（单通道 0~8、全帧通道和 384）、GRB 预览编码、两种字体、7 种数字颜色、12/24 小时制、冒号闪烁与整帧亮度预算、6 幅静态预设 + 6 段动画预设、10 种出场方式、开机动画 2.56 秒自动结束、暂停/继续/下一幅、`pc_ui_v2`/`pc_boot_v2`/`pc_sleep_v1`/`pc_weather_v1` 的默认值与保存行为均按固件源码移植。
- 常量和数据直接读取固件目录：`PC_VERSION` 取自 `ap/control.h`，内置预设取自 `ap/presets.h`，页面取自 `ap/canvas.html`。

模拟器与真机的有意差异：

- 时间使用系统 UTC+8（始终视为已校时），`rssi` 固定为 0（网页显示“暂无数据”），不模拟配网热点和断网走时。
- 天气由 Python 通过 HTTPS 请求 Open-Meteo（同一 URL/CSV 解析/重试节奏）；失败时给出与固件相同的 `wxRc` 错误分类，证书校验标志恒为 0。
- 模拟器状态保存在本地 JSON 文件而不是 EasyFlash。

## 测试

在 `desktop/` 目录中执行。

```powershell
.venv\Scripts\python.exe -m unittest discover -s tests -v
```

覆盖协议解析（命令/图案/动画/城市/相册）、矩阵布局与亮度/预算编码、时钟与天气绘制（含 1440 分钟与全部 WMO 天气码组合）、模拟器状态机（模式、预设、动画、暂停、开机动画、相册、定时、天气、持久化）、HTTP 服务与真实设备代理（Host/Origin 改写）、局域网设备自动发现（探测与识别）、主界面外壳与设置接口、不重启切换模拟器/真实时钟。

## 目录结构

```
desktop/
├── 启动像素时钟.bat            # 一键启动（首次自动准备 .venv）
├── 创建桌面快捷方式.bat        # 在桌面创建「像素时钟」快捷方式
├── setup_env.bat              # 虚拟环境与依赖安装
├── run.py                     # 启动入口（带错误弹窗与日志）
├── make_icon.py               # 生成应用图标 pixelclock.ico
├── requirements.txt           # pywebview、numpy、soundcard
├── pixelclock_desktop/
│   ├── audio.py                # 输出回环与无声演示
│   ├── visualize.py            # 频谱分析与点阵渲染
│   ├── music.py                # 共享音频分析与最新画面
│   ├── device_music.py         # 真机限速、重连、停止与显示恢复
│   ├── app.py                 # 桌面服务、运行时切换后端、窗口/菜单、命令行
│   ├── server.py              # 本地 HTTP 服务（/、/draw、/panel、/settings、/api/*）
│   ├── simulator.py           # 模拟设备（状态、命令、存档、天气任务）
│   ├── proxy.py               # 真实设备转发
│   ├── discovery.py           # 局域网扫描与时钟设备识别
│   ├── protocol.py            # /draw 协议解析（control.h、canvas.h、playback.h）
│   ├── matrix.py              # 矩阵布局、调色板、亮度预算、字体（matrix.h、canvas.h）
│   ├── playback.py            # 图案/动画/开机动画播放器（art.h、playback.h、gallery.h）
│   ├── render.py              # 时钟/日期/天气绘制（ap_main.c、weather_draw.h）
│   ├── weather.py             # 天气解析/缓存/轮播/请求（weather.h、weather.c）
│   ├── presets.py             # 读取 ap/presets.h 与 PC_VERSION
│   ├── paths.py               # 固件目录定位
│   └── assets/                # shell.html（主界面）、panel.html、settings.html、pixelclock.ico
└── tests/                     # unittest 主机测试，无需主板
```
