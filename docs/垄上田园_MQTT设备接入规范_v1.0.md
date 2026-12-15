# 垄上田园 · MQTT 设备数据接入规范

**协议版本 1.0　｜　联调设备 `demo001`　｜　2026-12-15**

设备每 10 秒提交一次五项气象和四项土壤数据。两个传感器已接入，字段名、单位和协议版本保持不变。默认关闭土壤模拟，探头缺测时保留气象数据并发送 `"soil": null`。

**联调注意**　当前探头悬空。`simulated: false` 表示来自硬件，不能证明探头已经入土。设备没有入土检测字段，请在平台单独标记调试期，确认安装和校验完成后再启用生产统计、告警和灌溉联动。

## 1. 连接与订阅

| 项目 | 约定 |
| --- | --- |
| Broker | broker.example.org（请替换） |
| 传输 | MQTT 3.1.1，TCP 1883，当前接入参数未启用 TLS |
| 设备 ID 与设备端 Client ID | `demo001`，一板一号 |
| Keep Alive | 60 秒 |
| 数据发布 | `device/demo001/data`，QoS 1，Retain 关闭 |
| 健康上报 | `device/demo001/health`，每 60 秒，详见 [健康报文](demo001_MQTT健康上报.md) |
| 状态发布 | `device/demo001/status`，QoS 1，纯文本 |
| 数据编码 | UTF-8，每条 MQTT 消息承载一个完整 JSON 对象 |
| 联调频率 | 每 10 秒一条，服务端不应将频率写死 |

服务端请使用独立的订阅账号和唯一的 Client ID。**不要用 `demo001` 作为服务端订阅客户端的 Client ID**，以免挤掉在线设备。连接凭据单独交付。当前明文端口适用于本轮联调，生产环境建议协商 TLS。

多设备接入时，可按授权范围订阅 `device/+/data` 和 `device/+/status`。以主题的第二段作为设备 ID，并校验它与数据正文中的 `device_id` 一致。

## 2. 数据报文

主题为 `device/demo001/data`。以下为联合报文格式示例（设备号与数值为示例）。探头悬空，仅供验证解析与单位。服务端直接使用 JSON 数字，不再除以 10。

```json
{
  "protocol_version": "1.0",
  "device_id": "demo001",
  "timestamp": "2026-12-15T09:25:12.355Z",
  "weather": {
    "simulated": false,
    "temperature_c": 22.0,
    "humidity_pct": 50.0,
    "pressure_kpa": 102.0,
    "co2_ppm": 1000,
    "illuminance_lux": 70
  },
  "soil": {
    "simulated": false,
    "temperature_c": 17.4,
    "moisture_pct": 0.0,
    "ph": 6.30,
    "ec_us_cm": 0
  }
}
```

### 2.1 顶层字段

| 字段 | JSON 类型 | 含义与处理 |
| --- | --- | --- |
| `protocol_version` | string | 固定为字符串 `"1.0"`，保留小数点及末尾的 0 |
| `device_id` | string | 设备唯一标识，本次为 `demo001` |
| `timestamp` | string | 气象采样时间，UTC，格式为 `YYYY-MM-DDTHH:mm:ss.sssZ` |
| `weather` | object，必填 | 五项气象数据和来源标记 |
| `soil` | object 或 null，可省略 | 土壤数据。兼容本轮早期仅含气象数据的报文 |

顶层必填字段为 `protocol_version`、`device_id`、`timestamp`、`weather`。ML307C 提供 UTC，MCU 上电后校时，每 30 分钟复校。RTC 读数异常时提前校时，必要时根据最近一次有效模块时间临时计时，最长一小时。无可信时间或无新鲜气象样本时暂停数据发送。数据库保存 UTC 和服务器接收时间，展示时转换时区。示例对应北京时间 2026-12-15 17:25:12.355。

### 2.2 气象字段

| 字段路径 | JSON 类型 | 含义与处理 |
| --- | --- | --- |
| `weather.simulated` | boolean | 当前为 `false`，表示气象百叶箱实测 |
| `weather.temperature_c` | number | 空气温度，℃，允许负值 |
| `weather.humidity_pct` | number | 空气相对湿度，%RH，0–100 |
| `weather.pressure_kpa` | number | 大气压，kPa。若显示为 hPa，乘以 10 |
| `weather.co2_ppm` | integer | 二氧化碳浓度，ppm |
| `weather.illuminance_lux` | integer | 光照度，lx |

本组字段均必填。若来源标记为 `true`，应单独标注为模拟数据并排除出实测统计。接入联调初期出现过五项气象数值直接放在顶层的旧报文。历史数据兼容时可在缺少 `weather` 时读取旧字段；新报文以分组为准，不重复写入顶层数值。

### 2.3 土壤字段

| 字段 | 类型 | 含义 | 串口原始字段及换算 |
| --- | --- | --- | --- |
| `soil.simulated` | boolean | 硬件读数为 false，历史演示为 true | 仅 MQTT 来源标记 |
| `soil.temperature_c` | number | 土温，℃，支持负值 | temp_c_x10 ÷ 10 |
| `soil.moisture_pct` | number | 含水率，% | moisture_x10 ÷ 10 |
| `soil.ph` | number | pH，无量纲 | ph_x10 ÷ 10 |
| `soil.ec_us_cm` | integer | 电导率，µS/cm | ec_us_cm 原值 |

零值和缺测应分开处理。水分与 EC 均为 0 时，保留原始读数并结合现场安装状态判断。缺测时整组为 null。当前探头不提供氮磷钾、盐度或 TDS。

| 设备状态 | 数据主题 | 健康主题 |
| --- | --- | --- |
| 四项读取成功 | soil 为对象，simulated 为 false | soil_enabled 与 soil_online 均为 true |
| 已启用但无新鲜数据 | soil 为 null | soil_enabled 为 true，soil_online 为 false |
| 手动停用且模拟关闭 | soil 为 null | 两项均为 false |

数据和健康主题独立采样，切换状态时可能有短暂差异。

## 3. 服务端处理规则

1. **解析与校验**　按主题区分数据和状态消息。数据主题只解析 JSON 对象。检查版本、设备 ID、时间格式和数字类型。未知扩展字段可忽略。错误报文记录原因并隔离。
2. **幂等入库**　QoS 1 可能导致重复投递。建议以 `(device_id, timestamp)` 为唯一键，按同一采样事件去重。乱序到达时可补存历史记录，避免旧样本覆盖较新的实时值。
3. **隔离模拟值**　仅当 `soil.simulated === false` 且测量字段有效时，才允许作为土壤实测数据使用。为 `true` 时在界面标注“模拟”，不纳入生产统计、告警、自动灌溉或施肥控制。标记缺失、为字符串或类型异常时按来源未知处理。
4. **处理缺测**　若 `soil` 缺失、为 `null` 或不完整，保留有效气象数据。土壤缺测值存空，不填 0，不把上次读数标成新数据。
5. **现场验收**　按设备记录入土时间，悬空期间的数据仅保留作通信测试。

## 4. 在线状态

状态主题为 `device/demo001/status`。消息是大小写敏感的 UTF-8 纯文本，不带 JSON 引号。

| 正文 | 发送时机 |
| --- | --- |
| `online` | MQTT 连接成功后主动发布 |
| `offline` | 计划停止上传、正常退出前主动发布 |

本次未启用遗嘱消息。异常掉电或网络中断可能不会出现 `offline`。建议结合最后一次收到数据的时间判断在线状态。当前 10 秒周期下，可先将连续 30 秒无新数据标为“数据延迟”，连续 90 秒无新数据标为“疑似离线”。这是服务端建议阈值，采样周期改变时应同步调整。

## 5. 联调验收

- [ ] 订阅端能收到 `online` 和数据主题中的 JSON，且设备保持在线。
- [ ] 五项气象数据单位正确。夜间光照 0 正常显示，UTC 转北京时间仅转换一次。
- [ ] 核对四项单位、零值和 null。模拟与悬空数据不参与生产联动。
- [ ] 核对健康主题中的 soil_enabled 和 soil_online，拔掉探头时气象数据仍可入库。
- [ ] 仅气象报文、重复报文和乱序报文均可正确处理。
- [ ] 通过服务端订阅日志、入库记录以及最新数据页面交叉核对。设备侧发送日志只能证明已提交发送，不能单独证明服务端已入库。

本文定义平台 MQTT 报文。调试串口内部的 `seq`、`*_x10`、`lux` 及测试日志字段不属于本版平台报文。
