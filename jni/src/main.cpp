// ============================================================
//  main.cpp  —  程序入口 + 全局状态
//  职责：全局变量定义、初始化、预处理、主循环
//  流程：选择渲染后端 → 创建窗口 → 加载字体 → 主循环渲染
// ============================================================

#include "draw.h"
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/system_properties.h>
#include <cstdint>
#include "root_status.h"
#include "Android_draw/glasmio_glass.h"
extern void ResetAvatarTexture();
extern "C" void root_services_start();
extern "C" int root_volume_take_toggle();
extern "C" void root_bg_set_canvas(int w, int h);
extern "C" void root_bg_destroy();
extern "C" { extern float g_nrRealFps; void noroot_toggle_menu(); }
#include "GraphicsManager.h"
#include "font.h"                   // 全局字体加载
#include "native_surface/Blurred.h" // 高斯模糊（g_Blurred 全局单例）
#include "change.h"
#include "glass/GlassBackend.h"   // 液态玻璃组件库运行时
#include "ytbl/GlassUI.h"

// ===================== 全局变量定义 =====================

int  abs_ScreenX = 0, abs_ScreenY = 0;     // 屏幕绝对坐标（短边/长边）
int  native_window_screen_x = 0;            // Native 窗口宽
int  native_window_screen_y = 0;            // Native 窗口高

bool permeate_record     = false;           // 录制穿透：当前是否开启
bool permeate_record_ini = false;           // 录制穿透：是否需要重建窗口

struct Last_ImRect LastCoordinate = {0, 0, 0, 0};  // 录制穿透前窗口位置

std::unique_ptr<AndroidImgui> graphics;     // 图形渲染接口
ANativeWindow *window = nullptr;            // Native 窗口
android::ANativeWindowCreator::DisplayInfo displayInfo;  // 屏幕信息
ImGuiWindow *g_window = nullptr;            // ImGui 窗口指针

static const float FONT_SIZE = 46.0f;       // 全局字号
TextureInfo my_picture = {0};               // 图片纹理（延迟加载）

// ===================== 初始化：字体 & 样式 =====================

void init_My_drawdata() {
    Font_Load(FONT_SIZE);                     // 加载中文字体
    ImGui::GetStyle().ScaleAllSizes(2.0f);    // 全局缩放 2x（适配高DPI）
}

// ===================== 获取屏幕信息 =====================

void screen_config() {
    ::displayInfo = android::ANativeWindowCreator::GetDisplayInfo();
}

// ===================== 每帧预处理 =====================

void drawBegin() {
    // ---------- 防录屏开关 → 动态同步主窗 & 模糊窗 eSkipScreenshot 标志（零销毁零闪烁）----------
    if (::permeate_record_ini) {
        if (::window != nullptr) {
            android::ANativeWindowCreator::ToggleSecureFlag(::window, permeate_record);
        }
        if (g_Blurred) {
            g_Blurred->SetSkipScreenshot(permeate_record);
        }
        permeate_record_ini = false;
    }

    // ---------- 屏幕方向变化 → 重置触摸 & 窗口位置 ----------
    static uint32_t orientation = -1;
    screen_config();
    if (orientation != displayInfo.orientation) {
        orientation = displayInfo.orientation;
        Touch::setOrientation(displayInfo.orientation);

        if (g_window != nullptr) {
            g_window->Pos.x = 100;           // 重置到默认位置
            g_window->Pos.y = 125;
        }
    }
}

// ===================== 程序入口 =====================

// 崩溃留痕：信号处理里只用 async-safe 的 open/write，把死因写进 log/status
static void CrashHandler(int sig, siginfo_t* info, void*) {
    const char* name = sig == SIGSEGV ? "SIGSEGV" : sig == SIGABRT ? "SIGABRT"
                     : sig == SIGBUS ? "SIGBUS" : "SIG?";
    char buf[320];
    int n = snprintf(buf, sizeof(buf),
                     "[yuhuiyu_root] CRASH %s stage=%s frames=%lld fault=%p code=%d\n",
                     name, rootstat::stage, rootstat::frames,
                     info ? info->si_addr : nullptr, info ? info->si_code : 0);
    int fd = open("/data/local/tmp/yuhuiyu_root.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) { (void)!write(fd, buf, n); close(fd); }
    char st[320];
    int m = snprintf(st, sizeof(st), "pid=%d\nstage=崩溃:%s(原stage=%s)\nframes=%lld\n",
                     (int)getpid(), name, rootstat::stage, rootstat::frames);
    fd = open("/data/local/tmp/yuhuiyu_root.status", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) { (void)!write(fd, st, m); close(fd); }
    _exit(128 + sig);
}

int main(int argc, char *argv[]) {
    // comm 固定成 yuhuiyu_root（linker64 加载时也认得出，主页按 comm 查 pid）
    prctl(PR_SET_NAME, "yuhuiyu_root", 0, 0, 0);
    if (argc > 1 && std::strcmp(argv[1], "--selftest") == 0) {
        rootstat::setStage("自检");
        std::printf("selftest ok uid=%d pid=%d\n", (int)getuid(), (int)getpid());
        std::fflush(stdout);
        return 0;
    }
    {
        struct sigaction sa{};
        sa.sa_sigaction = CrashHandler;
        sa.sa_flags = SA_SIGINFO;
        sigemptyset(&sa.sa_mask);
        sigaction(SIGSEGV, &sa, nullptr);
        sigaction(SIGABRT, &sa, nullptr);
        sigaction(SIGBUS, &sa, nullptr);
    }
    // v4.0 常驻待命：防 LMKD 回收 + 提优先级，音量键切换不被调度拖慢
    { int fd = open("/proc/self/oom_score_adj", O_WRONLY);
      if (fd >= 0) { (void)!write(fd, "-1000", 5); close(fd); } }
    setpriority(PRIO_PROCESS, 0, -10);
    rootstat::setStage("启动");
    // 服务线程（音量键/网络/刷新率/陀螺仪）提前启动，与下面 EGL/字体初始化并行，
    // 音量键监听不再等渲染就绪；触摸设备由 VolumeThread 按 ABS 能力自动排除
    root_services_start();
    {
        char rel[PROP_VALUE_MAX] = {0}, sdk[PROP_VALUE_MAX] = {0};
        __system_property_get("ro.build.version.release", rel);
        __system_property_get("ro.build.version.sdk", sdk);
        rootstat::logf("android release=%s sdk=%s", rel, sdk);
    }
    // ---- 1. 选择渲染后端（Vulkan） ----
    // 液态玻璃组件库用 GLES3 shader 画玻璃面板，故切到 OpenGL 后端
    ::graphics = GraphicsManager::getGraphicsInterface(GraphicsManager::OPENGL);

    // ---- 2. 获取屏幕信息，计算画布尺寸 ----
    ::screen_config();
    rootstat::dispW = ::displayInfo.width;
    rootstat::dispH = ::displayInfo.height;
    rootstat::orient = ::displayInfo.orientation;
    rootstat::logf("display %dx%d orient=%d", rootstat::dispW, rootstat::dispH, rootstat::orient);
    if (::displayInfo.width <= 0 || ::displayInfo.height <= 0) {
        rootstat::setStage("失败:拿不到屏幕信息(libgui符号或显示令牌)");
        return 3;
    }

    int max_dim = (::displayInfo.height > ::displayInfo.width)
                    ? ::displayInfo.height : ::displayInfo.width;

    ::native_window_screen_x = max_dim;      // 画布宽 = 屏幕长边
    ::native_window_screen_y = max_dim;      // 画布高 = 屏幕长边（正方形画布）
    ::abs_ScreenX = max_dim;                 // 绝对坐标 X
    ::abs_ScreenY = (::displayInfo.height < ::displayInfo.width)
                      ? ::displayInfo.height : ::displayInfo.width;

    // ---- 3. 创建悬浮窗 ----
    rootstat::setStage("创建SurfaceControl画布");
    ::window = android::ANativeWindowCreator::Create(
        "yuhuiyu_glass_root", native_window_screen_x, native_window_screen_y, permeate_record);
    rootstat::windowOk = (::window != nullptr) ? 1 : 0;
    rootstat::logf("surface window=%p canvas=%dx%d", (void*)::window,
                   native_window_screen_x, native_window_screen_y);
    if (::window == nullptr) {
        rootstat::setStage("失败:SurfaceControl画布创建失败");
        return 4;
    }
    rootstat::setStage("画布已创建,初始化EGL渲染");
    graphics->Init_Render(::window, native_window_screen_x, native_window_screen_y);
    rootstat::logf("Init_Render返回");

    root_bg_set_canvas(native_window_screen_x, native_window_screen_y);

    // ---- 4. 初始化触摸系统 ----
    rootstat::setStage("渲染就绪,初始化触摸与服务");
    Touch::Init({(float)::abs_ScreenX, (float)::abs_ScreenY}, false);
    // root_services_start 已在 main 开头提前启动（并行初始化）
    Touch::setOrientation(displayInfo.orientation);

    // ---- 5. 加载字体 & 样式 ----
    rootstat::setStage("加载字体");
    ::init_My_drawdata();

    // ---- 5.1 液态玻璃组件库初始化（当前 EGL/GLES3 上下文就绪）----
    rootstat::setStage("初始化液态玻璃组件库");
    glass_host::InstallBackend();
    glass_host::Startup();
    rootstat::setStage("进入渲染循环");

    // ---- 6. 主渲染循环 ----
    bool running = true;
    double fpsWinStart = 0; int fpsWinFrames = 0;
    while (running) {
        {   // 真实帧率 0.5s 窗口统计（与免 Root jni_entry 一致）
            struct timespec ts{}; clock_gettime(CLOCK_MONOTONIC, &ts);
            double now = ts.tv_sec + ts.tv_nsec * 1e-9;
            if (fpsWinStart <= 0) fpsWinStart = now;
            fpsWinFrames++;
            double span = now - fpsWinStart;
            if (span >= 0.5) { g_nrRealFps = (float)(fpsWinFrames / span); fpsWinStart = now; fpsWinFrames = 0; }
        }
        while (root_volume_take_toggle() > 0) {
            noroot_toggle_menu();
            rootstat::toggles++;
            rootstat::logf("volume toggle #%d", rootstat::toggles);
            rootstat::write();
        }
        drawBegin();                      // 预处理（穿透切换、旋转检测）
        lgx::beginFrame(ImGui::GetIO().DeltaTime);  // 液态玻璃库帧开始
        graphics->NewFrame();             // ImGui 新帧
        glass_host::SyncFrameState();     // 喂显示尺寸/指针状态给玻璃库
        Layout_tick_UI(&running);         // 绘制 UI（动画/模糊/触摸都在这里）
        graphics->EndFrame();             // 提交渲染
        rootstat::frames++;
        if (rootstat::frames == 1) rootstat::setStage("已出第一帧(胶囊应可见)");
        else if (rootstat::frames % 120 == 0) rootstat::write();
    }

    // ---- 7. 清理资源 ----
    glasmio::Shutdown();
    root_bg_destroy();
    ResetAvatarTexture();
    glass_host::Shutdown();
    graphics->Shutdown();
    android::ANativeWindowCreator::Destroy(::window);
    return 0;
}