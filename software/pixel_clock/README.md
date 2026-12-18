# 桌面像素时钟 · BK7258 启动验证

在主仓库根目录初始化子模块并安装 SDK 所需的编译环境后执行以下命令。

```bash
git submodule update --init --recursive
make -C software/pixel_clock bk7258
```

编译产物在本目录的 build/ 下。先打开开发板的日志串口再复位，搜索
`PIXEL_CLOCK READY (BK7258 AP)`。该日志只在启动时打印一次。
此版本验证 AP 进入 main 并完成 bk_init 调用，未配置灯板、Wi-Fi 或时钟。

AP 入口位于 ap/ap_main.c。CP 启动逻辑、构建模板、配置与分区来自
[Beken SDK 的 projects/app](https://github.com/bekencorp/bk_avdk_smp/tree/c3b560f3b972db7bf3883edaffa3b49060a865cd/projects/app)。
模板已调整 SDK 路径、版本及 AP 入口与组件依赖。上游许可见
[SDK LICENSE](../bk_avdk_smp/LICENSE)。默认使用同级 bk_avdk_smp。
