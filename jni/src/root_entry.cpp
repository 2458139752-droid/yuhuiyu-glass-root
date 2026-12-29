// root_entry.cpp — 玉惠玉玻璃 Root 版入口层
// 界面代码与免 Root v3.2 同一份 draw_Gui.cpp（NOROOT_BUILD 路径），
// 本文件在 Root 守护进程里提供它需要的背景渲染与数据喂入：
// 全屏壁纸双层渲染/双通道模糊/星月夜（整段搬自 jni_entry.cpp）、
// 纹理加载。网络/WiFi/刷新率/陀螺仪/音量键在 root_services.cpp。
#include <GLES3/gl3.h>
#include <android/log.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <unistd.h>

#include "draw.h"
#include "Android_draw/glasmio_glass.h"
#include "glass/GlassBackend.h"
#include "ytbl/GlassUI.h"
#include "font.h"
#include "native_surface/Blurred.h"
#include "stb_image.h"
#include "picture/menu_bg_data.h"
#include "picture/starry_bg_data.h"
#include "picture/rhone_bg_data.h"

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "YUHUIYU_ROOT", __VA_ARGS__)

// draw_Gui.cpp (NOROOT_BUILD) 导出的共享状态
extern "C" {
    extern bool  g_nrMenuVisible;
    extern float g_nrMenuX, g_nrMenuY, g_nrMenuW, g_nrMenuH;
    extern float g_nrBlurR;
    extern int   g_nrBlurRadius;
    extern bool  g_nrBlurLight;
    extern int   g_nrBgMode;
    extern int   g_nrThemeIdx;
    extern float g_nr3DDist, g_nr3DFocal;
    extern float g_nrRealFps;
    float g_nrGyroYaw   = 0.0f;
    float g_nrGyroPitch = 0.0f;
    void noroot_toggle_menu();
    void noroot_set_menu_visible(bool v);
    void noroot_set_net_sample(int target, float ms, int netType);
    void noroot_set_wifi_info(const char* ssid, const char* gateway, int rssi, int linkMbps, int freqMhz);
    void noroot_set_screen_rate(float curHz, float maxHz);
    void noroot_push_notice(const char* text);
}
extern void ResetAvatarTexture();

// 画布尺寸（正方形 max_dim，与 Root 原版一致）；方向看 displayInfo
static int g_width = 1080;
static int g_height = 2400;
extern "C" void root_bg_set_canvas(int w, int h) { if (w>0) g_width=w; if (h>0) g_height=h; }
extern "C" void root_bg_destroy() ; // defined below after DestroyBgRenderer

extern "C" TextureInfo noroot_load_texture_mem(void* data, int size) {
    TextureInfo info = {0};
    if (!data || size <= 0) return info;
    int w = 0, h = 0, ch = 0;
    unsigned char* px = stbi_load_from_memory(reinterpret_cast<const unsigned char*>(data), size, &w, &h, &ch, 4);
    if (!px || w <= 0 || h <= 0) {
        if (px) stbi_image_free(px);
        return info;
    }
    GLint prevTex = 0, prevAlign = 4;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevAlign);

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);

    glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlign);
    glBindTexture(GL_TEXTURE_2D, prevTex);
    stbi_image_free(px);
    info.DS = (ImTextureID)(uintptr_t)tex;
    info.w = w;
    info.h = h;
    return info;
}



// ---- Embedded Background GL Renderer + Dual Independent 2-Pass Separable Gaussian Blur FBOs + 3D Perspective ----
static GLuint g_bgProg   = 0;
static GLuint g_blurProg = 0;
static GLuint g_bgVao    = 0;
static GLuint g_bgVbo    = 0;

// Separate FBO pairs so Mode 0 (variable radius) & Mode 2 (soft fixed radius) NEVER alias during cross-fade!
static GLuint g_fullBlurFbo[2] = {0, 0};
static GLuint g_fullBlurTex[2] = {0, 0};
static int    g_fullBlurRadius = -1;
static bool   g_fullBlurLand   = false;
static bool   g_fullBlurValid  = false;

static GLuint g_softBlurFbo[2] = {0, 0};
static GLuint g_softBlurTex[2] = {0, 0};
static bool   g_softBlurLand   = false;
static bool   g_softBlurValid  = false;

static int    g_blurW = 0;
static int    g_blurH = 0;

static int    g_lastAnimBgMode = -1;
static GLuint g_transFromTex   = 0;
static GLuint g_transToTex     = 0;
static float  g_bgTransT       = 1.0f;

static TextureInfo g_bgPortTex = {0};
static TextureInfo g_bgLandTex = {0};
static TextureInfo g_bgStarryTex = {0};  // 星月夜原图（哥哥提供，完整 fit 不裁切柏树/弯月）
static TextureInfo g_bgRhoneTex = {0};   // 罗讷河星夜原图（哥哥提供，完整 fit 不裁切）
static int g_lastBgSrc = -1;             // 0横 1竖 2星月夜 3罗讷河星夜，源切换时失效模糊缓存
static inline bool StarryBgActive() { return g_nrThemeIdx == 2 || g_nrThemeIdx == 3; }  // 星月夜/罗讷河主题=壁纸+配色，正常布局
static const TextureInfo& PickBgTex(bool isLand, int& srcOut) {
    if (g_nrThemeIdx == 3 && g_bgRhoneTex.DS != 0) { srcOut = 3; return g_bgRhoneTex; }
    if (g_nrThemeIdx == 2 && g_bgStarryTex.DS != 0) { srcOut = 2; return g_bgStarryTex; }
    srcOut = isLand ? 0 : 1;
    return isLand ? g_bgLandTex : g_bgPortTex;
}

static GLint g_uScreen   = -1;
static GLint g_uRect     = -1;
static GLint g_uRadius   = -1;
static GLint g_uUvRect   = -1;
static GLint g_uSrcAspect = -1;
static GLint g_uScrimCol = -1;
static GLint g_uTexFrom  = -1;
static GLint g_uTexTo    = -1;
static GLint g_uBlend    = -1;
static GLint g_uAlpha    = -1;
static GLint g_uYaw      = -1;
static GLint g_uPar      = -1;
static GLint g_uPitch    = -1;
static GLint g_uDist     = -1;
static GLint g_uFocal    = -1;
static GLint g_uZOffset  = -1;
static GLint g_uSolidMode = -1;
static GLint g_uTheme     = -1;
static GLint g_uSolidCol = -1;

static GLint g_buDir     = -1;
static GLint g_buTex     = -1;

static const char* kBgVS = R"(#version 300 es
precision highp float;
layout(location=0) in vec2 aPos;
uniform vec2 uScreen;
uniform vec4 uRect;
uniform float uYaw;
uniform float uPitch;
uniform float uDist;
uniform float uFocal;
uniform float uZOffset;
out vec2 vLocal;
void main() {
    vLocal = aPos * uRect.zw;
    vec2 center = uRect.xy + uRect.zw * 0.5;
    float lx = vLocal.x - uRect.z * 0.5;
    float ly = uRect.w * 0.5 - vLocal.y;
    float cy = cos(uYaw), sy = sin(uYaw);
    float cp = cos(uPitch), sp = sin(uPitch);
    float wx = cy * lx + sy * uZOffset;
    float wy = sp * sy * lx + cp * ly - sp * cy * uZOffset;
    float wz = -cp * sy * lx + sp * ly + cp * cy * uZOffset + uDist;
    wz = max(wz, 8.0);
    float k = uFocal / wz;
    vec2 sp2 = vec2(center.x + wx * k, center.y - wy * k);
    vec2 ndc = (sp2 / uScreen) * 2.0 - 1.0;
    // Perspective-correct homogeneous clip coordinates!
    gl_Position = vec4(ndc.x * wz, -ndc.y * wz, 0.0, wz);
}
)";

static const char* kBgFS = R"(#version 300 es
precision highp float;
in vec2 vLocal;
uniform vec4 uRect;
uniform float uRadius;
uniform vec4 uUvRect;
uniform float uSrcAspect;
uniform vec4 uScrimCol;
uniform sampler2D uTexFrom;
uniform sampler2D uTexTo;
uniform float uBlend;
uniform vec2 uPar;
uniform float uAlpha;
uniform int uSolidMode;
uniform int uTheme;
uniform vec4 uSolidCol;
out vec4 fragColor;

float sdRoundedBox(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - b + vec2(r);
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

void main() {
    vec2 halfSize = uRect.zw * 0.5;
    float r = clamp(uRadius, 0.0, min(halfSize.x, halfSize.y));
    float d = sdRoundedBox(vLocal - halfSize, halfSize, r);
    float mask = clamp(0.5 - d, 0.0, 1.0);
    if (mask <= 0.001) discard;

    if (uSolidMode == 1) {
        fragColor = vec4(uSolidCol.rgb, uSolidCol.a * mask * uAlpha);
        return;
    }

    vec2 frac = vLocal / max(uRect.zw, vec2(1.0));
    float e = uBlend * uBlend * (3.0 - 2.0 * uBlend);
    // 全窗壁纸：底层 cover 铺满整窗（包括左栏底下），上层 fit 整图完整不裁切，
    // fit 边缘 feather 融进底层，不再有左右/上下黑边（哥哥反馈左边没壁纸）
    float dstAspect = uRect.z / max(uRect.w, 1.0);
    vec2 coverUv = frac;
    if (uSrcAspect > dstAspect) {
        coverUv.x = 0.5 + (frac.x - 0.5) * (dstAspect / uSrcAspect);
    } else {
        coverUv.y = 0.5 + (frac.y - 0.5) * (uSrcAspect / dstAspect);
    }
    vec2 ccuv = clamp(coverUv, vec2(0.002), vec2(0.998));
    vec3 fill = mix(texture(uTexFrom, ccuv).rgb, texture(uTexTo, ccuv).rgb, e);
    fill = mix(fill, uScrimCol.rgb, clamp(uScrimCol.a + 0.28, 0.0, 0.86));
    vec2 uv = uUvRect.xy + frac * uUvRect.zw;
    vec2 cuv = clamp(uv, vec2(0.002), vec2(0.998));
    vec3 fitCol = mix(texture(uTexFrom, cuv).rgb, texture(uTexTo, cuv).rgb, e);
    fitCol = mix(fitCol, uScrimCol.rgb, uScrimCol.a);
    // fit 图在 frac 空间的矩形，边缘 ~20px 羽化
    vec2 fitMin = (vec2(0.0) - uUvRect.xy) / uUvRect.zw;
    vec2 fitMax = (vec2(1.0) - uUvRect.xy) / uUvRect.zw;
    vec2 edgePx = min(frac - fitMin, fitMax - frac) * uRect.zw;
    float feather = smoothstep(0.0, 20.0, min(edgePx.x, edgePx.y));
    vec3 col = mix(fill, fitCol, feather);
    if (uTheme == 1) {
        // 浅色纯色背景：浅蓝白到暖奶油渐变+柔光斑，不透任何背景图
        vec3 topC = vec3(0.905, 0.937, 0.996);
        vec3 midC = vec3(0.965, 0.968, 0.992);
        vec3 botC = vec3(0.992, 0.961, 0.914);
        float diag = clamp(frac.x * 0.35 + frac.y * 0.85, 0.0, 1.0);
        vec3 grad = diag < 0.55 ? mix(topC, midC, diag / 0.55)
                                : mix(midC, botC, (diag - 0.55) / 0.45);
        float asp = uRect.z / max(uRect.w, 1.0);
        vec2 pp = vec2(frac.x * asp, frac.y);
        float g1 = exp(-dot(pp - vec2(0.18 * asp, 0.10), pp - vec2(0.18 * asp, 0.10)) * 5.5);
        float g2 = exp(-dot(pp - vec2(0.86 * asp, 0.30), pp - vec2(0.86 * asp, 0.30)) * 6.5);
        float g3 = exp(-dot(pp - vec2(0.55 * asp, 0.95), pp - vec2(0.55 * asp, 0.95)) * 5.0);
        grad += vec3(0.055, 0.030, -0.010) * g1;
        grad += vec3(-0.015, 0.020, 0.055) * g2;
        grad += vec3(0.035, 0.010, 0.050) * g3;
        col = clamp(grad, 0.0, 1.0);
    }
    fragColor = vec4(col, mask * uAlpha);
}
)";

static const char* kBlurVS = R"(#version 300 es
precision highp float;
layout(location=0) in vec2 aPos;
out vec2 vUv;
void main() {
    vUv = aPos;
    gl_Position = vec4(aPos * 2.0 - 1.0, 0.0, 1.0);
}
)";

// True smooth 9-tap separable Gaussian kernel (bilinear-friendly, zero mosaic!)
static const char* kBlurFS = R"(#version 300 es
precision highp float;
in vec2 vUv;
uniform vec2 uDir;
uniform sampler2D uTex;
out vec4 fragColor;

void main() {
    vec3 sum = texture(uTex, vUv).rgb * 0.2270270270;
    sum += texture(uTex, clamp(vUv + uDir * 1.3846153846, 0.0, 1.0)).rgb * 0.3162162162;
    sum += texture(uTex, clamp(vUv - uDir * 1.3846153846, 0.0, 1.0)).rgb * 0.3162162162;
    sum += texture(uTex, clamp(vUv + uDir * 3.2307692308, 0.0, 1.0)).rgb * 0.0702702703;
    sum += texture(uTex, clamp(vUv - uDir * 3.2307692308, 0.0, 1.0)).rgb * 0.0702702703;
    fragColor = vec4(sum, 1.0);
}
)";

static GLuint CompileShader(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
        LOGI("Shader compile err: %s", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

static void EnsureBgRenderer() {
    if (g_bgProg == 0) {
        GLuint vs = CompileShader(GL_VERTEX_SHADER, kBgVS);
        GLuint fs = CompileShader(GL_FRAGMENT_SHADER, kBgFS);
        if (vs && fs) {
            g_bgProg = glCreateProgram();
            glAttachShader(g_bgProg, vs);
            glAttachShader(g_bgProg, fs);
            glLinkProgram(g_bgProg);
            glDeleteShader(vs);
            glDeleteShader(fs);
            g_uScreen    = glGetUniformLocation(g_bgProg, "uScreen");
            g_uRect      = glGetUniformLocation(g_bgProg, "uRect");
            g_uRadius    = glGetUniformLocation(g_bgProg, "uRadius");
            g_uUvRect    = glGetUniformLocation(g_bgProg, "uUvRect");
            g_uSrcAspect = glGetUniformLocation(g_bgProg, "uSrcAspect");
            g_uScrimCol  = glGetUniformLocation(g_bgProg, "uScrimCol");
            g_uTexFrom   = glGetUniformLocation(g_bgProg, "uTexFrom");
            g_uTexTo     = glGetUniformLocation(g_bgProg, "uTexTo");
            g_uBlend     = glGetUniformLocation(g_bgProg, "uBlend");
            g_uAlpha     = glGetUniformLocation(g_bgProg, "uAlpha");
            g_uYaw       = glGetUniformLocation(g_bgProg, "uYaw");
            g_uPar       = glGetUniformLocation(g_bgProg, "uPar");
            g_uPitch     = glGetUniformLocation(g_bgProg, "uPitch");
            g_uDist      = glGetUniformLocation(g_bgProg, "uDist");
            g_uFocal     = glGetUniformLocation(g_bgProg, "uFocal");
            g_uZOffset   = glGetUniformLocation(g_bgProg, "uZOffset");
            g_uSolidMode = glGetUniformLocation(g_bgProg, "uSolidMode");
            g_uSolidCol  = glGetUniformLocation(g_bgProg, "uSolidCol");
            g_uTheme     = glGetUniformLocation(g_bgProg, "uTheme");
        }
    }
    if (g_blurProg == 0) {
        GLuint vs = CompileShader(GL_VERTEX_SHADER, kBlurVS);
        GLuint fs = CompileShader(GL_FRAGMENT_SHADER, kBlurFS);
        if (vs && fs) {
            g_blurProg = glCreateProgram();
            glAttachShader(g_blurProg, vs);
            glAttachShader(g_blurProg, fs);
            glLinkProgram(g_blurProg);
            glDeleteShader(vs);
            glDeleteShader(fs);
            g_buDir = glGetUniformLocation(g_blurProg, "uDir");
            g_buTex = glGetUniformLocation(g_blurProg, "uTex");
        }
    }
    if (g_bgVao == 0) {
        static const float kQuad[12] = {
            0.0f, 0.0f,  1.0f, 0.0f,  1.0f, 1.0f,
            0.0f, 0.0f,  1.0f, 1.0f,  0.0f, 1.0f
        };
        GLint prevVao = 0, prevVbo = 0;
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevVbo);

        glGenVertexArrays(1, &g_bgVao);
        glGenBuffers(1, &g_bgVbo);
        glBindVertexArray(g_bgVao);
        glBindBuffer(GL_ARRAY_BUFFER, g_bgVbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof(kQuad), kQuad, GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), (void*)0);

        glBindBuffer(GL_ARRAY_BUFFER, prevVbo);
        glBindVertexArray(prevVao);
    }
    if (g_bgPortTex.DS == 0) {
        g_bgPortTex = noroot_load_texture_mem((void*)g_MenuBgPortraitJpg, (int)g_MenuBgPortraitJpg_len);
    }
    if (g_bgLandTex.DS == 0) {
        g_bgLandTex = noroot_load_texture_mem((void*)g_MenuBgLandscapeJpg, (int)g_MenuBgLandscapeJpg_len);
    }
    if (g_bgStarryTex.DS == 0) {
        g_bgStarryTex = noroot_load_texture_mem((void*)g_StarryBgJpg, (int)g_StarryBgJpg_len);
    }
    if (g_bgRhoneTex.DS == 0) {
        g_bgRhoneTex = noroot_load_texture_mem((void*)g_RhoneBgJpg, (int)g_RhoneBgJpg_len);
    }
}

static void AllocFboPair(GLuint fbo[2], GLuint tex[2], int rw, int rh) {
    glGenFramebuffers(2, fbo);
    glGenTextures(2, tex);
    for (int i = 0; i < 2; ++i) {
        glBindTexture(GL_TEXTURE_2D, tex[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, rw, rh, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[i], 0);
    }
}

static void EnsureBlurFbos(int tw, int th) {
    int rw = std::max(64, tw / 3);
    int rh = std::max(64, th / 3);
    if (g_fullBlurFbo[0] != 0 && g_softBlurFbo[0] != 0 && g_blurW == rw && g_blurH == rh) return;
    if (g_fullBlurFbo[0] != 0) {
        glDeleteFramebuffers(2, g_fullBlurFbo);
        glDeleteTextures(2, g_fullBlurTex);
        g_fullBlurFbo[0] = g_fullBlurFbo[1] = 0;
        g_fullBlurTex[0] = g_fullBlurTex[1] = 0;
    }
    if (g_softBlurFbo[0] != 0) {
        glDeleteFramebuffers(2, g_softBlurFbo);
        glDeleteTextures(2, g_softBlurTex);
        g_softBlurFbo[0] = g_softBlurFbo[1] = 0;
        g_softBlurTex[0] = g_softBlurTex[1] = 0;
    }
    g_blurW = rw;
    g_blurH = rh;
    g_fullBlurValid = false;
    g_softBlurValid = false;
    g_lastAnimBgMode = -1;
    g_transFromTex = 0;
    g_transToTex = 0;
    g_bgTransT = 1.0f;

    AllocFboPair(g_fullBlurFbo, g_fullBlurTex, rw, rh);
    AllocFboPair(g_softBlurFbo, g_softBlurTex, rw, rh);
}

static void RunSeparableBlur(GLuint srcTex, int radius, GLuint dstFbo[2], GLuint dstTex[2]) {
    if (!g_blurProg || !g_bgVao || !dstFbo[0] || !dstFbo[1]) return;

    float rNorm = std::clamp((float)radius / 240.0f, 0.05f, 1.0f);
    int passes = (radius >= 160) ? 4 : ((radius >= 80) ? 3 : 2);
    float stepBase = 0.65f + rNorm * 1.65f;

    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glViewport(0, 0, g_blurW, g_blurH);
    glUseProgram(g_blurProg);
    glBindVertexArray(g_bgVao);
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(g_buTex, 0);

    GLuint curSrc = srcTex;
    for (int p = 0; p < passes; ++p) {
        float scale = stepBase * (0.85f + 0.35f * (float)p);
        glBindFramebuffer(GL_FRAMEBUFFER, dstFbo[0]);
        glBindTexture(GL_TEXTURE_2D, curSrc);
        glUniform2f(g_buDir, scale / (float)g_blurW, 0.0f);
        glDrawArrays(GL_TRIANGLES, 0, 6);

        glBindFramebuffer(GL_FRAMEBUFFER, dstFbo[1]);
        glBindTexture(GL_TEXTURE_2D, dstTex[0]);
        glUniform2f(g_buDir, 0.0f, scale / (float)g_blurH);
        glDrawArrays(GL_TRIANGLES, 0, 6);

        curSrc = dstTex[1];
    }
}

static void DestroyBgRenderer() {
    if (g_bgPortTex.DS != 0) {
        GLuint t = (GLuint)(uintptr_t)g_bgPortTex.DS;
        glDeleteTextures(1, &t);
        g_bgPortTex = {0};
    }
    if (g_bgLandTex.DS != 0) {
        GLuint t = (GLuint)(uintptr_t)g_bgLandTex.DS;
        glDeleteTextures(1, &t);
        g_bgLandTex = {0};
    }
    if (g_bgStarryTex.DS != 0) {
        GLuint t = (GLuint)(uintptr_t)g_bgStarryTex.DS;
        glDeleteTextures(1, &t);
        g_bgStarryTex = {0};
    }
    if (g_bgRhoneTex.DS != 0) {
        GLuint t = (GLuint)(uintptr_t)g_bgRhoneTex.DS;
        glDeleteTextures(1, &t);
        g_bgRhoneTex = {0};
    }
    g_lastBgSrc = -1;
    if (g_fullBlurFbo[0] != 0) {
        glDeleteFramebuffers(2, g_fullBlurFbo);
        glDeleteTextures(2, g_fullBlurTex);
        g_fullBlurFbo[0] = g_fullBlurFbo[1] = 0;
        g_fullBlurTex[0] = g_fullBlurTex[1] = 0;
    }
    if (g_softBlurFbo[0] != 0) {
        glDeleteFramebuffers(2, g_softBlurFbo);
        glDeleteTextures(2, g_softBlurTex);
        g_softBlurFbo[0] = g_softBlurFbo[1] = 0;
        g_softBlurTex[0] = g_softBlurTex[1] = 0;
    }
    if (g_bgVbo) { glDeleteBuffers(1, &g_bgVbo); g_bgVbo = 0; }
    if (g_bgVao) { glDeleteVertexArrays(1, &g_bgVao); g_bgVao = 0; }
    if (g_bgProg) { glDeleteProgram(g_bgProg); g_bgProg = 0; }
    if (g_blurProg) { glDeleteProgram(g_blurProg); g_blurProg = 0; }
    g_fullBlurValid = false;
    g_softBlurValid = false;
    g_fullBlurRadius = -1;
    g_lastAnimBgMode = -1;
    g_transFromTex = 0;
    g_transToTex = 0;
    g_bgTransT = 1.0f;
}

static void DrawMenuBackgroundGL() {
    if (g_nrMenuW <= 24.0f || g_nrMenuH <= 24.0f) return;
    EnsureBgRenderer();
    bool isLand = (displayInfo.width > displayInfo.height);
    int bgSrc = 0;
    const TextureInfo& texInfo = PickBgTex(isLand, bgSrc);
    if (!g_bgProg || !g_bgVao || texInfo.DS == 0 || texInfo.w <= 0 || texInfo.h <= 0) return;
    if (bgSrc != g_lastBgSrc) {  // 主题/版面切背景源：模糊与过渡缓存失效，三模式对新图重算
        g_lastBgSrc = bgSrc;
        g_fullBlurValid = false;
        g_softBlurValid = false;
        g_lastAnimBgMode = -1;
        g_transFromTex = 0;
        g_transToTex = 0;
        g_bgTransT = 1.0f;
    }

    // Save ALL relevant GL state before touching FBOs or shaders
    GLint prevProg = 0, prevVao = 0, prevVbo = 0, prevTex = 0, prevActive = 0, prevFbo = 0;
    GLint prevVp[4] = {0, 0, g_width, g_height};
    GLboolean prevBlend = glIsEnabled(GL_BLEND);
    GLboolean prevScissor = glIsEnabled(GL_SCISSOR_TEST);
    GLboolean prevDepth = glIsEnabled(GL_DEPTH_TEST);
    GLboolean prevCull = glIsEnabled(GL_CULL_FACE);
    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevVbo);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    glGetIntegerv(GL_VIEWPORT, prevVp);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActive);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);

    EnsureBlurFbos(texInfo.w, texInfo.h);
    GLuint rawTex = (GLuint)(uintptr_t)texInfo.DS;

    // 只算当前模式要用的模糊（原图模式不算）；半径量化 20 一档，
    // 展开动画中动态模糊每帧改半径曾触发全图分离模糊重算，是过渡卡顿主因
    int fullRad = (std::clamp(g_nrBlurRadius, 20, 250) + 10) / 20 * 20;
    // 悬浮窗尺寸还在变 = 展开/收起动画中：已有缓存就先用旧的，停稳再重算，保过渡帧率
    static float lastMenuW = 0.0f, lastMenuH = 0.0f;
    bool menuAnimating = std::fabs(g_nrMenuW - lastMenuW) > 1.0f || std::fabs(g_nrMenuH - lastMenuH) > 1.0f;
    lastMenuW = g_nrMenuW; lastMenuH = g_nrMenuH;
    if (g_nrBgMode == 0 && (!g_fullBlurValid || g_fullBlurLand != isLand ||
        (g_fullBlurRadius != fullRad && !menuAnimating))) {
        RunSeparableBlur(rawTex, fullRad, g_fullBlurFbo, g_fullBlurTex);
        g_fullBlurRadius = fullRad;
        g_fullBlurLand   = isLand;
        g_fullBlurValid  = true;
        glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
        glViewport(prevVp[0], prevVp[1], prevVp[2], prevVp[3]);
    }
    // Ensure soft blur (fixed gentle radius 45) is cached separately
    if (g_nrBgMode == 2 && (!g_softBlurValid || g_softBlurLand != isLand)) {
        RunSeparableBlur(rawTex, 45, g_softBlurFbo, g_softBlurTex);
        g_softBlurLand  = isLand;
        g_softBlurValid = true;
        glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
        glViewport(prevVp[0], prevVp[1], prevVp[2], prevVp[3]);
    }

    GLuint targetTex = rawTex;
    if (g_nrBgMode == 0 && g_fullBlurTex[1] != 0) targetTex = g_fullBlurTex[1];
    else if (g_nrBgMode == 2 && g_softBlurTex[1] != 0) targetTex = g_softBlurTex[1];
    else targetTex = rawTex;

    if (g_lastAnimBgMode != g_nrBgMode) {
        if (g_lastAnimBgMode == -1) {
            g_transFromTex = targetTex;
            g_transToTex   = targetTex;
            g_bgTransT     = 1.0f;
        } else {
            g_transFromTex = g_transToTex ? g_transToTex : targetTex;
            g_transToTex   = targetTex;
            g_bgTransT     = 0.0f;
        }
        g_lastAnimBgMode = g_nrBgMode;
    } else {
        g_transToTex = targetTex;
    }

    float animDt = std::clamp(ImGui::GetIO().DeltaTime, 0.001f, 0.05f);
    if (g_bgTransT < 1.0f) g_bgTransT = std::min(1.0f, g_bgTransT + animDt * 2.8f);

    float bgX = g_nrMenuX;
    float bgW = g_nrMenuW;
    // Fit/letterbox UV: whole background image visible, black bars fill the rest.
    float dstAspect = bgW / std::max(g_nrMenuH, 1.0f);
    float srcAspect = (float)texInfo.w / (float)texInfo.h;
    float u0 = 0.0f, v0 = 0.0f, du = 1.0f, dv = 1.0f;
    if (srcAspect > dstAspect) {
        dv = srcAspect / dstAspect;
        v0 = -(dv - 1.0f) * 0.5f;
    } else {
        du = dstAspect / srcAspect;
        u0 = -(du - 1.0f) * 0.5f;
    }

    bool starry = StarryBgActive();
    float scrimR = starry ? 0.030f : (g_nrBlurLight ? 0.96f : 0.05f);
    float scrimG = starry ? 0.065f : (g_nrBlurLight ? 0.97f : 0.06f);
    float scrimB = starry ? 0.170f : (g_nrBlurLight ? 1.00f : 0.10f);
    // 星月夜罩色压淡透出原图漩涡/弯月，letterbox 补边同为深海军蓝；浅色需强白罩
    float scrimA = starry ? 0.30f : (g_nrBlurLight ? 0.60f : 0.38f);

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

    glUseProgram(g_bgProg);
    glBindVertexArray(g_bgVao);
    glUniform2f(g_uScreen, (float)g_width, (float)g_height);
    glUniform4f(g_uRect, bgX, g_nrMenuY, bgW, g_nrMenuH);
    glUniform1f(g_uRadius, g_nrBlurR);
    glUniform4f(g_uUvRect, u0, v0, du, dv);
    glUniform1f(g_uSrcAspect, srcAspect);
    glUniform4f(g_uScrimCol, scrimR, scrimG, scrimB, scrimA);
    glUniform1f(g_uAlpha, 1.0f);
    glUniform1i(g_uTheme, g_nrThemeIdx);
    glUniform1f(g_uYaw, 0.0f);
    glUniform1f(g_uPitch, 0.0f);
    glUniform2f(g_uPar, 0.0f, 0.0f); // no parallax shift: keep whole image in frame
    glUniform1f(g_uDist, g_nr3DDist > 100.0f ? g_nr3DDist : 1600.0f);
    glUniform1f(g_uFocal, g_nr3DFocal > 100.0f ? g_nr3DFocal : 1600.0f);

    // Subtle extruded 3D glass thickness rim behind the tilted slab
    if (false) {
        glUniform1i(g_uSolidMode, 1);
        float rimR = g_nrBlurLight ? 0.78f : 0.08f;
        float rimG = g_nrBlurLight ? 0.82f : 0.10f;
        float rimB = g_nrBlurLight ? 0.90f : 0.16f;
        static const float kDepths[3] = {-18.0f, -12.0f, -6.0f};
        static const float kAlphas[3] = {0.26f, 0.36f, 0.48f};
        for (int i = 0; i < 3; ++i) {
            glUniform1f(g_uZOffset, kDepths[i]);
            glUniform4f(g_uSolidCol, rimR, rimG, rimB, kAlphas[i]);
            glDrawArrays(GL_TRIANGLES, 0, 6);
        }
    }

    // Main front textured face
    glUniform1i(g_uSolidMode, 0);
    glUniform1f(g_uZOffset, 0.0f);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_transFromTex ? g_transFromTex : targetTex);
    glUniform1i(g_uTexFrom, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, g_transToTex ? g_transToTex : targetTex);
    glUniform1i(g_uTexTo, 1);
    glUniform1f(g_uBlend, g_bgTransT);
    glDrawArrays(GL_TRIANGLES, 0, 6);

    // Restore ALL GL state strictly
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, prevTex);
    glActiveTexture(prevActive);
    glBindBuffer(GL_ARRAY_BUFFER, prevVbo);
    glBindVertexArray(prevVao);
    glUseProgram(prevProg);
    glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
    glViewport(prevVp[0], prevVp[1], prevVp[2], prevVp[3]);
    if (!prevBlend) glDisable(GL_BLEND);
    if (prevScissor) glEnable(GL_SCISSOR_TEST);
    if (prevDepth) glEnable(GL_DEPTH_TEST);
    if (prevCull) glEnable(GL_CULL_FACE);
}


extern "C" unsigned int noroot_get_bg_tex(bool blurred) {
    EnsureBgRenderer();
    bool isLand = (displayInfo.width > displayInfo.height);
    int bgSrc = 0;
    const TextureInfo& texInfo = PickBgTex(isLand, bgSrc);
    if (bgSrc != g_lastBgSrc) { g_lastBgSrc = bgSrc; g_fullBlurValid = false; g_softBlurValid = false; }
    GLuint raw = (GLuint)(uintptr_t)texInfo.DS;
    GLuint res = raw;
    if (blurred && raw != 0) {
        EnsureBlurFbos(texInfo.w, texInfo.h);
        if (!g_softBlurValid || g_softBlurLand != isLand) {
            RunSeparableBlur(raw, 45, g_softBlurFbo, g_softBlurTex);
            g_softBlurLand = isLand;
            g_softBlurValid = true;
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glViewport(0, 0, g_width, g_height);
        }
        if (g_softBlurTex[1] != 0) res = g_softBlurTex[1];
    }
    return res;
}

extern "C" void noroot_draw_bg_flat_cb(const ImDrawList*, const ImDrawCmd*) {
    DrawMenuBackgroundGL();
}

extern "C" void root_bg_destroy() { DestroyBgRenderer(); }
