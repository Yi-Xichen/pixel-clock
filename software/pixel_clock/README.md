# 桌面像素时钟 · CLOCK5.1

BK7258 AP 通过 GPIO25 和 U22 驱动一块 32×8 的 WS2812B 灯板。断电接线，数据线接 DIN，确认极性与共地。正面横放时，起点在左上角，逐列蛇形排列。保留已实板验证的 [V3.0 流水和演示时钟](https://github.com/Yi-Xichen/pixel-clock/tree/stable/v3.0)。

## 首次安装和更换网络

已安装别名的虚拟机只需执行一次以下命令，工具会同步 dev 并编译。

```bash
pixelbuild
```

1. 编译成功后烧录最后一行打印的 `all-app.bin`。开机时，时钟先扫描附近网络，最多等待扫描事件 6 秒。热点就绪后才开始计时 2 分钟。
2. 灯板显示橙色 **AP** 时，手机直接连接 **PixelClock-Setup**，无需热点密码。手机若保留旧版加密热点记录，可先忽略该网络再重连。提示无互联网时选择继续连接。一次只连接一台手机。
3. 用手机浏览器打开 **http://192.168.4.1/**。页面由时钟提供，无需外网。**热点与 HTTP 均不加密，附近的人可能看到提交的密码，也可能抢先连接并修改配置。请只在可信环境中配网。**
4. 在“附近的 Wi-Fi”中选择家里的 2.4 GHz 网络，名称自动填入，输入路由器密码后点“连接并保存”。隐藏网络或未扫描到的网络可手动输入。名称为 1～32 个 UTF-8 字节，密码为 8～63 个字节。路由器需使用个人密码，暂不支持开放、企业认证或需网页登录的网络。
5. 提交后热点断开，时钟尝试联网。取得 IPv4 地址后才把新配置写入 EasyFlash。串口 `CLOCK5 config saved` 表示已写入并回读。若出现 `save failed`，本次仅使用内存中的新配置。校时成功后显示北京时间。

**以后换网络只需重新开机，重复第 2～4 步。** 每次开机热点开放约 120 秒，期间暂不连接路由器。提交后提前结束。热点关闭后不在家庭局域网提供配网页面。

| 情况 | 时钟行为 |
|---|---|
| 已经保存过 Wi-Fi | 超时后自动连接上次的网络。可在网页点“直接使用上次的网络”提前连接 |
| 首次配网错过 2 分钟 | 热点关闭，显示 `--:--` 和橙点。重新开机即可再试 |
| 提交的网络约 40 秒未拿到 IP | 保留原配置，重新显示 AP 并开放 2 分钟，可再次连接手机填写 |
| 已拿到 IP 但没有外网 | 网络配置已通过连接检查，蓝点表示仍在等待校时 |

### 附近的 Wi-Fi

- 时钟每次进入配网模式时扫描一次。按信号强度排序，同名只保留信号最强的一项，最多列出 20 个 2.4 GHz WPA/WPA2/WPA3 个人网络。信号标为强、中、弱。列表不代表实际连接一定成功。
- 刷新网页使用同一份扫描结果，避免手机连着热点时切换信道。要重新扫描，可重新开机。若扫描超时或没有可选网络，仍可直接填写名称和密码。
- 用串口查看 `CLOCK5.1 scan rc=0 networks=...` 和 `CLOCK5.1 AP OPEN`，应用不在这些提示中打印网络名称和密码。

### 密码存放

- Python 3 只负责把网页嵌入固件。编译工具不再生成、读取或打印热点密码，也不会删除旧版虚拟机里的 `~/.config/pixel-clock/ap.key`。
- 设备在 EasyFlash 中明文保存路由器配置。页面不回显已保存的密码。SDK 调试级别日志可能包含密码，请勿分享带密码的终端截图和日志。
- 本版不再将路由器密码编入固件，也不读取或删除旧版 `~/.config/pixel-clock/wifi.json`。旧配置文件及旧固件可能仍含路由器密码。

## 开机和校时

使用 115200 8N1 查看串口。开机时先进入配网界面，退出配网后到首次取得有效时间前显示 `--:--`，不会显示虚构时间。

| 显示状态 | 串口提示 | 含义 |
|---|---|---|
| 橙色 AP | `CLOCK5.1 AP OPEN PixelClock-Setup` | 等待手机配网 |
| 右下角橙点 | `CLOCK5 WIFI joining` 或 `WIFI offline` | 等待 Wi-Fi 和 IPv4 地址 |
| 右下角蓝点 | `CLOCK5 WIFI got IPv4` 或 `NTP unavailable` | 等待网络校时 |
| 状态点熄灭 | `CLOCK5 NTP OK UTC+8` | 当前这一轮已校时 |

显示 24 小时制北京时间（UTC+8），冒号每秒切换。校时后按 AON RTC 经过时间走时，**断网仍走时，断电或复位后需重新校时**。RTC 未经外部校准，离线时间越长偏差可能越大。

- SDK 自动重连。使用已保存的配置连续 90 秒没有 IPv4 地址时重新启动 STA。若一直显示橙点，检查 Wi-Fi 名称、密码、信号和路由器 DHCP。
- 获取 IPv4 后按顺序尝试 `ntp.aliyun.com` 和 `time.cloudflare.com`。成功后每 6 小时校时，断线重连后立即重试。两台服务器均失败则 60 秒后重试。持续蓝点时检查 DNS 和出站 UDP 123。
- 网络任务与显示任务分开。校时采用 SNTP，校验服务器模式、层级、请求对应关系与响应时间，未启用认证。仅用于桌面显示。
- 保留 V3 的亮度限制。应用层可调用 `pc_set_brightness(0..100)`，0 为熄屏，100 仍受单通道 8/255 和全帧通道和 384 限制。尚未绑定实体按键。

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

恢复联网时钟时，直接执行 `pixelbuild`，烧录常规路径下的 `build/bk7258/pixel_clock/package/all-app.bin`，然后断电接回灯板。

## 显示驱动和测试

AP 入口为 `ap/ap_main.c`。与 V3 一样，P25 每次发送 4 颗再恢复本核中断。过长的中断会触发整帧重发。网络活动期间若出现 `display retry`，程序会重新校准重试。反复失败或出现 `STOP` 时请保留相关 CLOCK5 日志，先检查是否需要遮盖敏感信息。

在本目录执行主机测试，无需连接主板。覆盖附近网络排序和去重、HTML 转义、配网页面表单解析、来源检查、矩阵映射、GRB 编码、亮度限制、NTP 报文检查、跨日和离线走时、模拟发送与重试。

```bash
for f in tests/test_*.c; do
    cc -std=c11 -O2 -Wall -Wextra -Werror "$f" -o /tmp/pixel-test && /tmp/pixel-test || break
done
```

CP、构建模板、配置及分区基于
[Beken SDK projects/app](https://github.com/bekencorp/bk_avdk_smp/tree/c3b560f3b972db7bf3883edaffa3b49060a865cd/projects/app)。
上游许可见 [SDK LICENSE](../bk_avdk_smp/LICENSE)。
