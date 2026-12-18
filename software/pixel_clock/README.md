# 桌面像素时钟 · MATRIX3

BK7258 AP 通过 GPIO25 和 U22 驱动一块 32×8 的 WS2812B 灯板。**断电接线，数据线连接 DIN，确认极性与共地。**
从正面看，灯板长边水平，第 1 颗位于左上角。普通编译包含走线测试和演示时钟。请保留已验证的首灯固件，以便切回测试。

## 烧录后看什么

1. 串口设为 115200 8N1，复位后检查 `MATRIX3 START`。程序先清屏，让第 1 颗依次显示红、绿、蓝、熄灭，每种约一秒。若实物颜色与日志不符，记下顺序。
2. 单个光点沿物理串联顺序从第 1 颗走到第 256 颗，与时钟的坐标映射无关。普通位置为绿色，**1、8、9、32、33、256** 号位置用红色停留约 0.9 秒。记录第 2、9、33 颗的位置。串口 `CHASE` 使用从 1 开始的编号。
3. 开机约半分钟后，屏幕从 `12:34` 开始演示走时，冒号每秒切换一次。时间按 AON RTC 的经过时长计算，复位后重新开始，未联网校时。若数字错位，按下表核对走线。
4. 复位可重看整段测试。若光点中途跳回左上角、闪烁或无法走到末尾，请保存 `CHASE`、`retries`、`STOP` 日志和灯板照片。

## 左上角起点的走线

从正面看，表中行列从 1 开始。修改 `ap/ap_main.c` 中的 `PC_LAYOUT` 后用 `pixelbuild --local` 编译。默认暂用按列蛇形。

| 第 2 颗方向 | 换列或换行的位置 | PC_LAYOUT |
|---|---|---|
| 向下 | 第 9 颗在第 2 列最下方 | COLUMN_SNAKE |
| 向下 | 第 9 颗在第 2 列最上方 | COLUMN_STRAIGHT |
| 向右 | 第 33 颗在第 2 行最右端 | ROW_SNAKE |
| 向右 | 第 33 颗在第 2 行最左端 | ROW_STRAIGHT |

`ap/matrix.h` 中的 `set_pixel(&panel,x,y,r,g,b)` 使用零起点，x 为 0 到 31，y 为 0 到 7。越界写入会被忽略。
每个颜色通道上限为 8/255，`PC_BRIGHTNESS` 调节受限后的百分比。发送前按比例限制全帧 RGB 数值总和不超过 384。这是软件亮度限制，无法测量或保证实际供电电流。

## 在已有 Ubuntu 虚拟机上编译

沿用已安装的 BK7258 工具链和原仓库。在 Bash 中执行一次以下命令。
本地还没有 dev 分支时，git switch dev 会根据 origin/dev 创建本地跟踪分支。

```bash
cd ~/shizhanpai_bk7258 &&
git fetch origin dev &&
git switch dev &&
bash tools/pixelbuild --install
```

安装时会向 ~/.bashrc 追加 pixelbuild 别名，并立即同步和编译。
重新登录或在当前交互式终端执行 `source ~/.bashrc` 后，可以在任意目录使用以下命令。

- `pixelbuild` 只快进更新 dev 并编译，分支分叉或已跟踪文件有改动时停止。
- `pixelbuild --local` 直接编译当前本地工程，适合有未提交改动时使用。
- 不需要别名时，在 dev 仓库根目录运行 `bash tools/pixelbuild`。
- 取消别名时，从 ~/.bashrc 移除对应的 alias pixelbuild 行，再重新登录。

工具复用同级 SDK，首次缺少子模块时执行初始化。已安装的 SDK 若不匹配则停止。
不会清理 SDK 的未跟踪文件，不会自动推送或烧录。日志位于本目录下的 build.log。
仅在编译成功后使用 `build/bk7258/pixel_clock/package/all-app.bin` 烧录。

## P25 静态电平测试

先断电拔下灯板。已安装别名的虚拟机在 Bash 里执行一次以下命令。变量只对这次编译生效。

```bash
P25_STATIC=1 pixelbuild
```

工具在独立的临时工程中使用 `ap/p25_static.c`，复用原有配置、CP 和分区。日志在 `p25_static.log`。
请等到终端显示“P25 静态测试编译完成”，只烧录最后打印的 `build/p25_static/all-app.bin`。SDK 中途打印的临时工程路径会在编译结束后清理。

测试期间保持灯板断开。串口 115200 8N1 显示 `P25 STATIC START`，随后循环输出 `LOW 5s` 和 `HIGH 5s`，直到断电、烧录其他程序或出错。复位会重新开始。串口检查的是输出寄存器，实际电压用万用表直流电压档测量，黑表笔接主板 GND。可分几个周期测量以下位置。

| 测点 | LOW 期间 | HIGH 期间 |
|---|---|---|
| U18 第 9 脚 GPIO25 或 U22 第 2 脚 A | 约 0 V | 约 3.3 V |
| U22 第 4 脚 Y 或 U21 第 3、4 脚 DIN_5V | 约 0 V | 约 5 V |

若 U22 输入正常而输出异常，检查 U22 第 1 脚 OE# 是否约 0 V、第 5 脚 VCC 是否约 5 V。参见 [74AHCT1G125 数据手册](https://assets.nexperia.com/documents/data-sheet/74AHC_AHCT1G125.pdf)。

恢复矩阵测试时，直接执行 `pixelbuild`，烧录常规路径下的 `build/bk7258/pixel_clock/package/all-app.bin`，然后断电接回灯板。

## 发送时序与故障定位

P25 对应 U18 第 9 脚，U22 第 2 脚是输入，第 4 脚接 U21 第 3、4 脚 DIN_5V。见[原理图](../../SCH_Schematic1_2026-12-17.pdf)。
程序按 GRB 高位优先发送，每位四段。启动时请求 320 MHz 并用 AON RTC 估算平均每段时长。每帧先保持低电平复测，仅当结果落在 302 至 328 ns 才发送。
实际脉宽仍需示波器确认。时钟演示期间每次刷新完成后释放本程序的提频请求。

整帧有 6144 位，数据部分约 7.7 ms。每发送 4 颗灯就恢复本核中断一次，每段屏蔽约 120 µs。
若一组发送及其间隔合计超过 200 µs，程序丢弃本次尝试，等待后从第 1 颗重发。每帧最多尝试 5 次。
`retries` 是累计重试数。此方法无法排除所有中断造成的波形误差。最终灯板显示以实测为准。

| STOP code | 排查方向 |
|---|---|
| -10 | 无有效计时样本 |
| -11、-13、-14 | 连续写入过慢、无匹配延时档或复测漂移 |
| -15 | 分组耗时反复超限，可能发生长中断 |
| -25 | GPIO 配置异常，保留 `GPIO mismatch` 的阶段和寄存器值 |

## 在主机上测试

在本目录执行，无需连接主板。第二项使用模拟 GPIO 和 RTC，覆盖流水、整帧重试、引脚异常与计时失败。

```bash
cc -std=c11 -O2 -Wall -Wextra -Werror tests/test_matrix.c -o /tmp/test_matrix && /tmp/test_matrix
cc -std=c11 -O2 -Wall -Wextra -Werror tests/test_transport.c -o /tmp/test_transport && /tmp/test_transport
```

AP 入口位于 `ap/ap_main.c`。CP、构建模板、配置及分区基于
[Beken SDK projects/app](https://github.com/bekencorp/bk_avdk_smp/tree/c3b560f3b972db7bf3883edaffa3b49060a865cd/projects/app)。
上游许可见 [SDK LICENSE](../bk_avdk_smp/LICENSE)。
