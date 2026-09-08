# KinopioHub.ino

项目版本：**3.0.0**（尚未发布）。

[English](README.md) · [Wiki](https://github.com/skyboooox/KinopioHub/wiki/Arduino-ZH)

KinopioHub 的 ESP32 Arduino 客户端，复用 ESP32 Wi-Fi/TLS 和捆绑的 NATS 库，由 hub.loop() 驱动。自动发现或直连节点，不托管节点。

尚未发布的 v3 重写版。打开 examples/Basic/Basic.ino，在本地配置 Wi-Fi，使用已固定依赖的 PlatformIO 环境。

## 开始使用

在本仓库目录执行：

```sh
pio run
# Flash only when the intended ESP32 is connected:
pio run -t upload
```

变量只保存在 SDK 内存。断网期间可保留当前值；最后一个副本退出后状态消失。

安装、API、配置和测试说明均在 [Wiki](https://github.com/skyboooox/KinopioHub/wiki/Arduino-ZH)。

问题与反馈：[GitHub Issues](https://github.com/skyboooox/KinopioHub.ino/issues) · [许可证](LICENSE)
