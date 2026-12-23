# BKFIL · Windows 烧录工具

[项目首页](../../README.md) · [固件编译与配网](../../software/pixel_clock/README.md)

[下载 BKFIL Windows 4.1.2.260525141 原始压缩包](BKFIL_windows_4.1.2.260525141.zip)

此文件来自原仓库的「立创·实战派BK7258 / 1、官方烧录工具」。仓库只保留原始 ZIP，解压后请保留程序、DLL 和资源目录的相对位置。

## 烧录时钟固件

1. 确认 `pixelbuild` 已报告编译成功，将最后打印的 `all-app.bin` 复制到 Windows。常规时钟固件位于 `software/pixel_clock/build/bk7258/pixel_clock/package/all-app.bin`。请勿选用 `p25_static` 下的电平测试固件。
2. 完整解压工具包，打开 `BKFIL.exe`。用支持数据传输的 USB 线连接主板下载口，在 Windows 设备管理器中确认对应的 COM 端口，关闭占用该端口的串口终端。
3. 在 BKFIL 中选择 BK7258 和对应的 COM 端口，加载本次编译的 `all-app.bin`。核对文件后启动下载，按工具提示完成复位。写入期间保持连接，直至工具报告成功。
4. 重新启动时钟。首次使用时，在灯板显示 **AP** 后连接 `PixelClock-Setup`，打开 [配网页面](http://192.168.4.1/)。如果已有可用的 Wi-Fi 配置，时钟会直接联网。

如需保留配网、相册和显示设置，请避免全片擦除。找不到串口时先检查 USB 线、端口和 USB 转串口驱动。若一直等待连接，请确认串口没有被其他程序占用，再按主板的下载流程重试。
