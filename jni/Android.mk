LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE := yuhuiyu_root

# 界面代码与免 Root v3.2 同一份 draw_Gui.cpp，走 NOROOT_BUILD 路径；
# ROOT_DAEMON_BUILD 区分配置路径/录屏实现。入口是 Root 守护进程 main。
LOCAL_CFLAGS   := -std=c17 -fvisibility=hidden -DNOROOT_BUILD -DROOT_DAEMON_BUILD
LOCAL_CFLAGS   += -DVK_USE_PLATFORM_ANDROID_KHR -DIMGUI_IMPL_VULKAN_NO_PROTOTYPES

LOCAL_CPPFLAGS := -std=c++17 -fvisibility=hidden -DNOROOT_BUILD -DROOT_DAEMON_BUILD
LOCAL_CPPFLAGS += -DVK_USE_PLATFORM_ANDROID_KHR -DIMGUI_IMPL_VULKAN_NO_PROTOTYPES
LOCAL_CPPFLAGS += -DIMGUI_DISABLE_DEBUG_TOOLS

LOCAL_C_INCLUDES += $(LOCAL_PATH)/include
LOCAL_C_INCLUDES += $(LOCAL_PATH)/include/Android_draw
LOCAL_C_INCLUDES += $(LOCAL_PATH)/include/Android_Graphics
LOCAL_C_INCLUDES += $(LOCAL_PATH)/include/Android_touch
LOCAL_C_INCLUDES += $(LOCAL_PATH)/include/ImGui
LOCAL_C_INCLUDES += $(LOCAL_PATH)/include/ImGui/backends
LOCAL_C_INCLUDES += $(LOCAL_PATH)/include/tools
LOCAL_C_INCLUDES += $(LOCAL_PATH)/include/stb_image
LOCAL_C_INCLUDES += $(LOCAL_PATH)/include/fonts
LOCAL_C_INCLUDES += $(LOCAL_PATH)/include/picture
LOCAL_C_INCLUDES += $(LOCAL_PATH)/include/glass
LOCAL_C_INCLUDES += $(LOCAL_PATH)/src
LOCAL_C_INCLUDES += $(LOCAL_PATH)/src/ytbl

# 入口 + Root 服务层（音量键/网络/刷新率/陀螺仪）+ 背景渲染
LOCAL_SRC_FILES := src/main.cpp
LOCAL_SRC_FILES += src/root_entry.cpp
LOCAL_SRC_FILES += src/root_services.cpp

# 界面（与免 Root v3.2 完全相同）+ 触摸独占 + 系统模糊窗
LOCAL_SRC_FILES += src/Android_draw/draw_Gui.cpp
LOCAL_SRC_FILES += src/Android_draw/TouchHelperA.cpp
LOCAL_SRC_FILES += src/Android_draw/Blurred.cpp
LOCAL_SRC_FILES += src/Android_draw/glasmio_glass.cpp
LOCAL_SRC_FILES += src/Android_draw/GlassBackend.cpp
LOCAL_SRC_FILES += include/fonts/font.cpp

# 图形后端（SurfaceControl 原生窗口 + GLES3）
LOCAL_SRC_FILES += src/Android_Graphics/GraphicsManager.cpp
LOCAL_SRC_FILES += src/Android_Graphics/OpenGLGraphics.cpp
LOCAL_SRC_FILES += src/Android_Graphics/VulkanGraphics.cpp
LOCAL_SRC_FILES += src/Android_Graphics/vulkan_wrapper.cpp

# ImGui 核心 + 后端
LOCAL_SRC_FILES += src/ImGui/AndroidImgui.cpp
LOCAL_SRC_FILES += src/ImGui/my_imgui.cpp
LOCAL_SRC_FILES += src/ImGui/my_imgui_impl_android.cpp
LOCAL_SRC_FILES += src/ImGui/imgui.cpp
LOCAL_SRC_FILES += src/ImGui/imgui_demo.cpp
LOCAL_SRC_FILES += src/ImGui/imgui_draw.cpp
LOCAL_SRC_FILES += src/ImGui/imgui_tables.cpp
LOCAL_SRC_FILES += src/ImGui/imgui_widgets.cpp
LOCAL_SRC_FILES += src/ImGui/imgui_impl_android.cpp
LOCAL_SRC_FILES += src/ImGui/imgui_impl_opengl3.cpp
LOCAL_SRC_FILES += src/ImGui/imgui_impl_vulkan.cpp
LOCAL_SRC_FILES += src/ImGui/stb_image.cpp

# 液态玻璃组件库（ytbl 全部 .cpp）
GLASS_LIST := $(wildcard $(LOCAL_PATH)/src/ytbl/*.cpp)
LOCAL_SRC_FILES += $(GLASS_LIST:$(LOCAL_PATH)/%=%)

LOCAL_LDLIBS := -llog -landroid -lEGL -lGLESv3

include $(BUILD_EXECUTABLE)
