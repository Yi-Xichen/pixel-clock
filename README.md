# Pixel Clock · BK7258 桌面像素时钟

Pixel Clock 是一套 BK7258 + 32×8 WS2812B 点阵时钟工程。固件提供联网时钟、日期、天气、静态图、动画、手机控制中心、像素画板、定时熄屏和开机动画。Windows 桌面版提供模拟器、局域网控制和音乐律动。

## 快速入口

- [固件说明与按键操作](software/pixel_clock/README.md)
- [桌面软件说明](desktop/README.md)
- [BKFIL Windows 烧录工具](tools/bkfil/README.md)
- [硬件原理图 PDF](docs/SCH_Schematic1_2026-12-17.pdf)
- [硬件设计说明](docs/design.md)

## 开源资料状态

| 资料 | 当前状态 |
|---|---|
| 固件源码 | 已包含，位于 `software/pixel_clock/` |
| 桌面软件源码 | 已包含，位于 `desktop/` |
| Beken SDK | Git 子模块，固定在项目记录的提交 |
| 硬件原理图 | 已包含 PDF |
| BKFIL 烧录工具 | 已包含 Windows 压缩包 |
| 可编辑 PCB 工程 | 当前仓库未包含 |
| Gerber、钻孔文件 | 当前仓库未包含 |
| BOM、CPL、贴片坐标 | 当前仓库未包含 |
| 外壳 3D 文件 | 当前仓库未包含 |
| 项目许可证 | 当前仓库尚未设置根目录许可证 |

当前仓库可以用于固件编译、烧录和软件开发。要让其他人按嘉立创下单流程完整复刻硬件，还需要补充可编辑 PCB 源文件、Gerber、BOM、CPL、结构文件和项目许可证。原理图 PDF 适合查看连接关系，不能替代可生产 PCB 文件。

## 硬件概览

- 主控模块：Beken BK7258_L
- 显示屏：32×8 WS2812B，共 256 颗灯
- 数据输出：BK7258 GPIO25，经 74AHCT1G125 电平转换后连接 WS2812 DIN
- 按键：KEY1 GPIO22、KEY2 GPIO23、KEY3 GPIO24，低电平有效
- USB 下载与串口：CH340C，串口 115200 8N1
- 供电：两节锂电池串联，灯板约 5 V，主控使用 3.3 V
- 传感器和电源部分请以原理图和实物标注为准，首次上电前检查极性、共地和电池保护

不要把未经核对的电池、充电器或灯板连接到新制作的 PCB。WS2812 灯板需要 5 V 和 GND，数据线接 DIN，主控和灯板必须共地。

## 从空目录恢复代码

下面的命令在 Ubuntu 或其他 Debian 系 Linux 上执行。仓库不包含 Beken 编译工具链，工具链需要按 BK7258 SDK 的环境要求另行安装。

```bash
sudo apt update
sudo apt install -y git make gcc python3

cd ~
git clone --branch main --recurse-submodules \
  https://github.com/Yi-Xichen/pixel-clock.git

cd pixel-clock
git submodule status
```

如果首次克隆时子模块没有下载完整，再执行：

```bash
git submodule update --init --recursive
```

检查工具链、Git 和编译工具是否可用：

```bash
git --version
python3 --version
make --version
```

如果你的虚拟机之前有 BK7258 工具链环境脚本，先重新加载它。不同工具链的安装目录不同，仓库不会覆盖你的环境配置。

## 编译固件

在仓库根目录运行：

```bash
bash tools/pixelbuild --local
```

脚本会检查 SDK 子模块、生成本地配网页面头文件、调用 BK7258 Make 工程，并把编译日志写入 `software/pixel_clock/build.log`。

成功后的常规固件路径是：

```text
software/pixel_clock/build/bk7258/pixel_clock/package/all-app.bin
```

烧录前请确认这个文件是本次编译生成的文件。编译失败时查看：

```bash
less software/pixel_clock/build.log
```

不要烧录旧的 `all-app.bin`。

### 日常更新和快捷命令

首次成功编译后，可以安装快捷命令：

```bash
bash tools/pixelbuild --install
source ~/.bashrc
```

以后在仓库根目录运行：

```bash
pixelbuild
```

`pixelbuild` 会快进同步当前的 `main` 或 `dev` 分支，再编译。只编译当前本地改动时运行：

```bash
pixelbuild --local
```

这些命令只负责同步和编译，不会自动烧录、推送或清理你的改动。

## 主机测试

固件 C 主机测试不需要连接主板：

```bash
(
  set -e
  cd software/pixel_clock
  out=$(mktemp -d)
  trap 'rm -rf "$out"' EXIT
  for src in tests/test_*.c; do
    cc -std=c11 -O2 -Wall -Wextra -Werror "$src" -o "$out/test"
    "$out/test"
  done
)
```

桌面软件测试不需要 BK7258：

```bash
(cd desktop && python3 -m unittest discover -s tests -v)
```

## 把固件传到 Windows

如果 Windows 能通过 SSH 访问 Linux，可以在 Windows PowerShell 中执行：

```powershell
scp 用户名@Linux虚拟机IP:~/pixel-clock/software/pixel_clock/build/bk7258/pixel_clock/package/all-app.bin .
```

也可以通过虚拟机共享文件夹复制 `all-app.bin`。

## 使用 BKFIL 烧录

1. 在 Linux 编译并确认 `all-app.bin` 生成成功。
2. 把 `all-app.bin` 复制到 Windows。
3. 从 `tools/bkfil/` 解压 BKFIL 压缩包，保持程序、DLL 和资源目录的相对位置。
4. 用支持数据传输的 USB 线连接主板下载口。
5. 在 Windows 设备管理器中确认 COM 端口，关闭占用串口的终端程序。
6. 打开 `BKFIL.exe`，选择 BK7258、对应 COM 端口和本次编译的 `all-app.bin`。
7. 按工具提示开始下载并完成复位，等待工具报告成功。
8. 重新上电，使用 115200 8N1 串口查看启动日志。

除非你明确需要清除旧配置，否则不要执行全片擦除。全片擦除会清除 Wi-Fi、相册、显示设置和定时配置。

## 首次启动和配网

1. 上电后等待灯板显示橙色 `AP`。
2. 手机连接免密热点 `PixelClock-Setup`。
3. 打开 `http://192.168.4.1/`。
4. 选择 2.4 GHz Wi-Fi，输入密码并保存。
5. 设备联网后，串口会打印 `CLOCK6 CANVAS http://设备IP/`。
6. 手机或桌面电脑与设备连接到同一个局域网，再打开串口打印的地址。

配网热点和控制页面使用未加密 HTTP。只在可信环境中配网和控制设备，不要把设备端口暴露到公网。

## Windows 桌面版

Windows 电脑需要 Python 3.10 或更高版本：

```powershell
git clone --depth 1 https://github.com/Yi-Xichen/pixel-clock.git
cd pixel-clock
.\desktop\启动像素时钟.bat
```

桌面版默认进入模拟器。选择「真实时钟」后，填写设备 IP 即可控制已联网的时钟。音乐律动可以先选择「节拍演示（无声）」验证界面，再选择系统声音或本地音频。

## 仓库结构

| 路径 | 内容 |
|---|---|
| `desktop/` | Windows 桌面软件、模拟器、真机控制、音乐律动和测试 |
| `software/pixel_clock/` | BK7258 固件工程、网页、配置、分区和 C 测试 |
| `software/bk_avdk_smp/` | Beken AVDK SMP SDK 子模块 |
| `tools/pixelbuild` | SDK 检查、网页嵌入和一键编译脚本 |
| `tools/bkfil/` | Windows BKFIL 工具压缩包和说明 |
| `docs/` | 原理图 PDF 和硬件设计说明 |

## 版本和复刻建议

- 默认分支是 `main`，开发分支是 `dev`。
- SDK 使用 Git 子模块固定提交，克隆时请使用 `--recurse-submodules`。
- 复刻硬件前请先核对原理图、实际 PCB 版本、灯板方向和电源电压。
- 如果要发布可生产的硬件开源版本，请补充 KiCad 或立创 EDA 源文件、Gerber、钻孔文件、BOM、CPL、外壳文件和许可证。
