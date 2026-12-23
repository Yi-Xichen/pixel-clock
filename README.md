# Pixel Clock · 桌面像素时钟

一块 BK7258 主板和 256 颗 WS2812B 灯珠组成的 32 × 8 点阵时钟。可以用机身三键切换时钟、日期、天气、图案和动画，也可以用手机画图、用电脑控制灯板或播放音乐律动。

[固件 CLOCK8.3.2](software/pixel_clock/README.md) · [Windows 桌面版 1.4.0](desktop/README.md) · [BKFIL 烧录工具](tools/bkfil/README.md) · [硬件原理图](docs/SCH_Schematic1_2026-12-17.pdf)

![同一时间 12:34 在经典点阵与宽体方块字体下的显示效果](software/pixel_clock/clock-fonts.svg)

## 先选一种用法

| 手边有什么 | 从哪里开始 |
| --- | --- |
| 只有 Windows 电脑 | 启动桌面版的模拟器，试用控制中心、像素画板和动画，无需连接主板 |
| 已烧录的时钟 | 完成配网，在同一局域网用手机浏览器或桌面版连接 |
| 新主板或想修改固件 | 在 Ubuntu 编译，使用 Windows 上的 BKFIL 烧录，再配网 |

### 在 Windows 上运行桌面版

安装 Python 3.10 或更高版本，确保命令行能找到 `py` 或 `python`。下载并解压整个仓库，或用 Git 获取当前版本。

```powershell
git clone --depth 1 https://github.com/Yi-Xichen/pixel-clock.git
cd pixel-clock
.\desktop\启动像素时钟.bat
```

也可以双击 `desktop/启动像素时钟.bat`。首次启动会联网安装依赖。默认进入模拟器，在「像素画板」画一幅图并发送，即可在预览中看到效果。要体验音乐律动，先在「音乐」选择「节拍演示（无声）」。

桌面版直接读取 `software/pixel_clock/ap/` 中的网页、版本号和预设。**请保留这两个目录的相对位置**，无需初始化 SDK。旧版用户可按[迁移说明](desktop/README.md#一键启动)保留原来的设置和模拟器相册。

### 给时钟配网并连接

1. 灯板显示 **AP** 时，手机连接 `PixelClock-Setup`，打开 [192.168.4.1](http://192.168.4.1/)，选择 2.4 GHz Wi-Fi 并保存。换网时长按 KEY1 约 3 秒。
2. 联网后，让电脑或手机与时钟处于同一局域网。手机浏览器打开串口日志中 `CLOCK6 CANVAS` 后的地址。配网地址仅在热点模式下使用。
3. 在桌面版「设置」中选择「真实时钟」，自动搜索或手动填写设备 IP。连接后可以调整亮度和字体、设置定时熄屏、管理三格相册和选择开机动画。

配网热点和控制页面均不加密。请只在可信网络中使用，避免将设备端口暴露到公网。

### 在 Ubuntu 编译并烧录

以下命令假定已安装 BK7258 工具链、Git、Python 3 和 Make。在已有仓库中直接从子模块初始化这一步开始。

```bash
git clone https://github.com/Yi-Xichen/pixel-clock.git
cd pixel-clock
git submodule update --init --recursive
bash tools/pixelbuild --local
```

成功后将 `software/pixel_clock/build/bk7258/pixel_clock/package/all-app.bin` 复制到 Windows，按 [BKFIL 烧录说明](tools/bkfil/README.md)操作。编译失败时请查看 `software/pixel_clock/build.log`，不要使用旧固件。

日常开发可在仓库根目录执行一次 `bash tools/pixelbuild --install`。它会写入 Bash 别名并立即同步、编译。重新打开终端后，运行 `pixelbuild` 快进更新当前分支并编译，运行 `pixelbuild --local` 编译本地改动。两种方式都不会自动烧录。

## 仓库结构

| 路径 | 内容 |
| --- | --- |
| [desktop/](desktop/) | Windows 启动脚本、Python 模拟器、真机控制、音乐律动及测试 |
| [software/pixel_clock/](software/pixel_clock/) | 固件工程，包含 AP 应用、CP 配置、分区、网页和 C 测试 |
| [software/bk_avdk_smp/](https://github.com/bekencorp/bk_avdk_smp/tree/c3b560f3b972db7bf3883edaffa3b49060a865cd) | 固定版本的 Beken SDK 子模块，与固件工程同级 |
| [tools/](tools/) | 一键编译、网页嵌入、预设生成脚本和 Windows 烧录工具 |
| [docs/](docs/) | [电路原理图](docs/SCH_Schematic1_2026-12-17.pdf)和[早期设计方案](docs/design.md)，已实现功能以固件和桌面版说明为准 |

## 开发与测试

`main` 是默认分支，`dev` 用于日常开发。自动同步只支持这两个分支，其他分支可使用 `--local`。修改网页内置预设后，在仓库根目录运行 `node tools/export_presets.js` 并一并提交生成的 `presets.h`。

以下测试均不需要主板。桌面测试使用已安装依赖的 Python 环境，固件主机测试需要支持 C11 的编译器。

```bash
(cd desktop && python3 -m unittest discover -s tests -v)
```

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

主机测试覆盖协议、画面渲染、定时、配网和模拟设备交互。修改硬件驱动后还需在实板上检查灯珠顺序、亮度、按键和网络连接。
