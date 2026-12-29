// root_services.cpp — 玉惠玉玻璃 Root 版守护进程服务层
// 免 Root 版这些数据由 Java 喂给界面；Root 版守护进程自己采：
//  1) 音量键：直接读 /dev/input，独占音量键设备 + uinput 回注。
//     单击任意音量键（短按松开）切换悬浮窗展开/收起，不调音量；
//     按住超过 400ms 才回注按下开始调音量，继续按住由系统连续调，松开回注抬起。
//     取舍：单击让给悬浮窗，调音量改长按。
//     若音量键与触摸屏同一设备（已被 Touch 独占），TouchHelperA 把按键转到这里。
//  2) 网络延迟/WiFi：网关（/proc/net/route）ping+TCP，服务器/阿里DNS/Cloudflare TCP 计时。
//  3) 屏幕刷新率：dumpsys display 解析当前 mode，失败则用实测帧率吸附 60/90/120。
//  4) 陀螺仪：NDK ASensorManager 游戏旋转矢量，算法与免 Root Java 版一致。
#include <android/log.h>
#include <android/sensor.h>
#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <mutex>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <netdb.h>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <thread>
#include <unistd.h>
#include <vector>
#include "root_status.h"

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "YUHUIYU_ROOT", __VA_ARGS__)

extern "C" {
    extern float g_nrGyroYaw, g_nrGyroPitch;
    extern float g_nrRealFps;
    void noroot_set_net_sample(int target, float ms, int netType);
    void noroot_set_wifi_info(const char* ssid, const char* gateway, int rssi, int linkMbps, int freqMhz);
    void noroot_set_screen_rate(float curHz, float maxHz);
}

static double NowMs() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}
static std::string RunCapture(const char* cmd) {
    std::string out;
    FILE* p = popen(cmd, "r");
    if (!p) return out;
    char buf[1024];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), p)) > 0) {
        out.append(buf, n);
        if (out.size() > 262144) break;
    }
    pclose(p);
    return out;
}

// ================= 音量键 =================
static std::atomic<int> g_togglePending{0};
extern "C" int root_volume_take_toggle() { return g_togglePending.exchange(0); }

static int g_uinputFd = -1;
static bool g_uinputOk = false;

static void InjectKey(int code, int value) {
    if (g_uinputOk && g_uinputFd >= 0) {
        struct input_event ev[2]{};
        ev[0].type = EV_KEY; ev[0].code = (uint16_t)code; ev[0].value = value;
        ev[1].type = EV_SYN; ev[1].code = SYN_REPORT; ev[1].value = 0;
        if (write(g_uinputFd, ev, sizeof(ev)) == (ssize_t)sizeof(ev)) return;
    }
    // uinput 不可用兜底：input 命令调音量（只在按下时发，长按重复不走这里避免刷进程）
    if (value == 1) {
        char cmd[96];
        std::snprintf(cmd, sizeof(cmd), "input keyevent %d >/dev/null 2>&1 &",
                      code == KEY_VOLUMEUP ? 24 : 25);
        (void)system(cmd);
    }
}

static bool InitUinputKeys() {
    g_uinputFd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (g_uinputFd < 0) return false;
    ioctl(g_uinputFd, UI_SET_EVBIT, EV_KEY);
    ioctl(g_uinputFd, UI_SET_KEYBIT, KEY_VOLUMEUP);
    ioctl(g_uinputFd, UI_SET_KEYBIT, KEY_VOLUMEDOWN);
    ioctl(g_uinputFd, UI_SET_EVBIT, EV_SYN);
    struct uinput_user_dev ui{};
    std::snprintf(ui.name, sizeof(ui.name), "yuhuiyu-volume-keys");
    ui.id.bustype = BUS_VIRTUAL;
    ui.id.vendor = 0x1;
    ui.id.product = 0x1;
    ui.id.version = 1;
    if (write(g_uinputFd, &ui, sizeof(ui)) < 0) return false;
    if (ioctl(g_uinputFd, UI_DEV_CREATE) < 0) return false;
    g_uinputOk = true;
    return true;
}

// 单击状态机：任意音量键短按松开（<400ms）切换悬浮窗，不调音量；
// 按住 >=400ms 判定长按，回注按下开始调音量（uinput 按住不放，系统自动连续调），
// 松开回注抬起。单击让给悬浮窗，调音量改长按。
static constexpr int kLongPressMs = 400;
static std::mutex s_volMutex;
static bool s_keyDown[2] = {false, false};       // 0=音量+ 1=音量-
static bool s_longInjected[2] = {false, false};  // 已按长按回注按下
static unsigned s_keyGen[2] = {0, 0};            // 每次按下递增，作废旧计时线程

// 长按计时线程：按下后等 400ms，还按着就回注按下调音量
static void VolumeLongPressTimer(int code, int idx, unsigned gen) {
    usleep(kLongPressMs * 1000);
    {
        std::lock_guard<std::mutex> lk(s_volMutex);
        if (!s_keyDown[idx] || s_keyGen[idx] != gen || s_longInjected[idx]) return;
        s_longInjected[idx] = true;
        InjectKey(code, 1); // 长按成立：开始调音量，按住不放系统连续调
        LOGI("volume long-press -> adjust volume");
    }
    if (g_uinputOk) return;
    // uinput 不可用兜底：input keyevent 只能一格一格发，按住期间每 150ms 补一格
    for (;;) {
        usleep(150 * 1000);
        std::lock_guard<std::mutex> lk(s_volMutex);
        if (!s_keyDown[idx] || s_keyGen[idx] != gen || !s_longInjected[idx]) return;
        InjectKey(code, 1);
    }
}

extern "C" void root_volume_on_key(int code, int value) {
    if (code != KEY_VOLUMEUP && code != KEY_VOLUMEDOWN) return;
    int idx = (code == KEY_VOLUMEDOWN) ? 1 : 0;
    std::lock_guard<std::mutex> lk(s_volMutex);
    if (value == 1) { // down：先不回注，等松开（单击）或长按判定
        if (s_keyDown[idx]) return;
        s_keyDown[idx] = true;
        s_longInjected[idx] = false;
        unsigned gen = ++s_keyGen[idx];
        std::thread(VolumeLongPressTimer, code, idx, gen).detach();
    } else if (value == 2) { // 长按重复（部分驱动会发）
        if (!s_keyDown[idx]) return;
        if (!s_longInjected[idx]) {
            // 重复先到：直接判定长按，只回注按下（这一格），不叠加重复
            s_longInjected[idx] = true;
            InjectKey(code, 1);
            LOGI("volume repeat -> long-press adjust volume");
        } else {
            InjectKey(code, 2);
        }
    } else if (value == 0) { // up
        if (!s_keyDown[idx]) return;
        s_keyDown[idx] = false;
        s_keyGen[idx]++; // 作废长按计时
        if (s_longInjected[idx]) {
            s_longInjected[idx] = false;
            InjectKey(code, 0); // 长按结束，停止调音量，不切换悬浮窗
        } else {
            g_togglePending.fetch_add(1); // 单击：切换悬浮窗，不调音量
            LOGI("volume single-tap -> toggle menu");
        }
    }
}

static bool DeviceHasVolumeKeys(int fd) {
    unsigned long bits[(KEY_MAX / (sizeof(long) * 8)) + 1] = {0};
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(bits)), bits) < 0) return false;
    auto has = [&](int code) {
        return (bits[code / (sizeof(long) * 8)] >> (code % (sizeof(long) * 8))) & 1UL;
    };
    return has(KEY_VOLUMEUP) || has(KEY_VOLUMEDOWN);
}
static bool DeviceIsTouch(int fd) {
    unsigned long bits[(ABS_MAX / (sizeof(long) * 8)) + 1] = {0};
    if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(bits)), bits) < 0) return false;
    auto has = [&](int code) {
        return (bits[code / (sizeof(long) * 8)] >> (code % (sizeof(long) * 8))) & 1UL;
    };
    return has(ABS_MT_POSITION_X) && has(ABS_MT_POSITION_Y);
}

static void VolumeThread() {
    // Touch::Init 在 root_services_start 前已同步独占触摸屏，不用再等 300ms
    InitUinputKeys();
    std::vector<int> fds;
    DIR* dir = opendir("/dev/input");
    if (!dir) {
        std::snprintf(rootstat::volume, sizeof(rootstat::volume), "打不开/dev/input");
        rootstat::logf("volume: cannot open /dev/input");
        rootstat::write();
        return;
    }
    struct dirent* ent;
    while ((ent = readdir(dir)) != nullptr) {
        if (std::strncmp(ent->d_name, "event", 5) != 0) continue;
        char path[128];
        std::snprintf(path, sizeof(path), "/dev/input/%s", ent->d_name);
        int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        if (!DeviceHasVolumeKeys(fd)) { close(fd); continue; }
        if (DeviceIsTouch(fd)) {
            // 与触摸同设备：已被 Touch 独占，按键由 TouchHelperA 转发到 root_volume_on_key
            std::snprintf(rootstat::volume, sizeof(rootstat::volume),
                          "音量键在触摸设备%s,经Touch转发", path);
            rootstat::logf("volume keys on touch device %s, via TouchHelper", path);
            rootstat::write();
            close(fd);
            continue;
        }
        if (ioctl(fd, EVIOCGRAB, 1) < 0) {
            std::snprintf(rootstat::volume, sizeof(rootstat::volume),
                          "独占%s失败 errno=%d", path, errno);
            rootstat::logf("volume: grab %s failed errno=%d", path, errno);
            rootstat::write();
            close(fd);
            continue;
        }
        char name[128] = {0};
        ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
        std::snprintf(rootstat::volume, sizeof(rootstat::volume),
                      "已独占%s(%s) uinput=%d", path, name, g_uinputOk ? 1 : 0);
        rootstat::logf("volume: grabbed %s (%s) uinput=%d", path, name, g_uinputOk ? 1 : 0);
        rootstat::write();
        fds.push_back(fd);
    }
    closedir(dir);
    if (fds.empty()) {
        if (std::strstr(rootstat::volume, "未扫描"))
            std::snprintf(rootstat::volume, sizeof(rootstat::volume), "没找到音量键设备");
        rootstat::logf("volume: no standalone volume device (%s)", rootstat::volume);
        rootstat::write();
        return;
    }
    for (;;) {
        fd_set rf;
        FD_ZERO(&rf);
        int mx = -1;
        for (int fd : fds) { FD_SET(fd, &rf); mx = std::max(mx, fd); }
        struct timeval tv{1, 0};
        int r = select(mx + 1, &rf, nullptr, nullptr, &tv);
        if (r <= 0) continue;
        for (int fd : fds) {
            if (!FD_ISSET(fd, &rf)) continue;
            struct input_event evs[32];
            ssize_t n = read(fd, evs, sizeof(evs));
            if (n <= 0) continue;
            size_t cnt = (size_t)n / sizeof(struct input_event);
            for (size_t i = 0; i < cnt; ++i) {
                if (evs[i].type == EV_KEY) root_volume_on_key(evs[i].code, evs[i].value);
            }
        }
    }
}

// ================= 网络 / WiFi =================
struct RouteInfo { std::string gateway; std::string iface; int netType = 4; };
static RouteInfo ReadDefaultRoute() {
    RouteInfo ri;
    FILE* f = std::fopen("/proc/net/route", "r");
    if (!f) return ri;
    char line[512];
    bool first = true;
    while (std::fgets(line, sizeof(line), f)) {
        if (first) { first = false; continue; }
        char iface[64] = {0}, dest[32] = {0}, gw[32] = {0};
        unsigned flags = 0;
        if (std::sscanf(line, "%63s %31s %31s %x", iface, dest, gw, &flags) != 4) continue;
        if (std::strcmp(dest, "00000000") != 0) continue;
        unsigned long g = std::strtoul(gw, nullptr, 16);
        struct in_addr a{};
        a.s_addr = (in_addr_t)g;
        ri.gateway = inet_ntoa(a);
        ri.iface = iface;
        if (std::strncmp(iface, "wlan", 4) == 0) ri.netType = 1;
        else if (std::strncmp(iface, "rmnet", 5) == 0 || std::strncmp(iface, "ccmni", 5) == 0) ri.netType = 2;
        else if (std::strncmp(iface, "eth", 3) == 0) ri.netType = 3;
        else ri.netType = 1;
        break;
    }
    std::fclose(f);
    return ri;
}

static float TcpMs(const char* host, int port, int timeoutMs) {
    struct addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    char portStr[16];
    std::snprintf(portStr, sizeof(portStr), "%d", port);
    if (getaddrinfo(host, portStr, &hints, &res) != 0 || !res) return -1.0f;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { freeaddrinfo(res); return -1.0f; }
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    double t0 = NowMs();
    int rc = connect(fd, res->ai_addr, res->ai_addrlen);
    float ms = -1.0f;
    if (rc == 0) {
        ms = (float)(NowMs() - t0);
    } else if (errno == EINPROGRESS) {
        fd_set wf;
        FD_ZERO(&wf);
        FD_SET(fd, &wf);
        struct timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
        if (select(fd + 1, nullptr, &wf, nullptr, &tv) > 0) {
            int err = 0;
            socklen_t len = sizeof(err);
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
            // RST(ECONNREFUSED) 也说明往返通了，网关端口关闭时用这个估延迟
            if (err == 0 || err == ECONNREFUSED) ms = (float)(NowMs() - t0);
        }
    }
    close(fd);
    freeaddrinfo(res);
    if (ms >= 0 && ms < 0.1f) ms = 0.1f;
    return ms;
}

static float PingMs(const char* host) {
    char cmd[160];
    std::snprintf(cmd, sizeof(cmd), "/system/bin/ping -c 1 -W 1 %s 2>/dev/null", host);
    std::string out = RunCapture(cmd);
    const char* p = std::strstr(out.c_str(), "time=");
    if (!p) p = std::strstr(out.c_str(), "time<");
    if (!p) return -1.0f;
    return (float)std::atof(p + 5);
}

static void GatherWifi(const RouteInfo& ri) {
    std::string ssid;
    int rssi = 0, linkMbps = 0, freqMhz = 0;
    // /proc/net/wireless: wlan0 信号电平
    if (FILE* f = std::fopen("/proc/net/wireless", "r")) {
        char line[512];
        while (std::fgets(line, sizeof(line), f)) {
            if (std::strstr(line, "wlan")) {
                char iface[64]; int status; double link, level;
                if (std::sscanf(line, "%63s %d %lf. %lf.", iface, &status, &link, &level) >= 4)
                    rssi = (int)level;
            }
        }
        std::fclose(f);
    }
    // cmd wifi status（root 可读 SSID/RSSI/速率/频段，格式随系统版本尽力解析）
    std::string st = RunCapture("cmd wifi status 2>/dev/null");
    auto grabAfter = [&](const char* key) -> std::string {
        size_t pos = st.find(key);
        if (pos == std::string::npos) return "";
        pos += std::strlen(key);
        size_t end = st.find_first_of(",\n", pos);
        std::string v = st.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
        size_t b = v.find_first_not_of(" \t\"");
        size_t e = v.find_last_not_of(" \t\"");
        return (b == std::string::npos) ? "" : v.substr(b, e - b + 1);
    };
    ssid = grabAfter("SSID:");
    if (ssid == "<unknown ssid>") ssid.clear();
    std::string r = grabAfter("RSSI:");
    if (!r.empty() && rssi == 0) rssi = std::atoi(r.c_str());
    std::string lk = grabAfter("Link speed:");
    if (!lk.empty()) linkMbps = std::atoi(lk.c_str());
    std::string fq = grabAfter("Frequency:");
    if (!fq.empty()) freqMhz = std::atoi(fq.c_str());
    noroot_set_wifi_info(ssid.c_str(), ri.gateway.c_str(), rssi, linkMbps, freqMhz);
}

static void NetThread() {
    static const char* kHosts[3] = {"ccovo.xyz", "223.5.5.5", "1.1.1.1"};
    static const int kPorts[3] = {443, 53, 443};
    int tick = 0;
    for (;;) {
        double cycleStart = NowMs();
        RouteInfo ri = ReadDefaultRoute();
        if ((tick++ % 5) == 0) GatherWifi(ri);
        float gwMs = -1.0f;
        if (!ri.gateway.empty()) {
            gwMs = PingMs(ri.gateway.c_str());
            if (gwMs < 0) {
                for (int port : {80, 53, 443}) {
                    gwMs = TcpMs(ri.gateway.c_str(), port, 350);
                    if (gwMs >= 0) break;
                }
            }
        }
        noroot_set_net_sample(0, gwMs, ri.netType);
        for (int i = 0; i < 3; ++i) {
            float ms = TcpMs(kHosts[i], kPorts[i], 700);
            noroot_set_net_sample(i + 1, ms, ri.netType);
        }
        double elapsed = NowMs() - cycleStart;
        if (elapsed < 1000.0) usleep((useconds_t)((1000.0 - elapsed) * 1000.0));
    }
}

// ================= 屏幕刷新率 =================
static void ScreenRateThread() {
    for (;;) {
        float cur = 0, mx = 0;
        std::string out = RunCapture("dumpsys display 2>/dev/null | grep -E 'refreshRate|activeModeId' | head -40");
        // DisplayDeviceInfo 里 refreshRate=当前；modes 里取最大
        size_t pos = 0;
        while (true) {
            pos = out.find("refreshRate=", pos);
            if (pos == std::string::npos) break;
            float v = (float)std::atof(out.c_str() + pos + 12);
            if (v > 30 && v < 300) {
                if (cur == 0) cur = v;
                mx = std::max(mx, v);
            }
            pos += 12;
        }
        if (cur <= 0) {
            // 兜底：实测帧率吸附到常见档位
            float fps = g_nrRealFps;
            if (fps > 100) cur = 120;
            else if (fps > 75) cur = 90;
            else if (fps > 40) cur = 60;
            mx = std::max(mx, cur);
        }
        if (cur > 0) noroot_set_screen_rate(cur, mx > 0 ? mx : cur);
        sleep(2);
    }
}

// ================= 陀螺仪 =================
static void GyroThread() {
    ASensorManager* mgr = ASensorManager_getInstance();
    if (!mgr) return;
    const ASensor* sensor = ASensorManager_getDefaultSensor(mgr, ASENSOR_TYPE_GAME_ROTATION_VECTOR);
    if (!sensor) sensor = ASensorManager_getDefaultSensor(mgr, ASENSOR_TYPE_ROTATION_VECTOR);
    if (!sensor) sensor = ASensorManager_getDefaultSensor(mgr, ASENSOR_TYPE_ACCELEROMETER);
    if (!sensor) { LOGI("gyro: no sensor"); return; }
    ALooper* looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
    ASensorEventQueue* queue = ASensorManager_createEventQueue(mgr, looper, 1, nullptr, nullptr);
    if (!queue) return;
    ASensorEventQueue_enableSensor(queue, sensor);
    ASensorEventQueue_setEventRate(queue, sensor, 8000); // 125Hz
    int type = ASensor_getType(sensor);
    bool hasBase = false;
    float baseYaw = 0, basePitch = 0;
    for (;;) {
        ALooper_pollOnce(1000, nullptr, nullptr, nullptr);
        ASensorEvent ev;
        while (ASensorEventQueue_getEvents(queue, &ev, 1) > 0) {
            float rawYaw = 0, rawPitch = 0;
            if (type == ASENSOR_TYPE_GAME_ROTATION_VECTOR || type == ASENSOR_TYPE_ROTATION_VECTOR) {
                float x = ev.data[0], y = ev.data[1], z = ev.data[2];
                float w = (ev.data[3] != 0) ? ev.data[3]
                        : std::sqrt(std::max(0.0f, 1.0f - x * x - y * y - z * z));
                // 旋转矩阵（与 Android getRotationMatrixFromVector 一致）
                float R[9];
                R[0] = 1 - 2 * (y * y + z * z); R[1] = 2 * (x * y - z * w); R[2] = 2 * (x * z + y * w);
                R[3] = 2 * (x * y + z * w);     R[4] = 1 - 2 * (x * x + z * z); R[5] = 2 * (y * z - x * w);
                R[6] = 2 * (x * z - y * w);     R[7] = 2 * (y * z + x * w);     R[8] = 1 - 2 * (x * x + y * y);
                // getOrientation: pitch=asin(-R[7]), roll=atan2(-R[6], R[8])
                rawPitch = std::asin(std::clamp(-R[7], -1.0f, 1.0f));
                rawYaw = std::atan2(-R[6], R[8]);
            } else {
                rawYaw = std::clamp(ev.data[0] / 9.81f, -1.0f, 1.0f) * 0.45f;
                rawPitch = std::clamp((ev.data[1] - 4.5f) / 9.81f, -1.0f, 1.0f) * 0.35f;
            }
            if (!hasBase) { baseYaw = rawYaw; basePitch = rawPitch; hasBase = true; }
            float dYaw = rawYaw - baseYaw;
            // 角度跨 ±π 时折回，避免突然跳变
            while (dYaw > 3.14159265f) dYaw -= 6.2831853f;
            while (dYaw < -3.14159265f) dYaw += 6.2831853f;
            float tYaw = dYaw * 0.85f;
            float tPitch = (rawPitch - basePitch) * 0.85f;
            // 小角度死区去抖 + 低通平滑，手持微抖不让面板乱晃
            if (std::fabs(tYaw) < 0.012f) tYaw = 0.0f;
            if (std::fabs(tPitch) < 0.012f) tPitch = 0.0f;
            g_nrGyroYaw += (tYaw - g_nrGyroYaw) * 0.35f;
            g_nrGyroPitch += (tPitch - g_nrGyroPitch) * 0.35f;
        }
    }
}

extern "C" void root_services_start() {
    std::thread(VolumeThread).detach();
    std::thread(NetThread).detach();
    std::thread(ScreenRateThread).detach();
    std::thread(GyroThread).detach();
    LOGI("root services started");
}
