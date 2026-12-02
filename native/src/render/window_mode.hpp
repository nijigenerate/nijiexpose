#pragma once
#include <SDL3/SDL.h>
#include "scene_alpha.hpp"
namespace nijiexpose::render {
inline thread_local bool transparentWindow=false;
inline bool usesDesktopAlpha() {
#ifdef __linux__
    return transparentWindow || desktopBackgroundTransparency;
#else
    return transparentWindow;
#endif
}
inline bool isWaylandWindow() {
    const char* driver=SDL_GetCurrentVideoDriver();
    return driver && SDL_strcmp(driver,"wayland")==0;
}
#ifdef __linux__
// RGBA/BGRA byte order both have alpha at byte 3. The mask is independent of RGB.
bool canUpdateWaylandInputRegion(SDL_Window* window);
void updateWaylandInputRegion(SDL_Window* window,const unsigned char* pixels,
                              int width,int height,bool bottomUp);
#endif
#if defined(__linux__) && defined(NIJIEXPOSE_VULKAN)
SDL_Window* createLinuxVulkanWindow(const char* title,int width,int height,SDL_WindowFlags flags);
#endif
void configureWindowTransparency(SDL_Window* window,bool enabled);
#ifdef _WIN32
void restoreWindowDropEvents(SDL_Window* window);
#endif
void setWindowMousePassthrough(SDL_Window* window,bool enabled);
void processWindowPointerEvent(SDL_Window* window,const SDL_Event& event);
void updateWindowMousePassthrough(SDL_Window* window,bool transparent,bool sampleValid=true);
bool windowPointerPixel(SDL_Window* window,int width,int height,int& x,int& y);
}
