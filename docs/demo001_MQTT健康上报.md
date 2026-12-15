# demo001 设备健康状态上报

订阅 `device/demo001/health`，MQTT QoS 1，每 60 秒一条 UTF-8 JSON。服务端需要允许设备发布此主题，并给后台订阅账号授予读取权限。原有 `device/demo001/data` 气象数据和 `device/demo001/status` 在线状态格式不变。

## 设备端报文示例

CN3 土壤通道默认启用，地址 81。soil_online 仅表示收到新鲜有效的传感器帧。探头悬空也可能在线。请结合 [数据接入规范](垄上田园_MQTT设备接入规范_v1.0.md) 判断是否纳入生产统计。

```json
{
  "protocol_version": "1.0",
  "device_id": "demo001",
  "firmware": "1.1.1",
  "timestamp": "2026-12-15T09:25:04.542Z",
  "uptime_s": 36,
  "signal_csq": 25,
  "mqtt_connected": true,
  "weather_online": true,
  "soil_enabled": true,
  "soil_online": true,
  "rtc_valid": true,
  "reset_reason": "pin",
  "watchdog_resets": 1,
  "modem_resets": 0,
  "weather_errors": 0,
  "upload_sent": 1,
  "upload_skipped": 0,
  "upload_failures": 0,
  "pending_records": null
}
```

## 字段与处理

| 字段 | 含义 |
| --- | --- |
| protocol_version / firmware / device_id | 报文版本、固件版本、设备编号 |
| timestamp / rtc_valid | 健康快照的 UTC 时间。时钟无效时为 null，rtc_valid 为 false，此时使用服务器接收时间 |
| uptime_s / reset_reason | MCU 本次启动后的运行秒数、本次启动复位原因 |
| signal_csq | ML307C 信号强度原始值 0～31，未知或查询失败时为 null |
| mqtt_connected | 发布前通道 4 连接检查结果。断网时无法发出本报文，后台应根据最后接收时间判断离线 |
| weather_online | 气象盒最近一次采样成功并且仍在有效期内 |
| soil_enabled / soil_online | 实体土壤探头是否启用、是否有新鲜实测值。未启用时均为 false，模拟土壤数据不计入在线状态 |
| watchdog_resets | 备份域保留的看门狗复位累计次数。示例中的历史计数含故障注入测试 |
| modem_resets | 本次 MCU 启动后自动触发的 EN 断电重启次数 |
| weather_errors | 气象采集失败计数，重新配置总线时清零 |
| upload_sent / upload_skipped | 当前联合数据上报计划中交给模块的条数、跳过的发送时隙数 |
| upload_failures | 有新样本时，向模块提交气象报文失败的尝试次数，包含重试。不能据此推算服务器丢包数 |
| pending_records | 当前没有离线缓存统计，固定为 null |

设备启动后先等待模块就绪并校验配置，再发送第一条健康快照。气象传感器故障时仍独立上报。关闭周期上传也会停止健康上报。健康报文不做历史补传。建议后台连续 3 个周期未收到时标记为通信异常，并结合气象数据主题排查权限。

串口命令 `@report` 返回本机诊断信息。submitted 表示交给模块的健康报文数，skipped 表示未能提交的次数，last 是最近提交的 JSON。服务器只接收 last 中的对象。模块发布指令不返回服务器入库结果。
