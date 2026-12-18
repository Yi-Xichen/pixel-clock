# 桌面像素时钟 · P25 首灯测试

此版本用于自制 BK7258 主板和 32×8 灯板。P25 经 U22 电平转换后接灯板 DIN。
断电接线，确认电源极性与共地。此版本仅向第一颗灯发送 GRB 数据，通道值最高 8/255，
不会清空后续灯珠。测试前建议给灯板重新上电。请保留原来能启动的固件以便恢复。

## 在已有 Ubuntu 虚拟机上编译

沿用已安装的 BK7258 工具链和原仓库。在 Bash 中执行一次以下命令。
本地还没有 dev 分支时，git switch dev 会根据 origin/dev 创建本地跟踪分支。

```bash
cd ~/shizhanpai_bk7258 &&
git fetch origin dev &&
git switch dev &&
bash tools/pixelbuild --install
```

首次运行会向 ~/.bashrc 追加 pixelbuild 别名，并立即同步和编译。
重新登录或在当前交互式终端执行 `source ~/.bashrc` 后，可以在任意目录使用以下命令。

- `pixelbuild` 只快进更新 dev 并编译，分支分叉或已跟踪文件有改动时停止。
- `pixelbuild --local` 直接编译当前本地工程，适合有未提交改动时使用。
- 不需要别名时，在 dev 仓库根目录运行 `bash tools/pixelbuild`。
- 取消别名时，从 ~/.bashrc 移除对应的 alias pixelbuild 行，再重新登录。

工具复用同级 SDK，首次缺少子模块时执行初始化。已安装的 SDK 若不匹配则停止。
不会清理 SDK 的未跟踪文件，不会自动推送或烧录。日志位于本目录下的 build.log。
仅在编译成功后使用 `build/bk7258/pixel_clock/package/all-app.bin` 烧录。

## 串口验收

以 115200 8N1 观察 WS25V2 日志。程序在 AP0 运行，保持 P25 低电平，
用 AON RTC 估计发送循环耗时。EST 是软件估算值，实际脉宽须用示波器确认。
预期首灯依次显示低亮度红、绿、蓝和熄灭，每个状态约 1.5 秒，共三轮。
DONE 表示发送流程完成，灯珠是否响应要看实物。复位可重复测试。

| 日志 | 含义 |
|---|---|
| STOP -10 或 -11 | 计时样本无效或延时循环不适用 |
| STOP -12 或 -13 | 延时参数或实测均值不在预设范围 |
| DRIFT 或 STOP -14 | 发送前复测与预期不符 |
| STOP -25 | GPIO 模式、复用或电平配置异常 |

若出现错误，请保留从 WS25V2 START 到 STOP 的串口输出。
单灯诊断只在 24 位发送期间短暂屏蔽本核中断，不能直接扩展为 256 颗灯的整屏刷新。

AP 入口位于 ap/ap_main.c。CP、构建模板、配置及分区基于
[Beken SDK projects/app](https://github.com/bekencorp/bk_avdk_smp/tree/c3b560f3b972db7bf3883edaffa3b49060a865cd/projects/app)。
上游许可见 [SDK LICENSE](../bk_avdk_smp/LICENSE)。
