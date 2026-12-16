//
// Created by fang on 2022/8/12.
//

#include "view/mpv_core.hpp"
#include "api/http.hpp"
#include "api/jellyfin/media.hpp"
#include "utils/config.hpp"
#include <cstring>
#include <curl/curl.h>
#include <fmt/ranges.h>

static inline void check_error(int status) {
    if (status < 0) brls::Logger::error("MPV ERROR => {}", mpv_error_string(status));
}

#ifndef MPV_SW_RENDER
#if defined(BOREALIS_USE_DEKO3D)
#include <borealis/platforms/switch/switch_video.hpp>
#elif defined(BOREALIS_USE_GXM)
#include <borealis/platforms/psv/psv_video.hpp>
#include <borealis/extern/nanovg/nanovg_gxm.h>
#else
#ifdef BOREALIS_USE_D3D11
#include <borealis/platforms/driver/d3d11.hpp>
#endif
#ifdef __SDL2__
#include <SDL2/SDL.h>
#elif defined(__GLFW__)
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#if defined(__linux__) && !defined(ANDROID)
#define GLFW_EXPOSE_NATIVE_X11
#define GLFW_EXPOSE_NATIVE_WAYLAND
#include <GLFW/glfw3native.h>
#endif
#else
#include <EGL/egl.h>
#endif
static void *get_proc_address(void *unused, const char *name) {
#ifdef __SDL2__
    SDL_GL_GetCurrentContext();
    return (void *)SDL_GL_GetProcAddress(name);
#elif defined(__GLFW__)
    glfwGetCurrentContext();
    return (void *)glfwGetProcAddress(name);
#else
    return (void *)eglGetProcAddress(name);
#endif
}
#endif
#endif

#ifdef ANDROID
#include <jni.h>
extern "C" {
#include <libavcodec/jni.h>
}
static JavaVM *g_vm;
static jobject surface;

static int64_t getNativeSurface() {
    int64_t ptr = 0;
    JNIEnv *env = static_cast<JNIEnv *>(SDL_AndroidGetJNIEnv());
    if (!env) return ptr;
    jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
    jclass cls = env->GetObjectClass(activity);
    jmethodID jmethod = env->GetStaticMethodID(cls, "getMpvSurface", "()Landroid/view/Surface;");
    jobject surface_ = env->CallStaticObjectMethod(cls, jmethod);
    if (surface_ != nullptr) {
        if (surface) env->DeleteGlobalRef(surface);  // 避免 restart() 时泄漏
        surface = env->NewGlobalRef(surface_);
        ptr = (int64_t)(intptr_t)surface;
        env->DeleteLocalRef(surface_);
    }
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
    return ptr;
}

static void deleteSurfaceObj() {
    auto env = static_cast<JNIEnv *>(SDL_AndroidGetJNIEnv());
    if (surface) env->DeleteGlobalRef(surface);
    surface = nullptr;
}
#endif

#if defined(MPV_RENDER_TICKING)
bool MPVRenderTicking::onUpdate(brls::Time delta) {
    // While paused the FBO already holds the frame, so don't spend a full
    // render on every redraw request. Still render at most every 100 ms: a seek
    // while paused needs its new frame, and mpv's VO gives up waiting after
    // 200 ms.
    if (core->isPaused()) {
        pausedElapsed += delta;
        if (pausedElapsed < 100) return true;
    }
    pausedElapsed = 0;
    core->renderPendingFrame();
    return true;
}

void MPVCore::renderPendingFrame() {
    if (!mpv_context || !render_pending.exchange(false)) return;
    uint64_t flags = mpv_render_context_update(mpv_context);
    if (flags & MPV_RENDER_UPDATE_FRAME) {
        mpv_render_context_render(mpv_context, mpv_params);
        mpv_render_context_report_swap(mpv_context);
    }
}
#endif

void MPVCore::on_update(void *self) {
#if defined(MPV_RENDER_TICKING)
    // Called from an mpv thread: only flag it, MPVRenderTicking renders on the
    // main thread before the next UI frame.
    reinterpret_cast<MPVCore *>(self)->render_pending = true;
#elif defined(MPV_SW_RENDER)
    // SW 在回调中直接渲染，必须调用 update()。
    MPVCore *mpv = reinterpret_cast<MPVCore *>(self);
    brls::sync([mpv]() {
        if (!mpv->mpv_context) return;
        uint64_t flags = mpv_render_context_update(mpv->mpv_context);
        if (flags & MPV_RENDER_UPDATE_FRAME) {
            if (!mpv->pixels) return;
            mpv_render_context_render(mpv->mpv_context, mpv->mpv_params);
            mpv_render_context_report_swap(mpv->mpv_context);
        }
    });
#else
    (void)self;
#endif
}

void MPVCore::on_wakeup(void *self) {
    MPVCore *mpv = reinterpret_cast<MPVCore *>(self);
    brls::sync([mpv]() { mpv->eventMainLoop(); });
}

MPVCore::MPVCore() {
    this->init();
    // Destroy mpv when application exit
    brls::Application::getExitEvent()->subscribe([this]() {
        this->clean();
#ifdef MPV_SW_RENDER
        if (this->pixels) {
            free(this->pixels);
            this->pixels = nullptr;
            this->mpv_params[3].data = nullptr;
        }
#endif
    });
}

void MPVCore::init() {
    std::setlocale(LC_NUMERIC, "C");
#ifdef ANDROID
    auto env = static_cast<JNIEnv *>(SDL_AndroidGetJNIEnv());
    if (!env->GetJavaVM(&g_vm) && g_vm) av_jni_set_java_vm(g_vm, NULL);
#endif
    this->mpv = mpv_create();
    if (!mpv) {
        brls::fatal("Error Create mpv Handle");
    }

    auto &conf = AppConfig::instance();
    std::string confDir = conf.configDir();

    // misc
    mpv_set_option_string(mpv, "config", "yes");
    mpv_set_option_string(mpv, "config-dir", confDir.c_str());
    mpv_set_option_string(mpv, "sub-fonts-dir", fmt::format("{}/font", confDir).c_str());
    mpv_set_option_string(mpv, "watch-later-dir", fmt::format("{}/watch-later", confDir).c_str());
    mpv_set_option_string(mpv, "gpu-shader-cache-dir", fmt::format("{}/cache", confDir).c_str());
    mpv_set_option_string(mpv, "ytdl", "no");
    mpv_set_option_string(mpv, "referrer", conf.getUrl().c_str());
    mpv_set_option_string(mpv, "user-agent", HTTP::USER_AGENT.c_str());
    mpv_set_option_string(mpv, "tls-verify", HTTP::TLS_VERIFY ? "yes" : "no");
#if LIBCURL_VERSION_NUM >= 0x074A00
    if (CURL* easy = curl_easy_init()) {
        char* caBundle = nullptr;
        curl_easy_getinfo(easy, CURLINFO_CAINFO, &caBundle);
        if (caBundle) mpv_set_option_string(mpv, "tls-ca-file", caBundle);
        curl_easy_cleanup(easy);
    }
#endif
    mpv_set_option_string(mpv, "osd-level", "0");
    mpv_set_option_string(mpv, "video-timing-offset", "0");  // 60fps
    mpv_set_option_string(mpv, "video-latency-hacks", MPVCore::LATENCY_HACKS ? "yes" : "no");
    mpv_set_option_string(mpv, "reset-on-next-file", "speed,pause");
    mpv_set_option_string(mpv, "vo", MPVCore::VO.c_str());
#if defined(__PS4__) || defined(__PSV__) || defined(TRIMUI)
    mpv_set_option_string(mpv, "audio-channels", "stereo");
#else
    mpv_set_option_string(mpv, "audio-channels", MPVCore::AUDIO_CHANNELS.c_str());
#endif

    if (MPVCore::LOW_QUALITY) {
        // Less cpu cost
        brls::Logger::info("lavc: skip loop filter and set fast decode");
        mpv_set_option_string(mpv, "vd-lavc-skiploopfilter", "all");
        mpv_set_option_string(mpv, "vd-lavc-fast", "yes");
        if (mpv_client_api_version() > MPV_MAKE_VERSION(2, 1)) {
            mpv_set_option_string(mpv, "profile", "fast");
        }
    }

    if (MPVCore::INMEMORY_CACHE) {
        // cache
        brls::Logger::info("set memory cache: {}MB", MPVCore::INMEMORY_CACHE);
        mpv_set_option_string(mpv, "demuxer-max-bytes", fmt::format("{}MiB", MPVCore::INMEMORY_CACHE).c_str());
        mpv_set_option_string(mpv, "demuxer-max-back-bytes", fmt::format("{}MiB", MPVCore::INMEMORY_CACHE / 2).c_str());
    } else {
        mpv_set_option_string(mpv, "cache", "no");
    }
    // Making the loading process faster
#if defined(__SWITCH__)
    mpv_set_option_string(mpv, "vd-lavc-dr", "yes");
    mpv_set_option_string(mpv, "vd-lavc-threads", "3");
    // This should fix random crash, but I don't know why.
    mpv_set_option_string(mpv, "opengl-glfinish", "yes");
    // Set default subfont
    std::string locale = brls::Application::getPlatform()->getLocale();
    if (locale == brls::LOCALE_ZH_HANS)
        mpv_set_option_string(mpv, "sub-font", "nintendo_udsg-r_org_zh-cn_003");
    else if (locale == brls::LOCALE_ZH_HANT)
        mpv_set_option_string(mpv, "sub-font", "nintendo_udjxh-db_zh-tw_003");
    else if (locale == brls::LOCALE_Ko)
        mpv_set_option_string(mpv, "sub-font", "nintendo_udsg-r_ko_003");
#elif defined(__PS4__)
    mpv_set_option_string(mpv, "vd-lavc-threads", "6");
#elif defined(__PSV__)
    mpv_set_option_string(mpv, "vd-lavc-threads", "4");
    mpv_set_option_string(mpv, "fbo-format", "rgba8");
#elif defined(ANDROID)
    mpv_set_option_string(mpv, "gpu-context", "android");
    mpv_set_option_string(mpv, "opengl-es", "yes");
#endif

    // hardware decoding
    if (MPVCore::HARDWARE_DEC) {
        mpv_set_option_string(mpv, "hwdec", PLAYER_HWDEC_METHOD.c_str());
        brls::Logger::info("MPV hardware decode: {}", PLAYER_HWDEC_METHOD);
    } else {
        mpv_set_option_string(mpv, "hwdec", "no");
    }

    if (MPVCore::DEBUG) {
        mpv_set_option_string(mpv, "terminal", "yes");
        //  mpv_set_option_string(mpv, "msg-level", "all=no");
        mpv_set_option_string(mpv, "msg-level", "all=v");
    } else if (brls::Application::isDebuggingViewEnabled()) {
        mpv_request_log_messages(mpv, "info");
        mpv_set_option_string(mpv, "log-file", fmt::format("{}/mpv_{}.log", confDir, std::time(nullptr)).c_str());
#if defined(__PS4__)
        mpv_set_option_string(mpv, "ps4-dump-shaders", confDir.c_str());
#endif
    }

#if (defined(__APPLE__) || defined(__linux__) || defined(_WIN32)) && !defined(ANDROID)
    if (conf.getItem(AppConfig::SINGLE, false)) {
        mpv_set_option_string(mpv, "input-ipc-server", conf.ipcSocket().c_str());
    }
#endif

    if (mpv_initialize(mpv) < 0) {
        mpv_terminate_destroy(mpv);
        brls::fatal("Could not initialize mpv context");
    }

    this->setAspect(VIDEO_ASPECT);

    // set observe properties
    check_error(mpv_observe_property(mpv, 1, "core-idle", MPV_FORMAT_FLAG));
    check_error(mpv_observe_property(mpv, 2, "pause", MPV_FORMAT_FLAG));
    check_error(mpv_observe_property(mpv, 3, "duration", MPV_FORMAT_INT64));
    check_error(mpv_observe_property(mpv, 4, "playback-time", MPV_FORMAT_DOUBLE));
    check_error(mpv_observe_property(mpv, 5, "cache-speed", MPV_FORMAT_INT64));
    check_error(mpv_observe_property(mpv, 9, "speed", MPV_FORMAT_DOUBLE));
    check_error(mpv_observe_property(mpv, 10, "volume", MPV_FORMAT_INT64));
    check_error(mpv_observe_property(mpv, 11, "track-list", MPV_FORMAT_NONE));

#if MPV_CLIENT_API_VERSION >= MPV_MAKE_VERSION(2, 7)
    // 仅在指定渲染器时覆盖 libmpv 默认值（默认按 gpu-next -> gpu 依次尝试）
    bool useGpu = conf.getItem(AppConfig::MPV_RENDER, false);
    const char *renderer = useGpu ? MPV_RENDER_RENDERER_GPU : MPV_RENDER_RENDERER_GPU_NEXT;
#endif
// init renderer params
#ifdef ANDROID
    int64_t wid = getNativeSurface();
    mpv_set_option(mpv, "wid", MPV_FORMAT_INT64, (void *)&wid);
    mpv_set_option_string(mpv, "force-window", "yes");
#elif defined(MPV_SW_RENDER)
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_SW)},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
#elif defined(BOREALIS_USE_DEKO3D)
    auto videoContext = dynamic_cast<brls::SwitchVideoContext *>(brls::Application::getPlatform()->getVideoContext());
    mpv_deko3d_init_params deko_init_params{videoContext->getDeko3dDevice()};
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_DEKO3D)},
        {MPV_RENDER_PARAM_DEKO3D_INIT_PARAMS, &deko_init_params},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
#elif defined(BOREALIS_USE_GXM)
    auto videoContext = dynamic_cast<brls::PsvVideoContext *>(brls::Application::getPlatform()->getVideoContext());
    NVGXMwindow *gxm = videoContext->getWindow();
    NVGcontext *vg = brls::Application::getNVGContext();
    mpv_gxm_init_params gxm_params = {
        .context = gxm->context,
        .shader_patcher = gxm->shader_patcher,
        .buffer_index = 0,
        .msaa = SCE_GXM_MULTISAMPLE_4X,
    };
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_GXM)},
        {MPV_RENDER_PARAM_GXM_INIT_PARAMS, &gxm_params},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };

    if (!mpv_fbo.render_target) {
        int texture_width = DISPLAY_WIDTH;
        int texture_height = DISPLAY_HEIGHT;
        int texture_stride = ALIGN(texture_width, 8);
        nvg_image = nvgCreateImageRGBA(vg, texture_width, texture_height, 0, nullptr);
        NVGXMtexture *texture = nvgxmImageHandle(vg, nvg_image);

        NVGXMframebufferInitOptions framebufferOpts = {
            .display_buffer_count = 1,  // Must be 1 for custom FBOs
            .scenesPerFrame = 1,
            .render_target = texture,
            .color_format = SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR,
            .color_surface_type = SCE_GXM_COLOR_SURFACE_LINEAR,
            .display_width = texture_width,
            .display_height = texture_height,
            .display_stride = texture_stride,
        };
        NVGXMframebuffer *fbo = gxmCreateFramebuffer(&framebufferOpts);
        mpv_fbo.render_target = fbo->gxm_render_target;
        mpv_fbo.color_surface = &fbo->gxm_color_surfaces[0].surface;
        mpv_fbo.depth_stencil_surface = &fbo->gxm_depth_stencil_surface;
        mpv_fbo.w = texture_width;
        mpv_fbo.h = texture_height;
    }
#else
    auto *videoRender = brls::Application::getPlatform()->getVideoContext()->getRender();
    const brls::RenderAPI api = videoRender ? videoRender->getAPI() : brls::RenderAPI::OPENGL;
    mpv_render_param *params = nullptr;
#ifdef BOREALIS_USE_OPENGL
    mpv_opengl_init_params gl_init_params{get_proc_address, nullptr};
    mpv_render_param opengl_init[] = {
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl_init_params},
#if defined(GLFW_EXPOSE_NATIVE_X11)
        {MPV_RENDER_PARAM_X11_DISPLAY, glfwGetX11Display()},
#endif
#if defined(GLFW_EXPOSE_NATIVE_WAYLAND)
        {MPV_RENDER_PARAM_WL_DISPLAY, glfwGetWaylandDisplay()},
#endif
#if MPV_CLIENT_API_VERSION >= MPV_MAKE_VERSION(2, 7)
        {MPV_RENDER_PARAM_RENDERER, const_cast<char *>(renderer)},
#endif
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    if (api == brls::RenderAPI::OPENGL) {
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &default_framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, default_framebuffer);
        opengl_fbo.fbo = default_framebuffer;
        mpv_params     = opengl_params;
        params         = opengl_init;
    }
#endif
#ifdef BOREALIS_USE_D3D11
    mpv_d3d11_init_params d3d11_init{nullptr};
    mpv_render_param d3d11_init_params[] = {
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_D3D11)},
        {MPV_RENDER_PARAM_D3D11_INIT_PARAMS, &d3d11_init},
#if MPV_CLIENT_API_VERSION >= MPV_MAKE_VERSION(2, 7)
        {MPV_RENDER_PARAM_RENDERER, const_cast<char *>(renderer)},
#endif
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    if (api == brls::RenderAPI::D3D11) {
        d3d11_init.device = dynamic_cast<brls::D3D11Render *>(videoRender)->getDevice();
        params         = d3d11_init_params;
        mpv_params     = d3d11_params;
    }
#endif
    if (!params || !mpv_params) {
        mpv_terminate_destroy(mpv);
        brls::fatal("no compatible mpv render backend in this build");
    }
#endif

#ifndef ANDROID
    if (mpv_render_context_create(&mpv_context, mpv, params) < 0) {
        mpv_terminate_destroy(mpv);
        brls::fatal("failed to initialize mpv context");
    }
#endif
    brls::Logger::info("version: {} ffmpeg {}", getString("mpv-version"), getString("ffmpeg-version"));

    this->command("set", "audio-client-name", AppVersion::getPackageName().c_str());
    // set event callback
    mpv_set_wakeup_callback(mpv, on_wakeup, this);
#ifndef ANDROID
    // set render callback
    mpv_render_context_set_update_callback(mpv_context, on_update, this);
#endif
#if defined(MPV_RENDER_TICKING)
    // clean() may have left a stale request from the previous context.
    render_pending = false;
    renderTicking.start();
#endif

    focusSubscription = brls::Application::getWindowFocusChangedEvent()->subscribe([this](bool focus) {
        static bool playing = false;
        if (!focus) {
            // application is sleep, save the current state
            playing = !isPaused();
            command("set", "pause", "yes");
        } else if (playing) {  // application is on top
            command("set", "pause", "no");
        }
#if defined(ANDROID)
        this->enableVO(focus);
#endif
    });

    sizeSubscription = brls::Application::getWindowSizeChangedEvent()->subscribe([this]() {
        // Docking/undocking the Switch swaps the framebuffer between 1280x720
        // and 1920x1080 while the borealis layout stays in 1280x720 points, so
        // the rect guard in draw() never fires; refresh the FBO size here.
        setFrameSize(this->rect);
    });
}

void MPVCore::clean() {
    if (this->mpv) check_error(mpv_command_string(this->mpv, "quit"));
    brls::Application::getWindowFocusChangedEvent()->unsubscribe(focusSubscription);
    brls::Application::getWindowSizeChangedEvent()->unsubscribe(sizeSubscription);

    brls::Logger::info("trying free mpv context");
#if defined(MPV_RENDER_TICKING)
    renderTicking.stop();
    render_pending = false;
#endif
    if (this->mpv_context) {
        mpv_render_context_free(this->mpv_context);
        this->mpv_context = nullptr;
    }

    brls::Logger::info("trying terminate mpv");
    if (this->mpv) {
        mpv_terminate_destroy(this->mpv);
        // mpv_destroy(this->mpv);
        this->mpv = nullptr;
    }
#ifdef BOREALIS_USE_D3D11
    auto *videoRender = brls::Application::getPlatform()->getVideoContext()->getRender();
    if (videoRender && videoRender->getAPI() == brls::RenderAPI::D3D11) {
        auto *d3dRender = dynamic_cast<brls::D3D11Render *>(videoRender);
        // mpv 销毁时会对共享的 device context 调用 ClearState()，清空 render target 与 viewport。
        // 重新绑定 render target，并恢复 viewport（否则要等窗口 resize 才恢复）。
        d3dRender->beginFrame();
        ID3D11DeviceContext *ctx = nullptr;
        d3dRender->getDevice()->GetImmediateContext(&ctx);
        if (ctx) {
            D3D11_VIEWPORT vp = {0, 0, (float)brls::Application::windowWidth,
                (float)brls::Application::windowHeight, 0, 1};
            ctx->RSSetViewports(1, &vp);
            ctx->Release();
        }
    }
#endif
#ifdef ANDROID
    deleteSurfaceObj();
#endif
}

void MPVCore::restart() {
    this->clean();
    this->init();

    setFrameSize(rect);
}

MPVMap MPVCore::supportCodecs() {
    MPVMap codecs;
    mpv_node node;
    mpv_get_property(mpv, "decoder-list", MPV_FORMAT_NODE, &node);
    if (node.format == MPV_FORMAT_NODE_ARRAY) {
        mpv_node_list *codec_list = node.u.list;
        for (int i = 0; i < codec_list->num; i++) {
            if (codec_list->values[i].format == MPV_FORMAT_NODE_MAP) {
                mpv_node_list *codec_map = codec_list->values[i].u.list;
                std::string name, desc;
                for (int n = 0; n < codec_map->num; n++) {
                    char *key = codec_map->keys[n];
                    if (strcmp(key, "codec") == 0) {
                        name = codec_map->values[n].u.string;
                    } else if (strcmp(key, "description") == 0) {
                        desc = codec_map->values[n].u.string;
                    }
                }
                codecs.insert(std::make_pair(name, desc));
            }
        }
    }
    mpv_free_node_contents(&node);
    return codecs;
}

void MPVCore::setFrameSize(brls::Rect area) {
    rect = area;
    if (std::isnan(rect.getWidth()) || std::isnan(rect.getHeight())) return;

#ifdef MPV_SW_RENDER
#ifdef BOREALIS_USE_D3D11
    // 使用 dx11 的拷贝交换，否则视频渲染异常
    const static int mpvImageFlags = NVG_IMAGE_STREAMING | NVG_IMAGE_COPY_SWAP;
#else
    const static int mpvImageFlags = 0;
#endif
    int drawWidth = rect.getWidth() * brls::Application::windowScale;
    int drawHeight = rect.getHeight() * brls::Application::windowScale;
    if (drawWidth == 0 || drawHeight == 0) return;
    int frameSize = drawWidth * drawHeight;

    if (pixels != nullptr && frameSize > sw_size[0] * sw_size[1]) {
        brls::Logger::debug("Enlarge video surface buffer");
        free(pixels);
        pixels = nullptr;
    }

    if (pixels == nullptr) {
        pixels = malloc(frameSize * PIXCEL_SIZE);
        mpv_params[3].data = pixels;
    }

    auto vg = brls::Application::getNVGContext();
    if (nvg_image) nvgDeleteImage(vg, nvg_image);
    nvg_image = nvgCreateImageRGBA(vg, drawWidth, drawHeight, mpvImageFlags, (const unsigned char *)pixels);

    sw_size[0] = drawWidth;
    sw_size[1] = drawHeight;
    pitch = PIXCEL_SIZE * drawWidth;
#elif defined(BOREALIS_USE_GXM)
    brls::sync([this]() {
        if (!this->mpv_context) return;
        mpv_render_context_render(this->mpv_context, mpv_params);
        mpv_render_context_report_swap(this->mpv_context);
    });
#elif defined(BOREALIS_USE_DEKO3D)
    this->mpv_fbo.w = brls::Application::windowWidth;
    this->mpv_fbo.h = brls::Application::windowHeight;
#elif defined(BOREALIS_USE_OPENGL)
    // Using default framebuffer
    this->opengl_fbo.w = brls::Application::windowWidth;
    this->opengl_fbo.h = brls::Application::windowHeight;
#endif
}

bool MPVCore::isValid() {
#ifdef ANDROID
    return true;
#else
    return mpv_context != nullptr;
#endif
}

void MPVCore::draw(brls::Rect area, float alpha) {
    if (mpv_context == nullptr) return;
    if (!(this->rect == area)) this->setFrameSize(area);

#ifdef MPV_SW_RENDER
    if (!pixels) return;

    auto *vg = brls::Application::getNVGContext();
    nvgUpdateImage(vg, nvg_image, (const unsigned char *)pixels);

    // draw black background
    nvgBeginPath(vg);
    nvgFillColor(vg, NVGcolor{0, 0, 0, alpha});
    nvgRect(vg, rect.getMinX(), rect.getMinY(), rect.getWidth(), rect.getHeight());
    nvgFill(vg);

    // draw video
    nvgBeginPath(vg);
    nvgRect(vg, rect.getMinX(), rect.getMinY(), rect.getWidth(), rect.getHeight());
    nvgFillPaint(vg, nvgImagePattern(vg, 0, 0, rect.getWidth(), rect.getHeight(), 0, nvg_image, alpha));
    nvgFill(vg);
#elif defined(BOREALIS_USE_GXM)
    NVGcontext *vg = brls::Application::getNVGContext();
    NVGpaint img =
        nvgImagePattern(vg, area.getMinX(), area.getMinY(), area.getWidth(), area.getHeight(), 0, nvg_image, alpha);
    nvgBeginPath(vg);
    nvgRect(vg, area.getMinX(), area.getMinY(), area.getWidth(), area.getHeight());
    nvgFillPaint(vg, img);
    nvgFill(vg);
#elif defined(ANDROID)
#else
    // 只在非透明时绘制视频，可以避免退出页面时视频画面残留
    if (alpha >= 1 && !this->video_stopped) {
#ifdef BOREALIS_USE_D3D11
        brls::D3D11Render *d3d11Render =
            dynamic_cast<brls::D3D11Render *>(brls::Application::getPlatform()->getVideoContext()->getRender());
        if (d3d11Render) d3d11_fbo.tex = d3d11Render->getBackBuffer();
#elif defined(BOREALIS_USE_DEKO3D)
        static auto videoContext =
            dynamic_cast<brls::SwitchVideoContext *>(brls::Application::getPlatform()->getVideoContext());
        // Per-slot fence pair: a shared pair mis-binds cross-queue fences and can error the mpv queue.
        int slot = videoContext->getImageSlot();
        if (slot < 0 || slot >= 2) slot = 0;
        this->mpv_fbo.tex         = videoContext->getFramebuffer();
        this->mpv_fbo.ready_fence = &this->readyFences[slot];
        this->mpv_fbo.done_fence  = &this->doneFences[slot];
        videoContext->queueSignalFence(this->mpv_fbo.ready_fence);
        videoContext->queueFlush();
#endif
        // 绘制视频
        mpv_render_context_render(this->mpv_context, mpv_params);
#ifdef BOREALIS_USE_D3D11
        if (d3d11Render) d3d11Render->beginFrame();
#endif
#ifdef BOREALIS_USE_OPENGL
#ifdef BOREALIS_USE_D3D11
        else
#endif
        {
            glBindFramebuffer(GL_FRAMEBUFFER, default_framebuffer);
            glViewport(0, 0, brls::Application::windowWidth, brls::Application::windowHeight);
        }
#elif defined(BOREALIS_USE_DEKO3D)
        // done_fence is signalled on mpv's own queue, so wait it on the CPU side.
        if (this->mpv_fbo.done_fence) dkFenceWait(this->mpv_fbo.done_fence, -1);
#endif
        mpv_render_context_report_swap(this->mpv_context);
    }
#endif
}

std::string MPVCore::getCacheSpeed() const {
    if ((cache_speed >> 20) > 0) {
        return fmt::format("{:.2f} MB/s", (cache_speed >> 10) / 1024.0f);
    } else if ((cache_speed >> 10) > 0) {
        return fmt::format("{:.2f} KB/s", cache_speed / 1024.0f);
    } else {
        return fmt::format("{} B/s", cache_speed);
    }
}

void MPVCore::eventMainLoop() {
    while (true) {
        mpv_event *event = mpv_wait_event(this->mpv, 0);
        switch (event->event_id) {
        case MPV_EVENT_NONE:
            return;
        case MPV_EVENT_LOG_MESSAGE: {
            auto log = reinterpret_cast<mpv_event_log_message *>(event->data);
            std::string text = log->text;
            while (!text.empty() && text.back() == '\n') text.pop_back();
            if (log->log_level <= MPV_LOG_LEVEL_ERROR) {
                brls::Logger::error("{}: {}", log->prefix, text);
            } else if (log->log_level <= MPV_LOG_LEVEL_WARN) {
                brls::Logger::warning("{}: {}", log->prefix, text);
            } else if (log->log_level <= MPV_LOG_LEVEL_INFO) {
                brls::Logger::info("{}: {}", log->prefix, text);
            } else if (log->log_level <= MPV_LOG_LEVEL_V) {
                brls::Logger::debug("{}: {}", log->prefix, text);
            } else {
                brls::Logger::verbose("{}: {}", log->prefix, text);
            }
            break;
        }
        case MPV_EVENT_SHUTDOWN:
            brls::Logger::debug("MPVCore => EVENT_SHUTDOWN");
            return;
        case MPV_EVENT_FILE_LOADED:
            brls::Logger::info("MPVCore => EVENT_FILE_LOADED");
            // event 8: 文件预加载结束，准备解码
            mpvCoreEvent.fire(MpvEventEnum::MPV_LOADED);
            break;
        case MPV_EVENT_START_FILE:
            // event 6: 开始加载文件
            brls::Logger::info("MPVCore => EVENT_START_FILE");
            mpvCoreEvent.fire(MpvEventEnum::START_FILE);
            mpvCoreEvent.fire(MpvEventEnum::LOADING_START);
            break;
        case MPV_EVENT_PLAYBACK_RESTART:
            // event 21: 开始播放文件（一般是播放或调整进度结束之后触发）
            brls::Logger::info("MPVCore => EVENT_PLAYBACK_RESTART");
            this->video_stopped = false;
            if (this->isPaused())
                mpvCoreEvent.fire(MpvEventEnum::MPV_PAUSE);
            else
                mpvCoreEvent.fire(MpvEventEnum::MPV_RESUME);
            break;
        case MPV_EVENT_END_FILE: {
            // event 7: 文件播放结束
            this->video_stopped = true;
            auto node = (mpv_event_end_file *)event->data;
            if (node->reason == MPV_END_FILE_REASON_ERROR) {
                brls::Logger::error("MPVCore => FILE ERROR: {}", mpv_error_string(node->error));
                this->stop();
                mpvCoreEvent.fire(MpvEventEnum::MPV_FILE_ERROR);
            } else if (node->reason == MPV_END_FILE_REASON_EOF) {
                brls::Logger::info("MPVCore => END_OF_FILE");
                mpvCoreEvent.fire(MpvEventEnum::END_OF_FILE);
            } else {
                brls::Logger::info("MPVCore => STOP");
                mpvCoreEvent.fire(MpvEventEnum::MPV_STOP);
            }
            break;
        }
        case MPV_EVENT_COMMAND_REPLY: {
            mpv_event_command *cmd = (mpv_event_command *)event->data;
            if (event->error) {
                brls::Logger::error("MPVCore => COMMAND ERROR: {}", mpv_error_string(event->error));
                break;
            }
            if (event->reply_userdata > 0 && cmd->result.format == MPV_FORMAT_NODE_MAP) {
                mpv_node_list *node_list = cmd->result.u.list;
                for (int i = 0; i < node_list->num; i++) {
                    std::string key = node_list->keys[i];
                    auto &value = node_list->values[i];
                    if (key == "playlist_entry_id" && value.format == MPV_FORMAT_INT64) {
                        this->mpvCommandReply.fire(event->reply_userdata, value.u.int64);
                    }
                }
            }
            break;
        }
        case MPV_EVENT_PROPERTY_CHANGE: {
            /// https://mpv.io/manual/stable/#property-list
            mpv_event_property *prop = (mpv_event_property *)event->data;
            if (event->reply_userdata == 11) {
                mpvCoreEvent.fire(MpvEventEnum::TRACKS_CHANGED);
                break;
            }
            if (prop->format == MPV_FORMAT_NONE) break;

            switch (event->reply_userdata) {
            case 1:  // core-idle
                if (!*(int *)prop->data) {
                    mpvCoreEvent.fire(MpvEventEnum::LOADING_END);
                } else if (!this->video_stopped) {
                    brls::Logger::debug("MPVCore => IDLE");
                    mpvCoreEvent.fire(MpvEventEnum::LOADING_START);
                }
                break;
            case 2:  // pause
                this->video_paused = *(int *)prop->data;
                if (this->video_paused) {
                    brls::Logger::info("MPVCore => PAUSE");
                    mpvCoreEvent.fire(MpvEventEnum::MPV_PAUSE);
                } else if (!this->video_stopped) {
                    brls::Logger::info("MPVCore => RESUME");
                    mpvCoreEvent.fire(MpvEventEnum::MPV_RESUME);
                }
                break;
            case 3:  // duration
                duration = *(int64_t *)prop->data;
                if (duration >= 0) {
                    brls::Logger::debug("MPVCore => DURATION: {}", duration);
                    mpvCoreEvent.fire(MpvEventEnum::UPDATE_DURATION);
                }
                break;
            case 4:  // playback-time
                this->playback_time = *(double *)prop->data;
                if (video_progress != (int64_t)playback_time) {
                    video_progress = (int64_t)playback_time;
                    mpvCoreEvent.fire(MpvEventEnum::UPDATE_PROGRESS);
                }
                break;
            case 5:  // cache-speed
                this->cache_speed = *(int64_t *)prop->data;
                mpvCoreEvent.fire(MpvEventEnum::CACHE_SPEED_CHANGE);
                break;
            case 9:  // speed
                this->video_speed = *(double *)prop->data;
                mpvCoreEvent.fire(VIDEO_SPEED_CHANGE);
                break;
            case 10:  // volume
                if (*(int64_t *)prop->data > 0 && this->volume == 0) {
                    mpvCoreEvent.fire(VIDEO_UNMUTE);
                } else if (*(int64_t *)prop->data == 0 && this->volume > 0) {
                    mpvCoreEvent.fire(VIDEO_MUTE);
                }
                this->volume = *(int64_t *)prop->data;
                break;
            default:
                brls::Logger::debug("MPVCore => PROPERTY_CHANGE `{}` type {}", prop->name, int(prop->format));
            }
            break;
        }
        default:;
        }
    }
}

void MPVCore::reset() {
    brls::Logger::debug("MPVCore::reset");
    mpvCoreEvent.fire(MpvEventEnum::RESET);
    this->stop();
    this->video_stopped = true;
    this->video_paused = false;
    this->duration = 0;     // second
    this->cache_speed = 0;  // Bps
    this->playback_time = 0;
    this->video_progress = 0;

    setFrameSize(rect);
}

void MPVCore::setUrl(const std::string &url, const std::string &extra, const std::string &method, uint64_t userdata) {
    brls::Logger::debug("MPVCore {} ({}) extra: ({})", method, url, extra);
    if (mpv_client_api_version() >= MPV_MAKE_VERSION(2, 3)) {
        const char *cmd[] = {"loadfile", url.c_str(), method.c_str(), "0", extra.c_str(), nullptr};
        mpv_command_async(this->mpv, userdata, cmd);
    } else {
        const char *cmd[] = {"loadfile", url.c_str(), method.c_str(), extra.c_str(), nullptr};
        mpv_command_async(this->mpv, userdata, cmd);
    }
}

void MPVCore::togglePlay() { this->command("cycle", "pause"); }

void MPVCore::stop() { this->command("stop"); }

void MPVCore::seek(double value, const std::string &flags) {
    std::string pos = std::to_string(value);
    this->command("seek", pos.c_str(), flags.c_str());
}

bool MPVCore::isStopped() const { return video_stopped; }

bool MPVCore::isPaused() { return video_paused; }

double MPVCore::getSpeed() const { return video_speed; }

void MPVCore::setSpeed(double value) {
    std::string speed = std::to_string(value);
    this->command("set", "speed", speed.c_str());
}

void MPVCore::enableVO(bool value) {
    if (this->mpv == nullptr) return;
    mpv_set_property_string(this->mpv, "vo", value ? MPVCore::VO.c_str() : "null");
}

void MPVCore::setTlsVerify(bool value) {
    if (this->mpv == nullptr) return;
    mpv_set_property_string(this->mpv, "tls-verify", value ? "yes" : "no");
}

void MPVCore::setAspect(const std::string &value) {
    if (value == "auto") {
        this->command("set", "keepaspect", "yes");
        this->command("set", "video-aspect-override", "no");
        this->command("set", "panscan", "0.0");
    } else if (value == "stretch") {  // 拉伸全屏
        this->command("set", "keepaspect", "no");
        this->command("set", "video-aspect-override", "-1");
        this->command("set", "panscan", "0.0");
    } else if (value == "crop") {  // 裁剪填充
        this->command("set", "keepaspect", "yes");
        this->command("set", "video-aspect-override", "-1");
        this->command("set", "panscan", "1.0");
    } else if (!value.empty()) {
        this->command("set", "keepaspect", "yes");
        this->command("set", "video-aspect-override", value.c_str());
        this->command("set", "panscan", "0.0");
    }
}

std::string MPVCore::getString(const std::string &key) {
    char *value = nullptr;
    mpv_get_property(mpv, key.c_str(), MPV_FORMAT_STRING, &value);
    if (!value) return "";
    std::string result = std::string{value};
    mpv_free(value);
    return result;
}

double MPVCore::getDouble(const std::string &key) {
    double value = 0;
    mpv_get_property(mpv, key.c_str(), MPV_FORMAT_DOUBLE, &value);
    return value;
}

void MPVCore::setDouble(const std::string &key, double value) {
    mpv_set_property_async(mpv, 0, key.c_str(), MPV_FORMAT_DOUBLE, &value);
}

int64_t MPVCore::getInt(const std::string &key, int64_t default_value) {
    int64_t value = default_value;
    mpv_get_property(mpv, key.c_str(), MPV_FORMAT_INT64, &value);
    return value;
}

void MPVCore::setInt(const std::string &key, int64_t value) {
    mpv_set_property_async(mpv, 0, key.c_str(), MPV_FORMAT_INT64, &value);
}

std::vector<MPVTrackInfo> MPVCore::getTrackList() {
    std::vector<MPVTrackInfo> tracks;
    if (!this->mpv) return tracks;

    mpv_node node;
    if (mpv_get_property(mpv, "track-list", MPV_FORMAT_NODE, &node) < 0) return tracks;
    if (node.format != MPV_FORMAT_NODE_ARRAY) {
        mpv_free_node_contents(&node);
        return tracks;
    }

    mpv_node_list *array = node.u.list;
    tracks.reserve(array->num);
    for (int i = 0; i < array->num; i++) {
        mpv_node &item = array->values[i];
        if (item.format != MPV_FORMAT_NODE_MAP) continue;

        auto find = [&item](const char *key) -> mpv_node * {
            mpv_node_list *fields = item.u.list;
            for (int n = 0; n < fields->num; n++) {
                if (strcmp(fields->keys[n], key) == 0) return &fields->values[n];
            }
            return nullptr;
        };

        MPVTrackInfo info;
        if (auto *v = find("type"); v && v->format == MPV_FORMAT_STRING) {
            const char *type = v->u.string;
            if (strcmp(type, "video") == 0) info.trackType = jellyfin::streamTypeVideo;
            else if (strcmp(type, "audio") == 0) info.trackType = jellyfin::streamTypeAudio;
            else if (strcmp(type, "sub") == 0) info.trackType = jellyfin::streamTypeSubtitle;
        }
        if (auto *v = find("id"); v && v->format == MPV_FORMAT_INT64) info.id = v->u.int64;
        if (auto *v = find("ff-index"); v && v->format == MPV_FORMAT_INT64) info.ffIndex = v->u.int64;
        if (auto *v = find("external"); v && v->format == MPV_FORMAT_FLAG) info.external = v->u.flag != 0;
        if (auto *v = find("external-filename"); v && v->format == MPV_FORMAT_STRING)
            info.externalFilename = v->u.string;
        if (auto *v = find("lang"); v && v->format == MPV_FORMAT_STRING) info.lang = v->u.string;
        if (auto *v = find("title"); v && v->format == MPV_FORMAT_STRING) info.title = v->u.string;

        tracks.push_back(std::move(info));
    }

    mpv_free_node_contents(&node);
    return tracks;
}

std::unordered_map<std::string, mpv_node> MPVCore::getNodeMap(const std::string &key) {
    mpv_node node;
    std::unordered_map<std::string, mpv_node> nodeMap;
    if (mpv_get_property(mpv, key.c_str(), MPV_FORMAT_NODE, &node) >= 0) {
        if (node.format == MPV_FORMAT_NODE_MAP) {
            mpv_node_list *node_list = node.u.list;
            for (int i = 0; i < node_list->num; i++) {
                std::string key = node_list->keys[i];
                mpv_node &value = node_list->values[i];
                nodeMap.insert(std::make_pair(key, value));
            }
        }
        mpv_free_node_contents(&node);
    }
    return nodeMap;
}