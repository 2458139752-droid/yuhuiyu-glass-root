// root_status.h — Root 守护进程自检状态：写 /data/local/tmp/yuhuiyu_root.status
// 主页读这个文件显示真实状态（进程阶段/画布/帧数/音量设备），不再靠猜。
#pragma once
#include <android/log.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

namespace rootstat {
inline char stage[160] = "boot";
inline char volume[256] = "音量键设备未扫描";
inline long long frames = 0;
inline int dispW = 0, dispH = 0, orient = -1;
inline int toggles = 0;
inline int windowOk = 0;

inline void write() {
    const char* tmp = "/data/local/tmp/yuhuiyu_root.status.tmp";
    FILE* f = std::fopen(tmp, "w");
    if (!f) return;
    std::fprintf(f, "pid=%d\nstage=%s\ndisplay=%dx%d orient=%d window=%d\nframes=%lld\nvolume=%s\ntoggles=%d\n",
                 (int)getpid(), stage, dispW, dispH, orient, windowOk, frames, volume, toggles);
    std::fclose(f);
    std::rename(tmp, "/data/local/tmp/yuhuiyu_root.status");
    chmod("/data/local/tmp/yuhuiyu_root.status", 0644);
}

inline void setStage(const char* s) {
    std::snprintf(stage, sizeof(stage), "%s", s);
    std::fprintf(stderr, "[yuhuiyu_root] stage=%s pid=%d\n", stage, (int)getpid());
    std::fflush(stderr);
    __android_log_print(ANDROID_LOG_INFO, "YUHUIYU_ROOT", "stage=%s", stage);
    write();
}

inline void logf(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    std::fprintf(stderr, "[yuhuiyu_root] %s\n", buf);
    std::fflush(stderr);
    __android_log_print(ANDROID_LOG_INFO, "YUHUIYU_ROOT", "%s", buf);
}
} // namespace rootstat
