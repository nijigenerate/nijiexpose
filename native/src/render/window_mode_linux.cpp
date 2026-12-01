#include "window_mode.hpp"
#include "input_mask.hpp"
#include <wayland-client.h>
#include <memory>
#include <cmath>
#include <X11/Xlib.h>
#include <X11/extensions/Xrender.h>
#include <X11/extensions/shape.h>
#include <dlfcn.h>
#include <cstring>
#include <string>

namespace nijiexpose::render {
namespace {
struct X11 {
    void* library=dlopen("libX11.so.6",RTLD_NOW|RTLD_LOCAL);
    void* extension=dlopen("libXext.so.6",RTLD_NOW|RTLD_LOCAL);
#ifdef NIJIEXPOSE_VULKAN
    void* render=dlopen("libXrender.so.1",RTLD_NOW|RTLD_LOCAL);
#endif
    template<class T> static T symbol(void* library,const char* name) {
        return library?reinterpret_cast<T>(dlsym(library,name)):nullptr;
    }
    decltype(&XInternAtom) intern=symbol<decltype(intern)>(library,"XInternAtom");
    decltype(&XChangeProperty) change=symbol<decltype(change)>(library,"XChangeProperty");
    decltype(&XDeleteProperty) remove=symbol<decltype(remove)>(library,"XDeleteProperty");
    decltype(&XFlush) flush=symbol<decltype(flush)>(library,"XFlush");
    decltype(&XShapeCombineRectangles) shape=symbol<decltype(shape)>(extension,"XShapeCombineRectangles");
    decltype(&XShapeCombineMask) mask=symbol<decltype(mask)>(extension,"XShapeCombineMask");
    decltype(&XShapeQueryVersion) query=symbol<decltype(query)>(extension,"XShapeQueryVersion");
#ifdef NIJIEXPOSE_VULKAN
    decltype(&XOpenDisplay) openDisplay=symbol<decltype(openDisplay)>(library,"XOpenDisplay");
    decltype(&XCloseDisplay) closeDisplay=symbol<decltype(closeDisplay)>(library,"XCloseDisplay");
    decltype(&XGetVisualInfo) getVisualInfo=symbol<decltype(getVisualInfo)>(library,"XGetVisualInfo");
    decltype(&XFree) free=symbol<decltype(free)>(library,"XFree");
    decltype(&XRenderFindVisualFormat) findVisualFormat=symbol<decltype(findVisualFormat)>(render,"XRenderFindVisualFormat");
#endif
    ~X11() {
#ifdef NIJIEXPOSE_VULKAN
        if(render)dlclose(render);
#endif
        if(extension)dlclose(extension);
        if(library)dlclose(library);
    }
};
struct Native { Display* display; Window window; };
Native nativeWindow(SDL_Window* window) {
    auto props=SDL_GetWindowProperties(window);
    return {static_cast<Display*>(SDL_GetPointerProperty(props,SDL_PROP_WINDOW_X11_DISPLAY_POINTER,nullptr)),
        static_cast<Window>(SDL_GetNumberProperty(props,SDL_PROP_WINDOW_X11_WINDOW_NUMBER,0))};
}
X11& api() {static X11 value;return value;}
constexpr auto passthroughKey="nijiexpose.window.mouse_passthrough";

#ifdef NIJIEXPOSE_VULKAN
VisualID findAlphaVisual() {
    auto& x=api();
    if (!x.openDisplay || !x.closeDisplay || !x.getVisualInfo || !x.free || !x.findVisualFormat) return 0;
    auto* display=x.openDisplay(nullptr);
    if (!display) return 0;

    XVisualInfo criteria{};
    criteria.screen=DefaultScreen(display);
    criteria.depth=32;
    criteria.c_class=TrueColor;
    int count=0;
    auto* visuals=x.getVisualInfo(display,VisualScreenMask|VisualDepthMask|VisualClassMask,&criteria,&count);
    VisualID id=0;
    for (int i=0; i<count; ++i) {
        const auto* format=x.findVisualFormat(display,visuals[i].visual);
        if (format && format->type==PictTypeDirect && format->direct.alphaMask==0xff) {
            id=visuals[i].visualid;
            break;
        }
    }
    if (visuals) x.free(visuals);
    x.closeDisplay(display);
    return id;
}
#endif
}

#ifdef NIJIEXPOSE_VULKAN
SDL_Window* createLinuxVulkanWindow(const char* title,int width,int height,SDL_WindowFlags flags) {
    constexpr auto hint=SDL_HINT_VIDEO_X11_WINDOW_VISUALID;
    const auto* driver=SDL_GetCurrentVideoDriver();
    if (!driver || std::strcmp(driver,"x11")!=0 || SDL_GetHint(hint))
        return SDL_CreateWindow(title,width,height,flags);

    // SDL's X11 backend picks an alpha visual for OpenGL only. Vulkan needs
    // the visual at window creation, including when starting in normal mode.
    const auto id=findAlphaVisual();
    if (!id || !SDL_SetHint(hint,std::to_string(id).c_str()))
        return SDL_CreateWindow(title,width,height,flags);
    auto* window=SDL_CreateWindow(title,width,height,flags);
    SDL_ResetHint(hint);
    return window;
}
#endif

namespace {
constexpr auto waylandStateKey="nijiexpose.window.wayland_input_state";
struct WaylandInputState {
    wl_display* display=nullptr;
    wl_surface* surface=nullptr;
    wl_event_queue* queue=nullptr;
    wl_registry* registry=nullptr;
    wl_compositor* compositor=nullptr;
    Uint64 lastSample=0;
    bool sampled=false, initialized=false, warned=false;
    int width=0,height=0;
    std::vector<InputRect> rects;
    ~WaylandInputState() {
        if(compositor)wl_compositor_destroy(compositor);
        if(registry)wl_registry_destroy(registry);
        if(queue)wl_event_queue_destroy(queue);
    }
};
void registryGlobal(void* user,wl_registry* registry,uint32_t name,const char* interface,uint32_t version) {
    auto& s=*static_cast<WaylandInputState*>(user);
    if(!s.compositor && std::strcmp(interface,wl_compositor_interface.name)==0 && version>=1)
        s.compositor=static_cast<wl_compositor*>(wl_registry_bind(registry,name,&wl_compositor_interface,1));
}
void registryRemove(void*,wl_registry*,uint32_t) {}
const wl_registry_listener registryListener{registryGlobal,registryRemove};
WaylandInputState* waylandState(SDL_Window* window) {
    const auto props=SDL_GetWindowProperties(window);
    auto* state=static_cast<WaylandInputState*>(SDL_GetPointerProperty(props,waylandStateKey,nullptr));
    auto* surface=static_cast<wl_surface*>(SDL_GetPointerProperty(props,SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER,nullptr));
    if(state && state->surface==surface)return state;
    if(state)SDL_ClearProperty(props,waylandStateKey);
    state=new WaylandInputState;
    state->display=static_cast<wl_display*>(SDL_GetPointerProperty(props,SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER,nullptr));
    state->surface=surface;
    if(!SDL_SetPointerPropertyWithCleanup(props,waylandStateKey,state,
        [](void*,void* value){delete static_cast<WaylandInputState*>(value);},nullptr))return nullptr;
    if(state->display && state->surface) {
        state->queue=wl_display_create_queue(state->display);
        if(state->queue) {
            auto* wrapper=wl_proxy_create_wrapper(state->display);
            if(wrapper) {
                wl_proxy_set_queue(static_cast<wl_proxy*>(wrapper),state->queue);
                state->registry=wl_display_get_registry(static_cast<wl_display*>(wrapper));
                wl_proxy_wrapper_destroy(wrapper);
            }
            if(state->registry && wl_registry_add_listener(state->registry,&registryListener,state)==0)
                wl_display_roundtrip_queue(state->display,state->queue);
        }
    }
    if(!state->compositor)SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,"Wayland input region unavailable; preserving normal input");
    return state;
}
void resetWaylandInputRegion(SDL_Window* window) {
    const auto props=SDL_GetWindowProperties(window);
    auto* surface=static_cast<wl_surface*>(SDL_GetPointerProperty(props,SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER,nullptr));
    if(surface)wl_surface_set_input_region(surface,nullptr);
    SDL_ClearProperty(props,waylandStateKey);
    // The next SDL/EGL/Vulkan buffer commit applies the pending region.
}
}
bool waylandInputMaskDue(SDL_Window* window) {
    if(!isWaylandWindow() || !transparentWindow)return false;
    auto* state=waylandState(window);
    if(!state || !state->compositor)return false;
    const auto now=SDL_GetTicks();
    if(state->sampled && now-state->lastSample<33)return false;
    state->sampled=true;
    state->lastSample=now;
    return true;
}
void updateWaylandInputRegion(SDL_Window* window,const unsigned char* pixels,int pw,int ph,bool bottomUp) {
    if(!isWaylandWindow() || !transparentWindow)return;
    auto* state=waylandState(window);
    if(!state || !state->compositor || !state->surface)return;
    int lw=0,lh=0;
    if(!SDL_GetWindowSize(window,&lw,&lh) || lw<=0 || lh<=0 || pw<=0 || ph<=0)return;
    // SDL normally exposes surface-local logical units on Wayland. When
    // scale-to-display is explicitly enabled, SDL coordinates are pixels.
    if(SDL_GetHintBoolean("SDL_VIDEO_WAYLAND_SCALE_TO_DISPLAY",false)) {
        const float scale=SDL_GetDisplayContentScale(SDL_GetDisplayForWindow(window));
        if(scale>0.f){lw=std::max(1,int(std::lround(lw/scale)));lh=std::max(1,int(std::lround(lh/scale)));}
    }
    auto rects=inputRects(pixels,pw,ph,lw,lh,bottomUp);
    // Fail open if the entire scene is invisible, retaining Escape recovery.
    // Last-model removal also returns to normal mode at the app layer.
    if(state->initialized && state->width==lw && state->height==lh && state->rects==rects)return;
    if(rects.empty()) {
        wl_surface_set_input_region(state->surface,nullptr);
    } else {
        auto* region=wl_compositor_create_region(state->compositor);
        if(!region) {
            wl_surface_set_input_region(state->surface,nullptr);
            state->initialized=false;
            if(!state->warned){SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,"Could not create Wayland input region");state->warned=true;}
            return;
        }
        for(const auto& r:rects)wl_region_add(region,r.x,r.y,r.w,r.h);
        wl_surface_set_input_region(state->surface,region);
        wl_region_destroy(region);
    }
    state->rects=std::move(rects);
    state->width=lw;state->height=lh;state->initialized=true;
}
void setWindowMousePassthrough(SDL_Window* window,bool enabled) {
    const auto native=nativeWindow(window);
    if (!native.display || !native.window) return; // Wayland uses a surface input region.
    const auto props=SDL_GetWindowProperties(window);
    if (SDL_GetBooleanProperty(props,passthroughKey,false)==enabled) return;
    auto& x=api();
    int major=0,minor=0;
    if (!x.shape || !x.mask || !x.flush || !x.query || !x.query(native.display,&major,&minor) ||
        major<1 || (major==1 && minor<1)) return;
    if (enabled) {
        // Empty ShapeInput region, as in nijimi.
        x.shape(native.display,native.window,ShapeInput,0,0,nullptr,0,ShapeSet,Unsorted);
    } else {
        // Restore the default region, which follows future window resizes.
        x.mask(native.display,native.window,ShapeInput,0,0,None,ShapeSet);
    }
    x.flush(native.display);
    SDL_SetBooleanProperty(props,passthroughKey,enabled);
}
void configureWindowTransparency(SDL_Window* window,bool enabled) {
    if(isWaylandWindow()) {
        if(!enabled)resetWaylandInputRegion(window);
        return;
    }
    const auto native=nativeWindow(window);
    if (!native.display || !native.window) {
        if (enabled) SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,"Native desktop input passthrough unavailable");
        return;
    }
    auto& x=api();
    if (!x.intern || !x.change || !x.remove || !x.flush) return;
    const auto cardinal=x.intern(native.display,"CARDINAL",0);
    const auto bypass=x.intern(native.display,"_NET_WM_BYPASS_COMPOSITOR",0);
    const auto opacity=x.intern(native.display,"_NET_WM_WINDOW_OPACITY",0);
    if (enabled) {
        // Xlib format 32 consumes native longs, including on 64-bit systems.
        const unsigned long keepCompositing=2,full=0xffffffffUL;
        x.change(native.display,native.window,bypass,cardinal,32,PropModeReplace,reinterpret_cast<const unsigned char*>(&keepCompositing),1);
        x.change(native.display,native.window,opacity,cardinal,32,PropModeReplace,reinterpret_cast<const unsigned char*>(&full),1);
    } else {
        setWindowMousePassthrough(window,false);
        x.remove(native.display,native.window,bypass);
        x.remove(native.display,native.window,opacity);
    }
    x.flush(native.display);
}
}
