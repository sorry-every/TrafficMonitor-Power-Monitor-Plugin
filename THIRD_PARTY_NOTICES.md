# 第三方声明

## TrafficMonitor 插件接口

`include/PluginInterface.h` 来自 [zhongyang219/TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor)，文件中的原始版权声明保持不变。本项目仅使用该文件实现 TrafficMonitor 插件 ABI。

TrafficMonitor 项目许可证和完整源码请以其官方仓库为准。

## LibreHardwareMonitor

本项目不重新分发 `LibreHardwareMonitorLib.dll`，运行时使用目标 TrafficMonitor 安装目录中已有的官方组件。相关项目及许可证请参阅 [LibreHardwareMonitor](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor)。

## AMD ADL

AMD ADL 接口由已安装的 AMD 显卡驱动提供。本项目不包含 AMD 驱动 DLL，也不修改显卡驱动。
