# 1.1.1 离线回归

在本目录用 PowerShell 运行。参数为完整工程根目录和 Zig 编译器路径。所有测试在主机模拟，不连接串口，不修改板子。请在工程副本内执行，脚本在本目录生成同名 C 文件和测试程序。需要 Python 3 和 Zig。

```powershell
$project=(Resolve-Path ../..).Path
$zig=(Get-Command zig.exe).Source
foreach($name in 'storage','serialpaths','sensors','rtcstress','soak','storm'){
  python "$name.py" $project $zig
  if($LASTEXITCODE -ne 0){throw $name}
}
python soak.py $project $zig 31000
python storm.py $project $zig 31000
```

soak 与 storm 每组共 24 个 180 天场景。上传和健康调度、EN 保护逻辑使用源码，外设和时间使用桩函数。混合故障轮次不要求零漏报，观察重启间隔、越界发送和故障恢复。storage 注入断电写入、位翻转与模拟总线故障，serialpaths 检查通道 AT 响应和 UART 发送失败，sensors 依赖同级 station_guard 的模拟 HAL，rtcstress 包含 RTC 寄存器模拟。代码提取使用函数边界，重命名函数后需要同步修改。
