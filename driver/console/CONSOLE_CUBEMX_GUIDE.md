# console 模块配置说明

`console.c` 使用 USART2 输出调试日志，USART1 保留给 ESP32 AT 固件。

## CubeMX 配置

- USART2 使用异步模式，115200、8N1、无流控。
- USART2_TX 使用 DMA1 Stream6、Channel 4、Normal 模式。
- USART2 全局中断和 DMA1 Stream6 中断优先级设为 5。
- USART1 使用异步模式，115200、8N1、无流控，并开启 USART1 全局中断。

## 运行方式

应用任务调用 `console_log()`。函数先在调用者栈上完成格式化，再把完整日志消息放入 FreeRTOS 队列。队列支持多个任务并发写入，因此日志不会因 StreamBuffer 的单写入者限制而破坏内部状态。

`log` 任务从队列取出消息，通过 USART2 TX DMA 发送。DMA 启动、总线忙和完成等待都有超时，串口异常不会永久挂起日志任务。

```c
console_log("[WIFI] connected, RSSI %d\n", rssi);
```

日志队列满时，新消息会被丢弃。该行为用于保证业务任务不会因调试输出阻塞。

## HAL 回调

`console.c` 实现以下全局回调。

- `HAL_UART_TxCpltCallback()` 处理 USART2 DMA 发送完成。
- `HAL_UART_RxCpltCallback()` 处理 USART2 控制台接收和 USART1 ESP32 接收。
- `HAL_UART_ErrorCallback()` 在串口接收错误后重新启动中断接收。

工程中不要再定义同名 HAL 回调。如需增加处理逻辑，应合并到这些回调中。
