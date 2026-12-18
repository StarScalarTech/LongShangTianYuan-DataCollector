# 垄上田园数据采集端硬件

## 电路与制板

| 文件 | 用法 |
| --- | --- |
| [田园208.eprj2](pcb/田园208.eprj2) | 用嘉立创 EDA 专业版打开，查看或编辑 Schematic1 原理图和 PCB1 布局布线。 |
| [原理图 PDF](pcb/SCH_Schematic1_2026-12-18.pdf) | 共两页，可直接查阅接线。 |
| [四层板 Gerber](pcb/Gerber_PCB1_2026-12-18.zip) | 包含铜层、板框、阻焊、丝印和钻孔文件。制板前请用 Gerber 查看器复核。 |
| [板卡 STEP](pcb/3D_PCB1_2026-12-13.step) | 导入机械 CAD 检查装配空间。 |

**版本提示**　板卡 STEP 导出于 2026-12-13，原理图 PDF 和 Gerber 导出于 2026-12-18。打印外壳前，请按当前 PCB 复核板框、安装孔、接口位置和元件高度。修改 PCB 后请重新导出生产文件和板卡模型。

## V10 外壳

[下载外壳套件](enclosure/V10/V10.zip) · [查看全部文件](enclosure/V10/)

- FDM 打印选用 [底壳](enclosure/V10/Base.stl) 和 [上盖](enclosure/V10/Lid_FDM.stl)。[原始上盖](enclosure/V10/Lid.stl) 是另一版本，无需重复打印。
- 修改结构可打开 [整体 STEP](enclosure/V10/Case.step)，也可单独下载 [底壳](enclosure/V10/Base.step) 和 [上盖](enclosure/V10/Lid.step)。
- [PCB 简化模型](enclosure/V10/PCB_reference.stl) 仅供定位参考。实际装配请核对实板。

![V10 外壳预览](enclosure/V10/preview.png)
