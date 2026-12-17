//
// Created by fang on 2022/8/12.
//

#pragma once

#include <borealis.hpp>
#include <borealis/core/singleton.hpp>
#include <mpv/client.h>
#include <utils/event.hpp>
#ifdef MPV_SW_RENDER
#include <mpv/render.h>
#else
#if defined(BOREALIS_USE_DEKO3D)
#include <mpv/render_dk3d.h>
#elif defined(BOREALIS_USE_GXM)
#include <mpv/render.h>
#include <mpv/render_gxm.h>
#include <nanovg_gxm_utils.h>
#else
#if defined(BOREALIS_USE_D3D11)
#include <mpv/render_d3d11.h>
#endif
#include <mpv/render_gl.h>
#if defined(__PSV__) || defined(__PS4__)
#include <GLES2/gl2.h>
#elif defined(__SWITCH__) || defined(__SWITCH2__)
#include <GLES3/gl3.h>
#else
#include <glad/glad.h>
#endif
#endif
#endif

typedef std::unordered_map<std::string, std::string> MPVMap;

// Render mpv frames from a brls::Ticking (before Application::frame()) instead
// of a brls::sync task (after it). Other backends that draw mpv into a borealis
// FBO (deko3d, D3D11) can opt in by defining this.
#if defined(BOREALIS_USE_GXM)
#define MPV_RENDER_TICKING
#endif

#if defined(MPV_RENDER_TICKING)
#include <atomic>

class MPVCore;

/// Renders the pending mpv frame once per main loop iteration.
class MPVRenderTicking : public brls::Ticking {
public:
    explicit MPVRenderTicking(MPVCore *core) : core(core) {}

protected:
    bool onUpdate(brls::Time delta) override;

private:
    MPVCore *core;
    brls::Time pausedElapsed = 0;  // ms since the last render while paused
};
#endif

class MPVCore : public brls::Singleton<MPVCore> {
public:
    MPVCore();

    ~MPVCore() = default;

    void restart();

    void init();

#if defined(MPV_RENDER_TICKING)
    /// Render the frame mpv asked for in on_update(), if any (main thread only)
    void renderPendingFrame();
#endif

    void clean();

    template <typename... Args>
    void command(Args &&...args) {
        const char *cmd[] = {args..., nullptr};
        if (mpv) mpv_command_async(mpv, 0, cmd);
    }

    bool isStopped() const;

    bool isPaused();

    double getSpeed() const;

    std::string getCacheSpeed() const;

    /// Human-readable string for the last file error (mpv_error_string), or ""
    /// when there was none. Shown in the playback-error dialog for bug reports.
    std::string getError() const;

    void setUrl(const std::string &url, const std::string &extra = "", const std::string &method = "replace",
        uint64_t userdata = 0);

    std::string getString(const std::string &key);

    double getDouble(const std::string &key);
    void setDouble(const std::string &key, double value);

    int64_t getInt(const std::string &key, int64_t default_value = 0);
    void setInt(const std::string &key, int64_t value);

    std::unordered_map<std::string, mpv_node> getNodeMap(const std::string &key);

    /// The mirror setting (0 off, 1 horizontal, 2 vertical), keeping the HDR re-tag filter (PS4).
    void setMirror(int mirror);

    void togglePlay();

    void stop();

    void seek(int64_t value, const std::string &flags = "absolute");

    void setSpeed(double value);

    // 是否开启视频渲染
    void enableVO(bool value);

    /**
     * 强制设置视频比例
     * @param value auto 为自动, 可设置 16:9 或 1.333 这两种形式的字符串
     */
    void setAspect(const std::string &value);

    void setFrameSize(brls::Rect rect);

    bool isValid();

    void draw(brls::Rect rect, float alpha = 1.0);

    /// @brief 播放器内部事件
    /// @return
    MPVEvent *getEvent() { return &this->mpvCoreEvent; }

    /// @brief 可以用于共享自定义事件
    /// @return
    MPVCustomEvent *getCustomEvent() { return &this->mpvCoreCustomEvent; }

    /// @brief 异步命令回调
    /// @return
    MPVCommandReply *getCommandReply() { return &this->mpvCommandReply; }

    void reset();

    MPVMap supportCodecs();

    // core states
    int64_t duration = 0;  // second
    int64_t video_progress = 0;
    int64_t volume = 0;
    double video_speed = 0;
    double playback_time = 0;
    /// mpv error code of the last MPV_END_FILE_REASON_ERROR (0 = none). Kept so
    /// the OSD/error dialog can surface a concrete reason for bug reports.
    int last_error = 0;
    /// First log lines since the load or the last restart ("prefix: text",
    /// redacted): -13 covers every open failure, these carry its cause to the
    /// playback-error dialog.
    std::string last_error_line;  // first ERROR line, any prefix
    std::string last_warn_line;   // first WARN line from ffmpeg/stream
    uint64_t load_generation = 0;  // bumped on START_FILE: a deferred error of a previous load is ignored

    inline static bool DEBUG = false;

    inline static bool OSD_ON_TOGGLE = true;
    // 是否开启 TV 客户端的控制逻辑
    inline static bool OSD_TV_MODE = false;
    inline static bool TOUCH_GESTURE = true;
    inline static bool CLIP_POINT = true;

    // 低画质解码，剔除解码过程中的部分步骤，可以用来节省cpu
    inline static bool LOW_QUALITY = false;
    inline static bool SUBS_FALLBACK = true;

    // 视频缓存（是否使用内存缓存视频，值为缓存的大小，单位MB）
    inline static int INMEMORY_CACHE = 0;

    // 硬件解码
    inline static bool HARDWARE_DEC = false;
#if defined(__SWITCH2__)
    inline static std::string PLAYER_HWDEC_METHOD = "no";
#elif defined(__SWITCH__) || defined(BOREALIS_USE_GXM) || defined(ANDROID)
    inline static std::string PLAYER_HWDEC_METHOD = "auto";
#elif defined(__PSV__)
    inline static std::string PLAYER_HWDEC_METHOD = "vita-copy";
#elif defined(__PS4__)
    inline static std::string PLAYER_HWDEC_METHOD = "no";
#else
    inline static std::string PLAYER_HWDEC_METHOD = "auto-safe";
#endif
#if defined(ANDROID)
    inline static std::string VO = "gpu";
#else
    inline static std::string VO = "libmpv";
#endif
    inline static std::string VIDEO_CODEC = "h264";
    inline static int64_t VIDEO_QUALITY = 0;
    inline static int MAX_RESOLUTION = 0;  // transcode height limit; 0 = auto
    inline static bool RESOLUTION_LIMIT = false;  // also transcode direct play above MAX_RESOLUTION

    inline static bool FORCE_DIRECTPLAY = false;

    // 触发倍速时的默认值，单位为 %
    inline static int VIDEO_SPEED = 200;

    // 是否镜像视频
    inline static int VIDEO_FILTER = 0;
    inline static int VIDEO_ROTATION = 0;
    // 强制的视频比例 (-1 为自动)
    inline static std::string VIDEO_ASPECT = "auto";

    inline static std::string AUDIO_CHANNELS = "auto-safe";

private:
    mpv_handle *mpv = nullptr;
    mpv_render_context *mpv_context = nullptr;
    brls::Rect rect = {0, 0, 1920, 1080};
    bool video_stopped = true;
    // 不在 UI 线程阻塞等待帧的目标时间
    int block_for_target_time{0};
#ifdef __PS4__
    int usb_escapes = 0;  // loads from /mnt/usb still holding a ps4::beginEscape
    bool usb_file_loaded = false;  // FILE_LOADED seen for the current load: its escape is already released
    void releaseUsbEscape();
#endif
    bool video_paused = false;
    bool voEnabled = true;  // false in audio-only mode (music): keep playing when backgrounded
    int64_t cache_speed = 0;  // Bps

#ifdef __PS4__
    // HDR video (view/hdr_options.hpp): every file goes through a filter that re-tags it as SDR,
    // in the chain from the start. While a PQ file plays, saturation and contrast are raised; the
    // viewer's own values are kept here to put back when the file ends.
    void applyHdrHandling();
    bool hdr_active = false;
    int hdr_base_saturation = 0;
    int hdr_base_contrast = 0;
#endif

#ifdef MPV_SW_RENDER
    const int PIXCEL_SIZE = 4;
    int nvg_image = 0;
    const char *sw_format = "rgba";
    int sw_size[2] = {
        (int)brls::Application::windowWidth,
        (int)brls::Application::windowHeight,
    };
    size_t pitch = PIXCEL_SIZE * sw_size[0];
    void *pixels = nullptr;
    mpv_render_param mpv_params[6] = {
        {MPV_RENDER_PARAM_SW_SIZE, &sw_size[0]},
        {MPV_RENDER_PARAM_SW_FORMAT, (void *)sw_format},
        {MPV_RENDER_PARAM_SW_STRIDE, &pitch},
        {MPV_RENDER_PARAM_SW_POINTER, pixels},
        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block_for_target_time},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
#elif defined(BOREALIS_USE_DEKO3D)
    DkFence doneFence{};
    DkFence readyFence{};
    mpv_deko3d_fbo mpv_fbo{
        .tex = nullptr,
        .ready_fence = &readyFence,
        .done_fence = &doneFence,
        .w = 1280,
        .h = 720,
        .format = DkImageFormat_RGBA8_Unorm,
    };
    mpv_render_param mpv_params[4] = {
        {MPV_RENDER_PARAM_DEKO3D_FBO, &mpv_fbo},
        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block_for_target_time},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
#elif defined(BOREALIS_USE_GXM)
    int nvg_image = 0;
    mpv_gxm_fbo mpv_fbo = {
        .render_target = nullptr,
        .color_surface = nullptr,
        .depth_stencil_surface = nullptr,
        .w = DISPLAY_WIDTH,
        .h = DISPLAY_HEIGHT,
        .format = SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_RGBA,
    };
    int flip_y{1};
    mpv_render_param mpv_params[4] = {
        {MPV_RENDER_PARAM_FLIP_Y, &flip_y},
        {MPV_RENDER_PARAM_GXM_FBO, &mpv_fbo},
        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block_for_target_time},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
#else
    mpv_render_param *mpv_params = nullptr;
#if defined(BOREALIS_USE_D3D11)
    mpv_d3d11_fbo d3d11_fbo;
    mpv_render_param d3d11_params[3] = {
        {MPV_RENDER_PARAM_D3D11_FBO, &d3d11_fbo},
        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block_for_target_time},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
#endif
#if defined(BOREALIS_USE_OPENGL)
    GLint default_framebuffer = 0;
    mpv_opengl_fbo opengl_fbo{};
    int flip_y{1};
    mpv_render_param opengl_params[4] = {
        {MPV_RENDER_PARAM_OPENGL_FBO, &opengl_fbo},
        {MPV_RENDER_PARAM_FLIP_Y, &flip_y},
        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block_for_target_time},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
#endif
#endif
#if defined(MPV_RENDER_TICKING)
    std::atomic<bool> render_pending{false};
    MPVRenderTicking renderTicking{this};
#endif

    // MPV 内部事件，传递内容为: 事件类型
    MPVEvent mpvCoreEvent;
    // 自定义的事件，传递内容为: string类型的事件名与一个任意类型的指针
    MPVCustomEvent mpvCoreCustomEvent;
    // 命令异步回调
    MPVCommandReply mpvCommandReply;

    // 当前软件是否在前台的回调
    brls::Event<bool>::Subscription focusSubscription;

    // window/framebuffer size changes (Switch dock/undock): the mpv render
    // target size is in pixels and must follow Application::windowWidth/Height
    brls::VoidEvent::Subscription sizeSubscription;

    /// Will be called in main thread to get events from mpv core
    void eventMainLoop();

    static void on_update(void *self);
    static void on_wakeup(void *self);
};
