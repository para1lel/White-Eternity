#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/asset_manager.h>
#include <android/input.h>
#include <android/log.h>
#include <game-activity/native_app_glue/android_native_app_glue.h>
#include <jni.h>
#include <oboe/Oboe.h>
#include <swappy/swappyGL.h>

// GLES2/gl2ext.h requires GL types from GLES3/gl3.h above.
#include <GLES2/gl2ext.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "we/audio/oboe_driver.h"
#include "we/engine_api.h"
#include "we/render/gles_renderer.h"

namespace {

constexpr const char* kLogTag = "WhiteEternity";
constexpr int32_t kIdleVmTimerPollMs = 100;
constexpr int32_t kActiveVideoPollMs = 16;

int64_t NowMonotonicMs() noexcept {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

bool ReadAndroidAsset(AAssetManager* mgr, const char* path, std::vector<uint8_t>& out) {
    if (mgr == nullptr || path == nullptr) {
        return false;
    }
    AAsset* asset = AAssetManager_open(mgr, path, AASSET_MODE_BUFFER);
    if (asset == nullptr) {
        return false;
    }
    const off64_t len = AAsset_getLength64(asset);
    if (len < 0) {
        AAsset_close(asset);
        return false;
    }
    out.resize(static_cast<size_t>(len));
    size_t offset = 0;
    while (offset < out.size()) {
        const int n = AAsset_read(asset, out.data() + offset, out.size() - offset);
        if (n <= 0) {
            break;
        }
        offset += static_cast<size_t>(n);
    }
    AAsset_close(asset);
    out.resize(offset);
    return !out.empty();
}

struct JniVideoBridge {
    JavaVM* vm = nullptr;
    jobject global_ref = nullptr;
    jmethodID open_mid = nullptr;
    jmethodID state_mid = nullptr;
    jmethodID stop_mid = nullptr;
    jmethodID bind_tex_mid = nullptr;
    jmethodID update_tex_mid = nullptr;
    jmethodID has_frame_mid = nullptr;
    jmethodID get_matrix_mid = nullptr;

    void Clear(JNIEnv* env) {
        if (global_ref != nullptr && env != nullptr) {
            env->DeleteGlobalRef(global_ref);
        }
        global_ref = nullptr;
        open_mid = nullptr;
        state_mid = nullptr;
        stop_mid = nullptr;
        bind_tex_mid = nullptr;
        update_tex_mid = nullptr;
        has_frame_mid = nullptr;
        get_matrix_mid = nullptr;
    }

    JNIEnv* AttachThread(bool& did_attach) const {
        did_attach = false;
        if (vm == nullptr) {
            return nullptr;
        }
        JNIEnv* env = nullptr;
        if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK) {
            return env;
        }
        if (vm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
            did_attach = true;
            return env;
        }
        return nullptr;
    }

    void DetachIfNeeded(bool did_attach) const {
        if (did_attach && vm != nullptr) {
            vm->DetachCurrentThread();
        }
    }

    void BindTexture(uint32_t tex_id) const {
        bool attached = false;
        JNIEnv* env = AttachThread(attached);
        if (env != nullptr && global_ref != nullptr && bind_tex_mid != nullptr) {
            env->CallVoidMethod(global_ref, bind_tex_mid, static_cast<jint>(tex_id));
        }
        DetachIfNeeded(attached);
    }

    bool UpdateTextureAndMatrix(std::array<float, 16>& out_matrix) const {
        bool attached = false;
        JNIEnv* env = AttachThread(attached);
        if (env == nullptr || global_ref == nullptr || update_tex_mid == nullptr) {
            DetachIfNeeded(attached);
            return false;
        }
        const jboolean updated = env->CallBooleanMethod(global_ref, update_tex_mid);
        if (updated == JNI_TRUE && get_matrix_mid != nullptr) {
            auto* arr = static_cast<jfloatArray>(env->CallObjectMethod(global_ref, get_matrix_mid));
            if (arr != nullptr) {
                if (env->GetArrayLength(arr) >= 16) {
                    env->GetFloatArrayRegion(arr, 0, 16, out_matrix.data());
                }
                env->DeleteLocalRef(arr);
            }
        }
        DetachIfNeeded(attached);
        return updated == JNI_TRUE;
    }

    bool HasRenderedFrame() const {
        bool attached = false;
        JNIEnv* env = AttachThread(attached);
        if (env == nullptr || global_ref == nullptr || has_frame_mid == nullptr) {
            DetachIfNeeded(attached);
            return false;
        }
        const jboolean ready = env->CallBooleanMethod(global_ref, has_frame_mid);
        DetachIfNeeded(attached);
        return ready == JNI_TRUE;
    }
};

struct NativeRuntime {
    std::mutex mutex;
    we::Engine engine{we::EngineConfig{}};
    we::OboeAudioDriver oboe_driver{&engine.Audio()};
    JniVideoBridge jni_video;
    ALooper* main_looper = nullptr;
    std::atomic<bool> wake_requested{true};
    std::atomic<bool> swappy_ever_initialized{false};
    std::atomic<bool> exit_kill_process_on_destroy{false};
    std::atomic<uint64_t> active_session_id{0};
    int32_t mounted_pack_count = 0;
    bool assets_bootstrapped = false;
    std::string hcb_asset_path = "patch/WhiteEternity.hcb";
    std::string snow_table_path = "tables/snow_sjis_to_chs.json";
    std::string l10n_table_path = "tables/l10n_strings.json";

    void WakeLooper() noexcept {
        wake_requested.store(true);
        std::scoped_lock lock(mutex);
        if (main_looper != nullptr) {
            ALooper_wake(main_looper);
        }
    }
};

NativeRuntime& GetRuntime() {
    static NativeRuntime runtime;
    return runtime;
}

struct EglDisplayState {
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLConfig config = nullptr;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    int32_t width = 0;
    int32_t height = 0;
    bool swappy_initialized = false;

    bool HasCurrentContext() const noexcept {
        return display != EGL_NO_DISPLAY && surface != EGL_NO_SURFACE &&
               context != EGL_NO_CONTEXT && eglGetCurrentContext() == context;
    }

    // Attaches (or re-attaches after HOME -> resume) an ANativeWindow to the persistent
    // EGLDisplay/EGLContext & SwappyGL instance. Sets out_context_created = true when a new
    // EGLContext was created so the caller initializes GlesRenderer & OES textures.
    bool AttachWindow(android_app* app, bool allow_swappy, bool& out_context_created) {
        out_context_created = false;
        if (app->window == nullptr) {
            return false;
        }
        if (display == EGL_NO_DISPLAY) {
            display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
            if (display == EGL_NO_DISPLAY || !eglInitialize(display, nullptr, nullptr)) {
                Shutdown();
                return false;
            }
            const EGLint attribs[] = {
                EGL_RENDERABLE_TYPE,
                EGL_OPENGL_ES3_BIT,
                EGL_SURFACE_TYPE,
                EGL_WINDOW_BIT,
                EGL_RED_SIZE,
                8,
                EGL_GREEN_SIZE,
                8,
                EGL_BLUE_SIZE,
                8,
                EGL_ALPHA_SIZE,
                8,
                EGL_NONE,
            };
            EGLint num_configs = 0;
            if (!eglChooseConfig(display, attribs, &config, 1, &num_configs) || num_configs <= 0) {
                Shutdown();
                return false;
            }
            const EGLint ctx_attribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
            context = eglCreateContext(display, config, EGL_NO_CONTEXT, ctx_attribs);
            if (context == EGL_NO_CONTEXT) {
                Shutdown();
                return false;
            }
            out_context_created = true;
        }

        if (surface != EGL_NO_SURFACE) {
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            eglDestroySurface(display, surface);
            surface = EGL_NO_SURFACE;
        }

        surface = eglCreateWindowSurface(display, config, app->window, nullptr);
        if (surface == EGL_NO_SURFACE || !eglMakeCurrent(display, surface, surface, context)) {
            // Handle rare EGL_CONTEXT_LOST by rebuilding display/context once cleanly.
            if (!out_context_created) {
                Shutdown();
                return AttachWindow(app, allow_swappy, out_context_created);
            }
            Shutdown();
            return false;
        }

        eglQuerySurface(display, surface, EGL_WIDTH, &width);
        eglQuerySurface(display, surface, EGL_HEIGHT, &height);
        eglSwapInterval(display, 1);

        if (allow_swappy && !swappy_initialized) {
            JNIEnv* env = nullptr;
            if (app->activity->vm->AttachCurrentThread(&env, nullptr) == JNI_OK && env != nullptr) {
                if (!GetRuntime().swappy_ever_initialized.exchange(true)) {
                    if (SwappyGL_init(env, app->activity->javaGameActivity) &&
                        SwappyGL_isEnabled()) {
                        SwappyGL_setSwapIntervalNS(SWAPPY_SWAP_60FPS);
                        swappy_initialized = true;
                    }
                }
            }
        }
        if (swappy_initialized) {
            SwappyGL_setWindow(app->window);
        }
        return true;
    }

    // Releases only the EGLSurface on APP_CMD_TERM_WINDOW (HOME / app switch), keeping
    // EGLDisplay, EGLContext, GL textures, and SwappyGL alive so resume is instant & crash-free.
    void ReleaseSurface() {
        if (swappy_initialized) {
            SwappyGL_setWindow(nullptr);
        }
        if (display != EGL_NO_DISPLAY) {
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (surface != EGL_NO_SURFACE) {
                eglDestroySurface(display, surface);
                surface = EGL_NO_SURFACE;
            }
        }
        width = 0;
        height = 0;
    }

    void Swap() const {
        if (display == EGL_NO_DISPLAY || surface == EGL_NO_SURFACE) {
            return;
        }
        if (swappy_initialized) {
            SwappyGL_swap(display, surface);
        } else {
            eglSwapBuffers(display, surface);
        }
    }

    void Shutdown() {
        if (swappy_initialized) {
            SwappyGL_setWindow(nullptr);
            SwappyGL_destroy();
            swappy_initialized = false;
        }
        if (display != EGL_NO_DISPLAY) {
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (context != EGL_NO_CONTEXT) {
                eglDestroyContext(display, context);
            }
            if (surface != EGL_NO_SURFACE) {
                eglDestroySurface(display, surface);
            }
            eglTerminate(display);
        }
        display = EGL_NO_DISPLAY;
        config = nullptr;
        surface = EGL_NO_SURFACE;
        context = EGL_NO_CONTEXT;
        width = 0;
        height = 0;
    }
};

struct AppLoopContext {
    uint64_t session_id = 0;
    EglDisplayState egl;
    we::GlesRenderer renderer;
    uint32_t video_oes_tex = 0;
    std::array<float, 16> video_st_matrix{
        1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f,
    };
    bool has_window = false;
    bool first_frame_drawn = false;
    bool resumed = false;
    bool just_resumed = false;
    bool running = true;
};

void BootstrapGameFromAssets(android_app* app) {
    auto& rt = GetRuntime();
    if (rt.assets_bootstrapped) {
        // Re-arm initialized/dirty flags if MainActivity was recreated in the same process.
        (void)rt.engine.Initialize();
        return;
    }

    std::string hcb_path;
    std::string snow_path;
    std::string l10n_path;
    {
        std::scoped_lock lock(rt.mutex);
        hcb_path = rt.hcb_asset_path;
        snow_path = rt.snow_table_path;
        l10n_path = rt.l10n_table_path;
    }

    AAssetManager* mgr = app->activity->assetManager;
    std::vector<uint8_t> hcb_bytes;
    std::vector<uint8_t> snow_bytes;
    std::vector<uint8_t> l10n_bytes;
    std::vector<uint8_t> font_bytes;

    const bool has_hcb = ReadAndroidAsset(mgr, hcb_path.c_str(), hcb_bytes);
    (void)ReadAndroidAsset(mgr, snow_path.c_str(), snow_bytes);
    (void)ReadAndroidAsset(mgr, l10n_path.c_str(), l10n_bytes);
    (void)ReadAndroidAsset(mgr, "fonts/LXGWWenKai-Regular.ttf", font_bytes);

    if (!has_hcb) {
        __android_log_print(ANDROID_LOG_WARN, kLogTag, "%s absent in APK; running idle engine mode",
                            hcb_path.c_str());
        (void)rt.engine.Initialize();
        rt.assets_bootstrapped = true;
        return;
    }

    const std::string_view snow_sv(reinterpret_cast<const char*>(snow_bytes.data()),
                                   snow_bytes.size());
    const std::string_view l10n_sv(reinterpret_cast<const char*>(l10n_bytes.data()),
                                   l10n_bytes.size());

    const we::StatusCode st = rt.engine.InitializeFromBuffers(we::EngineBootBuffers{
        .hcb_bytes = hcb_bytes,
        .snow_sjis_to_chs_json = snow_sv,
        .l10n_strings_json = l10n_sv,
        .font_ttf_bytes = std::move(font_bytes),
    });

    if (st == we::StatusCode::kOk) {
        __android_log_print(
            ANDROID_LOG_INFO, kLogTag,
            "WhiteEternity VM booted (%s): hcb=%zu B, snow=%zu, l10n=%zu, font=%s, "
            "packs=%d",
            hcb_path.c_str(), hcb_bytes.size(), rt.engine.TextDecoder().SnowMapSize(),
            rt.engine.TextDecoder().L10nOverrideCount(),
            rt.engine.Scene().Text().IsFontLoaded() ? "ok" : "missing", rt.mounted_pack_count);
    } else {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag,
                            "Engine::InitializeFromBuffers failed (code=%d)", static_cast<int>(st));
        (void)rt.engine.Initialize();
    }
    rt.assets_bootstrapped = true;
}

void CreateVideoOesTexture(AppLoopContext& ctx) {
    if (ctx.video_oes_tex != 0) {
        return;
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_EXTERNAL_OES, tex);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_EXTERNAL_OES, 0);
    ctx.video_oes_tex = tex;
    GetRuntime().jni_video.BindTexture(tex);
}

void DestroyVideoOesTexture(AppLoopContext& ctx) {
    if (ctx.video_oes_tex != 0) {
        auto& rt = GetRuntime();
        if (rt.active_session_id.load() == ctx.session_id) {
            rt.jni_video.BindTexture(0);
        }
        if (ctx.egl.HasCurrentContext()) {
            const GLuint tex = ctx.video_oes_tex;
            glDeleteTextures(1, &tex);
        }
        ctx.video_oes_tex = 0;
    }
}

void ProcessGameActivityInputs(android_app* app) {
    android_input_buffer* ib = android_app_swap_input_buffers(app);
    if (ib == nullptr) {
        return;
    }
    auto& rt = GetRuntime();
    const int64_t now = NowMonotonicMs();

    for (uint64_t i = 0; i < ib->motionEventsCount; ++i) {
        const GameActivityMotionEvent& ev = ib->motionEvents[i];
        const int32_t action = ev.action & AMOTION_EVENT_ACTION_MASK;
        const int32_t ptr_idx = (ev.action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >>
                                AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
        if (ev.pointerCount == 0) {
            continue;
        }
        const int32_t safe_idx =
            (ptr_idx >= 0 && static_cast<uint32_t>(ptr_idx) < ev.pointerCount) ? ptr_idx : 0;
        const GameActivityPointerAxes& ptr = ev.pointers[safe_idx];
        const float px = GameActivityPointerAxes_getX(&ptr);
        const float py = GameActivityPointerAxes_getY(&ptr);

        switch (action) {
            case AMOTION_EVENT_ACTION_DOWN:
            case AMOTION_EVENT_ACTION_POINTER_DOWN:
                rt.engine.Input().OnTouchDown(ptr.id, px, py, static_cast<int32_t>(ev.pointerCount),
                                              now);
                rt.wake_requested.store(true);
                break;
            case AMOTION_EVENT_ACTION_MOVE:
                for (uint32_t p = 0; p < ev.pointerCount; ++p) {
                    const GameActivityPointerAxes& move_ptr = ev.pointers[p];
                    rt.engine.Input().OnTouchMove(move_ptr.id,
                                                  GameActivityPointerAxes_getX(&move_ptr),
                                                  GameActivityPointerAxes_getY(&move_ptr), now);
                }
                rt.wake_requested.store(true);
                break;
            case AMOTION_EVENT_ACTION_UP:
            case AMOTION_EVENT_ACTION_POINTER_UP:
                rt.engine.Input().OnTouchUp(ptr.id, px, py,
                                            static_cast<int32_t>(ev.pointerCount) - 1, now);
                rt.wake_requested.store(true);
                break;
            case AMOTION_EVENT_ACTION_CANCEL:
                rt.engine.Input().OnTouchCancel();
                rt.wake_requested.store(true);
                break;
            default:
                break;
        }
    }
    for (uint64_t i = 0; i < ib->keyEventsCount; ++i) {
        const GameActivityKeyEvent& kev = ib->keyEvents[i];
        if (kev.action == AKEY_EVENT_ACTION_DOWN && kev.repeatCount == 0) {
            switch (kev.keyCode) {
                case AKEYCODE_BACK:
                case AKEYCODE_ESCAPE:
                    rt.engine.Input().OnBackPressed();
                    rt.wake_requested.store(true);
                    break;
                case AKEYCODE_ENTER:
                case AKEYCODE_DPAD_CENTER:
                    rt.engine.Input().InjectPulse(we::InputBit::kReturn);
                    rt.wake_requested.store(true);
                    break;
                case AKEYCODE_SPACE:
                    rt.engine.Input().InjectPulse(we::InputBit::kSpace);
                    rt.wake_requested.store(true);
                    break;
                case AKEYCODE_DPAD_UP:
                    rt.engine.Input().InjectPulse(we::InputBit::kUp);
                    rt.wake_requested.store(true);
                    break;
                case AKEYCODE_DPAD_DOWN:
                    rt.engine.Input().InjectPulse(we::InputBit::kDown);
                    rt.wake_requested.store(true);
                    break;
                case AKEYCODE_CTRL_LEFT:
                case AKEYCODE_CTRL_RIGHT:
                    rt.engine.Input().SetHold(we::InputBit::kCtrl, true);
                    rt.wake_requested.store(true);
                    break;
                default:
                    break;
            }
        } else if (kev.action == AKEY_EVENT_ACTION_UP) {
            if (kev.keyCode == AKEYCODE_CTRL_LEFT || kev.keyCode == AKEYCODE_CTRL_RIGHT) {
                rt.engine.Input().SetHold(we::InputBit::kCtrl, false);
                rt.wake_requested.store(true);
            }
        }
    }
    android_app_clear_motion_events(ib);
    android_app_clear_key_events(ib);
}

void HandleAppCmd(android_app* app, int32_t cmd) {
    auto* ctx = static_cast<AppLoopContext*>(app->userData);
    if (ctx == nullptr) {
        return;
    }
    auto& rt = GetRuntime();
    const bool is_owner = (rt.active_session_id.load() == ctx->session_id);
    switch (cmd) {
        case APP_CMD_INIT_WINDOW: {
            if (!is_owner) {
                break;
            }
            bool context_created = false;
            const bool allow_swappy = !rt.swappy_ever_initialized.load();
            if (ctx->egl.AttachWindow(app, allow_swappy, context_created)) {
                ctx->has_window = true;
                ctx->first_frame_drawn = false;
                if (context_created || !ctx->renderer.IsReady()) {
                    if (ctx->video_oes_tex != 0) {
                        rt.jni_video.BindTexture(0);
                        ctx->video_oes_tex = 0;
                    }
                    ctx->renderer.OnSurfaceDestroyed();
                    if (ctx->renderer.OnSurfaceCreated()) {
                        CreateVideoOesTexture(*ctx);
                    }
                }
                if (ctx->renderer.IsReady()) {
                    ctx->renderer.OnSurfaceChanged(ctx->egl.width, ctx->egl.height);
                }
                rt.engine.Input().SetSurfaceSize(ctx->egl.width, ctx->egl.height);
                rt.engine.SetThumbnailCallback(
                    [ctx](uint32_t w, uint32_t h) { return ctx->renderer.CaptureThumbnail(w, h); });
                BootstrapGameFromAssets(app);
                __android_log_print(ANDROID_LOG_INFO, kLogTag,
                                    "EGL3+%s+GlesRenderer ready %dx%d (ctx=%s, %s, Oboe %s, "
                                    "packs=%d)",
                                    ctx->egl.swappy_initialized ? "Swappy" : "VSync",
                                    ctx->egl.width, ctx->egl.height,
                                    context_created ? "new" : "reused", we::Engine::VersionString(),
                                    oboe::getVersionText(), rt.mounted_pack_count);
                rt.wake_requested.store(true);
            }
            break;
        }
        case APP_CMD_TERM_WINDOW:
            if (is_owner) {
                rt.engine.SetThumbnailCallback(nullptr);
            }
            ctx->has_window = false;
            ctx->egl.ReleaseSurface();
            break;
        case APP_CMD_RESUME:
            ctx->resumed = true;
            ctx->just_resumed = true;
            if (is_owner) {
                if (!rt.oboe_driver.IsRunning()) {
                    (void)rt.oboe_driver.Start();
                } else {
                    rt.oboe_driver.Resume();
                }
                rt.wake_requested.store(true);
            }
            break;
        case APP_CMD_LOST_FOCUS:
            if (is_owner) {
                rt.engine.Input().OnTouchCancel();
            }
            break;
        case APP_CMD_PAUSE:
            ctx->resumed = false;
            if (is_owner) {
                rt.engine.Input().OnTouchCancel();
                rt.oboe_driver.Pause();
                if (rt.engine.Vm() != nullptr) {
                    (void)rt.engine.Vm()->FlushGlobalSave();
                }
            }
            break;
        case APP_CMD_LOW_MEMORY:
            if (is_owner) {
                rt.engine.Scene().TrimMemory(64ULL * 1024 * 1024);
            }
            if (ctx->has_window) {
                ctx->renderer.TrimVram(64ULL * 1024 * 1024);
            }
            break;
        case APP_CMD_WINDOW_RESIZED:
            if (ctx->has_window) {
                eglQuerySurface(ctx->egl.display, ctx->egl.surface, EGL_WIDTH, &ctx->egl.width);
                eglQuerySurface(ctx->egl.display, ctx->egl.surface, EGL_HEIGHT, &ctx->egl.height);
                ctx->renderer.OnSurfaceChanged(ctx->egl.width, ctx->egl.height);
                if (is_owner) {
                    rt.engine.Input().SetSurfaceSize(ctx->egl.width, ctx->egl.height);
                    rt.wake_requested.store(true);
                }
            }
            break;
        case APP_CMD_DESTROY:
            ctx->running = false;
            if (is_owner) {
                rt.engine.Shutdown();
                rt.oboe_driver.Stop();
            }
            break;
        default:
            break;
    }
}

}  // namespace

extern "C" {

JNIEXPORT void JNICALL Java_com_whiteeternity_game_MainActivity_nativeConfigureRuntime(
    JNIEnv* env, jobject /*thiz*/, jstring saves_dir_j, jstring hcb_path_j, jstring snow_path_j,
    jstring l10n_path_j, jobject video_bridge_obj) {
    auto& rt = GetRuntime();
    std::scoped_lock lock(rt.mutex);

    auto copy_jstring = [env](jstring src, std::string& dst) {
        if (src == nullptr) {
            return;
        }
        const char* chars = env->GetStringUTFChars(src, nullptr);
        if (chars != nullptr) {
            if (chars[0] != '\0') {
                dst.assign(chars);
            }
            env->ReleaseStringUTFChars(src, chars);
        }
    };

    if (saves_dir_j != nullptr) {
        const char* chars = env->GetStringUTFChars(saves_dir_j, nullptr);
        if (chars != nullptr) {
            rt.engine.SetSavesDir(std::string(chars));
            env->ReleaseStringUTFChars(saves_dir_j, chars);
        }
    }
    copy_jstring(hcb_path_j, rt.hcb_asset_path);
    copy_jstring(snow_path_j, rt.snow_table_path);
    copy_jstring(l10n_path_j, rt.l10n_table_path);

    rt.jni_video.Clear(env);
    if (video_bridge_obj != nullptr) {
        (void)env->GetJavaVM(&rt.jni_video.vm);
        rt.jni_video.global_ref = env->NewGlobalRef(video_bridge_obj);
        jclass cls = env->GetObjectClass(video_bridge_obj);
        if (cls != nullptr) {
            rt.jni_video.open_mid = env->GetMethodID(cls, "openMovie", "(Ljava/lang/String;I)Z");
            rt.jni_video.state_mid = env->GetMethodID(cls, "getMovieState", "(I)I");
            rt.jni_video.stop_mid = env->GetMethodID(cls, "stopMovie", "()V");
            rt.jni_video.bind_tex_mid = env->GetMethodID(cls, "bindExternalTexture", "(I)V");
            rt.jni_video.update_tex_mid = env->GetMethodID(cls, "updateTextureOnGlThread", "()Z");
            rt.jni_video.has_frame_mid = env->GetMethodID(cls, "hasRenderedFrame", "()Z");
            rt.jni_video.get_matrix_mid = env->GetMethodID(cls, "getTransformMatrix", "()[F");
            env->DeleteLocalRef(cls);
        }

        rt.engine.SetVideoHooks(we::VideoBackend::PlatformHooks{
            .open_fn = [&rt](const std::string& mp4_name, int32_t flags) -> bool {
                bool attached = false;
                JNIEnv* jenv = rt.jni_video.AttachThread(attached);
                if (jenv == nullptr || rt.jni_video.global_ref == nullptr ||
                    rt.jni_video.open_mid == nullptr) {
                    rt.jni_video.DetachIfNeeded(attached);
                    return false;
                }
                jstring jname = jenv->NewStringUTF(mp4_name.c_str());
                const jboolean res = jenv->CallBooleanMethod(rt.jni_video.global_ref,
                                                             rt.jni_video.open_mid, jname, flags);
                jenv->DeleteLocalRef(jname);
                rt.jni_video.DetachIfNeeded(attached);
                return res == JNI_TRUE;
            },
            .state_fn = [&rt](int32_t mode) -> int32_t {
                bool attached = false;
                JNIEnv* jenv = rt.jni_video.AttachThread(attached);
                if (jenv == nullptr || rt.jni_video.global_ref == nullptr ||
                    rt.jni_video.state_mid == nullptr) {
                    rt.jni_video.DetachIfNeeded(attached);
                    return 1;
                }
                const jint res =
                    jenv->CallIntMethod(rt.jni_video.global_ref, rt.jni_video.state_mid, mode);
                rt.jni_video.DetachIfNeeded(attached);
                return static_cast<int32_t>(res);
            },
            .stop_fn =
                [&rt]() {
                    bool attached = false;
                    JNIEnv* jenv = rt.jni_video.AttachThread(attached);
                    if (jenv != nullptr && rt.jni_video.global_ref != nullptr &&
                        rt.jni_video.stop_mid != nullptr) {
                        jenv->CallVoidMethod(rt.jni_video.global_ref, rt.jni_video.stop_mid);
                    }
                    rt.jni_video.DetachIfNeeded(attached);
                },
        });
    }
}

JNIEXPORT jboolean JNICALL
Java_com_whiteeternity_game_MainActivity_nativeHasMountedPacks(JNIEnv* /*env*/, jobject /*thiz*/) {
    auto& rt = GetRuntime();
    std::scoped_lock lock(rt.mutex);
    return rt.mounted_pack_count > 0 ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL Java_com_whiteeternity_game_MainActivity_nativeMountWepkFd(
    JNIEnv* /*env*/, jobject /*thiz*/, jint priority, jint fd, jlong start_offset, jlong length) {
    auto& rt = GetRuntime();
    auto archive = std::make_shared<we::WepkArchive>();
    const we::StatusCode st = archive->MountFromFd(
        static_cast<int>(fd), static_cast<uint64_t>(start_offset), static_cast<uint64_t>(length),
        /*take_ownership=*/true);
    if (st != we::StatusCode::kOk) {
        return JNI_FALSE;
    }
    std::scoped_lock lock(rt.mutex);
    rt.engine.MountArchive(static_cast<uint8_t>(priority), std::move(archive));
    ++rt.mounted_pack_count;
    return JNI_TRUE;
}

JNIEXPORT void JNICALL
Java_com_whiteeternity_game_MainActivity_nativeNotifyVideoFrame(JNIEnv* /*env*/, jobject /*thiz*/) {
    auto& rt = GetRuntime();
    rt.engine.NotifyVideoFrame();
    rt.WakeLooper();
}

JNIEXPORT void JNICALL
Java_com_whiteeternity_game_MainActivity_nativeOnBackPressed(JNIEnv* /*env*/, jobject /*thiz*/) {
    auto& rt = GetRuntime();
    rt.engine.Input().OnBackPressed();
    rt.WakeLooper();
}

JNIEXPORT jboolean JNICALL Java_com_whiteeternity_game_MainActivity_nativeConsumeExitKillFlag(
    JNIEnv* /*env*/, jobject /*thiz*/) {
    return GetRuntime().exit_kill_process_on_destroy.exchange(false) ? JNI_TRUE : JNI_FALSE;
}

void android_main(android_app* app) {
    auto& rt = GetRuntime();
    const uint64_t my_session = ++rt.active_session_id;
    {
        std::scoped_lock lock(rt.mutex);
        rt.main_looper = app->looper;
    }

    AppLoopContext ctx;
    ctx.session_id = my_session;
    app->userData = &ctx;
    app->onAppCmd = HandleAppCmd;

    int64_t last_tick_ms = NowMonotonicMs();
    we::RenderMode mode = we::RenderMode::kActiveAnimating;
    bool exited_by_game = false;

    // Demand-driven hybrid render loop:
    // - ACTIVE_ANIMATING: poll non-blocking (0 ms), render via GlesRenderer, SwappyGL_swap (60 Hz).
    // - IDLE_STATIC: skip GL rendering & eglSwapBuffers(), sleep in ALooper_pollOnce so Xiaomi
    //   LTPO OLED drops to 1-10 Hz and GPU stays at 0% while reading.
    while (ctx.running && !app->destroyRequested) {
        const int64_t now_ms = NowMonotonicMs();
        const bool animating =
            !exited_by_game && ctx.has_window && ctx.resumed &&
            (mode == we::RenderMode::kActiveAnimating || rt.wake_requested.exchange(false) ||
             rt.engine.Scene().NeedsRedraw() || rt.engine.Input().HasPendingInput() ||
             rt.engine.NeedsImmediateTick());

        int timeout_ms = -1;
        if (!exited_by_game) {
            if (animating) {
                timeout_ms = 0;
            } else if (ctx.has_window && ctx.resumed) {
                const int32_t gesture_ms = rt.engine.Input().NextWakeupMs(now_ms);
                const int32_t poll_cap =
                    rt.engine.Video().IsPlaying() ? kActiveVideoPollMs : kIdleVmTimerPollMs;
                if (gesture_ms >= 0) {
                    timeout_ms = std::min(gesture_ms, poll_cap);
                } else if (rt.engine.IsGameLoaded() || rt.engine.Video().IsPlaying()) {
                    timeout_ms = poll_cap;
                }
            }
        }

        int events = 0;
        android_poll_source* source = nullptr;
        while (ALooper_pollOnce(timeout_ms, nullptr, &events, reinterpret_cast<void**>(&source)) >=
               0) {
            if (source != nullptr) {
                source->process(app, source);
            }
            if (app->destroyRequested != 0) {
                ctx.running = false;
                break;
            }
            timeout_ms = 0;
        }

        if (!ctx.running || exited_by_game || !ctx.has_window || !ctx.resumed ||
            rt.active_session_id.load() != my_session) {
            continue;
        }

        ProcessGameActivityInputs(app);

        const int64_t tick_ms = NowMonotonicMs();
        double dt_ms = 16.0;
        if (ctx.just_resumed) {
            ctx.just_resumed = false;
            dt_ms = 16.0;
        } else {
            dt_ms = static_cast<double>(std::clamp<int64_t>(tick_ms - last_tick_ms, 0, 150));
        }
        last_tick_ms = tick_ms;

        rt.engine.Input().BeginFrame(tick_ms);
        mode = rt.engine.Tick(dt_ms);
        rt.engine.Input().EndFrame();

        if (!exited_by_game && rt.engine.HasExitRequested()) {
            exited_by_game = true;
            if (rt.engine.Vm() != nullptr) {
                (void)rt.engine.Vm()->FlushGlobalSave();
            }
            rt.oboe_driver.Pause();
            rt.engine.Video().MovieStop();
            // Reset engine state BEFORE GameActivity_finish() and ask MainActivity.onDestroy()
            // to terminate the cached process after super.onDestroy() completes so a relaunch
            // starts a clean AGDK GameActivity + SwappyGL instance with zero ANR or UAF.
            rt.engine.SetThumbnailCallback(nullptr);
            rt.engine.ResetGame();
            rt.assets_bootstrapped = false;
            rt.exit_kill_process_on_destroy.store(true);
            __android_log_print(
                ANDROID_LOG_INFO, kLogTag,
                "Game requested clean exit; waiting for Activity lifecycle teardown");
            GameActivity_finish(app->activity);
            continue;
        }

        bool video_updated = false;
        bool video_frame_ready = false;
        if (ctx.video_oes_tex != 0 && rt.engine.Video().IsPlaying()) {
            video_updated = rt.jni_video.UpdateTextureAndMatrix(ctx.video_st_matrix);
            video_frame_ready = rt.jni_video.HasRenderedFrame();
        }

        const bool must_draw =
            video_updated || rt.engine.Scene().NeedsRedraw() || !ctx.first_frame_drawn;
        if (must_draw && ctx.renderer.IsReady()) {
            ctx.renderer.RenderFrame(rt.engine.Scene(), video_frame_ready ? ctx.video_oes_tex : 0,
                                     ctx.video_st_matrix.data());
            rt.engine.Scene().ClearRedrawFlag();
            ctx.first_frame_drawn = true;
            ctx.egl.Swap();
        }
    }

    DestroyVideoOesTexture(ctx);
    ctx.renderer.OnSurfaceDestroyed();
    ctx.egl.Shutdown();
    if (rt.active_session_id.load() == my_session) {
        if (exited_by_game) {
            rt.engine.ResetGame();
            rt.assets_bootstrapped = false;
        } else {
            rt.engine.Shutdown();
        }
        rt.oboe_driver.Stop();
        {
            std::scoped_lock lock(rt.mutex);
            if (rt.main_looper == app->looper) {
                rt.main_looper = nullptr;
            }
        }
    }
}

}  // extern "C"
