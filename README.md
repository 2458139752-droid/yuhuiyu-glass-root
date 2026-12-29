# 玉惠玉玻璃 Root 版

液态玻璃风格悬浮窗，Root 版。包名 `dev.yuhuiyu.glassroot`，当前版本 v4.1。

## 功能

- 横屏宽幅液态玻璃面板，8 个页面：总览 / 外观 / 调节 / 工具 / 个性 / 数据 / 网络 / 更多
- 单击任意音量键展开或收起悬浮窗，长按调音量
- 主页打开即后台常驻待命，点启动零初始化立即出窗
- 悬浮窗严格居中，陀螺仪模式在居中基础上随手机倾斜平移，拖拽平滑跟手
- 外观四档主题：深色 / 浅色 / 星月夜 / 罗讷河，壁纸原图完整显示
- 数字选择为原版下拉弹窗，滑动时外面界面不跟随
- 网络页显示 WiFi 网关延迟，刷新率显示屏幕 Hz

## 构建

需要 Android NDK r26d、JDK 17、Android SDK build-tools 35。

```bash
# 1. 编译原生面板（jni/，ndk-build，arm64-v8a）
# 2. 编译 Java 主页并打包签名 APK
./build.sh
```

构建脚本里的工具链路径按本机环境修改。签名请使用自己的 keystore，仓库不含任何签名文件。

## 说明

本项目基于开源组件二次开发：液态玻璃 UI 基于 AKUN LiquidGlass 模板（MIT，见 `LICENSE` 与 `jni/src/ytbl/LICENSE`），界面绘制使用 Dear ImGui。原作者署名与许可证声明均保留，本项目不宣称全原创。

需要 Root（KernelSU / Magisk）运行，arm64 设备。
