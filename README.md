# 垄上田园数据采集端

基于 STM32H7B0VBT6 的双路 RS485 农业采集终端。固件解析 Modbus RTU 数据，通过 ML307C 发送 MQTT JSON。Windows 上位机通过 ST-LINK 虚拟串口读取数据、导出 CSV 和配置服务器。

**已有设备**可直接[下载 Windows 上位机](tools/dist/H7_Field_Station.exe)，在 GitHub 文件页选择 Download raw file。无需安装 Python。请配合 1 Mbps 版本固件使用。

[硬件资料](hardware/) 包含原理图、嘉立创 EDA 工程、Gerber、板卡 STEP 和 V10 外壳打印文件。

## 第一次使用

1. 断电接线。CN3 接土壤探头，CN4 接气象盒。两路端子均为 1 GND、2 A、3 B、4 VBUS。接入前核对实物针脚、电源极性和传感器额定电压。两路独立，CN3 土壤地址 81（0x51），CN4 气象地址 1，均为 4800 8N1，每 2 秒读取一次。
2. 安装物联网卡，连接 ST-LINK V3 和主板电源。上位机选择 STLink Virtual COM Port，点击连接。调试口为 1000000 8N1，不能由多个程序同时占用。
3. 查看实时监测。气象盒提供温度、湿度、气压、CO₂ 和光照。土壤探头未接时显示超时，接入后自动轮询。四参数探头已通过实板通信验证，界面和 CSV 记录土温、含水率、pH、EC。探头悬空时的读数不代表土壤状况。
4. 在服务器配置页填写地址、端口、账号、密码、客户端 ID、发布主题和上传间隔。先确认服务器允许该账号发布，再点击“配置并开始上传”。普通 TCP 1883 不加密，请评估网络环境。外置 W25Q512 会保存配置，请保护设备和备份。
5. 等待模块启动、注册网络和校时。用独立客户端订阅设定的数据主题和健康主题，确认时间戳持续更新。设备发送计数不代表服务器已入库。

## 数据与部署

公开版设备号为示例值 demo001。部署前在 [platform_json.h](Core/Inc/platform_json.h) 中设置唯一 DEVICE_ID 并重新编译。MQTT 客户端 ID 和数据主题在上位机中单独配置，例如 device/demo001/data。健康主题由固件生成，例如 device/demo001/health，每 60 秒上报。服务器地址与凭据自行提供。

**土壤数据**　默认关闭模拟。读取成功时 soil.simulated 为 false，未接、超时或数据失效时 soil 为 null。健康主题的 soil_online 表示通信和样本状态。探头是否入土需单独确认。服务器应隔离历史模拟值及悬空测试数据。

**验证范围**　四参数版重启后两路各连续采集 22 次，无失败。此前一小时稳定性测试仅接气象盒。详见 [四参数变更说明](docs/四参数接入变更.md)。

## 固件编译和下载

- 使用 STM32CubeIDE 2.2.0，选择 File → Import → Existing Projects into Workspace，选中仓库根目录。工程名 LSTY_H7_4G。已包含使用到的 HAL、CMSIS 和启动文件。
- 选择 Debug，执行 Build Project，用 ST-LINK 通过 SWD 下载。默认 24 MHz，连接不稳定时可降低 SWD 频率。Debug-2MiB 是特定样片的实验配置，正常部署使用 128 KiB 的 Debug。
- 默认关闭 LTDC。字库工具保留，外置字库文件、生产配置、服务器凭据和实板日志不随仓库发布。第三方组件的许可见 Drivers 内各 LICENSE.txt。

## 上位机源码和验证

在仓库根目录用 Python 3.13 运行以下命令。最后一行用于重新打包 Windows 单文件程序。

~~~powershell
python -m pip install -r tools/requirements.txt
python tools/station.py
python tools/test_cloud_setup.py
python tools/test_reconnect.py
python -m pip install pyinstaller==6.22.3
python -m PyInstaller --onefile --windowed --name H7_Field_Station --distpath tools/dist tools/station.py
~~~

关闭上位机串口后可执行 python tools/vcp_stress.py --port COM13 --count 5000，将 COM13 替换为实际端口。串口终端可依次发送 @config、@sensors、@modem、@probe、@upload 和 @report，每条命令以换行结束。

## 详细文档

- [上位机操作](docs/串口上位机.md) · [RS485 接线与寄存器](docs/RS485.md)
- [MQTT 数据格式](docs/垄上田园_MQTT设备接入规范_v1.0.md) · [健康报文](docs/demo001_MQTT健康上报.md)
- [故障排查与看门狗](docs/采集上传与看门狗.md) · [板级调试记录](docs/板级调试记录.md) · [离线故障模拟](tests/field_reliability/README.md)
