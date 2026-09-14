# KinopioHub.ino

[English](README.md) · [Wiki](https://github.com/skyboooox/KinopioHub/wiki/Arduino-ZH)

KinopioHub 的 ESP32 Arduino 客户端，复用 ESP32 Wi-Fi/TLS 和捆绑的 NATS 库，由 hub.loop() 驱动。自动发现或直连节点，不托管节点。

请从此源码检出构建。打开 `examples/Basic/Basic.ino`，在本地配置 Wi-Fi，使用已固定依赖的 PlatformIO 环境。

## 开始使用

在本仓库目录执行：

```sh
pio run
# Flash only when the intended ESP32 is connected:
pio run -t upload
```

通过 `Hub("demo")` 指定命名空间，再调用 `hub.var("battery")`。`Hub()` 在首次 `namespaceName()` 或 `begin()` 时生成独立 UUID，并在该 Hub 的生命周期中保留；通常在 Wi-Fi 启动后调用 `begin(config)`。共享数据需要相同的显式命名空间。

变量只保存在 SDK 内存。断网期间可保留当前值；最后一个副本退出后状态消失。

安装、API、配置和测试说明均在 [集中手册](https://github.com/skyboooox/KinopioHub/blob/main/docs/arduino.zh.md) 与 [Wiki](https://github.com/skyboooox/KinopioHub/wiki/Arduino-ZH)。

连接后，通过 `hub.var("battery").pub(80)` 发布事件，`sub(callback)` 接收数据，`handle(callback)` 返回 JSON 响应。`req(onReply)` 发送 JSON null，由持续调用的 `hub.loop()` 推进完成。`get(fallback)` 读取自有的本地 JSON，`watchValue(callback)` 监听当前值；长名称为 `publish`、`subscribe`、`request`。

参见[消息示例](examples/Messaging/Messaging.ino)与[消息语义](https://github.com/skyboooox/KinopioHub/blob/main/docs/messaging.zh.md)。请求、订阅就绪和 drain 均需继续运行 loop；离线事件不会缓存。

ESP32 基础 API 使用精确消息名称，每个请求只接收一个响应。处理器可调用 `context.defer()`，稍后在 `loop()` 中完成返回的句柄；`hub.drain()` 是唯一的有界排空操作。默认限制为 32 个变量、64 KiB 状态、16 个消息订阅、4 个进行中请求、1 KiB 业务载荷，以及全局 16 条 / 16 KiB 消息队列（每订阅 2 条 / 4 KiB）。不提供公开 Headers、Queue Group、通配符订阅、多响应收集或其他实例健康缓存。原生 NATS Headers 按 1 KiB / 16 项校验，丢弃应用字段，并支持无响应者状态。

定期心跳只保留自身身份、SDK/版本、连接与健康，有错误时附带当前错误；不保存其他设备的健康报告。

问题与反馈：[GitHub Issues](https://github.com/skyboooox/KinopioHub.ino/issues) · [许可证](LICENSE)
