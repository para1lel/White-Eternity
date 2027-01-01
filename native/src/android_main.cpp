#include <android/log.h>
#include <game-activity/native_app_glue/android_native_app_glue.h>
#include <oboe/Oboe.h>
#include <swappy/swappyGL.h>

#include "we/engine_api.h"

namespace {

constexpr const char* kLogTag = "WhiteEternity";

struct AppContext {
    we::Engine engine{we::EngineConfig{}};
    bool running = true;
};

void HandleAppCmd(android_app* app, int32_t cmd) {
    auto* ctx = static_cast<AppContext*>(app->userData);
    if (ctx == nullptr) {
        return;
    }
    switch (cmd) {
        case APP_CMD_INIT_WINDOW:
            if (app->window != nullptr) {
                __android_log_print(ANDROID_LOG_INFO, kLogTag, "Window initialized (%s, Oboe %s)",
                                    we::Engine::VersionString(), oboe::getVersionText());
                (void)ctx->engine.Initialize();
            }
            break;
        case APP_CMD_TERM_WINDOW:
            ctx->engine.Shutdown();
            break;
        case APP_CMD_DESTROY:
            ctx->running = false;
            break;
        default:
            break;
    }
}

}  // namespace

extern "C" void android_main(android_app* app) {
    AppContext ctx;
    app->userData = &ctx;
    app->onAppCmd = HandleAppCmd;

    // Reference SwappyGL symbol to verify Prefab linkage at scaffold stage.
    (void)SwappyGL_isEnabled();

    while (ctx.running && !app->destroyRequested) {
        int events = 0;
        android_poll_source* source = nullptr;
        const int timeout_ms = ctx.engine.IsInitialized() ? 16 : -1;
        while (ALooper_pollOnce(timeout_ms, nullptr, &events, reinterpret_cast<void**>(&source)) >=
               0) {
            if (source != nullptr) {
                source->process(app, source);
            }
            if (app->destroyRequested != 0) {
                ctx.running = false;
                break;
            }
        }
        (void)ctx.engine.Tick(16.67);
    }

    ctx.engine.Shutdown();
}
