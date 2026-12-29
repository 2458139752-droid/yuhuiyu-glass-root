#include <time.h>
// ============================================================
//  draw_Gui.cpp — v5.6
//  1. 三个下拉框（外观主题/主题配色/导航样式）全部恢复原生 lgx::PopMenu 液态玻璃下拉框，
//     点击触发器保留苹果官方极简风格（纯文字 + > 箭头，无按钮边框）
//  2. 所有开关与按钮默认一排两个（竖向/横向收起参数栏均生效），展开参数栏自动丝滑过渡为一行一个
//  3. 拖动条永远一行一个满宽显示，不放双列
//  4. 所有按钮（含右上角「参数/收起」）跟随窗口圆角调节实时联动
//  5. 彻底修复上下滑动抽搐（先钳制再绘制 + 速度低通滤波 + 边界清零）
//  6. 底部悬浮 lgx::TabStrip 独立窗口增加四周安全留白，消除截断与方框感
//  7. 横屏展开参数栏适度放宽总宽，不挤压中栏；竖屏悬浮窗放大（宽度贴近屏幕不溢出，高度拉大）
//  8. 横向导航栏模式下放大左上角头像
// ============================================================

#include "draw.h"
#include "native_surface/Blurred.h"
#include "Transform3D.h"
#include "menu3d_fbo.h"
extern "C" void noroot_draw_bg_flat_cb(const ImDrawList*, const ImDrawCmd*);
#ifdef NOROOT_BUILD
extern "C" {
    bool  g_nrBlurActive   = false;
    float g_nrBlurX        = 0.0f;
    float g_nrBlurY        = 0.0f;
    float g_nrBlurW        = 0.0f;
    float g_nrBlurH        = 0.0f;
    float g_nrBlurR        = 0.0f;
    bool  g_nrBlurLight    = false;
    int   g_nrBlurRadius   = 100;
    float g_nrGlassOpacity = 0.0f;
    bool  g_nrMenuVisible  = false;
    float g_nrMenuX        = 0.0f;
    float g_nrMenuY        = 0.0f;
    float g_nrMenuW        = 0.0f;
    float g_nrMenuH        = 0.0f;
    float g_nrIslandX      = 0.0f;
    float g_nrIslandY      = 0.0f;
    float g_nrIslandW      = 160.0f;
    float g_nrIslandH      = 34.0f;
    int   g_nrRecWantState = 0;
    float g_nrRealFps      = 0.0f;   // jni_entry 按真实帧间隔统计，不受 dt 钳制影响
    int   g_nrBgMode = 0; // 0=fullblur, 1=raw, 2=softblur
    int   g_nrThemeIdx = 0; // 0=dark 1=light 2=starry night 3=rhone starry night
    float g_nr3DYaw   = 0.0f;
    float g_nr3DPitch = 0.0f;
    float g_nr3DDist  = 1600.0f;
    float g_nr3DFocal = 1600.0f;
    extern float g_nrGyroYaw;
    extern float g_nrGyroPitch;
    void  noroot_toggle_menu();
    void  noroot_set_menu_visible(bool v);
    void  noroot_set_rec_state(bool active, float elapsed);
    void  noroot_push_notice(const char* text);
    void  noroot_reset_session_state();
    TextureInfo noroot_load_texture_mem(void* data, int size);
    unsigned int noroot_get_bg_tex(bool blurred);
}
#endif

#include "Android_draw/glasmio_glass.h"
#include "Android_touch/TouchHelperA.h"
#include "ytbl/GlassUI.h"
#include "font.h"
#include "picture/avatar.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <csignal>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <unordered_map>
#include <string>
#include <sys/statvfs.h>
#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif

void ReapplyGlassTheme();
namespace {

// ===================== 二阶阻尼弹簧 =====================
struct Spring {
    float val = 0.0f;
    float vel = 0.0f;
    bool  init = false;

    void Snap(float v) { val = v; vel = 0.0f; init = true; }

    float Step(float target, float dt, float dampingRatio, float stiffness) {
        if (!init) { val = target; vel = 0.0f; init = true; return val; }
        dt = std::clamp(dt, 0.001f, 0.033f);
        const int sub = 6;
        const float h = dt / (float)sub;
        const float c = 2.0f * dampingRatio * std::sqrt(stiffness);
        for (int i = 0; i < sub; ++i) {
            float force = -stiffness * (val - target) - c * vel;
            vel += force * h;
            val += vel * h;
        }
        if (std::fabs(val - target) < 0.0005f && std::fabs(vel) < 0.003f) {
            val = target;
            vel = 0.0f;
        }
        return val;
    }
};

// ===================== 4 个 Tab 自定义矢量图标 =====================
static void LgxIconHome(lgx::Canvas& c, const lgx::Point& mid, float sz, unsigned int col, void*) {
    float r = sz * 0.44f;
    float lw = std::max(2.0f, r * 0.17f);
    lgx::Point p0(mid.x, mid.y - r * 0.72f);
    lgx::Point p1(mid.x - r * 0.80f, mid.y - r * 0.05f);
    lgx::Point p2(mid.x + r * 0.80f, mid.y - r * 0.05f);
    c.line(p1, p0, col, lw);
    c.line(p0, p2, col, lw);
    c.strokeRect(lgx::Box(mid.x - r * 0.54f, mid.y - r * 0.05f, mid.x + r * 0.54f, mid.y + r * 0.72f), r * 0.12f, lw, col);
}

static void LgxIconSun(lgx::Canvas& c, const lgx::Point& mid, float sz, unsigned int col, void*) {
    float r = sz * 0.44f;
    float lw = std::max(2.0f, r * 0.16f);
    c.fillCircle(mid, r * 0.34f, col, 16);
    for (int i = 0; i < 8; ++i) {
        float a = i * 3.1415926f * 0.25f;
        c.line(lgx::Point(mid.x + cosf(a) * r * 0.52f, mid.y + sinf(a) * r * 0.52f),
               lgx::Point(mid.x + cosf(a) * r * 0.82f, mid.y + sinf(a) * r * 0.82f), col, lw * 0.9f);
    }
}

static void LgxIconSliders(lgx::Canvas& c, const lgx::Point& mid, float sz, unsigned int col, void*) {
    float r = sz * 0.44f;
    float lw = std::max(2.0f, r * 0.15f);
    for (int i = -1; i <= 1; ++i) {
        float y = mid.y + i * r * 0.48f;
        c.line(lgx::Point(mid.x - r * 0.74f, y), lgx::Point(mid.x + r * 0.74f, y), col, lw);
        c.fillCircle(lgx::Point(mid.x + (i == 0 ? r * 0.26f : -r * 0.26f), y), r * 0.17f, col, 12);
    }
}

static void LgxIconGrid(lgx::Canvas& c, const lgx::Point& mid, float sz, unsigned int col, void*) {
    float r = sz * 0.44f;
    float lw = std::max(2.0f, r * 0.15f);
    float s = r * 0.32f, g = r * 0.12f;
    c.strokeRect(lgx::Box(mid.x - g - s * 2, mid.y - g - s * 2, mid.x - g, mid.y - g), 2.5f, lw, col);
    c.strokeRect(lgx::Box(mid.x + g, mid.y - g - s * 2, mid.x + g + s * 2, mid.y - g), 2.5f, lw, col);
    c.strokeRect(lgx::Box(mid.x - g - s * 2, mid.y + g, mid.x - g, mid.y + g + s * 2), 2.5f, lw, col);
    c.strokeRect(lgx::Box(mid.x + g, mid.y + g, mid.x + g + s * 2, mid.y + g + s * 2), 2.5f, lw, col);
}

// ===================== 原生 LiquidGlass-Cpp 组件池 =====================
static lgx::TabStrip s_BottomTabs;
static lgx::PopMenu  s_MenuTheme;
static lgx::PopMenu  s_MenuAccent;
static lgx::PopMenu  s_MenuNav;
static lgx::PopMenu  s_Menu3D;
static lgx::PopMenu  s_Menu3DReset;
static lgx::PopMenu  s_MenuNumber;   // 数字选择：与主题配色同一个原生 PopMenu 组件
static int    s_3DResetMode   = 2;     // 0=关闭, 1=松手即复原, 2=3秒复原
static float  s_3DIdleTimer   = 0.0f;
static int    s_3DMode        = 0;     // 0=关闭, 1=拖拽, 2=陀螺仪
static float  s_3DYaw         = 0.0f;
static float  s_3DPitch       = 0.0f;
static float  s_3DTargetYaw   = 0.0f;
static float  s_3DTargetPitch = 0.0f;
static float  s_3DVelYaw      = 0.0f;
static float  s_3DVelPitch    = 0.0f;
static bool   s_3DDragging    = false;
static float  s_GyroOffX      = 0.0f;   // 陀螺仪/拖拽视差位移（居中为基准，px）
static float  s_GyroOffY      = 0.0f;
static ImVec2 s_3DLastMouse(0.0f, 0.0f);
static ui3d::Cam3D s_Cam3D;
static const char* Mode3DName(int m) {
    if (m == 1) return "拖拽";
    if (m == 2) return "陀螺仪";
    return "关闭";
}
static const char* Reset3DName(int m) {
    if (m == 1) return "松手即复原";
    if (m == 2) return "3秒复原";
    return "关闭";
}
static void Apply3DProjectDrawList(ImDrawList* list, int vtxStart, const ImVec2& wp, const ui3d::Cam3D& cam, const ImVec2& scr) {
    if (!list || (fabsf(cam.yaw) <= 0.0008f && fabsf(cam.pitch) <= 0.0008f)) return;
    int vtxCount = list->VtxBuffer.Size;
    if (vtxStart < 0) vtxStart = 0;
    for (int i = vtxStart; i < vtxCount; ++i) {
        ImVec2& p = list->VtxBuffer.Data[i].pos;
        p = cam.Project(p.x - wp.x, p.y - wp.y, 0.0f);
    }
    // Expand clip rects to full screen so tilted 3D corners are never sliced off
    for (int c = 0; c < list->CmdBuffer.Size; ++c) {
        ImDrawCmd& cmd = list->CmdBuffer.Data[c];
        if (cmd.UserCallback == nullptr) {
            cmd.ClipRect = ImVec4(0.0f, 0.0f, scr.x, scr.y);
        }
    }
}
static bool          s_MenusInit = false;

static std::unordered_map<std::string, lgx::Toggle>     s_LgxToggles;
static std::unordered_map<std::string, lgx::Slider>     s_LgxSliders;
static std::unordered_map<std::string, lgx::PillButton> s_LgxButtons;

static bool s_LgxThemeSynced = false;
static int  s_LgxLastTheme   = -1;

// ===================== 全局状态 =====================
static bool   s_Light           = false;   // 派生值：s_ThemeIdx==1 时为 true，其余分支沿用旧判断
static int    s_ThemeIdx        = 0;       // 0深色玻璃 1浅色玻璃 2星月夜 3罗讷河星夜
static bool   s_StarDecor       = true;    // Starlight 星点装饰
static bool   s_ShootingStars   = true;    // Shooting Stars 流星动画
static bool   s_Stardust        = true;    // Stardust 星尘粒子
static inline bool IsRhoneTheme()  { return s_ThemeIdx == 3; }
static inline bool IsStarryTheme() { return s_ThemeIdx == 2 || s_ThemeIdx == 3; }
static inline bool IsStarryBg()    { return s_ThemeIdx == 2 || s_ThemeIdx == 3; }  // 星月夜/罗讷河星夜仅主题皮肤+壁纸，无独立版面
static inline const char* ThemeName(int idx) {
    return idx == 3 ? "罗讷河星夜" : (idx == 2 ? "星月夜" : (idx == 1 ? "浅色玻璃" : "深色玻璃"));
}
static inline void SetThemeIdx(int idx) {
    s_ThemeIdx = std::clamp(idx, 0, 3);
    s_Light = (s_ThemeIdx == 1);
#ifdef NOROOT_BUILD
    g_nrThemeIdx = s_ThemeIdx;
#endif
}
static int    s_AccentIdx       = 0;       // 0海蓝 1森林绿 2紫罗兰 3珊瑚红
static int    s_TabLayout       = 0;       // 0侧边竖栏  1底部横栏(真实 lgx::TabStrip)
static bool   s_BlurEnabled     = true;
static int    s_BgMode          = 1;   // 0=模糊背景, 1=原图背景, 2=柔和磨砂
static bool   s_DynamicBlur     = true;
static int    s_BlurRadius      = 80;
static float  s_WinCornerDp     = 26.0f;
static float  s_GlassOpacity    = 0.25f;
static bool   s_IslandAlways    = true;
static bool   s_IslandWave      = true;
static bool   s_IslandRecDot    = true;
static float  s_IslandScale     = 1.15f;   // 0.70 ~ 1.45
static bool   s_ShowFps         = true;
static bool   s_WinVisible      = false;
static int    s_IslandContent   = 0;       // 0状态 1时间 2帧率 3电量
static int    s_WaveStyle       = 0;       // 0律动 1平稳 2活泼
static float  s_AnimSpeed       = 1.0f;    // 0.7~1.6
static int    s_PresetIdx       = -1;
// 配置方案（3 套，持久化）
struct CfgProfile { bool valid=false; int light=0, accent=0, bg=1, blurR=80, corner=26, opacity=25, island=115, mode3d=0; };
static CfgProfile s_Profiles[3];
// 计时器 / 倒计时
static int    s_TimerMode       = 0;       // 0秒表 1倒计时
static bool   s_TimerRunning    = false;
static float  s_TimerElapsed    = 0.0f;
static int    s_TimerTargetMin  = 5;
// 帧率历史
static float  s_FpsHist[120]    = {0};
static int    s_FpsHistPos      = 0;
static float  s_FpsSampleTimer  = 0.0f;
// 网络延迟（Java 回报，ms<0 为丢包）：0=WiFi网关(主) 1=服务器 2=阿里DNS 3=Cloudflare
static constexpr int kNetTargets = 4;
static float  s_NetHist[kNetTargets][120] = {};
static int    s_NetHistPos[kNetTargets]   = {0,0,0,0};
static float  s_NetCur[kNetTargets]       = {-2,-2,-2,-2};  // -2 未测
static int    s_NetType        = 0;       // 0未知 1WiFi 2移动数据 3以太网 4无网络
static int    s_NetSel         = 0;       // 默认看 WiFi 网关延迟
static double s_NetLastSampleWall = 0.0;
// WiFi 信息（Java WifiManager/DhcpInfo 回报）
static char   s_WifiSsid[96]   = "";
static char   s_WifiGateway[48]= "";
static int    s_WifiRssi       = 0;       // dBm，0=未知
static int    s_WifiLinkMbps   = 0;
static int    s_WifiFreqMhz    = 0;
// 屏幕刷新率（Java Display 当前 mode 回报，实时跟随系统 60/90/120 切换）
static float  s_ScreenHz       = 0.0f;    // 当前 mode 刷新率，0=未知
static float  s_ScreenMaxHz    = 0.0f;    // 同分辨率最高刷新率
// 折叠分组
static bool   s_FoldHelp        = true;
static bool   s_FoldVersion     = false;
static bool   s_FoldTips        = false;

static float  s_IntroTime       = 0.0f;
static double s_IntroStartWall  = 0.0;
static double s_WaveStartWall   = 0.0;
static double GetMonotonicSec() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}
static bool   s_IntroAutoOpen   = true;
static int    s_WarmupFrames    = 0;
static bool   s_PrevDrawWin     = false;

static Spring s_OpenSpring;
static Spring s_TabPosSpring;
static Spring s_TabPressSpring;
static Spring s_TabLayoutSpring;
static Spring s_PageAnimSpring;
static Spring s_RightRailSpring;
static Spring s_TwoColSpring;              // 0=单列, 1=双列
static Spring s_ChevronSpring;
static Spring s_NoticeSpring;
static Spring s_IslandWidthSpring;
static Spring s_IslandInteractSpring;

static constexpr int kTabCount  = 8; // 后续新增 tab 同步改此处、kTabNames 和 DrawTabIconImGui
static int    s_ActiveTab       = 0;
static bool   s_TabDragging     = false;
static bool   s_TabScrubMoved   = false;
static bool   s_TabStartedOnInd = false;
static float  s_TabPressStartY  = 0.0f;
static float  s_TabDragY        = 0.0f;
static float  s_TabLastIndY     = 0.0f;
static float  s_TabIndVel       = 0.0f;

// 竖向导航栏独立惯性滚动
static float  s_LeftTabScrollY       = 0.0f;
static float  s_LeftTabScrollVel     = 0.0f;
static bool   s_LeftTabScrolling     = false;
static bool   s_LeftTabScrollMoved   = false;
static float  s_LeftTabScrollStartMY = 0.0f;
static float  s_LeftTabScrollStartV  = 0.0f;
static float  s_LeftTabLastMY        = 0.0f;
static bool   s_RightExpanded   = false;   // 默认收起，一上来就呈现精致双列！
static float  s_DpScale         = 2.60f;
static float  s_Time            = 0.0f;
static float  s_IslandCX        = 0.0f;
static float  s_IslandCY        = 0.0f;
static float  s_IslandCurW      = 160.0f;
static float  s_IslandCurH      = 34.0f;
static float  s_MotionSpeed     = 0.0f;

// 顺滑无抽搐惯性滚动
static float  s_ScrollY[8]         = {0,0,0,0,0,0,0,0};
static float  s_MaxScroll[8]       = {0,0,0,0,0,0,0,0};
static float  s_ScrollVel          = 0.0f;
static bool   s_ScrollActive       = false;
static bool   s_ScrollIsDragging   = false;
static bool   s_ScrollBlockedTouch = false;
static float  s_ScrollStartY       = 0.0f;
static float  s_ScrollStartYVal    = 0.0f;
static float  s_ScrollLastY        = 0.0f;
static bool   s_AnyControlHitFrame = false;
static bool   s_AnySliderDragging  = false;

static char   s_NoticeText[96]  = "";
static float  s_NoticeTimer     = 0.0f;
static bool   s_NoticeHasBar    = false;
static float  s_NoticeBarFrac   = 0.0f;
static bool   s_SliderDraggingNow = false;

static TextureInfo s_AvatarTex = {0};
static bool s_AvatarTried = false;

// ===================== 内置 Root 录屏（/system/bin/screenrecord）=====================
static bool  s_RecActive    = false;
static bool  s_RecStopping  = false;
static pid_t s_RecPid       = -1;
static float s_RecElapsed   = 0.0f;
static char  s_RecPath[256] = "";
static char  s_RecFile[96]  = "";

static void PushNotice(const char* text, float duration = 1.8f);
// 真实帧率：jni_entry 用未钳制的帧间隔按 0.5s 窗口统计（ImGui Framerate 受 dt 钳制会虚高/失真）
static float RealFps() {  // 悬浮窗实际渲染帧率（次要显示，别和屏幕刷新率混）
#ifdef NOROOT_BUILD
    if (g_nrRealFps > 1.0f) return g_nrRealFps;
#endif
    return ImGui::GetIO().Framerate;
}
static float ScreenHz() {  // 手机屏幕当前刷新率（Display 当前 mode，Java 实时回报）
    return s_ScreenHz;
}
static void FmtScreenHz(char* buf, size_t n) {
    if (s_ScreenHz > 1.0f) std::snprintf(buf, n, "%.0f Hz", s_ScreenHz);
    else std::snprintf(buf, n, "-- Hz");
}

static void StartScreenRecord() {
#if defined(NOROOT_BUILD) && !defined(ROOT_DAEMON_BUILD)
    g_nrRecWantState = 1;
    PushNotice("正在启动录屏...");
    return;
#endif
    if (s_RecActive || s_RecPid > 0) return;
    mkdir("/sdcard/Movies", 0777);
    mkdir("/sdcard/Movies/ScreenRec", 0777);

    std::time_t now = std::time(nullptr);
    std::tm tmBuf{};
    localtime_r(&now, &tmBuf);
    std::snprintf(s_RecFile, sizeof(s_RecFile),
                  "YUHUIYU_%04d%02d%02d_%02d%02d%02d.mp4",
                  tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
                  tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);
    std::snprintf(s_RecPath, sizeof(s_RecPath),
                  "/sdcard/Movies/ScreenRec/%s", s_RecFile);

    pid_t pid = fork();
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > 2) close(devnull);
        }
        execl("/system/bin/screenrecord", "screenrecord",
              "--bit-rate", "8000000", s_RecPath, (char*)nullptr);
        _exit(127);
    } else if (pid > 0) {
        s_RecPid      = pid;
        s_RecActive   = true;
        s_RecStopping = false;
        s_RecElapsed  = 0.0f;
        PushNotice("开始录屏...");
    } else {
        PushNotice("录屏启动失败");
    }
}

static void StopScreenRecord(bool syncWait = false) {
#if defined(NOROOT_BUILD) && !defined(ROOT_DAEMON_BUILD)
    (void)syncWait;
    g_nrRecWantState = 2;
    PushNotice("正在保存录屏...");
    return;
#endif
    if (s_RecPid <= 0) {
        s_RecActive = false;
        s_RecStopping = false;
        return;
    }
    kill(s_RecPid, SIGINT);
    s_RecStopping = true;
    if (syncWait) {
        int status = 0;
        for (int i = 0; i < 30; ++i) {
            if (waitpid(s_RecPid, &status, WNOHANG) == s_RecPid) break;
            usleep(50000);
        }
        s_RecPid = -1;
        s_RecActive = false;
        s_RecStopping = false;
    } else {
        PushNotice("正在保存录屏...");
    }
}

static void UpdateScreenRecord(float dt) {
    if (s_RecPid <= 0) return;
    if (s_RecActive && !s_RecStopping) {
        s_RecElapsed += dt;
    }
    int status = 0;
    pid_t r = waitpid(s_RecPid, &status, WNOHANG);
    if (r == s_RecPid) {
        bool wasStop = s_RecStopping;
        s_RecPid = -1;
        s_RecActive = false;
        s_RecStopping = false;
        if (wasStop || WIFEXITED(status)) {
            char msg[128];
            std::snprintf(msg, sizeof(msg), "已存: Movies/ScreenRec");
            PushNotice(msg);
        } else {
            PushNotice("录屏已结束");
        }
    }
}

// ===================== 配置持久化（退出重启自动恢复外观配置）=====================
static bool  s_CfgLoaded = false;
static bool  s_CfgDirty  = false;
static float s_CfgSaveTimer = 0.0f;

static const char* GetCfgPath() {
#ifdef ROOT_DAEMON_BUILD
    return "/data/local/tmp/yuhuiyu_glass_root_cfg.ini";
#elif defined(NOROOT_BUILD)
    return "/data/data/dev.yuhuiyu.glass/files/yuhuiyu_glass2_cfg.ini";
#else
    return "/data/local/tmp/lg_tpl_cfg.ini";
#endif
}

static void SaveConfigNow() {
    FILE* f = std::fopen(GetCfgPath(), "w");
    if (!f) f = std::fopen("lg_tpl_cfg.ini", "w");
    if (!f) return;
    std::fprintf(f,
        "light=%d\naccent=%d\ntab_layout=%d\nblur=%d\ndyn_blur=%d\n"
        "blur_radius=%d\ncorner=%d\nopacity=%d\nisland_always=%d\n"
        "island_wave=%d\nisland_recdot=%d\nisland_scale=%d\nshow_fps=%d\n"
        "right_expanded=%d\npermeate=%d\n",
        s_Light ? 1 : 0, s_AccentIdx, s_TabLayout,
        s_BlurEnabled ? 1 : 0, s_DynamicBlur ? 1 : 0,
        s_BlurRadius, (int)std::lround(s_WinCornerDp), (int)std::lround(s_GlassOpacity * 100.0f),
        s_IslandAlways ? 1 : 0, s_IslandWave ? 1 : 0, s_IslandRecDot ? 1 : 0,
        (int)std::lround(s_IslandScale * 100.0f), s_ShowFps ? 1 : 0,
        s_RightExpanded ? 1 : 0, permeate_record ? 1 : 0);
    std::fprintf(f, "theme_idx=%d\nstar_decor=%d\nshooting_stars=%d\nstardust=%d\nbg_mode=%d\nmode3d=%d\nreset3d=%d\n",
        s_ThemeIdx, s_StarDecor ? 1 : 0,
        s_ShootingStars ? 1 : 0, s_Stardust ? 1 : 0,
        s_BgMode, s_3DMode, s_3DResetMode);
    std::fprintf(f, "island_content=%d\nwave_style=%d\nanim_speed=%d\npreset=%d\n",
        s_IslandContent, s_WaveStyle, (int)std::lround(s_AnimSpeed * 100.0f), s_PresetIdx);
    for (int i = 0; i < 3; ++i) {
        const CfgProfile& pr = s_Profiles[i];
        std::fprintf(f, "p%d_valid=%d\np%d_light=%d\np%d_accent=%d\np%d_bg=%d\np%d_blur=%d\np%d_corner=%d\np%d_opacity=%d\np%d_island=%d\np%d_mode3d=%d\n",
            i, pr.valid ? 1 : 0, i, pr.light, i, pr.accent, i, pr.bg, i, pr.blurR,
            i, pr.corner, i, pr.opacity, i, pr.island, i, pr.mode3d);
    }
    std::fclose(f);
    s_CfgDirty = false;
}

static void MarkCfgDirty() {
    s_CfgDirty = true;
    s_CfgSaveTimer = 0.35f;
}

static void LoadConfigOnce() {
    if (s_CfgLoaded) return;
    s_CfgLoaded = true;
    FILE* f = std::fopen(GetCfgPath(), "r");
#ifdef ROOT_DAEMON_BUILD
    // 首次启动继承免 Root 版配置，哥哥不用重新调一遍
    if (!f) f = std::fopen("/data/data/dev.yuhuiyu.glass/files/yuhuiyu_glass2_cfg.ini", "r");
#endif
    if (!f) f = std::fopen("lg_tpl_cfg.ini", "r");
    if (!f) return;
    char line[128];
    while (std::fgets(line, sizeof(line), f)) {
        char key[64]; int v = 0;
        if (std::sscanf(line, "%63[^=]=%d", key, &v) != 2) continue;
        std::string k(key);
        if (k == "light") SetThemeIdx(v != 0 ? 1 : 0);  // 旧配置兼容，theme_idx 在其后覆盖
        else if (k == "theme_idx") SetThemeIdx(v);
        else if (k == "star_decor") s_StarDecor = (v != 0);
        else if (k == "shooting_stars") s_ShootingStars = (v != 0);
        else if (k == "stardust") s_Stardust = (v != 0);
        else if (k == "bg_mode") { s_BgMode = std::clamp(v, 0, 2);
#ifdef NOROOT_BUILD
            g_nrBgMode = s_BgMode;
#endif
        }
        else if (k == "accent") s_AccentIdx = 0;  // 主题色已去掉，固定香槟金
        else if (k == "tab_layout") s_TabLayout = std::clamp(v, 0, 1);
        else if (k == "blur") s_BlurEnabled = (v != 0);
        else if (k == "mode3d") s_3DMode = std::clamp(v, 0, 2);
        else if (k == "reset3d") s_3DResetMode = std::clamp(v, 0, 2);
        else if (k == "dyn_blur") s_DynamicBlur = (v != 0);
        else if (k == "blur_radius") s_BlurRadius = std::clamp(v, 20, 240);
        else if (k == "corner") s_WinCornerDp = (float)std::clamp(v, 10, 40);
        else if (k == "opacity") s_GlassOpacity = std::clamp(v, 0, 100) * 0.01f;
        else if (k == "island_always") s_IslandAlways = (v != 0);
        else if (k == "island_wave") s_IslandWave = (v != 0);
        else if (k == "island_recdot") s_IslandRecDot = (v != 0);
        else if (k == "island_scale") s_IslandScale = std::clamp(v, 70, 145) * 0.01f;
        else if (k == "show_fps") s_ShowFps = (v != 0);
        else if (k == "right_expanded") s_RightExpanded = (v != 0);
        else if (k == "permeate") {
            permeate_record = (v != 0);
            permeate_record_ini = true;
        }
        else if (k == "island_content") s_IslandContent = std::clamp(v, 0, 3);
        else if (k == "wave_style") s_WaveStyle = std::clamp(v, 0, 2);
        else if (k == "anim_speed") s_AnimSpeed = std::clamp(v, 70, 160) * 0.01f;
        else if (k == "preset") s_PresetIdx = -1;
        else if (k.size() > 3 && k[0] == 'p' && k[1] >= '0' && k[1] <= '2' && k[2] == '_') {
            CfgProfile& pr = s_Profiles[k[1] - '0'];
            std::string f2 = k.substr(3);
            if (f2 == "valid") pr.valid = (v != 0);
            else if (f2 == "light") pr.light = std::clamp(v, 0, 3);  // 0深 1浅 2星月夜 3罗讷河星夜
            else if (f2 == "accent") pr.accent = std::clamp(v, 0, 7);
            else if (f2 == "bg") pr.bg = std::clamp(v, 0, 2);
            else if (f2 == "blur") pr.blurR = std::clamp(v, 20, 240);
            else if (f2 == "corner") pr.corner = std::clamp(v, 10, 40);
            else if (f2 == "opacity") pr.opacity = std::clamp(v, 0, 60);
            else if (f2 == "island") pr.island = std::clamp(v, 70, 145);
            else if (f2 == "mode3d") pr.mode3d = std::clamp(v, 0, 2);
        }
    }
    std::fclose(f);
}

static inline float SnapStep(float v, float step, float minV, float maxV) {
    float s = std::round(v / step) * step;
    return std::clamp(s, minV, maxV);
}

static inline float Dp(float v) { return v * s_DpScale; }
static inline float Clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
static inline float Smooth01(float t) { t = Clamp01(t); return t * t * (3.0f - 2.0f * t); }
static inline float Lerp(float a, float b, float t) { return a + (b - a) * t; }
static inline float CardRadius(float sc, float ratio = 0.56f) {
    return std::clamp(Dp(s_WinCornerDp * ratio) * sc, Dp(4.0f) * sc, Dp(24.0f) * sc);
}
static inline float BtnCornerDp() {
    return std::clamp(s_WinCornerDp * 0.45f, 5.0f, 18.0f);
}

// 数字选择状态：弹窗本体是原生 lgx::PopMenu（与外观主题/主题配色同一组件、
// 同一套弹簧液态展开动画），这里只记归属行与数值映射
struct NumDropState {
    std::string id, label, unit;
    float minV = 0.0f, step = 1.0f;
    int decimals = 0;
    bool drewOwner = false;
    bool hasSelection = false;
    float selectedValue = 0.0f;
};
static NumDropState s_NumDrop;
static char s_NumCapText[32] = "";
static char s_NumEntryText[64][32];
static inline bool AnyMenuOpen() {
    return s_MenuNumber.isOpen() || s_MenuTheme.isOpen() || s_MenuAccent.isOpen() || s_MenuNav.isOpen() || s_Menu3D.isOpen() || s_Menu3DReset.isOpen();
}
static inline void CloseNumberMenu() {
    s_MenuNumber.setOpen(false, false);
    s_NumDrop.id.clear();
    s_NumDrop.hasSelection = false;
}

static void PushNotice(const char* text, float duration) {
    std::snprintf(s_NoticeText, sizeof(s_NoticeText), "%s", text);
    s_NoticeTimer  = duration;
    s_NoticeHasBar = false;
}

static void PushSliderNotice(const char* label, const char* valueText, float frac) {
    std::snprintf(s_NoticeText, sizeof(s_NoticeText), "%s %s", label, valueText);
    s_NoticeTimer       = 0.72f;
    s_NoticeHasBar      = true;
    s_NoticeBarFrac     = Clamp01(frac);
    s_SliderDraggingNow = true;
}

static void SyncLgxTheme(bool animate) {
    lgx::GlassColors colors;
    if (IsStarryBg()) {
        // 星月夜：深海军蓝底 + 钴蓝（取自哥哥的星月夜图）
        colors.primary   = lgx::Rgba(0.035f, 0.070f, 0.170f, 1.0f);
        colors.secondary = lgx::Rgba(0.075f, 0.145f, 0.320f, 1.0f);
    } else if (s_Light) {
        colors.primary   = lgx::Rgba(0.96f, 0.97f, 0.99f, 1.0f);
        colors.secondary = lgx::Rgba(0.88f, 0.90f, 0.95f, 1.0f);
    } else {
        // 深色玻璃色抄原版 AKUN SyncLgxTheme 参数
        colors.primary   = lgx::Rgba(0.08f, 0.09f, 0.12f, 1.0f);
        colors.secondary = lgx::Rgba(0.13f, 0.15f, 0.20f, 1.0f);
    }
    lgx::setGlassColors(colors, animate);
    s_LgxThemeSynced = true;
    s_LgxLastTheme   = s_ThemeIdx;
}

static const char* AccentName(int idx) {
    (void)idx;
    return "香槟金";
}

// 分区点缀色：低饱和高级色板，不再用艳色（哥哥反馈廉价）
static ImVec4 AccentColorFor(int idx) {
    if (IsStarryBg()) {
        // 星月夜分区色：暖金/钴蓝/青蓝/淡金，低饱和不廉价（取自原图）
        switch (idx & 7) {
            case 1:  return ImVec4(0.360f, 0.520f, 0.860f, 1.0f);  // 钴蓝
            case 2:  return ImVec4(0.950f, 0.720f, 0.300f, 1.0f);  // 星体暖金
            case 3:  return ImVec4(0.380f, 0.680f, 0.780f, 1.0f);  // 青蓝
            case 4:  return ImVec4(0.880f, 0.800f, 0.520f, 1.0f);  // 淡金
            case 5:  return ImVec4(0.500f, 0.620f, 0.900f, 1.0f);  // 星空蓝
            case 6:  return ImVec4(0.900f, 0.600f, 0.260f, 1.0f);  // 弯月橙金
            case 7:  return ImVec4(0.620f, 0.720f, 0.880f, 1.0f);  // 淡蓝灰
            default: return ImVec4(0.980f, 0.780f, 0.380f, 1.0f);  // 暖金主色
        }
    }
    ImVec4 c;
    switch (idx) {
        case 1:  c = ImVec4(0.550f, 0.520f, 0.680f, 1.0f); break;  // 雾灰紫
        case 2:  c = ImVec4(0.780f, 0.560f, 0.540f, 1.0f); break;  // 干枯玫瑰
        case 3:  c = ImVec4(0.450f, 0.580f, 0.720f, 1.0f); break;  // 雾蓝灰
        case 4:  c = ImVec4(0.420f, 0.620f, 0.580f, 1.0f); break;  // 青灰
        case 5:  c = ImVec4(0.450f, 0.620f, 0.460f, 1.0f); break;  // 鼠尾草
        case 6:  c = ImVec4(0.820f, 0.600f, 0.350f, 1.0f); break;  // 琥珀棕
        case 7:  c = ImVec4(0.720f, 0.430f, 0.400f, 1.0f); break;  // 砖红灰
        default: c = ImVec4(0.850f, 0.680f, 0.420f, 1.0f); break;  // 香槟金
    }
    if (s_Light) { c.x *= 0.72f; c.y *= 0.72f; c.z *= 0.72f; }  // 浅色底上压暗保对比
    return c;
}

static ImVec4 AccentColor() {
    if (IsStarryBg()) return ImVec4(0.980f, 0.780f, 0.380f, 1.0f);  // 星月夜暖金（开关开启金黄发光）
    // 深色香槟金；浅色用深古铜，亮金在白玻璃上发飘显廉价
    return s_Light ? ImVec4(0.550f, 0.380f, 0.140f, 1.0f)
                   : ImVec4(0.850f, 0.680f, 0.420f, 1.0f);
}

static unsigned int AccentArgb() {
    ImVec4 c = AccentColor();
    return 0xFF000000u
         | ((unsigned int)(Clamp01(c.x) * 255.0f) << 16)
         | ((unsigned int)(Clamp01(c.y) * 255.0f) << 8)
         | ((unsigned int)(Clamp01(c.z) * 255.0f));
}

struct Theme {
    ImVec4 content, secondary, accent, danger, green;
    ImVec4 winTint, railTint, cardTint;
    ImVec4 islandBg, islandText;
};

static Theme GetTheme() {
    ImVec4 acc = AccentColor();
    if (IsStarryBg()) {
        // 星月夜：深海军蓝玻璃 + 米白淡金文字，半透明透出原图漩涡
        return {
            ImVec4(0.985f, 0.955f, 0.860f, 0.98f),   // 米白
            ImVec4(0.720f, 0.800f, 0.940f, 0.92f),   // 淡蓝灰
            acc,
            ImVec4(1.00f, 0.42f, 0.34f, 1.00f),
            ImVec4(0.45f, 0.80f, 0.62f, 1.00f),
            ImVec4(0.030f, 0.065f, 0.160f, std::clamp(0.10f + s_GlassOpacity * 0.42f, 0.10f, 0.42f)),
            ImVec4(0.045f, 0.095f, 0.230f, std::clamp(0.07f + s_GlassOpacity * 0.34f, 0.07f, 0.38f)),  // 左栏半透明透壁纸
            ImVec4(0.060f, 0.125f, 0.290f, std::clamp(0.26f + s_GlassOpacity * 0.66f, 0.26f, 0.78f)),
            ImVec4(0.030f, 0.060f, 0.150f, 0.96f),
            ImVec4(0.985f, 0.955f, 0.860f, 1.00f),
        };
    }
    if (s_Light) {
        // 浅色：原版参数是给亮色背景图的；我们的背景是黑图，
        // 底板不透明度抬高 + 背景白罩（jni_entry scrim）才读得出浅色玻璃
        return {
            ImVec4(0.05f, 0.06f, 0.09f, 0.98f),
            ImVec4(0.20f, 0.23f, 0.30f, 0.95f),
            acc,
            ImVec4(0.92f, 0.26f, 0.22f, 1.00f),
            ImVec4(0.20f, 0.62f, 0.30f, 1.00f),
            ImVec4(0.95f, 0.96f, 0.99f, std::clamp(0.20f + s_GlassOpacity * 0.35f, 0.20f, 0.50f)),
            ImVec4(0.96f, 0.97f, 0.99f, std::clamp(0.18f + s_GlassOpacity * 0.40f, 0.18f, 0.55f)),  // 左栏半透明透壁纸
            ImVec4(0.98f, 0.98f, 1.00f, std::clamp(0.44f + s_GlassOpacity * 0.50f, 0.44f, 0.84f)),
            ImVec4(0.06f, 0.07f, 0.09f, 0.92f),
            ImVec4(0.98f, 0.985f, 1.00f, 1.00f),
        };
    } else {
        // 深色整套抄原版 AKUN GetTheme
        return {
            ImVec4(0.96f, 0.97f, 0.99f, 0.97f),
            ImVec4(0.72f, 0.75f, 0.82f, 0.88f),
            acc,
            ImVec4(1.00f, 0.27f, 0.23f, 1.00f),
            ImVec4(0.35f, 0.72f, 0.42f, 1.00f),
            ImVec4(0.05f, 0.06f, 0.09f, std::clamp((s_GlassOpacity - 0.08f) * 0.48f, 0.00f, 0.40f)),
            ImVec4(0.07f, 0.08f, 0.12f, std::clamp(0.02f + s_GlassOpacity * 0.44f, 0.03f, 0.44f)),  // 左栏半透明透壁纸
            ImVec4(0.09f, 0.11f, 0.16f, std::clamp(0.08f + s_GlassOpacity * 0.88f, 0.10f, 0.82f)),
            ImVec4(0.04f, 0.043f, 0.055f, 1.00f),
            ImVec4(0.98f, 0.985f, 1.00f, 1.00f),
        };
    }
}

static inline ImU32 U32(const ImVec4& c, float alphaMul = 1.0f) {
    ImVec4 t = c;
    t.w = Clamp01(t.w * alphaMul);
    return ImGui::GetColorU32(t);
}

static void EnsureAvatar() {
    if (s_AvatarTried && s_AvatarTex.DS != 0) return;
    s_AvatarTried = true;
#ifdef NOROOT_BUILD
    s_AvatarTex = noroot_load_texture_mem(
        const_cast<unsigned char*>(avatar_png),
        static_cast<int>(sizeof(avatar_png))
    );
#else
    if (graphics) {
        s_AvatarTex = graphics->LoadTextureFromMemory(
            const_cast<unsigned char*>(avatar_png),
            static_cast<int>(sizeof(avatar_png))
        );
    }
#endif
}

static void EnsureMenus() {
    if (s_MenusInit) return;
    s_MenusInit = true;
    s_MenuTheme.setOpen(false, false);
    s_MenuAccent.setOpen(false, false);
    s_MenuNav.setOpen(false, false);
    s_Menu3D.setOpen(false, false);
    s_Menu3DReset.setOpen(false, false);
    s_MenuNumber.setOpen(false, false);
}

static void AddTextCentered(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, const char* text, float fontSize) {
    ImFont* f = ImGui::GetFont();
    ImVec2 ts = f->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, text);
    dl->AddText(f, fontSize, ImVec2(a.x + (b.x - a.x - ts.x) * 0.5f, a.y + (b.y - a.y - ts.y) * 0.5f), col, text);
}

static void DrawTabIconImGui(ImDrawList* dl, int idx, ImVec2 c, float r, ImU32 col) {
    float lw = std::max(2.2f, r * 0.14f);
    switch (idx) {
        case 0: {
            ImVec2 p0(c.x, c.y - r * 0.72f), p1(c.x - r * 0.76f, c.y - r * 0.06f), p2(c.x + r * 0.76f, c.y - r * 0.06f);
            dl->AddLine(p1, p0, col, lw);
            dl->AddLine(p0, p2, col, lw);
            dl->AddRect(ImVec2(c.x - r * 0.52f, c.y - r * 0.06f), ImVec2(c.x + r * 0.52f, c.y + r * 0.70f), col, r * 0.12f, 0, lw);
            break;
        }
        case 1: {
            dl->AddCircleFilled(c, r * 0.32f, col, 16);
            for (int i = 0; i < 8; ++i) {
                float a = i * 3.1415926f * 0.25f;
                dl->AddLine(ImVec2(c.x + cosf(a) * r * 0.52f, c.y + sinf(a) * r * 0.52f),
                            ImVec2(c.x + cosf(a) * r * 0.80f, c.y + sinf(a) * r * 0.80f), col, lw * 0.9f);
            }
            break;
        }
        case 2: {
            for (int i = -1; i <= 1; ++i) {
                float y = c.y + i * r * 0.46f;
                dl->AddLine(ImVec2(c.x - r * 0.68f, y), ImVec2(c.x + r * 0.68f, y), col, lw * 0.9f);
                dl->AddCircleFilled(ImVec2(c.x + (i == 0 ? r * 0.24f : -r * 0.24f), y), r * 0.16f, col);
            }
            break;
        }
        case 3: { // 工具：扳手
            dl->AddCircle(ImVec2(c.x - r * 0.34f, c.y - r * 0.34f), r * 0.34f, col, 20, lw);
            dl->AddLine(ImVec2(c.x - r * 0.10f, c.y - r * 0.10f), ImVec2(c.x + r * 0.62f, c.y + r * 0.62f), col, lw * 1.25f);
            break;
        }
        case 4: { // 个性：星星
            ImVec2 pts[10];
            for (int i = 0; i < 10; ++i) {
                float a = -1.5708f + i * 0.6283f;
                float rr = (i % 2 == 0) ? r * 0.78f : r * 0.34f;
                pts[i] = ImVec2(c.x + cosf(a) * rr, c.y + sinf(a) * rr);
            }
            for (int i = 0; i < 10; ++i) dl->AddLine(pts[i], pts[(i + 1) % 10], col, lw * 0.9f);
            break;
        }
        case 5: { // 数据：柱状图
            float bw2 = r * 0.30f;
            float hs[3] = {0.55f, 1.0f, 0.75f};
            for (int i = 0; i < 3; ++i) {
                float x0 = c.x + (i - 1) * r * 0.52f - bw2 * 0.5f;
                dl->AddRectFilled(ImVec2(x0, c.y + r * 0.68f - r * 1.36f * hs[i]),
                                  ImVec2(x0 + bw2, c.y + r * 0.68f), col, r * 0.08f);
            }
            break;
        }
        case 6: { // 网络：心跳脉冲
            ImVec2 pts[6] = {
                ImVec2(c.x - r * 0.82f, c.y), ImVec2(c.x - r * 0.38f, c.y),
                ImVec2(c.x - r * 0.16f, c.y - r * 0.62f), ImVec2(c.x + r * 0.10f, c.y + r * 0.58f),
                ImVec2(c.x + r * 0.30f, c.y), ImVec2(c.x + r * 0.82f, c.y)};
            for (int i = 0; i < 5; ++i) dl->AddLine(pts[i], pts[i + 1], col, lw);
            break;
        }
        case 7: default: {
            float s = r * 0.30f, g = r * 0.12f;
            dl->AddRect(ImVec2(c.x - g - s * 2, c.y - g - s * 2), ImVec2(c.x - g, c.y - g), col, 2.5f, 0, lw);
            dl->AddRect(ImVec2(c.x + g, c.y - g - s * 2), ImVec2(c.x + g + s * 2, c.y - g), col, 2.5f, 0, lw);
            dl->AddRect(ImVec2(c.x - g - s * 2, c.y + g), ImVec2(c.x - g, c.y + g + s * 2), col, 2.5f, 0, lw);
            dl->AddRect(ImVec2(c.x + g, c.y + g), ImVec2(c.x + g + s * 2, c.y + g + s * 2), col, 2.5f, 0, lw);
            break;
        }
    }
}

static void DrawChevron(ImDrawList* dl, ImVec2 c, float r, float angleRad, ImU32 col, float lw) {
    float ca = cosf(angleRad), sa = sinf(angleRad);
    auto rot = [&](float x, float y) { return ImVec2(c.x + x * ca - y * sa, c.y + x * sa + y * ca); };
    dl->AddLine(rot(-r * 0.45f, -r * 0.85f), rot(r * 0.45f, 0.0f), col, lw);
    dl->AddLine(rot(r * 0.45f, 0.0f), rot(-r * 0.45f, r * 0.85f), col, lw);
}


// ===================== 星月夜装饰绘制（程序叠加，原图作主背景）=====================
static void DrawSparkle(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
    // 四角星点：两条菱形交叉
    ImVec2 v[4] = {ImVec2(c.x, c.y - r), ImVec2(c.x + r * 0.22f, c.y), ImVec2(c.x, c.y + r), ImVec2(c.x - r * 0.22f, c.y)};
    ImVec2 h[4] = {ImVec2(c.x - r, c.y), ImVec2(c.x, c.y - r * 0.22f), ImVec2(c.x + r, c.y), ImVec2(c.x, c.y + r * 0.22f)};
    dl->AddConvexPolyFilled(v, 4, col);
    dl->AddConvexPolyFilled(h, 4, col);
    dl->AddCircleFilled(c, r * 0.16f, col, 10);
}
static float Hash01(int i) {
    unsigned int x = (unsigned int)(i * 2654435761u + 97531u);
    x ^= x >> 13; x *= 1274126177u; x ^= x >> 16;
    return (x & 0xFFFFFF) / 16777216.0f;
}
// 星空装饰层：漩涡弧线 + 星点 + 星尘 + 流星，叠在壁纸之上、控件之下
static void DrawStarryDecor(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha, float sc) {
    if (alpha <= 0.02f) return;
    dl->PushClipRect(a, b, true);
    float w = b.x - a.x, h = b.y - a.y;
    // 漩涡弧线（两组，钴蓝/青蓝/淡金细线，克制）
    const ImVec2 centers[2] = {ImVec2(a.x + w * 0.62f, a.y + h * 0.30f),
                               ImVec2(a.x + w * 0.82f, a.y + h * 0.58f)};
    const float radii[2] = {std::min(w, h) * 0.30f, std::min(w, h) * 0.19f};
    for (int ci = 0; ci < 2; ++ci) {
        for (int ring = 0; ring < 4; ++ring) {
            float r = radii[ci] * (0.35f + ring * 0.24f);
            float a0 = s_Time * 0.05f * (ci ? -1.0f : 1.0f) + ring * 0.9f;
            ImVec4 cc = (ring % 3 == 2) ? ImVec4(0.95f, 0.80f, 0.45f, 0.16f)
                       : (ring % 2)     ? ImVec4(0.40f, 0.66f, 0.85f, 0.20f)
                                        : ImVec4(0.36f, 0.52f, 0.88f, 0.22f);
            dl->PathClear();
            for (int k = 0; k <= 42; ++k) {
                float t = k / 42.0f;
                float ang = a0 + t * 4.4f;
                float rr = r * (0.55f + 0.45f * t);
                dl->PathLineTo(ImVec2(centers[ci].x + cosf(ang) * rr * 1.25f,
                                      centers[ci].y + sinf(ang) * rr * 0.72f));
            }
            dl->PathStroke(U32(cc, alpha), 0, Dp(1.6f) * sc);
        }
        // 发光星体核心
        ImVec4 glow(0.98f, 0.82f, 0.42f, 0.10f);
        dl->AddCircleFilled(centers[ci], radii[ci] * 0.30f, U32(glow, alpha), 28);
        if (s_StarDecor) DrawSparkle(dl, centers[ci], Dp(9.0f) * sc,
                                     U32(ImVec4(0.99f, 0.87f, 0.52f, 0.85f), alpha));
    }
    // 星点（固定散布 + 呼吸闪烁）
    if (s_StarDecor) {
        for (int i = 0; i < 46; ++i) {
            float x = a.x + Hash01(i * 3 + 1) * w;
            float y = a.y + Hash01(i * 3 + 2) * h * 0.82f;
            float tw = 0.45f + 0.55f * (0.5f + 0.5f * sinf(s_Time * (1.2f + Hash01(i) * 1.6f) + i * 1.7f));
            float r = Dp(1.1f + Hash01(i * 7) * 1.7f) * sc;
            ImVec4 cc = (i % 5 == 0) ? ImVec4(0.98f, 0.83f, 0.45f, 0.80f * tw)
                                     : ImVec4(0.88f, 0.92f, 1.00f, 0.65f * tw);
            if (i % 9 == 0) DrawSparkle(dl, ImVec2(x, y), r * 2.6f, U32(cc, alpha));
            else dl->AddCircleFilled(ImVec2(x, y), r, U32(cc, alpha), 10);
        }
    }
    // 星尘：缓慢上飘的细粒子
    if (s_Stardust) {
        for (int i = 0; i < 26; ++i) {
            float fx = Hash01(i * 11 + 5);
            float fy = Hash01(i * 11 + 6);
            float yy = fy - fmodf(s_Time * 0.012f * (0.6f + Hash01(i * 5)), 1.0f);
            if (yy < 0.0f) yy += 1.0f;
            float x = a.x + fx * w + sinf(s_Time * 0.7f + i * 2.1f) * Dp(4.0f) * sc;
            float y = a.y + yy * h;
            dl->AddCircleFilled(ImVec2(x, y), Dp(1.3f) * sc,
                                U32(ImVec4(0.95f, 0.85f, 0.58f, 0.35f), alpha), 8);
        }
    }
    // 流星：周期性划过
    if (s_ShootingStars) {
        float cycle = fmodf(s_Time, 7.0f);
        if (cycle < 1.15f) {
            float t = cycle / 1.15f;
            ImVec2 head(a.x + w * (0.18f + 0.55f * t), a.y + h * (0.10f + 0.30f * t));
            ImVec2 tail(head.x - Dp(74.0f) * sc * (1.0f - t * 0.35f), head.y - Dp(38.0f) * sc * (1.0f - t * 0.35f));
            float fade = sinf(t * 3.14159f);
            for (int k = 0; k < 5; ++k) {
                float f0 = k / 5.0f, f1 = (k + 1) / 5.0f;
                ImVec2 p0(tail.x + (head.x - tail.x) * f0, tail.y + (head.y - tail.y) * f0);
                ImVec2 p1(tail.x + (head.x - tail.x) * f1, tail.y + (head.y - tail.y) * f1);
                dl->AddLine(p0, p1, U32(ImVec4(0.98f, 0.90f, 0.62f, 0.55f * fade * f1), alpha),
                            Dp(0.8f + 1.8f * f1) * sc);
            }
            DrawSparkle(dl, head, Dp(6.0f) * sc, U32(ImVec4(1.0f, 0.92f, 0.66f, 0.9f * fade), alpha));
        }
    }
    dl->PopClipRect();
}

static float s_BgSelAnim[3] = { 1.0f, 0.0f, 0.0f };
static void DrawBgModePicker(ImVec2 a, float width, float height, const Theme& th, float winAlpha) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float gap = Dp(8.0f);
    float cw = (width - gap * 2.0f) / 3.0f;
    float r = Dp(10.0f);
    const char* labels[3] = { "模糊背景", "原图背景", "柔和磨砂" };
    unsigned int sharpTex = s_Light ? 0 : noroot_get_bg_tex(false);  // 浅色纯色背景，不取背景图
    unsigned int blurTex  = s_Light ? 0 : noroot_get_bg_tex(true);
    bool isLand = (ImGui::GetIO().DisplaySize.x > ImGui::GetIO().DisplaySize.y);
    float srcAspect = IsRhoneTheme() ? (1064.0f / 800.0f)
                      : IsStarryBg() ? (1021.0f / 641.0f)
                      : isLand ? (1280.0f / 1100.0f) : (960.0f / 1200.0f);  // 星月夜/罗讷河图完整 fit 不裁切
    float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.001f, 0.05f);
    for (int i = 0; i < 3; ++i) {
        ImVec2 ca(a.x + i * (cw + gap), a.y);
        ImVec2 cb(ca.x + cw, ca.y + height);
        bool active = (s_BgMode == i);
        float target = active ? 1.0f : 0.0f;
        s_BgSelAnim[i] += (target - s_BgSelAnim[i]) * std::min(1.0f, dt * 14.0f);
        float selT = s_BgSelAnim[i];
        // Fit whole image inside card on black, never crop.
        dl->AddRectFilled(ca, cb, IM_COL32(8, 8, 10, (int)(255 * winAlpha)), r);
        float fitW = cw, fitH = cw / srcAspect;
        if (fitH > height) { fitH = height; fitW = height * srcAspect; }
        ImVec2 fa(ca.x + (cw - fitW) * 0.5f, ca.y + (height - fitH) * 0.5f);
        ImVec2 fb(fa.x + fitW, fa.y + fitH);
        if (i == 0 && blurTex != 0) {
            dl->AddImage((ImTextureID)(uintptr_t)blurTex, fa, fb, ImVec2(0,0), ImVec2(1,1),
                                IM_COL32(255, 255, 255, (int)(255 * winAlpha)));
        } else if (i == 1 && sharpTex != 0) {
            dl->AddImage((ImTextureID)(uintptr_t)sharpTex, fa, fb, ImVec2(0,0), ImVec2(1,1),
                                IM_COL32(255, 255, 255, (int)(255 * winAlpha)));
        } else if (i == 2 && sharpTex != 0 && blurTex != 0) {
            dl->AddImage((ImTextureID)(uintptr_t)sharpTex, fa, fb, ImVec2(0,0), ImVec2(1,1),
                                IM_COL32(255, 255, 255, (int)(255 * winAlpha)));
            dl->PushClipRect(ImVec2((ca.x + cb.x) * 0.5f, ca.y), cb, true);
            dl->AddImage((ImTextureID)(uintptr_t)blurTex, fa, fb, ImVec2(0,0), ImVec2(1,1),
                                IM_COL32(255, 255, 255, (int)(255 * winAlpha)));
            dl->PopClipRect();
        } else {
            dl->AddRectFilled(ca, cb, U32(th.cardTint, winAlpha), r);
        }
        float labelH = Dp(17.0f);
        dl->AddRectFilled(ImVec2(ca.x, cb.y - labelH), cb, IM_COL32(0, 0, 0, (int)(135 * winAlpha)), r, ImDrawFlags_RoundCornersBottom);
        AddTextCentered(dl, ImVec2(ca.x, cb.y - labelH), cb,
                        IM_COL32(255, 255, 255, (int)(245 * winAlpha)), labels[i], Dp(10.0f));
        if (selT > 0.02f) {
            dl->AddRect(ca, cb, U32(th.accent, winAlpha * selT), r, 0, Dp(2.6f));
        } else {
            dl->AddRect(ca, cb, IM_COL32(255, 255, 255, (int)(75 * winAlpha)), r, 0, Dp(1.0f));
        }
        ImGui::SetCursorScreenPos(ca);
        char bid[32];
        std::snprintf(bid, sizeof(bid), "##bg_mode_%d", i);
        if (ImGui::InvisibleButton(bid, ImVec2(cw, height)) && !AnyMenuOpen()) {
            s_BgMode = i;
            g_nrBgMode = i;
            if (i == 0) {
                s_BlurEnabled = true;
                if (s_BlurRadius < 60) s_BlurRadius = 110;
                PushNotice("背景:模糊背景");
            } else if (i == 1) {
                s_BlurEnabled = false;
                PushNotice("背景:原图背景");
            } else {
                s_BlurEnabled = true;
                s_BlurRadius = 45;
                PushNotice("背景:柔和磨砂");
            }
            MarkCfgDirty();
        }
    }
}


// ===================== 设备信息（真实读取）=====================
static std::string ReadFileTrim(const char* path) {
    FILE* f = std::fopen(path, "r");
    if (!f) return "";
    char buf[256] = {0};
    if (!std::fgets(buf, sizeof(buf), f)) { std::fclose(f); return ""; }
    std::fclose(f);
    std::string r(buf);
    while (!r.empty() && (r.back() == '\n' || r.back() == '\r' || r.back() == ' ')) r.pop_back();
    return r;
}
static std::string SysProp(const char* key) {
#ifdef __ANDROID__
    char buf[PROP_VALUE_MAX] = {0};
    if (__system_property_get(key, buf) > 0) return std::string(buf);
#endif
    (void)key;
    return "";
}
static int BatteryPercent() {
    static int cached = -1;
    static double lastRead = 0.0;
    double now = GetMonotonicSec();
    if (cached >= 0 && now - lastRead < 5.0) return cached;
    lastRead = now;
    const char* paths[] = {"/sys/class/power_supply/battery/capacity",
                           "/sys/class/power_supply/Battery/capacity"};
    for (const char* pth : paths) {
        std::string v = ReadFileTrim(pth);
        if (!v.empty()) { cached = std::clamp(std::atoi(v.c_str()), 0, 100); return cached; }
    }
    return cached;
}
static void MemInfo(long long& totalKb, long long& availKb) {
    totalKb = 0; availKb = 0;
    FILE* f = std::fopen("/proc/meminfo", "r");
    if (!f) return;
    char line[256];
    while (std::fgets(line, sizeof(line), f)) {
        long long v = 0;
        if (std::sscanf(line, "MemTotal: %lld", &v) == 1) totalKb = v;
        else if (std::sscanf(line, "MemAvailable: %lld", &v) == 1) availKb = v;
        if (totalKb && availKb) break;
    }
    std::fclose(f);
}

static void DrawLgxCard(ImVec2 a, ImVec2 b, float radius, const Theme& th) {
    lgx::PanelStyle st;
    st.corners = lgx::Corners::rounded(radius);
    st.optics.colorBoost   = true;
    st.optics.blurPx       = lgx::px(0.0f);
    st.optics.lensHeightPx = lgx::px(7.5f);
    st.optics.lensAmountPx = lgx::px(18.0f);
    st.optics.depthAmount  = 0.45f;
    st.optics.spectral     = 0.30f;
    st.surface             = lgx::Rgba(0.0f, 0.0f, 0.0f, 0.0f);
    st.surfaceMode         = lgx::SurfaceMode::None;
    st.edgeOn              = true;
    st.edge                = lgx::EdgeLight::gradient();
    st.edge.widthDp        = 1.05f;
    st.edge.softnessDp     = 0.6f;
    st.edge.alpha          = s_Light ? 0.48f : 0.34f;
    st.shadowOn            = false;
    lgx::drawPanel(st, lgx::Box(a.x, a.y, b.x, b.y));
    ImDrawList* cdl = ImGui::GetWindowDrawList();
    cdl->AddRectFilled(a, b, U32(th.cardTint, 1.0f), radius);
    // 顶部柔和高光 + 内描边，卡片之间有层次
    float hl = std::min(radius, (b.y - a.y) * 0.5f);
    cdl->AddRectFilled(ImVec2(a.x + radius * 0.7f, a.y + 1.0f),
                       ImVec2(b.x - radius * 0.7f, a.y + 1.0f + std::max(1.0f, hl * 0.10f)),
                       IM_COL32(255, 255, 255, s_Light ? 70 : 42), 2.0f);
    cdl->AddRect(a, b, IM_COL32(255, 255, 255, s_Light ? 46 : 26), radius, 0, 1.0f);
}

static void DrawLgxRailPanel(ImVec2 a, ImVec2 b, float radius, float alpha, const Theme& th) {
    if (alpha <= 0.02f || b.x <= a.x + 2.0f || b.y <= a.y + 2.0f) return;
    lgx::PanelStyle st;
    st.corners = lgx::Corners::rounded(radius);
    st.optics.colorBoost   = true;
    st.optics.blurPx       = lgx::px(0.0f);
    st.optics.lensHeightPx = lgx::px(8.5f);
    st.optics.lensAmountPx = lgx::px(20.0f);
    st.optics.depthAmount  = 0.44f;
    st.optics.spectral     = 0.28f;
    st.surface             = lgx::Rgba(0.0f, 0.0f, 0.0f, 0.0f);
    st.surfaceMode         = lgx::SurfaceMode::None;
    st.edgeOn              = true;
    st.edge                = lgx::EdgeLight::gradient();
    st.edge.widthDp        = 1.15f;
    st.edge.softnessDp     = 0.6f;
    st.edge.alpha          = (s_Light ? 0.44f : 0.32f) * alpha;
    st.shadowOn            = false;
    lgx::drawPanel(st, lgx::Box(a.x, a.y, b.x, b.y));
    ImGui::GetWindowDrawList()->AddRectFilled(a, b, U32(th.railTint, alpha), radius);
}

static bool DrawLgxSwitchCard(const char* id, const char* label, bool* value,
                              ImVec2 a, ImVec2 b, const Theme& th, float winAlpha, float cardR, bool allowHit) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawLgxCard(a, b, cardR, th);

    float h = b.y - a.y;
    float fs = Dp(12.2f);
    ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.0f, label);
    bool onNow = value && *value;
    ImVec4 barCol = onNow ? AccentColor() : th.secondary;
    dl->AddRectFilled(ImVec2(a.x + Dp(7.0f), a.y + h * 0.28f),
                      ImVec2(a.x + Dp(10.0f), a.y + h * 0.72f),
                      U32(barCol, winAlpha * (onNow ? 0.95f : 0.35f)), Dp(1.5f));
    if (IsStarryBg() && s_StarDecor) {
        DrawSparkle(dl, ImVec2(a.x + Dp(12.0f), a.y + h * 0.5f), Dp(5.2f),
                    U32(onNow ? ImVec4(0.99f, 0.85f, 0.45f, 0.95f)
                              : ImVec4(0.72f, 0.80f, 0.94f, 0.55f), winAlpha));
    }
    dl->AddText(ImGui::GetFont(), fs,
                ImVec2(a.x + Dp(21.0f), a.y + (h - ts.y) * 0.5f),
                U32(th.content, winAlpha), label);

    lgx::Toggle& tg = s_LgxToggles[id];
    bool curVal = value ? *value : false;
    if (!tg.busy() && tg.on != curVal) tg.setOn(curVal, true);
    tg.accentColor = AccentArgb();
    tg.trackColor  = IsStarryBg() ? 0xFF8FA3C4u : lgx::config::Layout::TOGGLE_TRACK;  // 关闭淡蓝灰

    float thh = std::clamp(h * 0.66f, Dp(20.0f), Dp(26.0f));
    float tw  = thh * 1.88f;
    ImVec2 ta(b.x - Dp(8.0f) - tw, a.y + (h - thh) * 0.5f);
    ImVec2 mpT = ImGui::GetIO().MousePos;
    bool overToggle = (mpT.x >= ta.x - Dp(6.0f) && mpT.x <= ta.x + tw + Dp(6.0f) &&
                       mpT.y >= ta.y - Dp(6.0f) && mpT.y <= ta.y + thh + Dp(6.0f));
    if (overToggle || tg.busy()) s_AnyControlHitFrame = true;

    bool changed = tg.draw(lgx::Box(ta.x, ta.y, ta.x + tw, ta.y + thh));
    if (changed && s_ScrollIsDragging) { tg.setOn(curVal, true); changed = false; }
    if (changed && value && !AnyMenuOpen()) {
        *value = tg.on;
        char msg[96];
        std::snprintf(msg, sizeof(msg), "%s:%s", label, *value ? "已开启" : "已关闭");
        PushNotice(msg);
        MarkCfgDirty();
        return true;
    }
    return false;
}

static void DrawLgxSlider(const char* id, const char* title, const char* valueText,
                          float* val, float minV, float maxV, float step,
                          ImVec2 a, float width, const Theme& th, float winAlpha) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float fs = Dp(11.8f);
    dl->AddText(ImGui::GetFont(), fs, a, U32(th.content, winAlpha), title);
    ImVec2 vs = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.0f, valueText);
    dl->AddText(ImGui::GetFont(), fs, ImVec2(a.x + width - vs.x, a.y), U32(th.accent, winAlpha), valueText);

    lgx::Slider& sl = s_LgxSliders[id];
    sl.accentColor = AccentArgb();
    sl.setRange(minV, maxV);
    if (!sl.busy() && std::fabs(sl.value - *val) > (maxV - minV) * 0.005f) {
        sl.value = std::clamp(*val, minV, maxV);
    }

    float trackTop = a.y + Dp(17.5f);
    float trackH   = Dp(20.0f);
    ImVec2 mpS = ImGui::GetIO().MousePos;
    if (mpS.x >= a.x - Dp(6.0f) && mpS.x <= a.x + width + Dp(6.0f) &&
        mpS.y >= trackTop - Dp(8.0f) && mpS.y <= trackTop + trackH + Dp(8.0f)) {
        s_AnyControlHitFrame = true;
    }
    bool changed = sl.draw(lgx::Box(a.x, trackTop, a.x + width, trackTop + trackH));
    if (sl.busy()) s_AnySliderDragging = true;
    if (changed && (s_ScrollIsDragging || AnyMenuOpen())) changed = false;  // 滚动/弹窗中不应用滑杆变化
    if (changed) {
        *val = SnapStep(sl.value, step, minV, maxV);
        float frac = Clamp01((*val - minV) / (maxV - minV));
        PushSliderNotice(title, valueText, frac);
        MarkCfgDirty();
    }
}

static bool DrawLgxButton(const char* id, const char* label, ImVec2 a, ImVec2 b,
                          const Theme& th, bool danger = false, bool activeTint = false, bool allowDuringScroll = false) {
    lgx::PillButton& btn = s_LgxButtons[id];
    btn.label = label;
    btn.textSizeSp = 17.5f;
    btn.interactive = !AnyMenuOpen() && (allowDuringScroll || !s_ScrollIsDragging);
    btn.shadowOn = false;
    btn.cornerRadiusDp = -1.0f;
    btn.tinted = false;
    if (danger) {
        btn.surfaced = true;
        btn.surface = lgx::Rgba(1.0f, 0.231f, 0.188f, 0.90f);
        btn.textColor = 0xFFFFFFFFu;
    } else if (activeTint) {
        ImVec4 ac = AccentColor();
        btn.surfaced = true;
        btn.surface = lgx::Rgba(ac.x, ac.y, ac.z, 0.90f);
        btn.textColor = 0xFFFFFFFFu;
    } else {
        btn.surfaced = false;
        btn.textColor = (s_Light && !IsStarryBg()) ? 0xE812141Au : 0xF5FFFFFFu;  // 星月夜底上用米白字
    }
    return btn.draw(lgx::Box(a.x, a.y, b.x, b.y)) && !s_ScrollIsDragging;
}


// ===================== 新控件：分段 / 步进 / 色点 / 磁贴 / 进度 / 信息行 / 折叠 =====================
static std::unordered_map<std::string, Spring> s_SegSprings;
static bool HitRect(ImVec2 a, ImVec2 b) {
    ImVec2 mp = ImGui::GetIO().MousePos;
    bool over = mp.x >= a.x && mp.x <= b.x && mp.y >= a.y && mp.y <= b.y;
    if (over) s_AnyControlHitFrame = true;
    return over;
}
static bool TapRect(const char* id, ImVec2 a, ImVec2 b) {
    HitRect(a, b);
    ImGui::SetCursorScreenPos(a);
    return ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, b.x - a.x), std::max(1.0f, b.y - a.y)))
           && !AnyMenuOpen() && !s_ScrollIsDragging;
}
// 小尺寸液态玻璃片：lgx 玻璃面板（透镜折射+渐变边缘高光）+ 半透明染色，模糊透出
static void DrawGlassPill(ImVec2 a, ImVec2 b, float radius, ImVec4 tint, float alpha) {
    if (b.x <= a.x + 2.0f || b.y <= a.y + 2.0f) return;
    lgx::PanelStyle st;
    st.corners = lgx::Corners::rounded(radius);
    st.optics.colorBoost   = true;
    st.optics.blurPx       = lgx::px(0.0f);
    st.optics.lensHeightPx = lgx::px(6.0f);
    st.optics.lensAmountPx = lgx::px(14.0f);
    st.optics.depthAmount  = 0.42f;
    st.optics.spectral     = 0.30f;
    st.surface             = lgx::Rgba(0.0f, 0.0f, 0.0f, 0.0f);
    st.surfaceMode         = lgx::SurfaceMode::None;
    st.edgeOn              = true;
    st.edge                = lgx::EdgeLight::gradient();
    st.edge.widthDp        = 1.05f;
    st.edge.softnessDp     = 0.6f;
    st.edge.alpha          = (s_Light ? 0.50f : 0.38f) * alpha;
    st.shadowOn            = false;
    lgx::drawPanel(st, lgx::Box(a.x, a.y, b.x, b.y));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, b, U32(tint, alpha), radius);
    float hl = std::min(radius, (b.y - a.y) * 0.5f);
    dl->AddRectFilled(ImVec2(a.x + radius * 0.8f, a.y + 1.0f),
                      ImVec2(b.x - radius * 0.8f, a.y + 1.0f + std::max(1.0f, hl * 0.16f)),
                      IM_COL32(255, 255, 255, (int)((s_Light ? 80 : 52) * alpha)), 2.0f);
    dl->AddRect(a, b, IM_COL32(255, 255, 255, (int)(40 * alpha)), radius, 0, 1.0f);
}

// 分段选择器（玻璃胶囊 + 滑动指示器），真实生效
static bool DrawSegmented(const char* id, const char* label, const char* const* opts, int count,
                          int* val, ImVec2 a, ImVec2 b, const Theme& th, float alpha, float cardR, float sc) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawLgxCard(a, b, cardR, th);
    float h = b.y - a.y;
    float fs = Dp(12.2f) * sc;
    dl->AddText(ImGui::GetFont(), fs, ImVec2(a.x + Dp(13.0f) * sc, a.y + (h - fs) * 0.5f),
                U32(th.content, alpha), label);
    ImVec2 lts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.0f, label);
    float segX0 = a.x + Dp(22.0f) * sc + lts.x;
    float segX1 = b.x - Dp(9.0f) * sc;
    float segH = std::min(h - Dp(12.0f) * sc, Dp(32.0f) * sc);
    ImVec2 sa(segX0, a.y + (h - segH) * 0.5f), sb(segX1, a.y + (h + segH) * 0.5f);
    ImVec4 track = th.cardTint; track.w = std::min(0.55f, track.w + 0.10f);
    DrawGlassPill(sa, sb, segH * 0.5f, track, alpha);
    float segW = (sb.x - sa.x) / (float)count;
    Spring& spr = s_SegSprings[id];
    float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.001f, 0.05f);
    float pos = spr.Step((float)(*val), dt, 0.92f, 420.0f * s_AnimSpeed);
    ImVec2 ia(sa.x + segW * pos + Dp(2.5f) * sc, sa.y + Dp(2.5f) * sc);
    ImVec2 ib(sa.x + segW * (pos + 1.0f) - Dp(2.5f) * sc, sb.y - Dp(2.5f) * sc);
    ImVec4 accFill = AccentColor(); accFill.w = 0.34f;
    DrawGlassPill(ia, ib, (ib.y - ia.y) * 0.5f, accFill, alpha);
    bool changed = false;
    float ofs = Dp(11.6f) * sc;
    for (int i = 0; i < count; ++i) {
        ImVec2 ta(sa.x + segW * (float)i, sa.y), tb(ta.x + segW, sb.y);
        AddTextCentered(dl, ta, tb, U32(i == *val ? th.content : th.secondary, alpha), opts[i], ofs);
        char bid[64]; std::snprintf(bid, sizeof(bid), "##seg_%s_%d", id, i);
        if (TapRect(bid, ta, tb) && *val != i) {
            *val = i; changed = true;
            char msg[96]; std::snprintf(msg, sizeof(msg), "%s:%s", label, opts[i]);
            PushNotice(msg); MarkCfgDirty();
        }
    }
    return changed;
}
// 数字选择：行外观与原生菜单行一致，弹窗直接用原生 lgx::PopMenu
// （外观主题/主题配色同款：四弹簧液态形变展开、玻璃壳、逐行错峰淡入、
//   高亮带滑动、点外关闭；长列表靠 PopMenu 的限高滚动扩展）
static void FmtNumValue(char* buf, size_t n, float v, int decimals, const char* unit) {
    if (decimals > 0) std::snprintf(buf, n, "%.*f%s", decimals, v, unit ? unit : "");
    else std::snprintf(buf, n, "%.0f%s", v, unit ? unit : "");
}
static bool DrawNumberDropdownCard(const char* id, const char* label, float* value,
                                   float minV, float maxV, float step, int decimals,
                                   const char* unit,
                                   ImVec2 a, ImVec2 b, const Theme& th, float alpha,
                                   float cardR, float sc) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawLgxCard(a, b, cardR, th);
    float h = b.y - a.y;
    float fs = Dp(12.6f) * sc;
    bool owner = s_NumDrop.id == id;
    bool isOpen = owner && (s_MenuNumber.expanded || s_MenuNumber.isOpen());
    dl->AddText(ImGui::GetFont(), fs,
                ImVec2(a.x + Dp(12.0f) * sc, a.y + (h - fs) * 0.5f),
                U32(th.content, alpha), label);
    char vbuf[32];
    FmtNumValue(vbuf, sizeof(vbuf), *value, decimals, unit);
    float chevX = b.x - Dp(14.0f) * sc;
    DrawChevron(dl, ImVec2(chevX, a.y + h * 0.5f), Dp(4.4f) * sc,
                isOpen ? 1.5708f : 0.0f,
                U32(s_Light ? AccentColor() : ImVec4(1.0f, 1.0f, 1.0f, 0.85f), alpha), 2.1f);
    ImVec2 vs = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.0f, vbuf);
    ImVec4 valCol = s_Light ? AccentColor() : ImVec4(1.0f, 1.0f, 1.0f, 0.96f);
    dl->AddText(ImGui::GetFont(), fs,
                ImVec2(chevX - Dp(10.0f) * sc - vs.x, a.y + (h - vs.y) * 0.5f),
                U32(valCol, alpha), vbuf);
    // 消费弹窗里选中的值（原生 PopMenu 在顶层 overlay 选中后回传）
    bool changed = false;
    if (owner && s_NumDrop.hasSelection) {
        s_NumDrop.hasSelection = false;
        if (std::fabs(s_NumDrop.selectedValue - *value) > step * 0.01f) {
            *value = s_NumDrop.selectedValue;
            changed = true;
        }
    }
    int nSteps = (int)std::lround((maxV - minV) / step);
    int idx = std::clamp((int)std::lround((*value - minV) / step), 0, nSteps);
    if (owner) {
        // 与 DrawNativeMenuRow 完全一致的挂载：隐藏胶囊外壳，
        // 原生 PopMenu 作真实命中区 + 液态玻璃下拉框
        std::snprintf(s_NumCapText, sizeof(s_NumCapText), "%s", vbuf);
        s_MenuNumber.capHidden = true;
        s_MenuNumber.capText = s_NumCapText;
        s_MenuNumber.interactive = !s_ScrollIsDragging;
        if (!s_MenuNumber.expanded) s_MenuNumber.cursorRow = idx;
        float capW = std::min(Dp(126.0f), (b.x - a.x) * 0.55f);
        s_MenuNumber.draw(lgx::Box(b.x - capW, a.y + Dp(2.0f), b.x - Dp(4.0f), b.y - Dp(2.0f)));
        s_NumDrop.drewOwner = true;
    } else {
        HitRect(a, b);
        ImGui::SetCursorScreenPos(a);
        char bid[64]; std::snprintf(bid, sizeof(bid), "##numdrop_%s", id);
        bool tapped = ImGui::InvisibleButton(bid, ImVec2(std::max(1.0f, b.x - a.x),
                                                         std::max(1.0f, b.y - a.y)));
        if (tapped && !s_ScrollIsDragging && !AnyMenuOpen()) {
            int count = std::min(nSteps + 1, lgx::MENU_ENTRY_LIMIT);
            for (int i = 0; i < count; ++i) {
                FmtNumValue(s_NumEntryText[i], sizeof(s_NumEntryText[i]),
                            minV + i * step, decimals, unit);
                lgx::MenuEntry& e = s_MenuNumber.entries[i];
                e.kind = lgx::EntryKind::Action;
                e.caption = s_NumEntryText[i];
                e.detail = nullptr;
                e.shortcut = nullptr;
                e.texture = 0;
                e.painter = nullptr;
                e.tag = nullptr;
                e.selectable = true;
                e.danger = false;
                e.keepOpen = false;
                e.heightDp = 0.0f;
            }
            s_MenuNumber.count = count;
            s_MenuNumber.cursorRow = idx;
            s_MenuNumber.maxHeightDp = 300.0f;
            s_MenuNumber.scrollToRowOnOpen = idx;
            s_NumDrop.id = id; s_NumDrop.label = label; s_NumDrop.unit = unit ? unit : "";
            s_NumDrop.minV = minV; s_NumDrop.step = step; s_NumDrop.decimals = decimals;
            s_NumDrop.hasSelection = false;
            s_ScrollActive = false; s_ScrollVel = 0.0f;
            s_MenuNumber.setOpen(true, true);
        }
    }
    return changed;
}
// 数字下拉顶层绘制：原生 PopMenu overlay（与主题/配色弹层同一调用点）
static void DrawNumberDropdownOverlay() {
    if (!s_NumDrop.drewOwner && !s_MenuNumber.isOpen()) return;
    s_NumDrop.drewOwner = false;
    s_MenuNumber.drawOverlay();
    if (s_MenuNumber.activated >= 0) {
        s_NumDrop.selectedValue = s_NumDrop.minV + s_MenuNumber.activated * s_NumDrop.step;
        s_NumDrop.hasSelection = true;
        s_MenuNumber.cursorRow = s_MenuNumber.activated;
        char msg[96], vbuf[32];
        FmtNumValue(vbuf, sizeof(vbuf), s_NumDrop.selectedValue,
                    s_NumDrop.decimals, s_NumDrop.unit.c_str());
        std::snprintf(msg, sizeof(msg), "%s:%s", s_NumDrop.label.c_str(), vbuf);
        PushNotice(msg);
    }
}
// 磁贴按钮（图标 + 标题 + 副标题）
static bool DrawTileButton(const char* id, const char* title, const char* sub, int colIdx, int iconIdx,
                           ImVec2 a, ImVec2 b, const Theme& th, float alpha, float cardR, float sc) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawLgxCard(a, b, cardR, th);
    ImVec4 cc = AccentColorFor(colIdx);
    float chip = Dp(34.0f) * sc;
    ImVec2 ca(a.x + Dp(11.0f) * sc, a.y + (b.y - a.y - chip) * 0.5f);
    ImVec2 cb(ca.x + chip, ca.y + chip);
    ImVec4 fill = cc; fill.w = 0.18f;
    DrawGlassPill(ca, cb, Dp(10.0f) * sc, fill, alpha);
    DrawTabIconImGui(dl, iconIdx, ImVec2((ca.x + cb.x) * 0.5f, (ca.y + cb.y) * 0.5f),
                     Dp(9.5f) * sc, U32(cc, alpha));
    float tx = cb.x + Dp(10.0f) * sc;
    dl->AddText(ImGui::GetFont(), Dp(13.0f) * sc, ImVec2(tx, a.y + Dp(11.0f) * sc),
                U32(th.content, alpha), title);
    dl->AddText(ImGui::GetFont(), Dp(10.8f) * sc, ImVec2(tx, a.y + Dp(32.0f) * sc),
                U32(th.secondary, alpha), sub);
    char bid[64]; std::snprintf(bid, sizeof(bid), "##tile_%s", id);
    return TapRect(bid, a, b);
}
// 进度条行（真实数值）
static void DrawProgressRow(const char* label, float frac, const char* valueText, int colIdx,
                            ImVec2 a, ImVec2 b, const Theme& th, float alpha, float cardR, float sc) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawLgxCard(a, b, cardR, th);
    float fs = Dp(12.2f) * sc;
    dl->AddText(ImGui::GetFont(), fs, ImVec2(a.x + Dp(13.0f) * sc, a.y + Dp(8.0f) * sc),
                U32(th.content, alpha), label);
    ImVec2 vts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.0f, valueText);
    dl->AddText(ImGui::GetFont(), fs, ImVec2(b.x - Dp(13.0f) * sc - vts.x, a.y + Dp(8.0f) * sc),
                U32(AccentColorFor(colIdx), alpha), valueText);
    float barY = b.y - Dp(14.0f) * sc;
    float barH = Dp(6.0f) * sc;
    ImVec2 ba(a.x + Dp(13.0f) * sc, barY), bb(b.x - Dp(13.0f) * sc, barY + barH);
    ImVec4 track = th.cardTint; track.w = std::min(0.55f, track.w + 0.12f);
    DrawGlassPill(ba, bb, barH * 0.5f, track, alpha);
    float fw = (bb.x - ba.x) * Clamp01(frac);
    if (fw > barH) {
        ImVec4 fc = AccentColorFor(colIdx); fc.w = 0.78f;
        DrawGlassPill(ba, ImVec2(ba.x + fw, bb.y), barH * 0.5f, fc, alpha);
    }
}
// 信息行
static void DrawInfoRow(const char* label, const char* value,
                        ImVec2 a, ImVec2 b, const Theme& th, float alpha, float cardR, float sc) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawLgxCard(a, b, cardR, th);
    float h = b.y - a.y;
    float fs = Dp(12.2f) * sc;
    dl->AddText(ImGui::GetFont(), fs, ImVec2(a.x + Dp(13.0f) * sc, a.y + (h - fs) * 0.5f),
                U32(th.secondary, alpha), label);
    ImVec2 vts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.0f, value);
    dl->AddText(ImGui::GetFont(), fs, ImVec2(b.x - Dp(13.0f) * sc - vts.x, a.y + (h - fs) * 0.5f),
                U32(th.content, alpha), value);
}
// 折叠分组头
static bool DrawFoldHeader(const char* id, const char* title, bool* open,
                           ImVec2 a, ImVec2 b, const Theme& th, float alpha, float cardR, float sc) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawLgxCard(a, b, cardR, th);
    float h = b.y - a.y;
    float fs = Dp(12.6f) * sc;
    dl->AddText(ImGui::GetFont(), fs, ImVec2(a.x + Dp(13.0f) * sc, a.y + (h - fs) * 0.5f),
                U32(th.content, alpha), title);
    DrawChevron(dl, ImVec2(b.x - Dp(16.0f) * sc, a.y + h * 0.5f), Dp(4.6f) * sc,
                *open ? 1.5708f : 0.0f, U32(th.accent, alpha), 2.1f);
    char bid[64]; std::snprintf(bid, sizeof(bid), "##fold_%s", id);
    if (TapRect(bid, a, b)) { *open = !*open; return true; }
    return false;
}

// ===================== 原生 lgx::PopMenu 行（苹果极简触发器 + 真液态玻璃下拉框）=====================
static void DrawNativeMenuRow(lgx::PopMenu& menu, const char* label, const char* valueText,
                              bool showDot, ImVec4 dotCol,
                              ImVec2 a, ImVec2 b, const Theme& th, float winAlpha, float cardR) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawLgxCard(a, b, cardR, th);

    float h = b.y - a.y;
    float fs = Dp(12.6f);
    ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.0f, label);
    dl->AddText(ImGui::GetFont(), fs,
                ImVec2(a.x + Dp(12.0f), a.y + (h - ts.y) * 0.5f),
                U32(th.content, winAlpha), label);

    bool isOpen = menu.isOpen();
    float chevX = b.x - Dp(14.0f);
    DrawChevron(dl, ImVec2(chevX, a.y + h * 0.5f), Dp(4.4f),
                isOpen ? 1.5708f : 0.0f, U32(s_Light ? AccentColor() : ImVec4(1.0f, 1.0f, 1.0f, 0.85f), winAlpha), 2.1f);

    ImVec2 vs = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.0f, valueText);
    float valRight = chevX - Dp(10.0f);
    ImVec4 valCol = s_Light ? AccentColor() : ImVec4(1.0f, 1.0f, 1.0f, 0.96f);
    dl->AddText(ImGui::GetFont(), fs,
                ImVec2(valRight - vs.x, a.y + (h - vs.y) * 0.5f),
                U32(valCol, winAlpha), valueText);

    if (showDot) {
        dl->AddCircleFilled(ImVec2(valRight - vs.x - Dp(9.0f), a.y + h * 0.5f), Dp(4.5f), U32(dotCol, winAlpha), 16);
    }

    // 隐藏原生胶囊按钮外壳，只用原生 lgx::PopMenu 作为真实命中区和液态玻璃下拉框
    menu.capHidden = true;
    menu.capText   = valueText;
    menu.interactive = !s_ScrollIsDragging;
    float capW = std::min(Dp(126.0f), (b.x - a.x) * 0.55f);
    menu.draw(lgx::Box(b.x - capW, a.y + Dp(2.0f), b.x - Dp(4.0f), b.y - Dp(2.0f)));
}

static void SetMenuAction(lgx::MenuEntry& e, const char* caption) {
    e.kind = lgx::EntryKind::Action;
    e.caption = caption;
    e.painter = nullptr;
    e.detail = nullptr;
    e.shortcut = nullptr;
}

static void SetupThemeMenu() {
    s_MenuTheme.count = 4;
    SetMenuAction(s_MenuTheme.entries[0], "深色玻璃");
    SetMenuAction(s_MenuTheme.entries[1], "浅色玻璃");
    SetMenuAction(s_MenuTheme.entries[2], "星月夜");
    SetMenuAction(s_MenuTheme.entries[3], "罗讷河星夜");
    s_MenuTheme.cursorRow = s_ThemeIdx;
}

static void SetupAccentMenu() {
    s_MenuAccent.count = 8;
    for (int i = 0; i < 8; ++i) {
        SetMenuAction(s_MenuAccent.entries[i], AccentName(i));
    }
    s_MenuAccent.cursorRow = s_AccentIdx; MarkCfgDirty();
}

static void SetupNavMenu() {
    s_MenuNav.count = 2;
    SetMenuAction(s_MenuNav.entries[0], "侧边竖栏");
    SetMenuAction(s_MenuNav.entries[1], "底部横栏");
    s_MenuNav.cursorRow = s_TabLayout;
}
static void Setup3DMenu() {
    s_Menu3D.count = 3;
    SetMenuAction(s_Menu3D.entries[0], "关闭");
    SetMenuAction(s_Menu3D.entries[1], "拖拽");
    SetMenuAction(s_Menu3D.entries[2], "陀螺仪");
    s_Menu3D.cursorRow = s_3DMode;
}
static void Setup3DResetMenu() {
    s_Menu3DReset.count = 3;
    SetMenuAction(s_Menu3DReset.entries[0], "关闭");
    SetMenuAction(s_Menu3DReset.entries[1], "松手即复原");
    SetMenuAction(s_Menu3DReset.entries[2], "3秒复原");
    s_Menu3DReset.cursorRow = s_3DResetMode;
}

// ===================== 首次打开欢迎动画 =====================
static void DrawWelcomeIntro(float realW, float realH, const Theme& th) {
    if (s_IntroTime < 0.50f || s_IntroTime > 2.55f) return;

    float tIn  = Smooth01((s_IntroTime - 0.50f) / 0.45f);
    float tOut = 1.0f - Smooth01((s_IntroTime - 2.05f) / 0.45f);
    float a    = Clamp01(tIn * tOut);
    if (a <= 0.01f) return;

    float liftY = (1.0f - tIn) * Dp(14.0f) - (1.0f - tOut) * Dp(10.0f);
    float w = Dp(186.0f), h = Dp(92.0f);
    ImVec2 center(realW * 0.5f, realH * 0.5f + liftY);
    ImVec2 pa(center.x - w * 0.5f, center.y - h * 0.5f);
    ImVec2 pb(center.x + w * 0.5f, center.y + h * 0.5f);

    ImDrawList* fg = ImGui::GetForegroundDrawList();
    glasmio::SetGlobalAlpha(a);
    glasmio::DrawGlass(fg, pa, pb, Dp(22.0f), glasmio::LensRole::DropdownPopup,
                       s_Light ? ImVec4(0.96f, 0.97f, 1.0f, 0.72f)
                               : ImVec4(0.10f, 0.12f, 0.16f, 0.78f),
                       0.35f, !s_Light, true);
    glasmio::SetGlobalAlpha(1.0f);

    float fs1 = Dp(16.0f), fs2 = Dp(21.0f);
    ImVec2 ts1 = ImGui::GetFont()->CalcTextSizeA(fs1, FLT_MAX, 0.0f, "欢迎使用");
    ImVec2 ts2 = ImGui::GetFont()->CalcTextSizeA(fs2, FLT_MAX, 0.0f, "玉惠玉");
    fg->AddText(ImGui::GetFont(), fs1, ImVec2(center.x - ts1.x * 0.5f, pa.y + Dp(20.0f)), U32(th.content, a), "欢迎使用");
    fg->AddText(ImGui::GetFont(), fs2, ImVec2(center.x - ts2.x * 0.5f + Dp(18.0f), pa.y + Dp(46.0f)), U32(th.accent, a), "玉惠玉");
}

// ===================== 灵动岛胶囊 =====================
static void DrawDynamicIsland(float realW, bool isLandscape, const Theme& th, float dt) {
    if (!s_IslandAlways && s_WinVisible) return;

    if (s_IntroStartWall <= 0.0) s_IntroStartWall = GetMonotonicSec();
    float introElapsed = (float)(GetMonotonicSec() - s_IntroStartWall);
    float introFade = Smooth01((introElapsed - 0.05f) / 0.28f);
    float introExpand = Smooth01((introElapsed - 0.16f) / 0.50f);
    if (introFade <= 0.01f) return;

    s_NoticeTimer = std::max(0.0f, s_NoticeTimer - dt);
    bool showNotice = (s_NoticeTimer > 0.0f && s_NoticeText[0] != '\0');
    float nt = Clamp01(s_NoticeSpring.Step(showNotice ? 1.0f : 0.0f, dt, 0.96f, 260.0f));
    if (!showNotice && nt < 0.05f) {
        s_NoticeHasBar = false;
        s_SliderDraggingNow = false;
    }

    float interactTarget = (s_SliderDraggingNow && showNotice) ? 1.0f : 0.0f;
    float it = Clamp01(s_IslandInteractSpring.Step(interactTarget, dt, 0.92f, 240.0f));
    s_SliderDraggingNow = false;

    UpdateScreenRecord(dt);

    char recLabel[48];
    if (s_RecActive) {
        int totSec = (int)s_RecElapsed;
        std::snprintf(recLabel, sizeof(recLabel), "录屏 %02d:%02d", totSec / 60, totSec % 60);
    }

    char islandBuf[48];
    const char* idleTxt = s_WinVisible ? "收起悬浮窗" : "展开悬浮窗";
    if (s_IslandContent == 1) {
        std::time_t nowT = std::time(nullptr);
        std::tm tmB{}; localtime_r(&nowT, &tmB);
        std::snprintf(islandBuf, sizeof(islandBuf), "%02d:%02d", tmB.tm_hour, tmB.tm_min);
        idleTxt = islandBuf;
    } else if (s_IslandContent == 2) {
        FmtScreenHz(islandBuf, sizeof(islandBuf));  // 胶囊显示屏幕刷新率
        idleTxt = islandBuf;
    } else if (s_IslandContent == 3) {
        int bp = BatteryPercent();
        if (bp >= 0) { std::snprintf(islandBuf, sizeof(islandBuf), "电量 %d%%", bp); idleTxt = islandBuf; }
    }
    const char* txt = (nt > 0.15f && s_NoticeText[0] != '\0')
        ? s_NoticeText
        : (s_RecActive ? recLabel : idleTxt);

    float iScale = std::clamp(s_IslandScale, 0.70f, 1.45f) * Lerp(1.0f, 1.15f, it);
    float fs = Dp(11.4f) * iScale;
    ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.0f, txt);
    float h = Dp(32.0f) * iScale;

    bool showRecDot = s_RecActive || (s_IslandRecDot && permeate_record);
    float dotSpace  = showRecDot ? Dp(13.0f) * iScale : 0.0f;
    float waveSpace = s_IslandWave ? Dp(25.0f) * iScale : 0.0f;
    float leftSlot  = h + Dp(4.0f) * iScale;
    float rightSlot = waveSpace + Dp(24.0f) * iScale;
    float targetW   = std::clamp(leftSlot + dotSpace + ts.x + rightSlot,
                                 Dp(140.0f) * iScale, std::min(realW - Dp(24.0f), Dp(270.0f) * iScale));
    float w = Lerp(h, s_IslandWidthSpring.Step(targetW, dt, 0.96f, 240.0f), introExpand);
    s_IslandCurW = w;
    s_IslandCurH = h;

    float safeTop = (isLandscape ? Dp(26.0f) : Dp(44.0f)) + Dp(14.0f) * it;
    ImVec2 a((realW - w) * 0.5f, safeTop);
    ImVec2 b(a.x + w, a.y + h);
    s_IslandCX = (a.x + b.x) * 0.5f;
    s_IslandCY = (a.y + b.y) * 0.5f;
#ifdef NOROOT_BUILD
    g_nrIslandX = a.x;
    g_nrIslandY = a.y;
    g_nrIslandW = w;
    g_nrIslandH = h;
#endif

    ImDrawList* fg = ImGui::GetForegroundDrawList();
    fg->AddRectFilled(a, b, IM_COL32(0, 0, 0, (int)(255 * introFade)), h * 0.5f);
    ImU32 islandBorder = s_RecActive
        ? IM_COL32(255, 69, 58, (int)((140 + 55 * (0.5f + 0.5f * sinf(s_Time * 4.5f))) * introFade))
        : IM_COL32(255, 255, 255, (int)((58 + 38 * it) * introFade));
    fg->AddRect(a, b, islandBorder, h * 0.5f, 0, (s_RecActive ? 1.5f : 1.2f) * iScale);

    if (s_NoticeHasBar && nt > 0.05f) {
        float padX = Dp(15.0f) * iScale;
        float barH = Dp(2.4f) * iScale;
        float barW = (w - padX * 2.0f) * s_NoticeBarFrac;
        float barY = b.y - Dp(4.2f) * iScale;
        fg->AddRectFilled(ImVec2(a.x + padX, barY), ImVec2(b.x - padX, barY + barH),
                          IM_COL32(255, 255, 255, (int)(55 * nt * introFade)), barH * 0.5f);
        if (barW > 1.0f) {
            fg->AddRectFilled(ImVec2(a.x + padX, barY), ImVec2(a.x + padX + barW, barY + barH),
                              U32(th.accent, 0.96f * nt * introFade), barH * 0.5f);
        }
    }

    if (s_AvatarTex.DS != 0) {
        float ar = h * 0.32f;
        ImVec2 ac(a.x + h * 0.52f, a.y + h * 0.5f);
        fg->AddImageRounded((ImTextureID)(intptr_t)s_AvatarTex.DS,
                            ImVec2(ac.x - ar, ac.y - ar), ImVec2(ac.x + ar, ac.y + ar),
                            ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, (int)(255 * introFade)), ar);
        fg->AddCircle(ac, ar, IM_COL32(216, 184, 115, (int)(200 * introFade)), 48, 1.2f * iScale);
    }

    if (showRecDot) {
        float pulse = 0.65f + 0.35f * sinf(s_Time * 4.5f);
        ImVec2 dc(a.x + h + Dp(3.5f) * iScale, a.y + h * 0.5f);
        fg->AddCircleFilled(dc, Dp(5.0f) * iScale, IM_COL32(255, 59, 48, (int)(65 * pulse * introFade)));
        fg->AddCircleFilled(dc, Dp(3.2f) * iScale, IM_COL32(255, 59, 48, (int)(255 * introFade)));
    }

    float waveBaseX = b.x - Dp(22.0f) * iScale - waveSpace;
    if (s_IslandWave) {
        float waveMidY = (a.y + b.y) * 0.5f;
        for (int i = 0; i < 4; ++i) {
            if (s_WaveStartWall <= 0.0) s_WaveStartWall = GetMonotonicSec();
            float waveT = (float)(GetMonotonicSec() - s_WaveStartWall);
            float wFreq = (s_WaveStyle == 1) ? 1.1f : (s_WaveStyle == 2) ? 4.6f : 2.35f;
            float wAmp  = (s_WaveStyle == 1) ? 0.35f : (s_WaveStyle == 2) ? 1.0f : 0.72f;
            float amp = 0.28f + wAmp * (0.5f + 0.5f * sinf(waveT * wFreq + i * 1.15f));
            float bh = Dp(4.0f + 9.0f * amp) * iScale;
            float bx = waveBaseX + Dp(3.0f) * iScale + i * Dp(4.6f) * iScale;
            fg->AddRectFilled(ImVec2(bx, waveMidY - bh * 0.5f),
                              ImVec2(bx + Dp(2.3f) * iScale, waveMidY + bh * 0.5f),
                              U32(th.green, 0.95f * introFade), Dp(1.2f) * iScale);
        }
    }

    float contentAlpha = introFade * Smooth01((introExpand - 0.45f) / 0.55f);
    AddTextCentered(fg,
                    ImVec2(a.x + leftSlot + dotSpace, a.y),
                    ImVec2(waveBaseX - Dp(4.0f) * iScale, b.y),
                    IM_COL32(255, 255, 255, (int)(255 * contentAlpha)), txt, fs);

    float angle = s_ChevronSpring.Step(s_WinVisible ? -1.5708f : 1.5708f, dt, 0.96f, 300.0f);
    ImVec2 cc(b.x - Dp(12.0f) * iScale, a.y + h * 0.5f);
    DrawChevron(fg, cc, Dp(3.6f) * iScale, angle, IM_COL32(255, 255, 255, (int)(230 * introFade)), 2.0f * iScale);

    ImGui::SetNextWindowPos(a, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::Begin("##island_hit", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    if (ImGui::InvisibleButton("##island_btn", ImVec2(w, h))) {
        s_WinVisible = !s_WinVisible;
        s_MenuTheme.setOpen(false, false);
        s_MenuAccent.setOpen(false, false);
        s_MenuNav.setOpen(false, false);
    s_Menu3D.setOpen(false, false);
    s_Menu3DReset.setOpen(false, false);
                CloseNumberMenu();
        s_IntroAutoOpen = true;
        s_IntroTime = 3.0f;
        PushNotice(s_WinVisible ? "悬浮窗已展开" : "悬浮窗已隐藏");
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

} // namespace

#ifdef NOROOT_BUILD
extern "C" void noroot_toggle_menu() {
    s_WinVisible = !s_WinVisible;
    s_OpenSpring.vel = s_WinVisible ? 3.2f : -3.2f;  // 初速踢：点一下马上动
    s_MenuTheme.setOpen(false, false);
    s_MenuAccent.setOpen(false, false);
    s_MenuNav.setOpen(false, false);
    s_Menu3D.setOpen(false, false);
    s_Menu3DReset.setOpen(false, false);
                CloseNumberMenu();
    s_IntroAutoOpen = true;
    s_IntroTime = 3.0f;
    g_nrMenuVisible = s_WinVisible;
    PushNotice(s_WinVisible ? "悬浮窗已展开" : "悬浮窗已隐藏");
}
extern "C" void noroot_set_menu_visible(bool v) {
    s_WinVisible = v;
    s_MenuTheme.setOpen(false, false);
    s_MenuAccent.setOpen(false, false);
    s_MenuNav.setOpen(false, false);
    s_Menu3D.setOpen(false, false);
    s_Menu3DReset.setOpen(false, false);
                CloseNumberMenu();
    s_IntroAutoOpen = true;
    s_IntroTime = 3.0f;
    g_nrMenuVisible = s_WinVisible;
}
extern "C" void noroot_set_rec_state(bool active, float elapsed) {
    s_RecActive = active;
    s_RecStopping = false;
    s_RecElapsed = elapsed;
}
extern "C" void noroot_reset_session_state() {
    s_WinVisible = false;
    s_PrevDrawWin = false;
    s_IntroAutoOpen = true;
    s_IntroTime = 0.0f;
    s_IntroStartWall = 0.0;
    s_WaveStartWall = 0.0;
    s_OpenSpring = {0.0f, 0.0f};
    s_IslandWidthSpring = {0.0f, 0.0f};
    s_IslandInteractSpring = {0.0f, 0.0f};
    s_NoticeText[0] = '\0';
    s_NoticeTimer = 0.0f;
    s_WarmupFrames = 0;
    g_nrMenuVisible = false;
    g_nrMenuW = 0.0f;
    g_nrMenuH = 0.0f;
    g_nrBlurActive = false;
}
extern "C" void noroot_set_net_sample(int target, float ms, int netType) {
    if (target < 0 || target >= kNetTargets) return;
    s_NetCur[target] = ms;
    s_NetType = netType;
    s_NetHist[target][s_NetHistPos[target]] = ms;
    s_NetHistPos[target] = (s_NetHistPos[target] + 1) % 120;
    s_NetLastSampleWall = GetMonotonicSec();
}
extern "C" void noroot_set_wifi_info(const char* ssid, const char* gateway,
                                     int rssi, int linkMbps, int freqMhz) {
    std::snprintf(s_WifiSsid, sizeof(s_WifiSsid), "%s", ssid ? ssid : "");
    std::snprintf(s_WifiGateway, sizeof(s_WifiGateway), "%s", gateway ? gateway : "");
    s_WifiRssi = rssi; s_WifiLinkMbps = linkMbps; s_WifiFreqMhz = freqMhz;
}
extern "C" void noroot_set_screen_rate(float curHz, float maxHz) {
    s_ScreenHz = curHz; s_ScreenMaxHz = maxHz;
}
extern "C" void noroot_push_notice(const char* text) {
    if (text && text[0]) PushNotice(text, 2.2f);
}
#endif

void ResetAvatarTexture() {
    s_AvatarTex = {0};
    s_AvatarTried = false;
}

void ReapplyGlassTheme() {
    if (g_Blurred) g_Blurred->SetTheme(s_Light);
#ifdef NOROOT_BUILD
    g_nrThemeIdx = s_ThemeIdx;
#endif
    SyncLgxTheme(true);
}

void Layout_tick_UI(bool *main_thread_flag) {
    LoadConfigOnce();
    EnsureAvatar();
    EnsureMenus();
#ifdef NOROOT_BUILD
    g_nrThemeIdx = s_ThemeIdx;
#endif
    if (!s_LgxThemeSynced || s_LgxLastTheme != s_ThemeIdx) {
        SyncLgxTheme(s_LgxThemeSynced);
    }

    const Theme th = GetTheme();
    const float realW = (displayInfo.width  > 0) ? (float)displayInfo.width  : ImGui::GetIO().DisplaySize.x;
    const float realH = (displayInfo.height > 0) ? (float)displayInfo.height : ImGui::GetIO().DisplaySize.y;
    const bool  isLandscape = (realW > realH);
    const float dt = std::min(ImGui::GetIO().DeltaTime, 0.05f);
    if (s_CfgDirty) {
        s_CfgSaveTimer -= dt;
        if (s_CfgSaveTimer <= 0.0f) SaveConfigNow();
    }
    s_Time += dt;
    s_IntroTime += dt;
    if (s_TimerRunning) {
        s_TimerElapsed += dt;
        if (s_TimerMode == 1 && s_TimerElapsed >= s_TimerTargetMin * 60.0f) {
            s_TimerRunning = false;
            s_TimerElapsed = s_TimerTargetMin * 60.0f;
            PushNotice("倒计时结束", 3.0f);
        }
    }
    s_FpsSampleTimer += dt;
    if (s_FpsSampleTimer >= 0.25f) {
        s_FpsSampleTimer = 0.0f;
        s_FpsHist[s_FpsHistPos] = ScreenHz();  // 历史图记屏幕刷新率
        s_FpsHistPos = (s_FpsHistPos + 1) % 120;
    }

#ifdef NOROOT_BUILD
    s_IntroAutoOpen = true;
#else
    if (!s_IntroAutoOpen && s_IntroTime >= 2.45f) {
        s_IntroAutoOpen = true;
        s_WinVisible = true;
    }
#endif

    if (isLandscape) {
        // 横屏优先：按高度定缩放，窗口铺满宽屏
        float sw = realW / 820.0f;
        float sh = realH / 408.0f;
        s_DpScale = std::clamp(std::min(sw, sh), 1.90f, 2.90f);
    } else {
        // 竖屏放大：宽度贴近手机屏幕不溢出，高度明显加大
        float sw = (realW * 0.96f) / 510.0f;
        s_DpScale = std::clamp(sw, 1.65f, 2.30f);
    }

    float lgxScale = isLandscape
        ? std::clamp(s_DpScale * 0.56f, 1.38f, 1.88f)
        : std::clamp(s_DpScale * 0.70f, 1.28f, 1.72f);
    lgx::setScale(lgxScale);

    s_ActiveTab = std::clamp(s_ActiveTab, 0, kTabCount - 1);
    float openP       = s_OpenSpring.Step(s_WinVisible ? 1.0f : 0.0f, dt, 0.94f, 480.0f * s_AnimSpeed);
    float openClamped = Clamp01(openP);
    float openEase    = Smooth01(openClamped);
    float visualAlpha = Clamp01(openClamped / 0.32f);  // 淡入拉长，内容不再 20% 处突然蹦出

    // DrawDynamicIsland moved AFTER m3d::EndCb so it stays flat above the 3D slab!
    // v5.2: 已移除启动欢迎动画

    bool drawWindow = (openClamped > 0.01f);
    // 首次点击前静默预热着色器/FBO/模糊底板，彻底消除第一次展开卡顿
    if (!drawWindow && s_WarmupFrames < 2) {
        s_WarmupFrames++;
        glasmio::BeginFrame();
        ImGui::SetNextWindowPos(ImVec2(-20.0f, -20.0f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(8.0f, 8.0f), ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::Begin("##lgx_warmup", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground |
                     ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
        lgx::PanelStyle wpStyle;
        wpStyle.corners = lgx::Corners::rounded(4.0f);
        wpStyle.alpha = 0.0f;
        wpStyle.shadowOn = false;
        wpStyle.edgeOn = false;
        lgx::drawPanel(wpStyle, lgx::Box(-16.0f, -16.0f, -10.0f, -10.0f));
        ImGui::End();
        ImGui::PopStyleVar();
        if (g_Blurred && s_BlurEnabled) {
            g_Blurred->UpdateBlurWindow(ImVec2(-8.0f, -8.0f), ImVec2(2.0f, 2.0f), 1.0f, true, s_BlurRadius);
        }
    }
    s_PrevDrawWin = drawWindow;
    float blurX = 0, blurY = 0, blurW = 0, blurH = 0;
    float motionVel = std::fabs(s_OpenSpring.vel) + std::fabs(s_RightRailSpring.vel) * 0.5f;
    s_MotionSpeed += (motionVel - s_MotionSpeed) * Clamp01(dt * 12.0f);

    static const char* kTabNames[9] = {"总览", "外观", "调节", "工具", "个性", "数据", "网络", "更多"};
    bool showBottomBar = false;
    ImVec2 bBarPos(0, 0), bBarSize(0, 0);

    if (drawWindow) {
        glasmio::BeginFrame();
        glasmio::SetGlobalAlpha(visualAlpha);

        // 横屏优先：左侧身份/导航栏 + 右侧双列内容；竖屏单列+分段标签
        float layoutT = isLandscape ? 0.0f : 1.0f;
        float rightP  = 0.0f;
        float twoColT = isLandscape ? 1.0f : 0.0f;
        float gap     = 0.0f;
        float winWdp  = isLandscape ? std::min(786.0f, realW / s_DpScale * 0.965f) : 404.0f;
        float leftW   = isLandscape ? Dp(152.0f) : 0.0f;
        float leftGap = isLandscape ? Dp(10.0f) : 0.0f;
        float winW    = Dp(winWdp);
        float midW    = winW - leftW - leftGap;
        float fullRW  = 0.0f;
        float curRW   = 0.0f;
        float rGap    = 0.0f;
        float baseH   = isLandscape ? Dp(std::min(392.0f, realH / s_DpScale * 0.94f)) : Dp(548.0f);

        // 不论哪种模式悬浮窗都以屏幕正中心为基准（与免 Root 版一致）
        float winH       = std::min(baseH, std::max(Dp(200.0f), realH - Dp(16.0f)));
        float maxWinW    = realW - Dp(16.0f);
        if (winW > maxWinW) {
            float k = maxWinW / winW;
            midW *= k;
            leftW *= k;
            fullRW *= k;
            curRW *= k;
            winW = maxWinW;
        }

        float targetCX = realW * 0.5f;
        float targetCY = realH * 0.5f;

        float sc = Lerp(0.08f, 1.0f, openEase);
        float cx = Lerp(s_IslandCX, targetCX, openEase);
        float cy = Lerp(s_IslandCY, targetCY, openEase);
        // 陀螺仪/拖拽模式：居中基准上随倾斜平移（视差），关闭模式严格居中
        if (s_3DMode != 0 && s_WinVisible) {
            cx += s_GyroOffX * openEase;
            cy += s_GyroOffY * openEase;
        }
        float dw = winW * sc, dh = winH * sc;
        ImVec2 wp(cx - dw * 0.5f, cy - dh * 0.5f);
        ImVec2 ws(dw, dh);

        blurX = wp.x; blurY = wp.y; blurW = ws.x; blurH = ws.y;
        m3d::Update(wp.x, wp.y, ws.x, ws.y, Dp(s_WinCornerDp) * sc, s_3DYaw, s_3DPitch, s_Cam3D.dist, s_Cam3D.focal, s_Light);
        if (ws.x > 24.0f && ws.y > 24.0f) {
            ImGui::GetBackgroundDrawList()->AddCallback(m3d::BeginCb, nullptr);
            ImGui::GetBackgroundDrawList()->AddCallback(noroot_draw_bg_flat_cb, nullptr);
            ImGui::GetBackgroundDrawList()->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
        }

        ImGui::SetNextWindowPos(wp, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ws, ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));

        ImGui::Begin("##v50_glass_root", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);

        g_window = ImGui::GetCurrentWindow();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const int vtxStartMain = dl->VtxBuffer.Size;

        // ---- 3D 悬浮窗物理与相机矩阵更新 (Transform3D.h) ----
        {
            float dt3 = std::clamp(ImGui::GetIO().DeltaTime, 0.001f, 0.05f);
            float tNow = (float)ImGui::GetTime(); (void)tNow;
            s_Cam3D.center = ImVec2(wp.x + ws.x * 0.5f, wp.y + ws.y * 0.5f);
            s_Cam3D.panelW = ws.x;
            s_Cam3D.panelH = ws.y;
            s_Cam3D.dist   = 1600.0f;
            s_Cam3D.focal  = 1600.0f;

            if (s_3DMode == 0 || !s_WinVisible) { s_GyroOffX = 0.0f; s_GyroOffY = 0.0f;
                s_3DTargetYaw = 0.0f;
                s_3DTargetPitch = 0.0f;
                s_3DVelYaw = 0.0f;
                s_3DVelPitch = 0.0f;
                s_3DDragging = false;
            } else if (s_3DMode == 1) {
                ImGuiIO& io3 = ImGui::GetIO();
                bool overPanel = (io3.MousePos.x >= wp.x && io3.MousePos.x <= wp.x + ws.x &&
                                  io3.MousePos.y >= wp.y && io3.MousePos.y <= wp.y + ws.y);
                bool anyMenuOpen = AnyMenuOpen();
                bool inCenterList = (io3.MousePos.x >= wp.x + leftW * sc && io3.MousePos.x <= wp.x + (leftW + midW) * sc &&
                                     io3.MousePos.y >= wp.y + Dp(48.0f) * sc && io3.MousePos.y <= wp.y + ws.y - Dp(12.0f) * sc);
                if (io3.MouseClicked[0] && overPanel && !inCenterList && !anyMenuOpen && !s_AnyControlHitFrame && !s_AnySliderDragging && !s_TabDragging) {
                    s_3DDragging = true;
                    s_3DIdleTimer = 0.0f;
                    s_3DLastMouse = io3.MousePos;
                    s_3DVelYaw = 0.0f;
                    s_3DVelPitch = 0.0f;
                }
                if (s_3DDragging) {
                    if (io3.MouseDown[0]) {
                        float dx = io3.MousePos.x - s_3DLastMouse.x;
                        float dy = io3.MousePos.y - s_3DLastMouse.y;
                        s_3DLastMouse = io3.MousePos;
                        float tiltGain = 1.15f;
                        s_3DVelYaw   = dx * 0.0042f * tiltGain;
                        s_3DVelPitch = -dy * 0.0038f * tiltGain;
                        s_3DIdleTimer = 0.0f;
                        s_3DTargetYaw   = std::clamp(s_3DTargetYaw   + s_3DVelYaw,   -0.46f, 0.46f);
                        s_3DTargetPitch = std::clamp(s_3DTargetPitch + s_3DVelPitch, -0.34f, 0.34f);
                    } else {
                        s_3DDragging = false;
                    }
                } else {
                    s_3DIdleTimer += dt3;
                    if (s_3DResetMode == 1 || (s_3DResetMode == 2 && s_3DIdleTimer >= 3.0f)) {
                        s_3DTargetYaw = 0.0f;
                        s_3DTargetPitch = 0.0f;
                        s_3DVelYaw = 0.0f;
                        s_3DVelPitch = 0.0f;
                    } else {
                        s_3DTargetYaw   = std::clamp(s_3DTargetYaw   + s_3DVelYaw,   -0.46f, 0.46f);
                        s_3DTargetPitch = std::clamp(s_3DTargetPitch + s_3DVelPitch, -0.34f, 0.34f);
                        s_3DVelYaw   *= std::pow(0.08f, dt3);
                        s_3DVelPitch *= std::pow(0.08f, dt3);
                    }
                }
            } else if (s_3DMode == 2) {
                s_3DDragging = false;
#ifdef NOROOT_BUILD
                float gyroGain = 1.25f;
                s_3DTargetYaw   = std::clamp(g_nrGyroYaw * gyroGain,   -0.48f, 0.48f);
                s_3DTargetPitch = std::clamp(g_nrGyroPitch * gyroGain * 0.92f, -0.34f, 0.34f);
                // 视差位移：手机往哪倾，悬浮窗就往哪跟（居中为零点，平滑跟随）
                float tOffX = std::clamp(g_nrGyroYaw, -0.55f, 0.55f) * Dp(64.0f);
                float tOffY = std::clamp(g_nrGyroPitch, -0.55f, 0.55f) * Dp(52.0f);
                float offFollow = std::min(1.0f, dt3 * 14.0f);
                s_GyroOffX += (tOffX - s_GyroOffX) * offFollow;
                s_GyroOffY += (tOffY - s_GyroOffY) * offFollow;
#else
                // Smooth breathing parallax tilt for Root native daemon
                s_3DTargetYaw   = sinf(tNow * 0.85f) * 0.14f;
                s_3DTargetPitch = cosf(tNow * 0.65f) * 0.09f;
#endif
            }
            if (s_3DMode == 1) {
                // 拖拽视差：面板随倾斜方向轻微平移，松手复原时一起回中心
                float tOffX = s_3DTargetYaw * Dp(56.0f);
                float tOffY = -s_3DTargetPitch * Dp(44.0f);
                float offFollow = std::min(1.0f, dt3 * 14.0f);
                s_GyroOffX += (tOffX - s_GyroOffX) * offFollow;
                s_GyroOffY += (tOffY - s_GyroOffY) * offFollow;
            }
            float follow = std::min(1.0f, dt3 * (s_3DMode == 2 ? 22.0f : 16.0f));
            s_3DYaw   += (s_3DTargetYaw   - s_3DYaw)   * follow;
            s_3DPitch += (s_3DTargetPitch - s_3DPitch) * follow;
            if (fabsf(s_3DYaw) < 0.0004f && s_3DTargetYaw == 0.0f) s_3DYaw = 0.0f;
            if (fabsf(s_3DPitch) < 0.0004f && s_3DTargetPitch == 0.0f) s_3DPitch = 0.0f;
            s_Cam3D.Update(s_3DYaw, s_3DPitch);
#ifdef NOROOT_BUILD
            g_nr3DYaw   = s_3DYaw;
            g_nr3DPitch = s_3DPitch;
            g_nr3DDist  = s_Cam3D.dist;
            g_nr3DFocal = s_Cam3D.focal;
#else
            root_update_bg_3d(s_3DYaw, s_3DPitch, s_Cam3D.dist, s_Cam3D.focal);
#endif
        }
        const float outerR = Dp(s_WinCornerDp) * sc;
        const float cardR  = Dp(15.0f) * sc;

        // 让原生 lgx::PopMenu 知道整个悬浮窗宿主的边界
        lgx::setHostBounds(lgx::Box(wp.x, wp.y, wp.x + ws.x, wp.y + ws.y));

        dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), U32(th.winTint, visualAlpha), outerR);
        dl->AddRect(wp, ImVec2(wp.x + ws.x, wp.y + ws.y),
                    U32(s_Light ? ImVec4(1, 1, 1, 0.48f) : ImVec4(1, 1, 1, 0.14f), visualAlpha), outerR, 0, 1.2f);

        if (openClamped > 0.04f) {
            // ============ 1. 左侧竖栏 ============
            float leftVis = Clamp01(1.0f - layoutT);
            ImVec2 la = wp;
            ImVec2 lb(wp.x + leftW * sc, wp.y + ws.y);

            if (leftVis > 0.03f) {
                dl->PushClipRect(la, lb, true);
                DrawLgxRailPanel(la, lb, outerR, visualAlpha * leftVis, th);
                // 左栏氛围光晕（金/紫双色，透出玻璃层次）
                {
                    ImVec4 g1 = AccentColorFor(0); g1.w = 0.07f;
                    ImVec4 g2 = AccentColorFor(1); g2.w = 0.06f;
                    dl->AddCircleFilled(ImVec2(la.x + Dp(18.0f) * sc, la.y + Dp(26.0f) * sc), Dp(52.0f) * sc, U32(g1, visualAlpha * leftVis), 40);
                    dl->AddCircleFilled(ImVec2(lb.x - Dp(6.0f) * sc, la.y + Dp(118.0f) * sc), Dp(44.0f) * sc, U32(g2, visualAlpha * leftVis), 40);
                    ImVec4 g3 = AccentColorFor(3); g3.w = 0.05f;
                    dl->AddCircleFilled(ImVec2(la.x + Dp(30.0f) * sc, lb.y - Dp(70.0f) * sc), Dp(40.0f) * sc, U32(g3, visualAlpha * leftVis), 40);
                }

                float avSz = Dp(44.0f) * sc;
                ImVec2 avA(la.x + (lb.x - la.x - avSz) * 0.5f, la.y + Dp(10.0f) * sc);
                ImVec2 avB(avA.x + avSz, avA.y + avSz);
                if (s_AvatarTex.DS != 0) {
                    dl->AddImageRounded((ImTextureID)(intptr_t)s_AvatarTex.DS, avA, avB,
                                        ImVec2(0, 0), ImVec2(1, 1),
                                        IM_COL32(255, 255, 255, (int)(255 * visualAlpha * leftVis)), avSz * 0.5f);
                    dl->AddCircle(ImVec2(avA.x + avSz * 0.5f, avA.y + avSz * 0.5f), avSz * 0.5f,
                                  IM_COL32(216, 184, 115, (int)(210 * visualAlpha * leftVis)), 64, Dp(1.4f) * sc);
                    dl->AddCircle(ImVec2(avA.x + avSz * 0.5f, avA.y + avSz * 0.5f), avSz * 0.5f - Dp(2.6f) * sc,
                                  IM_COL32(255, 255, 255, (int)(70 * visualAlpha * leftVis)), 64, Dp(1.0f) * sc);
                }
                AddTextCentered(dl, ImVec2(la.x, avB.y + Dp(4.0f) * sc), ImVec2(lb.x, avB.y + Dp(24.0f) * sc),
                                U32(th.content, visualAlpha * leftVis), "玉惠玉", Dp(15.0f) * sc);
                AddTextCentered(dl, ImVec2(la.x, avB.y + Dp(24.0f) * sc), ImVec2(lb.x, avB.y + Dp(38.0f) * sc),
                                U32(th.secondary, visualAlpha * leftVis), IsRhoneTheme() ? "罗讷河星夜 · Root v4.1" : (IsStarryBg() ? "星月夜 · Root v4.1" : "液态玻璃 · Root v4.1"), Dp(9.5f) * sc);

                float actH = Dp(46.0f) * sc;
                ImVec2 aa(la.x + Dp(7.0f), lb.y - Dp(8.0f) * sc - actH);
                ImVec2 ab(lb.x - Dp(7.0f), lb.y - Dp(8.0f) * sc);

                float tabStartY  = avB.y + Dp(44.0f) * sc;
                float tabViewBot = std::max(tabStartY + Dp(42.0f) * sc, aa.y - Dp(6.0f) * sc);
                float tabViewH   = tabViewBot - tabStartY;
                float tabH       = std::clamp(tabViewH / (float)kTabCount, Dp(23.0f) * sc, Dp(42.0f) * sc);
                float tabTotalH  = tabH * (float)kTabCount;
                float leftMaxScr = std::max(0.0f, tabTotalH - tabViewH);
                float leftOver   = Dp(42.0f) * sc;

                bool scrubbing = false;
                if (!AnyMenuOpen() && layoutT < 0.2f && openClamped > 0.85f) {
                    ImGui::SetCursorScreenPos(ImVec2(la.x + Dp(4.0f), tabStartY));
                    ImGui::InvisibleButton("##tab_scrubber", ImVec2((lb.x - la.x) - Dp(8.0f), tabViewH));
                    const float curMY = ImGui::GetIO().MousePos.y;
                    if (ImGui::IsItemActivated()) {
                        float indScreenTop = tabStartY + (float)s_ActiveTab * tabH - s_LeftTabScrollY;
                        s_TabStartedOnInd      = (curMY >= indScreenTop && curMY <= indScreenTop + tabH);
                        s_TabPressStartY       = curMY;
                        s_TabScrubMoved        = false;
                        s_TabDragging          = false;
                        s_TabDragY             = (float)s_ActiveTab * tabH;
                        s_LeftTabScrollStartMY = curMY;
                        s_LeftTabScrollStartV  = s_LeftTabScrollY;
                        s_LeftTabLastMY        = curMY;
                        s_LeftTabScrollMoved   = false;
                        s_LeftTabScrolling     = false;
                        s_LeftTabScrollVel     = 0.0f;
                    }
                    if (ImGui::IsItemActive()) {
                        if (s_TabStartedOnInd) {
                            scrubbing = true;
                            if (!s_TabScrubMoved && std::fabs(curMY - s_TabPressStartY) > Dp(6.0f)) {
                                s_TabScrubMoved = true;
                            }
                            if (s_TabScrubMoved) {
                                s_TabDragging = true;
                                float rawY = curMY - tabStartY + s_LeftTabScrollY - tabH * 0.5f;
                                s_TabDragY = std::clamp(rawY, 0.0f, std::max(0.0f, tabTotalH - tabH));
                            }
                        } else {
                            // 按在非指示器区域：上下拖拽只滚动竖向 tab 列表，绝不触发指示器跟随！
                            if (!s_LeftTabScrollMoved && std::fabs(curMY - s_LeftTabScrollStartMY) > Dp(6.0f)) {
                                s_LeftTabScrollMoved = true;
                                s_LeftTabScrolling   = true;
                            }
                            if (s_LeftTabScrolling) {
                                float rawScr = s_LeftTabScrollStartV - (curMY - s_LeftTabScrollStartMY);
                                if (rawScr < 0.0f) rawScr *= 0.35f;
                                else if (rawScr > leftMaxScr) rawScr = leftMaxScr + (rawScr - leftMaxScr) * 0.35f;
                                s_LeftTabScrollY = std::clamp(rawScr, -leftOver, leftMaxScr + leftOver);
                                s_LeftTabScrollVel = (s_LeftTabLastMY - curMY) / std::max(dt, 1e-3f);
                            }
                            s_LeftTabLastMY = curMY;
                        }
                    } else if (ImGui::IsItemDeactivated()) {
                        int target = s_ActiveTab;
                        if (s_TabStartedOnInd) {
                            if (s_TabScrubMoved) {
                                target = std::clamp((int)std::round(s_TabDragY / tabH), 0, kTabCount - 1);
                            }
                        } else if (!s_LeftTabScrollMoved) {
                            target = std::clamp((int)std::floor((curMY - tabStartY + s_LeftTabScrollY) / tabH), 0, kTabCount - 1);
                        }
                        if (target != s_ActiveTab) {
                            s_ActiveTab = target;
                            if (target < s_BottomTabs.tabCount) s_BottomTabs.select(target, true);
                            s_ScrollActive = false;
                            s_ScrollIsDragging = false;
                            s_ScrollVel = 0.0f;
                            s_PageAnimSpring.val = 0.0f;
                            s_PageAnimSpring.vel = 0.0f;
                        }
                        s_TabDragging        = false;
                        s_TabScrubMoved      = false;
                        s_TabStartedOnInd    = false;
                        s_LeftTabScrolling   = false;
                        s_LeftTabScrollMoved = false;
                    }
                    if (ImGui::IsItemHovered() && std::fabs(ImGui::GetIO().MouseWheel) > 0.01f) {
                        s_LeftTabScrollY = std::clamp(s_LeftTabScrollY - ImGui::GetIO().MouseWheel * Dp(34.0f), 0.0f, leftMaxScr);
                        s_LeftTabScrollVel = 0.0f;
                    }
                }

                // 竖向导航栏惯性滚动 & 阻尼回弹
                if (!s_LeftTabScrolling) {
                    if (std::fabs(s_LeftTabScrollVel) > 4.0f) {
                        s_LeftTabScrollY += s_LeftTabScrollVel * dt;
                        s_LeftTabScrollVel *= std::exp(-dt * 8.5f);
                    } else {
                        s_LeftTabScrollVel = 0.0f;
                    }
                    if (s_LeftTabScrollY < 0.0f) {
                        s_LeftTabScrollY = Lerp(s_LeftTabScrollY, 0.0f, Clamp01(dt * 12.0f));
                        s_LeftTabScrollVel *= 0.5f;
                        if (s_LeftTabScrollY > -0.5f) s_LeftTabScrollY = 0.0f;
                    } else if (s_LeftTabScrollY > leftMaxScr) {
                        s_LeftTabScrollY = Lerp(s_LeftTabScrollY, leftMaxScr, Clamp01(dt * 12.0f));
                        s_LeftTabScrollVel *= 0.5f;
                        if (s_LeftTabScrollY < leftMaxScr + 0.5f) s_LeftTabScrollY = leftMaxScr;
                    }
                    s_LeftTabScrollY = std::clamp(s_LeftTabScrollY, -leftOver, leftMaxScr + leftOver);
                }

                // 竖向导航栏视口裁剪（独立于底部按钮区）
                ImVec2 tabClipA(la.x, tabStartY);
                ImVec2 tabClipB(lb.x, tabViewBot);
                dl->PushClipRect(tabClipA, tabClipB, true);

                // 与横向 lgx::TabStrip 完全一致的液态玻璃胶囊指示器 + 速度形变 + 双遍裁剪着色！
                float indTargetY = s_TabDragging ? s_TabDragY : ((float)s_ActiveTab * tabH);
                float indY       = s_TabPosSpring.Step(indTargetY, dt, 0.94f, s_TabDragging ? 980.0f : 380.0f);
                float rawIndVel  = (indY - s_TabLastIndY) / std::max(dt, 1e-3f);
                s_TabLastIndY    = indY;
                s_TabIndVel      = Lerp(s_TabIndVel, rawIndVel, Clamp01(dt * 14.0f));
                float indLift    = s_TabPressSpring.Step(scrubbing ? 1.0f : 0.0f, dt, 0.92f, 380.0f);

                float baseIndW = (lb.x - la.x) - Dp(14.0f);
                float baseIndH = tabH - Dp(4.0f);
                float speedFrac = std::clamp(std::fabs(s_TabIndVel) / (tabH * 14.0f), 0.0f, 1.0f);
                float pressSclX = Lerp(1.0f, 1.055f, indLift) * (1.0f - speedFrac * 0.04f);
                float pressSclY = Lerp(1.0f, 1.075f, indLift) / (1.0f - speedFrac * 0.10f);
                float indW = baseIndW * pressSclX;
                float indH = baseIndH * pressSclY;
                float indCX = (la.x + lb.x) * 0.5f;
                float indCY = tabStartY - s_LeftTabScrollY + indY + tabH * 0.5f;
                ImVec2 ia(indCX - indW * 0.5f, indCY - indH * 0.5f);
                ImVec2 ib(indCX + indW * 0.5f, indCY + indH * 0.5f);

                auto drawVertTabs = [&](bool activePass) {
                    for (int i = 0; i < kTabCount; ++i) {
                        ImVec2 ta(la.x + Dp(7.0f), tabStartY - s_LeftTabScrollY + i * tabH);
                        ImVec2 tb(lb.x - Dp(7.0f), ta.y + tabH);
                        if (tb.y < tabStartY - tabH || ta.y > tabViewBot + tabH) continue;
                        ImVec4 iconCol = activePass ? th.accent : th.secondary;
                        ImVec4 textCol = activePass ? th.accent : th.content;
                        float aMul = activePass ? 1.0f : 0.92f;
                        DrawTabIconImGui(dl, i, ImVec2(ta.x + Dp(20.0f) * sc, (ta.y + tb.y) * 0.5f),
                                         Dp(8.0f) * sc, U32(iconCol, visualAlpha * leftVis));
                        float tfs = Dp(12.8f) * sc;
                        dl->AddText(ImGui::GetFont(), tfs,
                                    ImVec2(ta.x + Dp(35.0f) * sc, ta.y + (tabH - tfs) * 0.5f),
                                    U32(textCol, visualAlpha * leftVis * aMul),
                                    kTabNames[i]);
                    }
                };

                // 第1遍：未选中态图标与文字
                drawVertTabs(false);

                // 第2遍：指示器胶囊内裁剪绘制高亮主题色图标与文字（对齐 TabBar.cpp 双遍裁剪效果）
                ImVec2 icA(std::max(ia.x, tabClipA.x), std::max(ia.y, tabClipA.y));
                ImVec2 icB(std::min(ib.x, tabClipB.x), std::min(ib.y, tabClipB.y));
                if (icB.x > icA.x && icB.y > icA.y) {
                    dl->PushClipRect(icA, icB, true);
                    drawVertTabs(true);
                    dl->PopClipRect();
                }

                // 第3遍：顶层液态玻璃胶囊指示器（对齐 lgx::TabStrip 参数：capsule + 透镜折射 + 光谱色散 + 渐变高光 + 内/外阴影）
                {
                    const float idleAlpha  = lgx::config::Layout::TAB_IDLE_ALPHA * (1.0f - indLift);
                    const float pressAlpha = lgx::config::Layout::TAB_PRESS_ALPHA * indLift;
                    const float baseAlpha  = idleAlpha * (1.0f - pressAlpha);
                    const float totalAlpha = pressAlpha + baseAlpha;
                    const float luma = s_Light ? 0.0f
                        : (totalAlpha > lgx::config::Motion::TAB_ALPHA_EPSILON ? baseAlpha / totalAlpha : 0.0f);

                    lgx::PanelStyle st;
                    st.corners             = lgx::Corners::capsule();
                    st.optics.colorBoost   = false;
                    st.optics.blurPx       = 0.0f;
                    st.optics.lensHeightPx = lgx::px(lgx::config::Layout::TAB_PRESS_LENS_HEIGHT_DP) * indLift;
                    st.optics.lensAmountPx = lgx::px(lgx::config::Layout::TAB_PRESS_LENS_AMOUNT_DP) * indLift;
                    st.optics.depthAmount  = 0.0f;
                    st.optics.spectral     = lgx::config::Layout::TAB_SPECTRAL;
                    st.surface             = lgx::Rgba(luma, luma, luma, totalAlpha * visualAlpha * leftVis);
                    st.surfaceMode         = lgx::SurfaceMode::Overlay;
                    st.edge                = lgx::EdgeLight::gradient();
                    st.edge.color          = lgx::config::Render::EDGE_TINT;
                    st.edge.alpha          = (0.28f * (1.0f - indLift) + indLift) * visualAlpha * leftVis;
                    st.edgeOn              = true;
                    st.shadowOn            = indLift > 0.02f;
                    st.shadow              = lgx::DropShadow(
                        lgx::config::Layout::TAB_SHADOW_DP, 0.0f,
                        lgx::config::Layout::TAB_SHADOW_DP / 6.0f,
                        lgx::rgba(lgx::config::Layout::TAB_SHADOW_ALPHA * indLift * visualAlpha * leftVis, 0x000000u),
                        1.0f);
                    st.insetOn             = indLift > 0.02f;
                    st.inset               = lgx::InsetShadow(
                        lgx::px(lgx::config::Layout::TAB_PRESS_INNER_DP) * indLift,
                        indLift * visualAlpha * leftVis);
                    lgx::drawPanel(st, lgx::Box(ia.x, ia.y, ib.x, ib.y));
                }

                // 可滚动时在竖栏右边缘显示细长指示条
                if (leftMaxScr > 1.0f) {
                    float barFrac = std::clamp(tabViewH / tabTotalH, 0.16f, 1.0f);
                    float barH = tabViewH * barFrac;
                    float barPos = std::clamp(s_LeftTabScrollY / leftMaxScr, 0.0f, 1.0f) * (tabViewH - barH);
                    dl->AddRectFilled(
                        ImVec2(lb.x - Dp(3.5f), tabStartY + barPos),
                        ImVec2(lb.x - Dp(1.5f), tabStartY + barPos + barH),
                        U32(th.secondary, (s_LeftTabScrolling ? 0.55f : 0.25f) * visualAlpha * leftVis),
                        Dp(2.0f));
                }

                dl->PopClipRect();
                DrawLgxCard(aa, ab, cardR, th);
                if (!AnyMenuOpen() && layoutT < 0.2f) {
                    ImGui::SetCursorScreenPos(aa);
                    if (ImGui::InvisibleButton("##act_hide", ImVec2(ab.x - aa.x, actH * 0.5f))) {
                        s_WinVisible = false;
                        PushNotice("悬浮窗已隐藏");
                    }
                    ImGui::SetCursorScreenPos(ImVec2(aa.x, aa.y + actH * 0.5f));
                    if (ImGui::InvisibleButton("##act_exit", ImVec2(ab.x - aa.x, actH * 0.5f))) {
                        StopScreenRecord(true);
                        SaveConfigNow(); if (main_thread_flag) *main_thread_flag = false;
                    }
                }
                AddTextCentered(dl, aa, ImVec2(ab.x, aa.y + actH * 0.5f), U32(th.content, visualAlpha * leftVis), "隐藏悬浮窗", Dp(11.4f) * sc);
                AddTextCentered(dl, ImVec2(aa.x, aa.y + actH * 0.5f), ab, U32(th.danger, visualAlpha * leftVis), "退出程序", Dp(11.4f) * sc);
                dl->PopClipRect();
            }

            // ============ 2. 中间内容区 ============
            ImVec2 ma(lb.x + leftGap * sc, wp.y);
            ImVec2 mb(ma.x + midW * sc, wp.y + ws.y);
            DrawLgxRailPanel(ma, mb, outerR, visualAlpha, th);
        

            if (IsStarryBg()) {
                // 星月夜壁纸铺满窗口，此处叠漩涡/星点/流星装饰
                DrawStarryDecor(dl, ma, mb, visualAlpha * 0.55f, sc);
            }

            // ===== 顶部区：横屏横幅+数据磁贴 / 竖屏身份区+分段标签 =====
            float hdrH = (isLandscape ? Dp(68.0f) : Dp(122.0f)) * sc;
            float barX = 0, barY = 0, barW = 0, barH = 0;
            if (isLandscape) {
                float tx = ma.x + Dp(18.0f) * sc;
                dl->AddRectFilled(ImVec2(tx, ma.y + Dp(16.0f) * sc), ImVec2(tx + Dp(4.0f) * sc, ma.y + Dp(50.0f) * sc),
                                  U32(th.accent, visualAlpha), Dp(2.0f) * sc);
                dl->AddText(ImGui::GetFont(), Dp(21.0f) * sc, ImVec2(tx + Dp(13.0f) * sc, ma.y + Dp(13.0f) * sc),
                            U32(th.content, visualAlpha), kTabNames[s_ActiveTab]);
                dl->AddText(ImGui::GetFont(), Dp(10.5f) * sc, ImVec2(tx + Dp(13.0f) * sc, ma.y + Dp(41.0f) * sc),
                            U32(th.secondary, visualAlpha), "玉惠玉 · 液态玻璃悬浮窗");
                // 右侧三块数据磁贴
                struct Tile { const char* label; char value[24]; int colIdx; };
                Tile tiles[3];
                tiles[0].label = "录屏状态"; tiles[0].colIdx = 2;
                std::snprintf(tiles[0].value, sizeof(tiles[0].value), "%s", s_RecActive ? "录制中" : "未录制");
                tiles[1].label = "灵动岛"; tiles[1].colIdx = 0;
                std::snprintf(tiles[1].value, sizeof(tiles[1].value), "%s", s_IslandAlways ? "常驻" : "自动");
                tiles[2].label = "3D 模式"; tiles[2].colIdx = 3;
                std::snprintf(tiles[2].value, sizeof(tiles[2].value), "%s", Mode3DName(s_3DMode));
                float tileW = Dp(104.0f) * sc, tileH = Dp(48.0f) * sc, tileGap = Dp(9.0f) * sc;
                float tilesX = mb.x - Dp(16.0f) * sc - tileW * 3.0f - tileGap * 2.0f;
                for (int ti = 0; ti < 3; ++ti) {
                    ImVec2 ta(tilesX + ti * (tileW + tileGap), ma.y + Dp(10.0f) * sc);
                    ImVec2 tb(ta.x + tileW, ta.y + tileH);
                    DrawLgxCard(ta, tb, Dp(13.0f) * sc, th);
                    ImVec4 tc = AccentColorFor(tiles[ti].colIdx);
                    dl->AddCircleFilled(ImVec2(ta.x + Dp(13.0f) * sc, ta.y + Dp(14.0f) * sc), Dp(3.4f) * sc, U32(tc, visualAlpha), 16);
                    dl->AddText(ImGui::GetFont(), Dp(10.0f) * sc, ImVec2(ta.x + Dp(21.0f) * sc, ta.y + Dp(8.0f) * sc),
                                U32(th.secondary, visualAlpha), tiles[ti].label);
                    dl->AddText(ImGui::GetFont(), Dp(16.0f) * sc, ImVec2(ta.x + Dp(12.0f) * sc, ta.y + Dp(24.0f) * sc),
                                U32(th.content, visualAlpha), tiles[ti].value);
                }
            } else {
                float avSz = Dp(46.0f) * sc;
                ImVec2 avA(ma.x + Dp(16.0f) * sc, ma.y + Dp(14.0f) * sc);
                ImVec2 avB(avA.x + avSz, avA.y + avSz);
                if (s_AvatarTex.DS != 0) {
                    dl->AddImageRounded((ImTextureID)(intptr_t)s_AvatarTex.DS, avA, avB,
                                        ImVec2(0, 0), ImVec2(1, 1),
                                        IM_COL32(255, 255, 255, (int)(255 * visualAlpha)), avSz * 0.5f);
                    dl->AddCircle(ImVec2(avA.x + avSz * 0.5f, avA.y + avSz * 0.5f), avSz * 0.5f,
                                  U32(th.accent, visualAlpha * 0.9f), 64, Dp(1.4f) * sc);
                }
                float tx = avB.x + Dp(12.0f) * sc;
                dl->AddText(ImGui::GetFont(), Dp(19.0f) * sc, ImVec2(tx, ma.y + Dp(15.0f) * sc),
                            U32(th.content, visualAlpha), "玉惠玉");
                dl->AddText(ImGui::GetFont(), Dp(11.0f) * sc, ImVec2(tx, ma.y + Dp(41.0f) * sc),
                            U32(th.secondary, visualAlpha), "液态玻璃悬浮窗 · Root v3.2");
                char fpsBuf[24];
                FmtScreenHz(fpsBuf, sizeof(fpsBuf));
                float chipFs = Dp(10.5f) * sc;
                ImVec2 fts = ImGui::GetFont()->CalcTextSizeA(chipFs, FLT_MAX, 0.0f, fpsBuf);
                float chipW = fts.x + Dp(30.0f) * sc, chipH = Dp(24.0f) * sc;
                ImVec2 chipA(mb.x - Dp(16.0f) * sc - chipW, ma.y + Dp(18.0f) * sc);
                ImVec2 chipB(chipA.x + chipW, chipA.y + chipH);
                dl->AddRectFilled(chipA, chipB, U32(th.cardTint, visualAlpha), chipH * 0.5f);
                dl->AddRect(chipA, chipB, U32(th.accent, visualAlpha * 0.45f), chipH * 0.5f, 0, 1.0f);
                dl->AddCircleFilled(ImVec2(chipA.x + Dp(12.0f) * sc, (chipA.y + chipB.y) * 0.5f),
                                    Dp(3.2f) * sc, U32(th.green, visualAlpha));
                dl->AddText(ImGui::GetFont(), chipFs,
                            ImVec2(chipA.x + Dp(20.0f) * sc, chipA.y + (chipH - fts.y) * 0.5f),
                            U32(th.content, visualAlpha), fpsBuf);
            // 分段标签（竖屏）
            float segH = Dp(38.0f) * sc;
            ImVec2 segA(ma.x + Dp(14.0f) * sc, ma.y + Dp(72.0f) * sc);
            ImVec2 segB(mb.x - Dp(14.0f) * sc, segA.y + segH);
            barX = segA.x; barY = segA.y; barW = segB.x - segA.x; barH = segH;
            dl->AddRectFilled(segA, segB, U32(th.cardTint, visualAlpha * 0.85f), segH * 0.5f);
            dl->AddRect(segA, segB, IM_COL32(255, 255, 255, (int)(36 * visualAlpha)), segH * 0.5f, 0, 1.0f);
            float segW = (segB.x - segA.x) / (float)kTabCount;
            float indX = s_TabPosSpring.Step(segA.x + segW * (float)s_ActiveTab, dt, 0.92f, 380.0f);
            ImVec2 ia(indX + Dp(3.0f) * sc, segA.y + Dp(3.0f) * sc);
            ImVec2 ib(indX + segW - Dp(3.0f) * sc, segB.y - Dp(3.0f) * sc);
            lgx::PanelStyle st;
            st.corners = lgx::Corners::capsule();
            st.optics.colorBoost = true;
            st.optics.blurPx = 0.0f;
            st.optics.lensHeightPx = lgx::px(6.0f);
            st.optics.lensAmountPx = lgx::px(14.0f);
            st.optics.depthAmount = 0.4f;
            st.optics.spectral = 0.3f;
            st.surface = lgx::Rgba(0.0f, 0.0f, 0.0f, 0.0f);
            st.surfaceMode = lgx::SurfaceMode::None;
            st.edgeOn = true;
            st.edge = lgx::EdgeLight::gradient();
            st.edge.widthDp = 1.05f;
            st.edge.softnessDp = 0.6f;
            st.edge.alpha = (s_Light ? 0.48f : 0.36f) * visualAlpha;
            st.shadowOn = false;
            lgx::drawPanel(st, lgx::Box(ia.x, ia.y, ib.x, ib.y));
            ImVec4 accFill = AccentColor(); accFill.w = 0.30f;
            dl->AddRectFilled(ia, ib, U32(accFill, visualAlpha), (ib.y - ia.y) * 0.5f);
            ImVec2 mpSeg = ImGui::GetIO().MousePos;
            if (mpSeg.x >= segA.x && mpSeg.x <= segB.x && mpSeg.y >= segA.y && mpSeg.y <= segB.y)
                s_AnyControlHitFrame = true;
            for (int i = 0; i < kTabCount; ++i) {
                ImVec2 ta(segA.x + segW * (float)i, segA.y);
                ImVec2 tb(ta.x + segW, segB.y);
                bool act = (i == s_ActiveTab);
                float tfs = Dp(12.0f) * sc;
                AddTextCentered(dl, ta, tb,
                                U32(act ? th.content : th.secondary, visualAlpha), kTabNames[i], tfs);
                dl->AddCircleFilled(ImVec2(ta.x + segW * 0.5f, tb.y - Dp(5.0f) * sc),
                                    Dp(2.2f) * sc,
                                    U32(th.accent, visualAlpha * (act ? 1.0f : 0.35f)), 14);
                ImGui::SetCursorScreenPos(ta);
                char sid[24]; std::snprintf(sid, sizeof(sid), "##seg_%d", i);
                if (ImGui::InvisibleButton(sid, ImVec2(segW, segH)) && !AnyMenuOpen() && i != s_ActiveTab) {
                    s_ActiveTab = i;
                    s_ScrollActive = false;
                    s_ScrollIsDragging = false;
                    s_ScrollVel = 0.0f;
                    s_PageAnimSpring.val = 0.0f;
                    s_PageAnimSpring.vel = 0.0f;
                }
            }
            
  // starry arc / segmented
            }

            float pageT = Clamp01(s_PageAnimSpring.Step(1.0f, dt, 0.94f, 320.0f));
            float pageOffsetY = (1.0f - pageT) * Dp(8.0f);
            float pageAlpha   = visualAlpha * (0.35f + 0.65f * pageT);

            ImVec2 viewA(ma.x + Dp(4.0f) * sc, ma.y + hdrH + Dp(2.0f) * sc);
            ImVec2 viewB(mb.x - Dp(4.0f) * sc, mb.y - (isLandscape ? Dp(10.0f) : Dp(58.0f)) * sc);
            float viewH = std::max(10.0f, viewB.y - viewA.y);

            // 稳定无抽搐的手指拖拽滚动
            ImVec2 mp = ImGui::GetIO().MousePos;
            bool inBottomTab  = (mp.x >= barX && mp.x <= barX + barW && mp.y >= barY && mp.y <= barY + barH);
            bool inScrollView = (mp.x >= viewA.x && mp.x <= viewB.x && mp.y >= viewA.y && mp.y <= viewB.y) && !inBottomTab;

            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                s_ScrollBlockedTouch = false;
            }
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                // 注意：不能用 s_AnyControlHitFrame 拦滚动——它按上一帧残留的鼠标位置
                // 判断是否压在控件上，内容区几乎全是控件卡片，会把第一下滑动整段吞掉
                // （哥哥反馈“滑不动、要滑两下”就是这个）。控件点击靠
                // !s_ScrollIsDragging 守卫，滑动开始后不会误触。
                if (s_TabDragging || !inScrollView || AnyMenuOpen()) {
                    s_ScrollBlockedTouch = true;
                    s_ScrollActive = false;
                    s_ScrollIsDragging = false;
                } else {
                    s_ScrollBlockedTouch = false;
                    s_ScrollActive     = true;
                    s_ScrollIsDragging = false;
                    s_ScrollStartY     = mp.y;
                    s_ScrollStartYVal  = s_ScrollY[s_ActiveTab];
                    s_ScrollLastY      = mp.y;
                    s_ScrollVel        = 0.0f;
                }
            }
            if (!AnyMenuOpen() && !s_ScrollBlockedTouch && !s_AnySliderDragging && !s_TabDragging) {
                if (s_ScrollActive && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    float totalDelta = mp.y - s_ScrollStartY;
                    if (!s_ScrollIsDragging && std::fabs(totalDelta) > Dp(6.0f)) {
                        s_ScrollIsDragging = true;
                    }
                    if (s_ScrollIsDragging) {
                        // 1:1 绝对锚点映射，彻底消除帧间增量累积抽搐！
                        s_ScrollY[s_ActiveTab] = s_ScrollStartYVal - totalDelta;
                        float dy = mp.y - s_ScrollLastY;
                        s_ScrollLastY = mp.y;
                        float instVel = -dy / std::max(dt, 0.012f);
                        s_ScrollVel = Lerp(s_ScrollVel, instVel, 0.25f);
                    }
                }
                if (s_ScrollActive && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    s_ScrollActive = false;
                }
                if (inScrollView && std::fabs(ImGui::GetIO().MouseWheel) > 0.01f) {
                    s_ScrollY[s_ActiveTab] -= ImGui::GetIO().MouseWheel * Dp(34.0f);
                    s_ScrollVel = 0.0f;
                }
            } else {
                s_ScrollActive = false;
                s_ScrollIsDragging = false;
                s_ScrollVel = 0.0f;
            }
            s_AnySliderDragging = false;
            s_AnyControlHitFrame = false;

            float curMax = s_MaxScroll[s_ActiveTab];
            float overLim = Dp(26.0f);
            if (!s_ScrollActive) {
                if (std::fabs(s_ScrollVel) > 2.0f) {
                    s_ScrollY[s_ActiveTab] += s_ScrollVel * dt;
                    s_ScrollVel *= std::pow(0.18f, dt);
                } else {
                    s_ScrollVel = 0.0f;
                }
                // 柔和橡皮筋回弹（丝滑不死板）
                if (s_ScrollY[s_ActiveTab] < 0.0f) {
                    s_ScrollY[s_ActiveTab] = Lerp(s_ScrollY[s_ActiveTab], 0.0f, Clamp01(dt * 12.0f));
                    s_ScrollVel *= 0.65f;
                    if (s_ScrollY[s_ActiveTab] > -0.5f) s_ScrollY[s_ActiveTab] = 0.0f;
                } else if (s_ScrollY[s_ActiveTab] > curMax) {
                    s_ScrollY[s_ActiveTab] = Lerp(s_ScrollY[s_ActiveTab], curMax, Clamp01(dt * 12.0f));
                    s_ScrollVel *= 0.65f;
                    if (s_ScrollY[s_ActiveTab] < curMax + 0.5f) s_ScrollY[s_ActiveTab] = curMax;
                }
            } else {
                s_ScrollY[s_ActiveTab] = std::clamp(s_ScrollY[s_ActiveTab], -overLim, curMax + overLim);
            }

            dl->PushClipRect(viewA, viewB, true);

            float cx0 = viewA.x + Dp(12.0f) * sc;
            float cw  = std::max(40.0f, (viewB.x - viewA.x) - Dp(24.0f) * sc);
            float rg  = Dp(8.0f) * sc;
            float ch  = Dp(46.0f) * sc;
            float cy0 = viewA.y + Dp(4.0f) * sc + pageOffsetY - s_ScrollY[s_ActiveTab];
            float contentStartY = cy0;

            auto pairWidth = [&](float fullW) {
                return Lerp(fullW, (fullW - rg) * 0.5f, twoColT);
            };
            auto placePair = [&](float rowY, float itemH, auto&& drawA, auto&& drawB) {
                float pw = pairWidth(cw);
                float bx = Lerp(cx0, cx0 + pw + rg, twoColT);
                float by = Lerp(rowY + itemH + rg, rowY, twoColT);
                drawA(ImVec2(cx0, rowY), ImVec2(cx0 + pw, rowY + itemH));
                drawB(ImVec2(bx, by), ImVec2(bx + pw, by + itemH));
                return rowY + Lerp((itemH + rg) * 2.0f, itemH + rg, twoColT);
            };

            bool allowHits = !AnyMenuOpen() && !inBottomTab && openClamped > 0.85f;  // 展开动画中不响应点击
            auto section = [&](const char* title, int colIdx = 0) {
                float sfs = Dp(11.5f) * sc;
                ImVec4 scol = AccentColorFor(colIdx);
                dl->AddRectFilled(ImVec2(cx0, cy0 + Dp(1.0f) * sc),
                                  ImVec2(cx0 + Dp(16.0f) * sc, cy0 + Dp(16.0f) * sc),
                                  U32(ImVec4(scol.x, scol.y, scol.z, 0.13f), pageAlpha), Dp(5.0f) * sc);
                if (IsStarryBg() && s_StarDecor) {
                    DrawSparkle(dl, ImVec2(cx0 + Dp(8.0f) * sc, cy0 + Dp(8.5f) * sc), Dp(5.5f) * sc,
                                U32(ImVec4(0.99f, 0.86f, 0.48f, 0.95f), pageAlpha));
                } else {
                    dl->AddCircleFilled(ImVec2(cx0 + Dp(8.0f) * sc, cy0 + Dp(8.5f) * sc), Dp(3.0f) * sc,
                                        U32(scol, pageAlpha), 16);
                }
                dl->AddText(ImGui::GetFont(), sfs, ImVec2(cx0 + Dp(22.0f) * sc, cy0 + Dp(1.0f) * sc),
                            U32(th.content, pageAlpha * 0.92f), title);
                ImVec2 tts = ImGui::GetFont()->CalcTextSizeA(sfs, FLT_MAX, 0.0f, title);
                float lineX = cx0 + Dp(30.0f) * sc + tts.x;
                dl->AddLine(ImVec2(lineX, cy0 + Dp(8.5f) * sc), ImVec2(cx0 + cw, cy0 + Dp(8.5f) * sc),
                            IM_COL32(255, 255, 255, (int)(34 * pageAlpha)), 1.0f);
                cy0 += Dp(24.0f) * sc;
            };
            bool drewTheme = false, drewAccent = false, drewNav = false, drew3D = false, drew3DReset = false;
            if (s_ActiveTab == 0) {
                {
                    // 公告大卡（横屏与数据面板并排，竖屏满宽）
                    float annW = isLandscape ? cw * 0.565f : cw;
                    ImVec2 pa(cx0, cy0), pb(cx0 + annW, cy0 + Dp(132.0f) * sc);
                    if (isLandscape) {
                        float dx0 = cx0 + annW + rg;
                        float dw2 = cw - annW - rg;
                        float dh2 = (Dp(132.0f) * sc - rg) * 0.5f;
                        struct DT { const char* label; char value[24]; int colIdx; };
                        DT dts[4];
                        dts[0].label = "屏幕刷新率"; dts[0].colIdx = 0;
                        FmtScreenHz(dts[0].value, sizeof(dts[0].value));
                        dts[1].label = "模糊半径"; dts[1].colIdx = 1;
                        std::snprintf(dts[1].value, sizeof(dts[1].value), "%d", s_BlurRadius);
                        dts[2].label = "窗口圆角"; dts[2].colIdx = 3;
                        std::snprintf(dts[2].value, sizeof(dts[2].value), "%.0f", s_WinCornerDp);
                        dts[3].label = "玻璃浓度"; dts[3].colIdx = 2;
                        std::snprintf(dts[3].value, sizeof(dts[3].value), "%.0f%%", s_GlassOpacity * 100.0f);
                        for (int di = 0; di < 4; ++di) {
                            float tw2 = (dw2 - rg) * 0.5f;
                            ImVec2 ta(dx0 + (di % 2) * (tw2 + rg), cy0 + (di / 2) * (dh2 + rg));
                            ImVec2 tb(ta.x + tw2, ta.y + dh2);
                            DrawLgxCard(ta, tb, cardR, th);
                            ImVec4 dc = AccentColorFor(dts[di].colIdx);
                            dl->AddRectFilled(ImVec2(ta.x, ta.y + Dp(10.0f) * sc),
                                              ImVec2(ta.x + Dp(3.5f) * sc, tb.y - Dp(10.0f) * sc),
                                              U32(dc, pageAlpha), Dp(2.0f) * sc);
                            dl->AddText(ImGui::GetFont(), Dp(10.5f) * sc, ImVec2(ta.x + Dp(13.0f) * sc, ta.y + Dp(9.0f) * sc),
                                        U32(th.secondary, pageAlpha), dts[di].label);
                            dl->AddText(ImGui::GetFont(), Dp(19.0f) * sc, ImVec2(ta.x + Dp(13.0f) * sc, ta.y + Dp(25.0f) * sc),
                                        U32(th.content, pageAlpha), dts[di].value);
                        }
                    }
                    DrawLgxCard(pa, pb, cardR, th);
                    dl->AddRectFilled(ImVec2(pa.x, pa.y + Dp(14.0f) * sc),
                                      ImVec2(pa.x + Dp(3.5f) * sc, pb.y - Dp(14.0f) * sc),
                                      U32(th.accent, pageAlpha), Dp(2.0f) * sc);
                    float tx = pa.x + Dp(16.0f) * sc;
                    float ty = pa.y + Dp(12.0f) * sc;
                    dl->AddText(ImGui::GetFont(), Dp(14.5f) * sc, ImVec2(tx, ty),
                                U32(th.content, pageAlpha), "公告");
                    const char* verTxt = "Root v3.2";
                    float vfs = Dp(10.0f) * sc;
                    ImVec2 vts = ImGui::GetFont()->CalcTextSizeA(vfs, FLT_MAX, 0.0f, verTxt);
                    ImVec2 va(pb.x - Dp(14.0f) * sc - vts.x - Dp(16.0f) * sc, ty);
                    ImVec2 vb(pb.x - Dp(14.0f) * sc, ty + Dp(19.0f) * sc);
                    ImVec4 accFill2 = AccentColor(); accFill2.w = 0.28f;
                    dl->AddRectFilled(va, vb, U32(accFill2, pageAlpha), (vb.y - va.y) * 0.5f);
                    AddTextCentered(dl, va, vb, U32(th.accent, pageAlpha), verTxt, vfs);
                    const char* lines[] = {
                        "本程序由玉惠玉开发维护",
                        "外观页可切换星月夜/罗讷河星夜主题与壁纸",
                        "单击音量键展开/收起，长按调音量",
                        "遇到问题欢迎反馈，持续改进中",
                        "感谢你的使用与支持",
                    };
                    float ly = ty + Dp(27.0f) * sc;
                    for (const char* ln : lines) {
                        dl->AddText(ImGui::GetFont(), Dp(11.8f) * sc, ImVec2(tx, ly),
                                    U32(th.content, pageAlpha * 0.92f), ln);
                        ly += Dp(18.5f) * sc;
                    }
                    cy0 += Dp(132.0f) * sc + rg;
                }
                section("快捷操作", 0);
                cy0 = placePair(cy0, Dp(34.0f) * sc,
                    [&](ImVec2 a, ImVec2 b) {
                        if (DrawLgxButton("btn_n", "恢复默认", a, b, th)) {
                            s_BlurRadius = 80; s_WinCornerDp = 26.0f; s_GlassOpacity = 0.25f; s_BgMode = 1;
                            SetThemeIdx(0); s_AccentIdx = 0; s_BlurEnabled = true; s_DynamicBlur = true;
                            s_IslandScale = 1.15f; s_IslandWave = true; s_IslandRecDot = true;
                            ReapplyGlassTheme(); MarkCfgDirty();
                            PushNotice("已恢复默认参数");
                        }
                    },
                    [&](ImVec2 a, ImVec2 b) {
                        if (DrawLgxButton("btn_r", s_RecActive ? "停止录屏" : "开始录屏", a, b, th, s_RecActive)) {
                            if (s_RecActive) StopScreenRecord(false);
                            else StartScreenRecord();
                        }
                    });
                section("胶囊与显示", 3);
                cy0 = placePair(cy0, ch,
                    [&](ImVec2 a, ImVec2 b) { DrawLgxSwitchCard("sw_i", "常驻胶囊", &s_IslandAlways, a, b, th, pageAlpha, cardR, allowHits); },
                    [&](ImVec2 a, ImVec2 b) { DrawLgxSwitchCard("sw_fps", "显示刷新率", &s_ShowFps, a, b, th, pageAlpha, cardR, allowHits); });

                cy0 = placePair(cy0, ch,
                    [&](ImVec2 a, ImVec2 b) { DrawLgxSwitchCard("sw_w", "波浪组件", &s_IslandWave, a, b, th, pageAlpha, cardR, allowHits); },
                    [&](ImVec2 a, ImVec2 b) { DrawLgxSwitchCard("sw_rd", "录屏红点", &s_IslandRecDot, a, b, th, pageAlpha, cardR, allowHits); });

            } else if (s_ActiveTab == 1) {
                section("主题", 1);
                SetupThemeMenu();
                cy0 = placePair(cy0, ch,
                    [&](ImVec2 a, ImVec2 b) {
                        DrawNativeMenuRow(s_MenuTheme, "外观主题", ThemeName(s_ThemeIdx),
                                          false, ImVec4(0,0,0,0), a, b, th, pageAlpha, cardR);
                        drewTheme = true;
                    },
                    [&](ImVec2 a, ImVec2 b) {
                        DrawLgxSwitchCard("ap_db", "动态模糊", &s_DynamicBlur, a, b, th, pageAlpha, cardR, allowHits);
                    });

                cy0 = placePair(cy0, ch,
                    [&](ImVec2 a, ImVec2 b) {
                        DrawLgxSwitchCard("ap_stardust", "星尘粒子", &s_Stardust, a, b, th, pageAlpha, cardR, allowHits);
                    },
                    [&](ImVec2 a, ImVec2 b) { DrawLgxSwitchCard("ap_shooting", "流星动画", &s_ShootingStars, a, b, th, pageAlpha, cardR, allowHits); });
                cy0 = placePair(cy0, ch,
                    [&](ImVec2 a, ImVec2 b) { DrawLgxSwitchCard("ap_stardecor", "星点装饰", &s_StarDecor, a, b, th, pageAlpha, cardR, allowHits); },
                    [&](ImVec2 a, ImVec2 b) { DrawLgxSwitchCard("ap_fps", "显示刷新率", &s_ShowFps, a, b, th, pageAlpha, cardR, allowHits); });

                section("背景", 2);
                float bgPickH = (isLandscape ? Dp(78.0f) : Dp(56.0f)) * sc;
                DrawBgModePicker(ImVec2(cx0, cy0), cw, bgPickH, th, pageAlpha);
                cy0 += bgPickH + rg;

                section("空间效果", 3);
                Setup3DMenu();
                Setup3DResetMenu();
                cy0 = placePair(cy0, ch,
                    [&](ImVec2 a, ImVec2 b) {
                        DrawNativeMenuRow(s_Menu3D, "3D 悬浮窗", Mode3DName(s_3DMode),
                                          false, ImVec4(0,0,0,0), a, b, th, pageAlpha, cardR);
                        drew3D = true;
                    },
                    [&](ImVec2 a, ImVec2 b) {
                        DrawNativeMenuRow(s_Menu3DReset, "3D 自动复原", Reset3DName(s_3DResetMode),
                                          false, ImVec4(0,0,0,0), a, b, th, pageAlpha, cardR);
                        drew3DReset = true;
                    });
                cy0 = placePair(cy0, ch,
                    [&](ImVec2 a, ImVec2 b) {
                        float v = s_IslandScale * 100.0f;
                        if (DrawNumberDropdownCard("ap_is", "灵动岛大小", &v, 70.0f, 145.0f, 5.0f, 0, "%",
                                                a, b, th, pageAlpha, cardR, sc)) {
                            s_IslandScale = v * 0.01f; MarkCfgDirty();
                        }
                    },
                    [&](ImVec2 a, ImVec2 b) {
                        DrawLgxSwitchCard("ap_fps", "显示刷新率", &s_ShowFps, a, b, th, pageAlpha, cardR, allowHits);
                    });
            } else if (s_ActiveTab == 2) {
                section("性能", 0);
                cy0 = placePair(cy0, ch,
                    [&](ImVec2 a, ImVec2 b) { DrawLgxSwitchCard("rg_f", "显示刷新率", &s_ShowFps, a, b, th, pageAlpha, cardR, allowHits); },
                    [&](ImVec2 a, ImVec2 b) {
                        char buf[32]; FmtScreenHz(buf, sizeof(buf));
                        DrawLgxCard(a, b, cardR, th);
                        float cfs = Dp(12.2f) * sc;
                        dl->AddText(ImGui::GetFont(), cfs, ImVec2(a.x + Dp(11.0f) * sc, a.y + Dp(7.0f) * sc), U32(th.content, pageAlpha), "屏幕刷新率");
                        char sub[48];
                        std::snprintf(sub, sizeof(sub), "悬浮窗渲染 %.0f FPS", RealFps());
                        dl->AddText(ImGui::GetFont(), Dp(9.8f) * sc, ImVec2(a.x + Dp(11.0f) * sc, a.y + Dp(26.0f) * sc), U32(th.secondary, pageAlpha), sub);
                        ImVec2 vs = ImGui::GetFont()->CalcTextSizeA(Dp(15.0f) * sc, FLT_MAX, 0.0f, buf);
                        dl->AddText(ImGui::GetFont(), Dp(15.0f) * sc, ImVec2(b.x - Dp(11.0f) * sc - vs.x, a.y + (ch - vs.y) * 0.5f), U32(th.green, pageAlpha), buf);
                    });

                section("尺寸与模糊", 1);
                cy0 = placePair(cy0, ch,
                    [&](ImVec2 a, ImVec2 b) {
                        float v = s_IslandScale * 100.0f;
                        if (DrawNumberDropdownCard("rg_is", "灵动岛大小", &v, 70.0f, 145.0f, 5.0f, 0, "%",
                                                a, b, th, pageAlpha, cardR, sc)) {
                            s_IslandScale = v * 0.01f; MarkCfgDirty();
                        }
                    },
                    [&](ImVec2 a, ImVec2 b) {
                        float v = (float)s_BlurRadius;
                        if (DrawNumberDropdownCard("rg_br", "模糊半径", &v, 20.0f, 240.0f, 10.0f, 0, "",
                                                a, b, th, pageAlpha, cardR, sc)) {
                            s_BlurRadius = (int)std::lround(v); MarkCfgDirty();
                        }
                    });
                cy0 = placePair(cy0, ch,
                    [&](ImVec2 a, ImVec2 b) {
                        if (DrawNumberDropdownCard("rg_cr", "窗口圆角", &s_WinCornerDp, 10.0f, 40.0f, 2.0f, 0, "",
                                                a, b, th, pageAlpha, cardR, sc)) MarkCfgDirty();
                    },
                    [&](ImVec2 a, ImVec2 b) {
                        float v = s_GlassOpacity * 100.0f;
                        if (DrawNumberDropdownCard("rg_go", "玻璃浓度", &v, 0.0f, 60.0f, 5.0f, 0, "%",
                                                a, b, th, pageAlpha, cardR, sc)) {
                            s_GlassOpacity = v * 0.01f; MarkCfgDirty();
                        }
                    });
                section("数字选择", 4);
                cy0 = placePair(cy0, ch,
                    [&](ImVec2 a, ImVec2 b) {
                        float v = (float)s_BlurRadius;
                        if (DrawNumberDropdownCard("rg_stp_blur", "模糊半径", &v, 20.0f, 240.0f, 10.0f, 0, "",
                                                a, b, th, pageAlpha, cardR, sc)) {
                            s_BlurRadius = (int)std::lround(v); MarkCfgDirty();
                        }
                    },
                    [&](ImVec2 a, ImVec2 b) {
                        if (DrawNumberDropdownCard("rg_stp_corner", "窗口圆角", &s_WinCornerDp, 10.0f, 40.0f, 2.0f, 0, "",
                                                a, b, th, pageAlpha, cardR, sc)) MarkCfgDirty();
                    });
                cy0 = placePair(cy0, ch,
                    [&](ImVec2 a, ImVec2 b) {
                        if (DrawNumberDropdownCard("rg_stp_anim", "动画速度", &s_AnimSpeed, 0.7f, 1.6f, 0.1f, 1, "倍",
                                                a, b, th, pageAlpha, cardR, sc)) MarkCfgDirty();
                    },
                    [&](ImVec2 a, ImVec2 b) {
                        float v = s_GlassOpacity * 100.0f;
                        if (DrawNumberDropdownCard("rg_stp_op", "玻璃浓度", &v, 0.0f, 60.0f, 5.0f, 0, "%",
                                                a, b, th, pageAlpha, cardR, sc)) {
                            s_GlassOpacity = v * 0.01f; MarkCfgDirty();
                        }
                    });
                section("配置方案", 6);
                for (int pi = 0; pi < 3; ++pi) {
                    ImVec2 pa(cx0, cy0), pb(cx0 + cw, cy0 + Dp(54.0f) * sc);
                    DrawLgxCard(pa, pb, cardR, th);
                    char title[32]; std::snprintf(title, sizeof(title), "方案 %d", pi + 1);
                    dl->AddText(ImGui::GetFont(), Dp(13.0f) * sc,
                                ImVec2(pa.x + Dp(13.0f) * sc, pa.y + Dp(9.0f) * sc),
                                U32(th.content, pageAlpha), title);
                    char desc[96];
                    if (s_Profiles[pi].valid)
                        std::snprintf(desc, sizeof(desc), "%s · 模糊 %d · 圆角 %d",
                                      ThemeName(s_Profiles[pi].light),
                                      s_Profiles[pi].blurR, s_Profiles[pi].corner);
                    else std::snprintf(desc, sizeof(desc), "空方案，保存当前参数到这里");
                    dl->AddText(ImGui::GetFont(), Dp(10.8f) * sc,
                                ImVec2(pa.x + Dp(13.0f) * sc, pa.y + Dp(30.0f) * sc),
                                U32(th.secondary, pageAlpha), desc);
                    float bw2 = Dp(72.0f) * sc, bh2 = Dp(32.0f) * sc;
                    ImVec2 loadA(pb.x - Dp(11.0f) * sc - bw2, pa.y + (Dp(54.0f) * sc - bh2) * 0.5f);
                    ImVec2 saveA(loadA.x - rg - bw2, loadA.y);
                    char sid[24], lid[24];
                    std::snprintf(sid, sizeof(sid), "pf_save_%d", pi);
                    std::snprintf(lid, sizeof(lid), "pf_load_%d", pi);
                    if (DrawLgxButton(sid, "保存", saveA, ImVec2(saveA.x + bw2, saveA.y + bh2), th)) {
                        CfgProfile& pr = s_Profiles[pi];
                        pr.valid = true; pr.light = s_ThemeIdx; pr.accent = s_AccentIdx;
                        pr.bg = s_BgMode; pr.blurR = s_BlurRadius;
                        pr.corner = (int)std::lround(s_WinCornerDp);
                        pr.opacity = (int)std::lround(s_GlassOpacity * 100.0f);
                        pr.island = (int)std::lround(s_IslandScale * 100.0f);
                        pr.mode3d = s_3DMode;
                        MarkCfgDirty(); PushNotice("方案已保存");
                    }
                    if (DrawLgxButton(lid, "套用", loadA, ImVec2(loadA.x + bw2, loadA.y + bh2), th,
                                      false, s_Profiles[pi].valid)) {
                        if (s_Profiles[pi].valid) {
                            const CfgProfile& pr = s_Profiles[pi];
                            SetThemeIdx(pr.light); s_AccentIdx = 0; s_BgMode = pr.bg;
                            s_BlurRadius = pr.blurR; s_WinCornerDp = (float)pr.corner;
                            s_GlassOpacity = pr.opacity * 0.01f; s_IslandScale = pr.island * 0.01f;
                            s_3DMode = pr.mode3d; s_BlurEnabled = (pr.bg != 1); s_PresetIdx = -1;
#ifdef NOROOT_BUILD
                            g_nrBgMode = pr.bg;
#endif
                            ReapplyGlassTheme(); MarkCfgDirty(); PushNotice("方案已套用");
                        } else PushNotice("这个方案还是空的");
                    }
                    cy0 += Dp(54.0f) * sc + rg;
                }
            } else if (s_ActiveTab == 3) {
                section("快捷工具", 3);
                cy0 = placePair(cy0, Dp(56.0f) * sc,
                    [&](ImVec2 a, ImVec2 b) {
                        if (DrawTileButton("rec", s_RecActive ? "停止录屏" : "开始录屏",
                                           s_RecActive ? "正在录制，点此保存" : "录制到 Movies 文件夹",
                                           2, 3, a, b, th, pageAlpha, cardR, sc)) {
                            if (s_RecActive) StopScreenRecord(false); else StartScreenRecord();
                        }
                    },
                    [&](ImVec2 a, ImVec2 b) {
                        if (DrawTileButton("hide", "隐藏悬浮窗", "单击音量键可再展开",
                                           0, 0, a, b, th, pageAlpha, cardR, sc)) {
                            s_WinVisible = false; PushNotice("悬浮窗已隐藏");
                        }
                    });
                cy0 = placePair(cy0, Dp(56.0f) * sc,
                    [&](ImVec2 a, ImVec2 b) {
                        if (DrawTileButton("reset", "恢复默认", "参数回到出厂状态",
                                           1, 2, a, b, th, pageAlpha, cardR, sc)) {
                            s_BlurRadius = 80; s_WinCornerDp = 26.0f; s_GlassOpacity = 0.25f; s_BgMode = 1;
                            SetThemeIdx(0); s_AccentIdx = 0; s_BlurEnabled = true; s_DynamicBlur = true;
                            s_IslandScale = 1.15f; s_PresetIdx = -1;
                            ReapplyGlassTheme(); MarkCfgDirty(); PushNotice("已恢复默认参数");
                        }
                    },
                    [&](ImVec2 a, ImVec2 b) {
                        char sub[48];
                        int bp = BatteryPercent();
                        if (bp >= 0) std::snprintf(sub, sizeof(sub), "当前电量 %d%%", bp);
                        else std::snprintf(sub, sizeof(sub), "点此查看设备数据");
                        if (DrawTileButton("data", "设备数据", sub, 5, 5, a, b, th, pageAlpha, cardR, sc)) {
                            s_ActiveTab = 5; s_PageAnimSpring.val = 0.0f; s_PageAnimSpring.vel = 0.0f;
                        }
                    });
                section("计时器", 0);
                {
                    const char* modes[2] = {"秒表", "倒计时"};
                    cy0 = placePair(cy0, ch,
                        [&](ImVec2 a, ImVec2 b) {
                            if (DrawSegmented("timer_mode", "模式", modes, 2, &s_TimerMode,
                                              a, b, th, pageAlpha, cardR, sc)) {
                                s_TimerRunning = false; s_TimerElapsed = 0.0f;
                            }
                        },
                        [&](ImVec2 a, ImVec2 b) {
                            float v = (float)s_TimerTargetMin;
                            if (DrawNumberDropdownCard("timer_min", "倒计时长", &v, 1.0f, 60.0f, 1.0f, 0, "分钟",
                                                    a, b, th, pageAlpha, cardR, sc)) {
                                s_TimerTargetMin = (int)std::lround(v);
                            }
                        });
                    float remain = (s_TimerMode == 1)
                        ? std::max(0.0f, s_TimerTargetMin * 60.0f - s_TimerElapsed)
                        : s_TimerElapsed;
                    int tot = (int)remain;
                    char tbuf[32];
                    std::snprintf(tbuf, sizeof(tbuf), "%02d:%02d.%d", tot / 60, tot % 60,
                                  (int)((remain - tot) * 10.0f));
                    ImVec2 pa(cx0, cy0), pb(cx0 + cw, cy0 + Dp(74.0f) * sc);
                    DrawLgxCard(pa, pb, cardR, th);
                    AddTextCentered(dl, pa, ImVec2(pb.x, pa.y + Dp(50.0f) * sc),
                                    U32(s_TimerRunning ? th.accent : th.content, pageAlpha),
                                    tbuf, Dp(30.0f) * sc);
                    if (s_TimerMode == 1) {
                        float frac = Clamp01(s_TimerElapsed / std::max(1.0f, s_TimerTargetMin * 60.0f));
                        float barY = pb.y - Dp(16.0f) * sc, barH = Dp(6.0f) * sc;
                        ImVec2 ba(pa.x + Dp(16.0f) * sc, barY), bb(pb.x - Dp(16.0f) * sc, barY + barH);
                        ImVec4 track = th.cardTint; track.w = std::min(0.55f, track.w + 0.12f);
                        DrawGlassPill(ba, bb, barH * 0.5f, track, pageAlpha);
                        if (frac > 0.01f) {
                            ImVec4 fc = th.accent; fc.w = 0.78f;
                            DrawGlassPill(ba, ImVec2(ba.x + (bb.x - ba.x) * frac, bb.y),
                                          barH * 0.5f, fc, pageAlpha);
                        }
                    }
                    cy0 += Dp(74.0f) * sc + rg;
                    cy0 = placePair(cy0, Dp(36.0f) * sc,
                        [&](ImVec2 a, ImVec2 b) {
                            if (DrawLgxButton("tm_go", s_TimerRunning ? "暂停" : "开始", a, b, th,
                                              false, s_TimerRunning)) {
                                s_TimerRunning = !s_TimerRunning;
                                PushNotice(s_TimerRunning ? "计时开始" : "计时暂停");
                            }
                        },
                        [&](ImVec2 a, ImVec2 b) {
                            if (DrawLgxButton("tm_rst", "重置", a, b, th)) {
                                s_TimerRunning = false; s_TimerElapsed = 0.0f;
                                PushNotice("计时已重置");
                            }
                        });
                }
                section("录制开关", 2);
                cy0 = placePair(cy0, ch,
                    [&](ImVec2 a, ImVec2 b) {
                        if (DrawLgxSwitchCard("tl_p", "防录屏", &permeate_record, a, b, th, pageAlpha, cardR, allowHits)) {
                            permeate_record_ini = true;
                            PushNotice(permeate_record ? "防录屏已开启" : "防录屏已关闭");
                        }
                    },
                    [&](ImVec2 a, ImVec2 b) { DrawLgxSwitchCard("tl_rd", "录屏红点", &s_IslandRecDot, a, b, th, pageAlpha, cardR, allowHits); });
            } else if (s_ActiveTab == 4) {
                section("灵动岛", 4);
                {
                    const char* contents[4] = {"状态", "时间", "刷新率", "电量"};
                    const char* waves[3] = {"律动", "平稳", "活泼"};
                    cy0 = placePair(cy0, ch,
                        [&](ImVec2 a, ImVec2 b) {
                            DrawSegmented("island_content", "胶囊显示", contents, 4, &s_IslandContent,
                                          a, b, th, pageAlpha, cardR, sc);
                        },
                        [&](ImVec2 a, ImVec2 b) {
                            DrawSegmented("wave_style", "波浪风格", waves, 3, &s_WaveStyle,
                                          a, b, th, pageAlpha, cardR, sc);
                        });
                }
                cy0 = placePair(cy0, ch,
                    [&](ImVec2 a, ImVec2 b) { DrawLgxSwitchCard("ps_i", "常驻胶囊", &s_IslandAlways, a, b, th, pageAlpha, cardR, allowHits); },
                    [&](ImVec2 a, ImVec2 b) { DrawLgxSwitchCard("ps_w", "波浪组件", &s_IslandWave, a, b, th, pageAlpha, cardR, allowHits); });
                cy0 = placePair(cy0, ch,
                    [&](ImVec2 a, ImVec2 b) {
                        float v = s_IslandScale * 100.0f;
                        if (DrawNumberDropdownCard("ps_island", "胶囊大小", &v, 70.0f, 145.0f, 5.0f, 0, "%",
                                                a, b, th, pageAlpha, cardR, sc)) {
                            s_IslandScale = v * 0.01f; MarkCfgDirty();
                        }
                    },
                    [&](ImVec2 a, ImVec2 b) {
                        if (DrawNumberDropdownCard("ps_anim", "动画速度", &s_AnimSpeed, 0.7f, 1.6f, 0.1f, 1, "倍",
                                                a, b, th, pageAlpha, cardR, sc)) MarkCfgDirty();
                    });
                {
                    const char* themes[4] = {"深色", "浅色", "星月夜", "罗讷河"};
                    int themeIdx = s_ThemeIdx;
                    cy0 = placePair(cy0, ch,
                        [&](ImVec2 a, ImVec2 b) {
                            if (DrawSegmented("ps_theme", "外观", themes, 4, &themeIdx,
                                              a, b, th, pageAlpha, cardR, sc)) {
                                SetThemeIdx(themeIdx); ReapplyGlassTheme(); MarkCfgDirty();
                            }
                        },
                        [&](ImVec2 a, ImVec2 b) { DrawLgxSwitchCard("ps_db", "动态模糊", &s_DynamicBlur, a, b, th, pageAlpha, cardR, allowHits); });
                }
            } else if (s_ActiveTab == 5) {
                section("实时状态", 5);
                {
                    // 帧率历史图
                    ImVec2 pa(cx0, cy0), pb(cx0 + cw, cy0 + Dp(104.0f) * sc);
                    DrawLgxCard(pa, pb, cardR, th);
                    char fbuf[32]; FmtScreenHz(fbuf, sizeof(fbuf));
                    dl->AddText(ImGui::GetFont(), Dp(12.2f) * sc,
                                ImVec2(pa.x + Dp(13.0f) * sc, pa.y + Dp(9.0f) * sc),
                                U32(th.secondary, pageAlpha), "屏幕刷新率历史");
                    dl->AddText(ImGui::GetFont(), Dp(19.0f) * sc,
                                ImVec2(pa.x + Dp(13.0f) * sc, pa.y + Dp(25.0f) * sc),
                                U32(th.green, pageAlpha), fbuf);
                    float sum = 0.0f, mx = 0.0f, mn = 1e9f; int cnt = 0;
                    for (int i = 0; i < 120; ++i) {
                        float v = s_FpsHist[i];
                        if (v > 0.0f) { sum += v; mx = std::max(mx, v); mn = std::min(mn, v); cnt++; }
                    }
                    char stat[80];
                    if (cnt > 0) std::snprintf(stat, sizeof(stat), "平均 %.0f · 最高 %.0f · 最低 %.0f Hz",
                                               sum / cnt, mx, mn);
                    else std::snprintf(stat, sizeof(stat), "采集中");
                    ImVec2 sts = ImGui::GetFont()->CalcTextSizeA(Dp(11.0f) * sc, FLT_MAX, 0.0f, stat);
                    dl->AddText(ImGui::GetFont(), Dp(11.0f) * sc,
                                ImVec2(pb.x - Dp(13.0f) * sc - sts.x, pa.y + Dp(12.0f) * sc),
                                U32(th.secondary, pageAlpha), stat);
                    float gx0 = pa.x + Dp(13.0f) * sc, gx1 = pb.x - Dp(13.0f) * sc;
                    float gy0 = pa.y + Dp(52.0f) * sc, gy1 = pb.y - Dp(12.0f) * sc;
                    float scaleMax = std::max({60.0f, mx * 1.15f, s_ScreenMaxHz * 1.05f});
                    ImVec2 prev(0, 0); bool hasPrev = false;
                    for (int i = 0; i < 120; ++i) {
                        float v = s_FpsHist[(s_FpsHistPos + i) % 120];
                        float x = gx0 + (gx1 - gx0) * (float)i / 119.0f;
                        float y = gy1 - (gy1 - gy0) * Clamp01(v / scaleMax);
                        if (hasPrev && v > 0.0f) {
                            dl->AddLine(prev, ImVec2(x, y), U32(th.accent, pageAlpha * 0.9f), 2.0f);
                            dl->AddRectFilled(ImVec2(prev.x, prev.y), ImVec2(x, gy1),
                                              U32(ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.10f), pageAlpha));
                        }
                        prev = ImVec2(x, y); hasPrev = v > 0.0f;
                    }
                    cy0 += Dp(104.0f) * sc + rg;
                }
                {
                    char hzB[32], maxB[32], renB[32];
                    FmtScreenHz(hzB, sizeof(hzB));
                    if (s_ScreenMaxHz > 1.0f) std::snprintf(maxB, sizeof(maxB), "%.0f Hz", s_ScreenMaxHz);
                    else std::snprintf(maxB, sizeof(maxB), "未知");
                    std::snprintf(renB, sizeof(renB), "%.0f FPS", RealFps());
                    cy0 = placePair(cy0, ch,
                        [&](ImVec2 a, ImVec2 b) { DrawInfoRow("屏幕刷新率", hzB, a, b, th, pageAlpha, cardR, sc); },
                        [&](ImVec2 a, ImVec2 b) { DrawInfoRow("屏幕最高", maxB, a, b, th, pageAlpha, cardR, sc); });
                    cy0 = placePair(cy0, ch,
                        [&](ImVec2 a, ImVec2 b) { DrawInfoRow("悬浮窗渲染", renB, a, b, th, pageAlpha, cardR, sc); },
                        [&](ImVec2 a, ImVec2 b) {
                            const char* note = (s_ScreenHz > 1.0f && RealFps() < s_ScreenHz - 8.0f)
                                ? "渲染受系统限制" : "渲染跟随屏幕";
                            DrawInfoRow("渲染状态", note, a, b, th, pageAlpha, cardR, sc);
                        });
                }
                {
                    int bp = BatteryPercent();
                    long long memT = 0, memA = 0; MemInfo(memT, memA);
                    float memUsed = (memT > 0) ? 1.0f - (float)memA / (float)memT : 0.0f;
                    char bbuf[40], mbuf[48];
                    if (bp >= 0) std::snprintf(bbuf, sizeof(bbuf), "%d%%", bp);
                    else std::snprintf(bbuf, sizeof(bbuf), "未知");
                    if (memT > 0) std::snprintf(mbuf, sizeof(mbuf), "%.1f / %.1f GB",
                        (memT - memA) / 1048576.0, memT / 1048576.0);
                    else std::snprintf(mbuf, sizeof(mbuf), "未知");
                    cy0 = placePair(cy0, Dp(52.0f) * sc,
                        [&](ImVec2 a, ImVec2 b) {
                            DrawProgressRow("电池电量", bp >= 0 ? bp / 100.0f : 0.0f, bbuf, 5,
                                            a, b, th, pageAlpha, cardR, sc);
                        },
                        [&](ImVec2 a, ImVec2 b) {
                            DrawProgressRow("内存占用", memUsed, mbuf, 3,
                                            a, b, th, pageAlpha, cardR, sc);
                        });
                    struct statvfs sv{};
                    float storeFrac = 0.0f; char sbuf[48];
                    if (statvfs("/data", &sv) == 0 && sv.f_blocks > 0) {
                        double total = (double)sv.f_blocks * sv.f_frsize;
                        double freeB = (double)sv.f_bavail * sv.f_frsize;
                        storeFrac = (float)(1.0 - freeB / total);
                        std::snprintf(sbuf, sizeof(sbuf), "可用 %.0f GB", freeB / 1073741824.0);
                    } else std::snprintf(sbuf, sizeof(sbuf), "未知");
                    char tbuf2[32];
                    std::time_t nowT = std::time(nullptr);
                    std::tm tmB{}; localtime_r(&nowT, &tmB);
                    std::snprintf(tbuf2, sizeof(tbuf2), "%02d:%02d:%02d", tmB.tm_hour, tmB.tm_min, tmB.tm_sec);
                    cy0 = placePair(cy0, Dp(52.0f) * sc,
                        [&](ImVec2 a, ImVec2 b) {
                            DrawProgressRow("存储空间", storeFrac, sbuf, 6,
                                            a, b, th, pageAlpha, cardR, sc);
                        },
                        [&](ImVec2 a, ImVec2 b) {
                            DrawProgressRow("当前时间", (tmB.tm_hour * 60 + tmB.tm_min) / 1440.0f, tbuf2, 0,
                                            a, b, th, pageAlpha, cardR, sc);
                        });
                }
                section("设备信息", 3);
                {
                    std::string model = SysProp("ro.product.model");
                    std::string brand = SysProp("ro.product.brand");
                    std::string release = SysProp("ro.build.version.release");
                    std::string sdk = SysProp("ro.build.version.sdk");
                    char res[40]; std::snprintf(res, sizeof(res), "%.0f × %.0f", realW, realH);
                    std::string up = ReadFileTrim("/proc/uptime");
                    double upSec = up.empty() ? 0.0 : std::atof(up.c_str());
                    char upBuf[48];
                    std::snprintf(upBuf, sizeof(upBuf), "%d 天 %d 小时",
                                  (int)(upSec / 86400), (int)((long long)upSec % 86400) / 3600);
                    std::string devName = brand.empty() ? model : (brand + " " + model);
                    if (devName.empty()) devName = "未知设备";
                    std::string sysName = release.empty() ? "Android" : ("Android " + release);
                    if (!sdk.empty()) sysName += " · API " + sdk;
                    cy0 = placePair(cy0, ch,
                        [&](ImVec2 a, ImVec2 b) { DrawInfoRow("设备型号", devName.c_str(), a, b, th, pageAlpha, cardR, sc); },
                        [&](ImVec2 a, ImVec2 b) { DrawInfoRow("系统版本", sysName.c_str(), a, b, th, pageAlpha, cardR, sc); });
                    cy0 = placePair(cy0, ch,
                        [&](ImVec2 a, ImVec2 b) { DrawInfoRow("屏幕分辨率", res, a, b, th, pageAlpha, cardR, sc); },
                        [&](ImVec2 a, ImVec2 b) { DrawInfoRow("开机时长", upBuf, a, b, th, pageAlpha, cardR, sc); });
                    cy0 = placePair(cy0, ch,
                        [&](ImVec2 a, ImVec2 b) { DrawInfoRow("外观主题", ThemeName(s_ThemeIdx), a, b, th, pageAlpha, cardR, sc); },
                        [&](ImVec2 a, ImVec2 b) {
                            DrawInfoRow("背景模式", s_BgMode == 0 ? "模糊背景" : (s_BgMode == 2 ? "柔和磨砂" : "原图背景"),
                                        a, b, th, pageAlpha, cardR, sc);
                        });
                }

            } else if (s_ActiveTab == 6) {
                // ================= 网络延迟（WiFi 网关为主，心跳图）=================
                section("实时延迟", 7);
                const char* netNames[kNetTargets] = {"WiFi 网关", "服务器", "阿里 DNS", "Cloudflare"};
                const char* netHosts[kNetTargets] = {s_WifiGateway[0] ? s_WifiGateway : "网关",
                                                     "ccovo.xyz", "223.5.5.5", "1.1.1.1"};
                const char* netTypeTxt = s_NetType == 1 ? "WiFi"
                                       : s_NetType == 2 ? "移动数据"
                                       : s_NetType == 3 ? "以太网"
                                       : s_NetType == 4 ? "无网络" : "未知";
                auto fmtMs = [](char* buf, size_t n, float v) {
                    if (v < -1.5f) std::snprintf(buf, n, "测量中");
                    else if (v < 0.0f) std::snprintf(buf, n, "超时");
                    else if (v < 10.0f) std::snprintf(buf, n, "%.1f ms", v);
                    else std::snprintf(buf, n, "%.0f ms", v);
                };
                {
                    float ph = Dp(158.0f) * sc;
                    ImVec2 pa(cx0, cy0), pb(cx0 + cw, cy0 + ph);
                    DrawLgxCard(pa, pb, cardR, th);
                    int sel = std::clamp(s_NetSel, 0, kNetTargets - 1);
                    float cur = s_NetCur[sel];
                    char curBuf[40]; fmtMs(curBuf, sizeof(curBuf), cur);
                    const char* mainTitle = netNames[sel];
                    if (sel == 0 && s_NetType == 2) mainTitle = "移动网关";
                    else if (sel == 0 && s_NetType != 1) mainTitle = "网关";
                    ImVec4 acc = AccentColorFor(7);
                    dl->AddText(ImGui::GetFont(), Dp(12.2f) * sc,
                                ImVec2(pa.x + Dp(14.0f) * sc, pa.y + Dp(10.0f) * sc),
                                U32(th.secondary, pageAlpha), mainTitle);
                    if (sel == 0 && s_WifiGateway[0]) {
                        ImVec2 mts = ImGui::GetFont()->CalcTextSizeA(Dp(12.2f) * sc, FLT_MAX, 0.0f, mainTitle);
                        dl->AddText(ImGui::GetFont(), Dp(11.0f) * sc,
                                    ImVec2(pa.x + Dp(22.0f) * sc + mts.x, pa.y + Dp(11.0f) * sc),
                                    U32(th.secondary, pageAlpha * 0.75f), s_WifiGateway);
                    }
                    dl->AddText(ImGui::GetFont(), Dp(21.0f) * sc,
                                ImVec2(pa.x + Dp(14.0f) * sc, pa.y + Dp(27.0f) * sc),
                                U32(cur < 0.0f && cur > -1.5f ? ImVec4(0.96f, 0.36f, 0.36f, 1.0f) : acc,
                                    pageAlpha), curBuf);
                    ImVec2 nts = ImGui::GetFont()->CalcTextSizeA(Dp(11.6f) * sc, FLT_MAX, 0.0f, netTypeTxt);
                    dl->AddText(ImGui::GetFont(), Dp(11.6f) * sc,
                                ImVec2(pb.x - Dp(14.0f) * sc - nts.x, pa.y + Dp(12.0f) * sc),
                                U32(th.secondary, pageAlpha), netTypeTxt);
                    // 心跳图区域
                    float gx0 = pa.x + Dp(14.0f) * sc, gx1 = pb.x - Dp(14.0f) * sc;
                    float gy0 = pa.y + Dp(60.0f) * sc, gy1 = pb.y - Dp(14.0f) * sc;
                    float mx = 0.0f;
                    for (int i2 = 0; i2 < 120; ++i2) mx = std::max(mx, s_NetHist[sel][i2]);
                    // 网关延迟只有几毫秒，量程要小才看得出心跳起伏
                    float scaleMax = (sel == 0) ? std::max(20.0f, mx * 1.3f)
                                                : std::max(80.0f, mx * 1.25f);
                    for (int i2 = 0; i2 <= 3; ++i2) {
                        float y = gy0 + (gy1 - gy0) * (float)i2 / 3.0f;
                        dl->AddLine(ImVec2(gx0, y), ImVec2(gx1, y),
                                    IM_COL32(255, 255, 255, (int)(22 * pageAlpha)), 1.0f);
                    }
                    for (int i2 = 0; i2 <= 6; ++i2) {
                        float x = gx0 + (gx1 - gx0) * (float)i2 / 6.0f;
                        dl->AddLine(ImVec2(x, gy0), ImVec2(x, gy1),
                                    IM_COL32(255, 255, 255, (int)(14 * pageAlpha)), 1.0f);
                    }
                    dl->PushClipRect(ImVec2(gx0, gy0 - Dp(4.0f) * sc),
                                     ImVec2(gx1, gy1 + Dp(4.0f) * sc), true);
                    float stepX = (gx1 - gx0) / 119.0f;
                    double sinceSample = GetMonotonicSec() - s_NetLastSampleWall;
                    float shift = (float)std::clamp(sinceSample, 0.0, 1.0) * stepX;
                    ImVec2 prev(0, 0); bool hasPrev = false; ImVec2 head(0, 0); bool hasHead = false;
                    for (int i2 = 0; i2 < 120; ++i2) {
                        float v = s_NetHist[sel][(s_NetHistPos[sel] + i2) % 120];
                        float x = gx0 + stepX * (float)i2 - shift;
                        if (v == 0.0f) { hasPrev = false; continue; }        // 未采样
                        if (v < 0.0f) {                                       // 丢包：底部红 tick
                            dl->AddLine(ImVec2(x, gy1 - Dp(9.0f) * sc), ImVec2(x, gy1),
                                        IM_COL32(245, 92, 92, (int)(220 * pageAlpha)), 2.0f);
                            hasPrev = false;
                            continue;
                        }
                        float y = gy1 - (gy1 - gy0) * Clamp01(v / scaleMax);
                        if (hasPrev) {
                            dl->AddLine(prev, ImVec2(x, y), U32(acc, pageAlpha * 0.28f), 5.0f);
                            dl->AddLine(prev, ImVec2(x, y), U32(acc, pageAlpha), 2.0f);
                        }
                        prev = ImVec2(x, y); hasPrev = true; head = prev; hasHead = true;
                    }
                    if (hasHead) {
                        float pulse = 0.5f + 0.5f * sinf(s_Time * 6.0f);
                        dl->AddCircleFilled(head, Dp(6.5f) * sc + pulse * Dp(2.5f) * sc,
                                            U32(acc, pageAlpha * 0.30f), 24);
                        dl->AddCircleFilled(head, Dp(3.4f) * sc, U32(acc, pageAlpha), 20);
                    }
                    dl->PopClipRect();
                    cy0 += ph + rg;
                }
                {
                    const char* opts[kNetTargets] = {"网关", "服务器", "阿里DNS", "Cloudflare"};
                    cy0 = placePair(cy0, ch,
                        [&](ImVec2 a, ImVec2 b) {
                            DrawSegmented("net_sel", "目标", opts, kNetTargets, &s_NetSel,
                                          a, b, th, pageAlpha, cardR, sc);
                        },
                        [&](ImVec2 a, ImVec2 b) {
                            DrawInfoRow("网络类型", netTypeTxt, a, b, th, pageAlpha, cardR, sc);
                        });
                }
                if (s_NetType == 1) {
                    section("WiFi 信息", 4);
                    char rssiB[48], linkB[40], bandB[32];
                    if (s_WifiRssi != 0) {
                        const char* q = s_WifiRssi >= -50 ? "极好" : s_WifiRssi >= -60 ? "很好"
                                      : s_WifiRssi >= -70 ? "一般" : "较弱";
                        std::snprintf(rssiB, sizeof(rssiB), "%d dBm · %s", s_WifiRssi, q);
                    } else std::snprintf(rssiB, sizeof(rssiB), "未知");
                    if (s_WifiLinkMbps > 0) std::snprintf(linkB, sizeof(linkB), "%d Mbps", s_WifiLinkMbps);
                    else std::snprintf(linkB, sizeof(linkB), "未知");
                    if (s_WifiFreqMhz >= 5925) std::snprintf(bandB, sizeof(bandB), "6 GHz");
                    else if (s_WifiFreqMhz >= 4900) std::snprintf(bandB, sizeof(bandB), "5 GHz");
                    else if (s_WifiFreqMhz > 0) std::snprintf(bandB, sizeof(bandB), "2.4 GHz");
                    else std::snprintf(bandB, sizeof(bandB), "未知");
                    const char* ssidTxt = s_WifiSsid[0] ? s_WifiSsid : "已连接 · 名称需定位权限";
                    cy0 = placePair(cy0, ch,
                        [&](ImVec2 a, ImVec2 b) { DrawInfoRow("WiFi 名称", ssidTxt, a, b, th, pageAlpha, cardR, sc); },
                        [&](ImVec2 a, ImVec2 b) { DrawInfoRow("信号强度", rssiB, a, b, th, pageAlpha, cardR, sc); });
                    cy0 = placePair(cy0, ch,
                        [&](ImVec2 a, ImVec2 b) { DrawInfoRow("链路速率", linkB, a, b, th, pageAlpha, cardR, sc); },
                        [&](ImVec2 a, ImVec2 b) { DrawInfoRow("频段", bandB, a, b, th, pageAlpha, cardR, sc); });
                    cy0 = placePair(cy0, ch,
                        [&](ImVec2 a, ImVec2 b) {
                            DrawInfoRow("网关地址", s_WifiGateway[0] ? s_WifiGateway : "未知",
                                        a, b, th, pageAlpha, cardR, sc);
                        },
                        [&](ImVec2 a, ImVec2 b) { DrawInfoRow("测量方式", "网关 ICMP/TCP · 每秒", a, b, th, pageAlpha, cardR, sc); });
                } else {
                    section("网络信息", 4);
                    cy0 = placePair(cy0, ch,
                        [&](ImVec2 a, ImVec2 b) { DrawInfoRow("网络类型", netTypeTxt, a, b, th, pageAlpha, cardR, sc); },
                        [&](ImVec2 a, ImVec2 b) {
                            DrawInfoRow("网关地址", s_WifiGateway[0] ? s_WifiGateway : "未知",
                                        a, b, th, pageAlpha, cardR, sc);
                        });
                    cy0 = placePair(cy0, ch,
                        [&](ImVec2 a, ImVec2 b) {
                            DrawInfoRow("说明", s_NetType == 2 ? "移动数据无 WiFi 网关" : "未连接 WiFi",
                                        a, b, th, pageAlpha, cardR, sc);
                        },
                        [&](ImVec2 a, ImVec2 b) { DrawInfoRow("测量方式", "网关 ICMP/TCP · 每秒", a, b, th, pageAlpha, cardR, sc); });
                }
                section("统计", 5);
                {
                    int sel = std::clamp(s_NetSel, 0, kNetTargets - 1);
                    float sum = 0.0f, mx = 0.0f, mn = 1e9f; int ok = 0, loss = 0;
                    for (int i2 = 0; i2 < 120; ++i2) {
                        float v = s_NetHist[sel][i2];
                        if (v > 0.0f) { sum += v; mx = std::max(mx, v); mn = std::min(mn, v); ok++; }
                        else if (v < 0.0f) loss++;
                    }
                    char avgB[32], maxB[32], minB[32], lossB[32];
                    if (ok > 0) {
                        fmtMs(avgB, sizeof(avgB), sum / ok);
                        fmtMs(maxB, sizeof(maxB), mx);
                        fmtMs(minB, sizeof(minB), mn);
                    } else {
                        std::snprintf(avgB, sizeof(avgB), "—");
                        std::snprintf(maxB, sizeof(maxB), "—");
                        std::snprintf(minB, sizeof(minB), "—");
                    }
                    int tot = ok + loss;
                    if (tot > 0) std::snprintf(lossB, sizeof(lossB), "%.0f%%", 100.0f * loss / tot);
                    else std::snprintf(lossB, sizeof(lossB), "—");
                    cy0 = placePair(cy0, ch,
                        [&](ImVec2 a, ImVec2 b) { DrawInfoRow("平均延迟", avgB, a, b, th, pageAlpha, cardR, sc); },
                        [&](ImVec2 a, ImVec2 b) { DrawInfoRow("丢包率", lossB, a, b, th, pageAlpha, cardR, sc); });
                    cy0 = placePair(cy0, ch,
                        [&](ImVec2 a, ImVec2 b) { DrawInfoRow("最高延迟", maxB, a, b, th, pageAlpha, cardR, sc); },
                        [&](ImVec2 a, ImVec2 b) { DrawInfoRow("最低延迟", minB, a, b, th, pageAlpha, cardR, sc); });
                }
                section("各目标当前延迟", 3);
                {
                    auto netRow = [&](int idx, ImVec2 a, ImVec2 b) {
                        char vb[40]; fmtMs(vb, sizeof(vb), s_NetCur[idx]);
                        char label[96];
                        std::snprintf(label, sizeof(label), "%s %s", netNames[idx], netHosts[idx]);
                        DrawInfoRow(label, vb, a, b, th, pageAlpha, cardR, sc);
                    };
                    cy0 = placePair(cy0, ch,
                        [&](ImVec2 a, ImVec2 b) { netRow(0, a, b); },
                        [&](ImVec2 a, ImVec2 b) { netRow(1, a, b); });
                    cy0 = placePair(cy0, ch,
                        [&](ImVec2 a, ImVec2 b) { netRow(2, a, b); },
                        [&](ImVec2 a, ImVec2 b) { netRow(3, a, b); });
                }
            } else {
                section("录制", 2);
                cy0 = placePair(cy0, ch,
                    [&](ImVec2 a, ImVec2 b) {
                        if (DrawLgxSwitchCard("ot_p", "防录屏", &permeate_record, a, b, th, pageAlpha, cardR, allowHits)) {
                            permeate_record_ini = true;
                            PushNotice(permeate_record ? "防录屏已开启" : "防录屏已关闭");
                        }
                    },
                    [&](ImVec2 a, ImVec2 b) { DrawLgxSwitchCard("ot_i", "常驻胶囊", &s_IslandAlways, a, b, th, pageAlpha, cardR, allowHits); });

                cy0 = placePair(cy0, ch,
                    [&](ImVec2 a, ImVec2 b) { DrawLgxSwitchCard("ot_w", "波浪组件", &s_IslandWave, a, b, th, pageAlpha, cardR, allowHits); },
                    [&](ImVec2 a, ImVec2 b) { DrawLgxSwitchCard("ot_rd", "录屏红点", &s_IslandRecDot, a, b, th, pageAlpha, cardR, allowHits); });

                {
                    char recBtnTxt[48];
                    if (s_RecActive) {
                        int totSec = (int)s_RecElapsed;
                        std::snprintf(recBtnTxt, sizeof(recBtnTxt), "停止录屏 %02d:%02d", totSec / 60, totSec % 60);
                    } else {
                        std::snprintf(recBtnTxt, sizeof(recBtnTxt), "开始录屏");
                    }
                    if (DrawLgxButton("ot_rec", recBtnTxt,
                                      ImVec2(cx0, cy0), ImVec2(cx0 + cw, cy0 + Dp(38.0f) * sc),
                                      th, s_RecActive)) {
                        if (s_RecActive) StopScreenRecord(false);
                        else StartScreenRecord();
                    }
                    cy0 += Dp(38.0f) * sc + rg;
                }

                {
                    ImVec2 pa(cx0, cy0), pb(cx0 + cw, cy0 + Dp(30.0f) * sc);
                    DrawLgxCard(pa, pb, cardR, th);
                    float pfs = Dp(11.6f) * sc;
                    dl->AddText(ImGui::GetFont(), pfs, ImVec2(pa.x + Dp(11.0f), pa.y + (pb.y - pa.y - pfs) * 0.5f),
                                U32(th.secondary, pageAlpha), "保存位置");
                    const char* pathTxt = "/sdcard/Movies/ScreenRec";
                    ImVec2 pts = ImGui::GetFont()->CalcTextSizeA(pfs, FLT_MAX, 0.0f, pathTxt);
                    dl->AddText(ImGui::GetFont(), pfs, ImVec2(pb.x - Dp(11.0f) - pts.x, pa.y + (pb.y - pa.y - pfs) * 0.5f),
                                U32(th.content, pageAlpha), pathTxt);
                    cy0 += Dp(30.0f) * sc + rg;
                }

                {
                    auto drawAbout = [&](ImVec2 pa, ImVec2 pb) {
                        DrawLgxCard(pa, pb, cardR, th);
                        dl->AddRectFilled(ImVec2(pa.x, pa.y + Dp(12.0f) * sc),
                                          ImVec2(pa.x + Dp(3.5f) * sc, pb.y - Dp(12.0f) * sc),
                                          U32(AccentColorFor(0), pageAlpha), Dp(2.0f) * sc);
                        float tx = pa.x + Dp(15.0f) * sc;
                        float ty = pa.y + Dp(10.0f) * sc;
                        dl->AddText(ImGui::GetFont(), Dp(13.5f) * sc, ImVec2(tx, ty),
                                    U32(th.accent, pageAlpha), "关于 · 玉惠玉 Root v3.2");
                        const char* lines[] = {
                            "玉惠玉开发维护",
                            "基于开源液态玻璃组件二次开发",
                            "天才就是 1% 的灵感加 99% 的 token",
                        };
                        float ly = ty + Dp(23.0f) * sc;
                        for (const char* ln : lines) {
                            dl->AddText(ImGui::GetFont(), Dp(11.6f) * sc, ImVec2(tx, ly),
                                        U32(th.content, pageAlpha * 0.92f), ln);
                            ly += Dp(17.5f) * sc;
                        }
                    };
                    auto drawHelp = [&](ImVec2 pa, ImVec2 pb) {
                        DrawLgxCard(pa, pb, cardR, th);
                        dl->AddRectFilled(ImVec2(pa.x, pa.y + Dp(12.0f) * sc),
                                          ImVec2(pa.x + Dp(3.5f) * sc, pb.y - Dp(12.0f) * sc),
                                          U32(AccentColorFor(3), pageAlpha), Dp(2.0f) * sc);
                        float tx = pa.x + Dp(15.0f) * sc;
                        float ty = pa.y + Dp(10.0f) * sc;
                        dl->AddText(ImGui::GetFont(), Dp(12.5f) * sc, ImVec2(tx, ty),
                                    U32(th.content, pageAlpha), "单击音量键展开/收起");
                        dl->AddText(ImGui::GetFont(), Dp(11.4f) * sc, ImVec2(tx, ty + Dp(22.0f) * sc),
                                    U32(th.secondary, pageAlpha), "Root 版直接监听，第一次正常调音量");
                        dl->AddText(ImGui::GetFont(), Dp(11.4f) * sc, ImVec2(tx, ty + Dp(40.0f) * sc),
                                    U32(th.secondary, pageAlpha), "点顶部胶囊也可以展开/收起");
                    };
                    if (isLandscape) {
                        section("关于与说明", 0);
                        cy0 = placePair(cy0, Dp(86.0f) * sc, drawAbout, drawHelp);
                    } else {
                        drawAbout(ImVec2(cx0, cy0), ImVec2(cx0 + cw, cy0 + Dp(86.0f) * sc));
                        cy0 += Dp(86.0f) * sc + rg;
                        section("操作说明", 3);
                        drawHelp(ImVec2(cx0, cy0), ImVec2(cx0 + cw, cy0 + Dp(68.0f) * sc));
                        cy0 += Dp(68.0f) * sc + rg;
                    }
                }
                section("折叠信息", 4);
                {
                    auto foldBlock = [&](const char* id, const char* title, bool* open,
                                         const char* const* lines, int n) {
                        DrawFoldHeader(id, title, open, ImVec2(cx0, cy0),
                                       ImVec2(cx0 + cw, cy0 + ch), th, pageAlpha, cardR, sc);
                        cy0 += ch + rg;
                        if (*open) {
                            float bh = Dp(14.0f) * sc + n * Dp(19.0f) * sc;
                            ImVec2 pa(cx0, cy0), pb(cx0 + cw, cy0 + bh);
                            DrawLgxCard(pa, pb, cardR, th);
                            float ly = pa.y + Dp(9.0f) * sc;
                            for (int i = 0; i < n; ++i) {
                                dl->AddText(ImGui::GetFont(), Dp(11.6f) * sc,
                                            ImVec2(pa.x + Dp(14.0f) * sc, ly),
                                            U32(th.content, pageAlpha * 0.92f), lines[i]);
                                ly += Dp(19.0f) * sc;
                            }
                            cy0 += bh + rg;
                        }
                    };
                    const char* helpLines[] = {
                        "单击音量键展开/收起，点胶囊也可以",
                        "数字点行下拉选择，拖动标题区 3D 倾斜",
                        "外观页可切换深色/浅色/星月夜/罗讷河星夜",
                        "调节页可保存三套配置方案",
                    };
                    const char* verLines[] = {
                        "玉惠玉 Root v3.2 · 液态玻璃悬浮窗",
                        "网络页主测 WiFi 网关延迟",
                        "数字改下拉弹窗选择，与主题下拉同款玻璃列表",
                    };
                    const char* tipLines[] = {
                        "个性页可改胶囊显示时间/刷新率/电量",
                        "工具页有秒表和倒计时",
                        "数据页可看刷新率历史和设备状态",
                    };
                    foldBlock("help", "操作说明", &s_FoldHelp, helpLines, 4);
                    foldBlock("ver", "版本信息", &s_FoldVersion, verLines, 3);
                    foldBlock("tips", "使用小贴士", &s_FoldTips, tipLines, 3);
                }
            }

            float extraBotPad = Dp(12.0f) * sc;
            float totalContentH = (cy0 - contentStartY) + extraBotPad;
            s_MaxScroll[s_ActiveTab] = std::max(0.0f, totalContentH - viewH);

            dl->PopClipRect();
            // ===== 竖屏底部操作栏（横屏在左栏） =====
            if (!isLandscape) {
                float fh = Dp(42.0f) * sc;
                float fy = mb.y - Dp(50.0f) * sc;
                float fx0 = ma.x + Dp(16.0f) * sc;
                float fw = (mb.x - ma.x) - Dp(32.0f) * sc;
                float bw = (fw - Dp(10.0f) * sc) * 0.5f;
                dl->AddLine(ImVec2(ma.x + Dp(16.0f) * sc, fy - Dp(7.0f) * sc),
                            ImVec2(mb.x - Dp(16.0f) * sc, fy - Dp(7.0f) * sc),
                            IM_COL32(255, 255, 255, (int)(30 * visualAlpha)), 1.0f);
                if (DrawLgxButton("ft_hide", "隐藏悬浮窗", ImVec2(fx0, fy), ImVec2(fx0 + bw, fy + fh), th)) {
                    s_WinVisible = false;
                    PushNotice("悬浮窗已隐藏");
                }
                if (DrawLgxButton("ft_exit", "退出程序", ImVec2(fx0 + bw + Dp(10.0f) * sc, fy),
                                  ImVec2(fx0 + fw, fy + fh), th, true)) {
                    StopScreenRecord(true);
                    SaveConfigNow(); if (main_thread_flag) *main_thread_flag = false;
                }
            }

            // ============ 3. 右侧参数栏（新界面已停用）============
            if (rightP > 0.01f) {
                ImVec2 ra(mb.x + rGap * sc, wp.y);
                ImVec2 rb(wp.x + ws.x, wp.y + ws.y);
                dl->PushClipRect(ra, rb, true);
                DrawLgxRailPanel(ra, rb, outerR, visualAlpha * rightP, th);
                AddTextCentered(dl, ra, ImVec2(ra.x + fullRW * sc, ra.y + Dp(36.0f) * sc),
                                U32(th.content, visualAlpha * rightP), "参数调节", Dp(13.8f) * sc);

                float rx = ra.x + Dp(12.0f) * sc;
                float rw = (fullRW - Dp(24.0f)) * sc;
                float ry = ra.y + Dp(48.0f) * sc;
                char buf[32];

                float br = (float)s_BlurRadius;
                std::snprintf(buf, sizeof(buf), "%d", s_BlurRadius);
                DrawLgxSlider("r_br", "模糊半径", buf, &br, 20.0f, 240.0f, 10.0f, ImVec2(rx, ry), rw, th, visualAlpha * rightP);
                s_BlurRadius = (int)br;
                ry += Dp(56.0f) * sc;

                std::snprintf(buf, sizeof(buf), "%.0f", s_WinCornerDp);
                DrawLgxSlider("r_cr", "窗口圆角", buf, &s_WinCornerDp, 10.0f, 40.0f, 5.0f, ImVec2(rx, ry), rw, th, visualAlpha * rightP);
                ry += Dp(56.0f) * sc;


                std::snprintf(buf, sizeof(buf), "%.0f%%", s_IslandScale * 100.0f);
                DrawLgxSlider("r_is", "灵动岛大小", buf, &s_IslandScale, 0.70f, 1.45f, 0.05f, ImVec2(rx, ry), rw, th, visualAlpha * rightP);
                dl->PopClipRect();
            }

            // 原生 lgx::PopMenu 液态玻璃下拉弹层绘制（在宿主顶层）
            if (drewTheme || s_MenuTheme.isOpen()) {
                s_MenuTheme.drawOverlay();
                if (s_MenuTheme.activated >= 0 && s_MenuTheme.activated <= 3) {
                    SetThemeIdx(s_MenuTheme.activated);
                    s_MenuTheme.cursorRow = s_ThemeIdx;
                    ReapplyGlassTheme(); MarkCfgDirty();
                    char msg[64]; std::snprintf(msg, sizeof(msg), "主题:%s", ThemeName(s_ThemeIdx));
                    PushNotice(msg);
                }
            }
            if (drewAccent || s_MenuAccent.isOpen()) {
                s_MenuAccent.drawOverlay();
                if (s_MenuAccent.activated >= 0 && s_MenuAccent.activated < 8) {
                    s_AccentIdx = s_MenuAccent.activated;
                    s_MenuAccent.cursorRow = s_AccentIdx; MarkCfgDirty();
                    char msg[64];
                    std::snprintf(msg, sizeof(msg), "配色:%s", AccentName(s_AccentIdx));
                    PushNotice(msg);
                }
            }
            if (drewNav || s_MenuNav.isOpen()) {
                s_MenuNav.drawOverlay();
                if (s_MenuNav.activated == 0) {
                    s_TabLayout = 0; s_MenuNav.cursorRow = 0; MarkCfgDirty(); PushNotice("导航栏:侧边竖栏");
                } else if (s_MenuNav.activated == 1) {
                    s_TabLayout = 1; s_MenuNav.cursorRow = 1; MarkCfgDirty(); PushNotice("导航栏:底部横栏");
                }
            }
            if (drew3D || s_Menu3D.isOpen()) {
                s_Menu3D.drawOverlay();
                if (s_Menu3D.activated >= 0 && s_Menu3D.activated <= 2) {
                    s_3DMode = s_Menu3D.activated;
                    s_Menu3D.cursorRow = s_3DMode;
                    if (s_3DMode == 0) { s_3DTargetYaw = 0.0f; s_3DTargetPitch = 0.0f; }
                    MarkCfgDirty();
                    char msg[64];
                    std::snprintf(msg, sizeof(msg), "3D模式:%s", Mode3DName(s_3DMode));
                    PushNotice(msg);
                }
            }
            if (drew3DReset || s_Menu3DReset.isOpen()) {
                s_Menu3DReset.drawOverlay();
                if (s_Menu3DReset.activated >= 0 && s_Menu3DReset.activated <= 2) {
                    s_3DResetMode = s_Menu3DReset.activated;
                    s_Menu3DReset.cursorRow = s_3DResetMode;
                    s_3DIdleTimer = 0.0f;
                    MarkCfgDirty();
                    char msg[64];
                    std::snprintf(msg, sizeof(msg), "3D复原:%s", Reset3DName(s_3DResetMode));
                    PushNotice(msg);
                }
            }
            DrawNumberDropdownOverlay();
        }

        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);

        // ============ 4. 独立悬浮底部 lgx::TabStrip（加四周安全留白，绝不截断！）============
        if (showBottomBar && openClamped > 0.25f) {
            float pad = Dp(20.0f);
            ImGui::SetNextWindowPos(ImVec2(bBarPos.x - pad, bBarPos.y - pad), ImGuiCond_Always);
            ImGui::SetNextWindowSize(ImVec2(bBarSize.x + pad * 2.0f, bBarSize.y + pad * 2.0f), ImGuiCond_Always);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
            ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
            ImGui::Begin("##floating_tab_win", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
            ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
            const int vtxStartTab = ImGui::GetWindowDrawList()->VtxBuffer.Size;

            s_BottomTabs.titles[0]   = "总览";
            s_BottomTabs.titles[1]   = "外观";
            s_BottomTabs.titles[2]   = "调节";
            s_BottomTabs.titles[3]   = "更多";
            s_BottomTabs.painters[0] = LgxIconHome;
            s_BottomTabs.painters[1] = LgxIconSun;
            s_BottomTabs.painters[2] = LgxIconSliders;
            s_BottomTabs.painters[3] = LgxIconGrid;
            s_BottomTabs.tabCount    = 4;
            s_BottomTabs.iconSizeDp = 28.0f;
            s_BottomTabs.labelSizeDp = 15.0f;
            s_BottomTabs.accentColor = AccentArgb();
            if (s_BottomTabs.activeIndex != s_ActiveTab && !s_BottomTabs.changed) {
                s_BottomTabs.select(s_ActiveTab, true);
            }
            s_BottomTabs.draw(lgx::Box(bBarPos.x, bBarPos.y, bBarPos.x + bBarSize.x, bBarPos.y + bBarSize.y));
            if (s_BottomTabs.changed) {
                s_ActiveTab = s_BottomTabs.activeIndex;
                s_ScrollActive = false;
                s_ScrollIsDragging = false;
                s_ScrollVel = 0.0f;
                s_MenuTheme.setOpen(false, false);
                s_MenuAccent.setOpen(false, false);
                s_MenuNav.setOpen(false, false);
    s_Menu3D.setOpen(false, false);
    s_Menu3DReset.setOpen(false, false);
                CloseNumberMenu();
                s_PageAnimSpring.val = 0.0f;
                s_PageAnimSpring.vel = 0.0f;
            }

            ImGui::End();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar(2);
        }
    }

#ifdef NOROOT_BUILD
    g_nrMenuVisible = s_WinVisible;
    if (drawWindow) {
        g_nrMenuX = blurX;
        g_nrMenuY = blurY;
        g_nrMenuW = blurW;
        g_nrMenuH = blurH;
    } else {
        g_nrMenuW = 0.0f;
        g_nrMenuH = 0.0f;
    }
    if (drawWindow) {
        int dynBoost = s_DynamicBlur ? (int)(std::min(60.0f, s_MotionSpeed * 22.0f) / 20.0f) * 20 : 0;  // 量化：半径每帧变会触发全图模糊重算，展开就卡
        g_nrBlurActive   = s_BlurEnabled;
        g_nrBlurX        = blurX;
        g_nrBlurY        = blurY;
        g_nrBlurW        = blurW;
        g_nrBlurH        = blurH;
        g_nrBlurR        = Dp(s_WinCornerDp) * std::clamp(openEase, 0.30f, 1.0f);
        g_nrBlurLight    = s_Light;
        g_nrBlurRadius   = std::clamp(s_BlurRadius + dynBoost, 20, 250);
        g_nrGlassOpacity = s_GlassOpacity;
    } else {
        g_nrBlurActive = false;
    }
#endif
    if (g_Blurred) {
        if (drawWindow && s_BlurEnabled) {
            int dynBoost = s_DynamicBlur ? (int)(std::min(60.0f, s_MotionSpeed * 22.0f) / 20.0f) * 20 : 0;  // 量化：半径每帧变会触发全图模糊重算，展开就卡
            int effBlur  = std::clamp(s_BlurRadius + dynBoost, 20, 250);
            float effR   = Dp(s_WinCornerDp) * std::clamp(openEase, 0.30f, 1.0f);
            g_Blurred->UpdateBlurWindow(ImVec2(blurX, blurY), ImVec2(blurW, blurH),
                                        effR, true, effBlur);
        } else if (s_WarmupFrames >= 2) {
            g_Blurred->UpdateBlurWindow(ImVec2(0, 0), ImVec2(0, 0), 0.0f, false, 0);
        }
    }

    My_Vector2 obsPos[2], obsSize[2];
    int obsCount = 0;
    if (drawWindow) {
        obsPos[obsCount]  = {blurX, blurY};
        obsSize[obsCount] = {blurW, blurH};
        obsCount++;
    }
    float safeTop = isLandscape ? Dp(26.0f) : Dp(42.0f);
    obsPos[obsCount]  = {(realW - s_IslandCurW) * 0.5f, safeTop};
    obsSize[obsCount] = {s_IslandCurW, s_IslandCurH + Dp(20.0f)};
    obsCount++;
    if (drawWindow) {
        ImGui::GetForegroundDrawList()->AddCallback(m3d::EndCb, nullptr);
        ImGui::GetForegroundDrawList()->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
    }
    DrawDynamicIsland(realW, isLandscape, th, dt);
    Touch::SetTouchObstacle(obsPos, obsSize, obsCount);
}
