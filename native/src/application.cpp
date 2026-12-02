// legacy D: app.d startup and shutdown, shared by the executable and app interaction tests.
#include "application.hpp"
#include "log.hpp"
#include "render/renderer.hpp"
#include "i18n.hpp"
#include "plugins/package.hpp"
#include "scene/package.hpp"
#include "framesend.hpp"
#include "tracking/expr.hpp"
#include "tracking/tracker.hpp"
#include "panels/factory.hpp"
#include "panels/scene.hpp"
#include "panels/plugin.hpp"
#include "nijilive/opengl/runtime.hpp"
#include "nijilive/opengl/dynamic_composite.hpp"
#include <core/runtime_state.hpp>
#include "nijilive/opengl/blending.hpp"
#include "nijiui/core/app.hpp"
#include "nijiui/core/core.hpp"
#include "nijiui/core/settings.hpp"
namespace nijiexpose {
std::shared_ptr<nijiui::InApplicationWindow> initializeApplication(const std::vector<std::string>& args){
    // D inPanel module constructors register panels before main and locale initialization.
    nijiui::inAddPanel(panels::createTrackingPanel());
    nijiui::inAddPanel(panels::createAnimationsPanel());
    nijiui::inAddPanel(panels::createBlendshapesPanel());
    nijiui::inAddPanel(std::make_shared<panels::ScenePanel>());
    nijiui::inAddPanel(std::make_shared<panels::PluginPanel>());
    nijiui::inSetApplication({"net.nijilive.nijiexpose","nijiexpose","nijiexpose"});
    plugins::insLuaInit();
#ifdef __linux__
    const auto* waylandDisplay=SDL_getenv("WAYLAND_DISPLAY");
    const auto* sessionType=SDL_getenv("XDG_SESSION_TYPE");
    if(!SDL_GetHint(SDL_HINT_VIDEO_DRIVER) &&
       ((waylandDisplay && *waylandDisplay) ||
        (sessionType && SDL_strcmp(sessionType,"wayland")==0))) {
        // XWayland cannot sample the desktop pointer over native surfaces
        // after our input shape has passed the pointer through to them.
        SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER,"wayland,x11",SDL_HINT_DEFAULT);
    }
#endif
    nijiui::inInitUI();
#ifdef __linux__
    if(const char* driver=SDL_GetCurrentVideoDriver())
        insLogInfo("SDL video driver: %s",driver);
#endif
    neLocaleInitFromSettings();
    tracking::insInitExpressions();
    auto window=windows::neCreateWindow(args);
    scene::insScene()->init();
    tracking::neInitTracker();
    insInitFrameSending();
    nicxlive::core::getCurrentRenderBackend()->addBasicLightingPostProcess();
#ifdef NIJIEXPOSE_OPENGL
    bool fallback=nijiui::inSettingsGet<bool>("TripleBufferFallback",ogl::nlIsTripleBufferFallbackEnabled());
    ogl::nlSetTripleBufferFallback(fallback);
#endif
    return window;
}
void shutdownApplication(){
    tracking::neShutdownTracker();
    tracking::insCleanupExpressions();
    plugins::insLuaUnload();
    insCleanupFrameSending();
    scene::insScene()->cleanup();
#ifndef NIJIEXPOSE_OPENGL
    nicxlive::core::inSetRenderBackend(nullptr);
#else
    if(SDL_GL_GetCurrentContext()) {
        nicxlive::core::inSetRenderBackend(nullptr);
        ogl::oglCollectDynamicFramebuffers(true);
    }
#endif
    nijiui::inSettingsSave();
}
}
