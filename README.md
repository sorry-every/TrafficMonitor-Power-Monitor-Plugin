# TrafficMonitor CPU/GPU 功耗监控插件

这是一个面向 TrafficMonitor V1.86 x64 的纯插件，用于在 TrafficMonitor 中显示 CPU Package 功耗和 AMD GPU 功耗。

## 功能

- CPU 功耗：Intel RAPL Package Energy，适用于 Intel 处理器。
- GPU 功耗：AMD ADL/PMLog，适用于 AMD Radeon 显卡。
- 通过 TrafficMonitor 插件接口提供 `CPU Power`、`GPU Power` 和「今日用电」三个显示项目。
- 自动记录 CPU、GPU 的用电量。在功耗项目上右键可查看分项和合计（kWh），也可按时间段筛选。
- 插件为单个 x64 DLL，不修改 `TrafficMonitor.exe`、`OpenHardwareMonitorApi.dll` 或 `LibreHardwareMonitorLib.dll`。
- 不需要安装 AIDA64、HWiNFO 等外部监控软件。

## 已测试环境

- TrafficMonitor V1.86 x64
- Intel Core i5-13490F
- AMD Radeon RX 5700 XT
- Windows x64

在上述环境中，插件能够连续读取并显示 CPU、GPU 功耗。不同处理器、显卡或 TrafficMonitor 版本可能提供不同的传感器接口；读取不到时会显示 `N/A`，不会影响 TrafficMonitor 主程序。

## 安装

1. 退出 TrafficMonitor。
2. 将 `plugins/PurePower.dll` 复制到 TrafficMonitor 安装目录的 `plugins` 文件夹。
3. 启动 TrafficMonitor。
4. 右键点击 Windows 任务栏里 TrafficMonitor 显示的读数，打开「显示设置」，勾选「今日用电」。如需分别显示实时功耗，也可勾选 `CPU Power` 和 `GPU Power`。

使用官方 V1.86 x64 发行包时，插件只需要这一个 DLL。CPU RAPL 读取要求 TrafficMonitor 自身的“硬件监控”功能已开启，并且主程序能够正常初始化其硬件监控通道。

## 查看用电量

任务栏的「今日用电」显示当前自然日已记录的用电量。左键或右键点击它可打开历史统计。也可在 TrafficMonitor 的主窗口或任务栏显示区域右键点击 `CPU Power` 或 `GPU Power`。

- **5小时、12小时、24小时**以查询时刻为终点，向前计算对应的时长。
- **今天、本周、本月**从本地日历的起点统计到查询时刻。自然周从周一零点开始，自然月从月初零点开始。**上周、上月**分别查询完整的上一自然周、上一自然月。
- 使用**自定义时间**可选择起止日期和时间（精确到分钟）。开始时刻计入，结束时刻为区间上界。
- 统计窗口显示 CPU、GPU 各自的用电量和有效采样时长。合计只包含这两个传感器实际记录的用电量。TrafficMonitor 退出、系统休眠或传感器不可用期间可能缺少采样。

历史从新版插件首次运行后开始积累，保存在 TrafficMonitor 配置目录的 `plugins` 子目录中。插件按分钟汇总。查询边界截断某分钟的采样记录时，按该分钟内采样时段的重叠比例估算。

## 卸载

退出 TrafficMonitor 后删除 `plugins/PurePower.dll`，再从显示项目中移除对应项目即可。卸载不需要恢复或替换 TrafficMonitor 的任何核心文件。

## 编译

本项目使用 Visual C++/CLI 编译。打开 x64 Visual Studio Developer Command Prompt 后执行：

```bat
build.cmd
```

生成文件为 `plugins/PurePower.dll`。

在同一个命令行中可以运行用电量回归测试。

```bat
cl /nologo /std:c++17 /EHsc /utf-8 /W4 /MD tests\EnergyHistoryTests.cpp EnergyHistory.cpp /Fo:build\ /Fe:build\EnergyHistoryTests.exe
build\EnergyHistoryTests.exe build
```

插件通过反射调用 TrafficMonitor 已加载的 LibreHardwareMonitor Ring0 读取入口来获取 Intel RAPL 数据；这样可以复用主程序已经打开的驱动句柄，不重复安装驱动。AMD GPU 功耗则通过显卡驱动提供的 ADL 接口读取。

## 兼容性与限制

- 当前发布包针对 TrafficMonitor V1.86 x64；x86、ARM64 或其他版本不保证兼容。
- Intel 非 RAPL 平台、禁用硬件监控、驱动不提供传感器时，CPU 功耗可能为 `N/A`。
- AMD 驱动未提供 PMLog/Overdrive 功耗接口时，GPU 功耗可能为 `N/A`。
- 插件不执行超频、调压、风扇控制等写操作，只读取功耗数据。

## 许可证

本插件代码使用 MIT License。`include/PluginInterface.h` 保留 TrafficMonitor 原始版权声明，并作为第三方接口文件单独说明；详见 `THIRD_PARTY_NOTICES.md`。
