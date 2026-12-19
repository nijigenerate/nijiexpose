#include "context.hpp"
#include "backend.hpp"
#include "render/window_mode.hpp"
#include "vulkan/opaque_alpha_vert.hpp"
#include "vulkan/opaque_alpha_frag.hpp"
#ifdef _WIN32
#include "windows_spout.hpp"
#endif
#include <SDL3/SDL_vulkan.h>
#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>

namespace nijiexpose::vulkan {
namespace {
Context *current{};

}
void check(VkResult result) {
  if (result < 0)
    throw std::runtime_error("Vulkan error " + std::to_string(result));
}
Context &context() {
  if (!current)
    throw std::logic_error("Vulkan context is not initialized");
  return *current;
}
Context::Context(SDL_Window *window) : window_(window) {
  if (current)
    throw std::logic_error("Only one application Vulkan context is supported");
  try {
    uint32_t count = 0;
    auto extensions = SDL_Vulkan_GetInstanceExtensions(&count);
    if (!extensions)
      throw std::runtime_error(SDL_GetError());
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "nijiexpose";
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    std::vector<const char *> instanceExtensions(extensions,
                                                 extensions + count);
#ifdef __APPLE__
    instanceExtensions.push_back("VK_KHR_portability_enumeration");
    ci.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
#endif
    ci.enabledExtensionCount = uint32_t(instanceExtensions.size());
    ci.ppEnabledExtensionNames = instanceExtensions.data();
    check(vkCreateInstance(&ci, nullptr, &instance));
    if (!SDL_Vulkan_CreateSurface(window, instance, nullptr, &swap_.Surface))
      throw std::runtime_error(SDL_GetError());
    check(vkEnumeratePhysicalDevices(instance, &count, nullptr));
    std::vector<VkPhysicalDevice> devices(count);
    check(vkEnumeratePhysicalDevices(instance, &count, devices.data()));
    // A graphics family must also be able to present to this actual SDL
    // surface.
    for (auto candidate : devices) {
      uint32_t n = 0;
      vkGetPhysicalDeviceQueueFamilyProperties(candidate, &n, nullptr);
      std::vector<VkQueueFamilyProperties> props(n);
      vkGetPhysicalDeviceQueueFamilyProperties(candidate, &n, props.data());
      for (uint32_t i = 0; i < n; ++i) {
        VkBool32 present = 0;
        check(vkGetPhysicalDeviceSurfaceSupportKHR(candidate, i, swap_.Surface,
                                                   &present));
        if (present && (props[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) {
          physical = candidate;
          family = i;
          break;
        }
      }
      if (physical)
        break;
    }
    if (!physical)
      throw std::runtime_error("No Vulkan graphics/present device");
    float priority = 1;
    VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    q.queueFamilyIndex = family;
    q.queueCount = 1;
    q.pQueuePriorities = &priority;
    uint32_t extensionCount = 0;
    check(vkEnumerateDeviceExtensionProperties(physical, nullptr,
                                               &extensionCount, nullptr));
    std::vector<VkExtensionProperties> deviceExtensions(extensionCount);
    check(vkEnumerateDeviceExtensionProperties(
        physical, nullptr, &extensionCount, deviceExtensions.data()));
    std::vector<const char *> required{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    for (const auto &e : deviceExtensions)
      if (std::strcmp(e.extensionName,
                      VK_EXT_BLEND_OPERATION_ADVANCED_EXTENSION_NAME) == 0)
        advancedBlendSupported = true;
    if (advancedBlendSupported)
      required.push_back(VK_EXT_BLEND_OPERATION_ADVANCED_EXTENSION_NAME);
    for (const auto &e : deviceExtensions)
      if (std::strcmp(e.extensionName, "VK_KHR_portability_subset") == 0)
        required.push_back("VK_KHR_portability_subset");
#ifdef _WIN32
    auto supports = [&](const char *name) {
      return std::any_of(deviceExtensions.begin(), deviceExtensions.end(),
                         [&](const auto &e) {
                           return std::strcmp(e.extensionName, name) == 0;
                         });
    };
    externalWin32Supported = supports("VK_KHR_external_memory_win32");
    if (externalWin32Supported) {
      required.push_back("VK_KHR_external_memory_win32");
    }
#endif
    VkPhysicalDeviceFeatures features{};
    VkPhysicalDeviceFeatures availableFeatures{};
    vkGetPhysicalDeviceFeatures(physical, &availableFeatures);
    features.samplerAnisotropy = availableFeatures.samplerAnisotropy;
    if (features.samplerAnisotropy) {
      VkPhysicalDeviceProperties properties{};
      vkGetPhysicalDeviceProperties(physical, &properties);
      maxSamplerAnisotropy_ = properties.limits.maxSamplerAnisotropy;
    }
    VkPhysicalDeviceBlendOperationAdvancedFeaturesEXT blendFeatures{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BLEND_OPERATION_ADVANCED_FEATURES_EXT};
    if (advancedBlendSupported) {
      VkPhysicalDeviceFeatures2 available{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
      available.pNext=&blendFeatures;
      vkGetPhysicalDeviceFeatures2(physical,&available);
      advancedBlendCoherent=blendFeatures.advancedBlendCoherentOperations==VK_TRUE;
    }
    VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    if (advancedBlendSupported) dc.pNext=&blendFeatures;
    dc.queueCreateInfoCount = 1;
    dc.pQueueCreateInfos = &q;
    dc.enabledExtensionCount = uint32_t(required.size());
    dc.ppEnabledExtensionNames = required.data();
    dc.pEnabledFeatures = &features;
    check(vkCreateDevice(physical, &dc, nullptr, &device));
    vkGetDeviceQueue(device, family, 0, &queue);
    VkDescriptorPoolSize sizes[] = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 16384},
        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 8192},
        {VK_DESCRIPTOR_TYPE_SAMPLER, 128}};
    VkDescriptorPoolCreateInfo dp{
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dp.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    dp.maxSets = 8192;
    dp.poolSizeCount = 3;
    dp.pPoolSizes = sizes;
    check(vkCreateDescriptorPool(device, &dp, nullptr, &descriptors));
    sampler = createSampler(VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    // Match the OpenGL renderer's default wrapping for part textures.
    textureSampler = createSampler(VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER);
    VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pc.queueFamilyIndex = family;
    pc.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    check(vkCreateCommandPool(device, &pc, nullptr, &uploadPool_));
    VkFormat formats[] = {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM};
    swap_.SurfaceFormat = ImGui_ImplVulkanH_SelectSurfaceFormat(
        physical, swap_.Surface, formats, 2, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR);
    swap_.PresentMode = VK_PRESENT_MODE_FIFO_KHR;
    swap_.AttachmentDesc.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    swap_.AttachmentDesc.initialLayout =
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    resize();
    current = this;
  } catch (...) {
    release();
    throw;
  }
}
Context::~Context() { release(); }
void Context::release() {
  if (device)
    vkDeviceWaitIdle(device);
#ifdef _WIN32
  if (spoutBridge_)
    spoutBridge_->shutdown();
#endif
  if (renderBackend_)
    renderBackend_->shutdown();
  shutdownImGui();
  if (device) {
    vkDestroyPipeline(device, opaqueAlphaPipeline_, nullptr);
    vkDestroyPipelineLayout(device, opaqueAlphaLayout_, nullptr);
    destroy(pointerPixel_);
    vkDestroySampler(device, textureSampler, nullptr);
    vkDestroySampler(device, sampler, nullptr);
    vkDestroyCommandPool(device, uploadPool_, nullptr);
    vkDestroyDescriptorPool(device, descriptors, nullptr);
    auto surface = swap_.Surface;
    ImGui_ImplVulkanH_DestroyWindow(instance, device, &swap_, nullptr);
    swap_.Surface = surface;
    vkDestroyDevice(device, nullptr);
  }
  if (instance && swap_.Surface)
    vkDestroySurfaceKHR(instance, swap_.Surface, nullptr);
  if (instance)
    vkDestroyInstance(instance, nullptr);
  if (current == this)
    current = nullptr;
}
void Context::idle() {
  check(vkDeviceWaitIdle(device));
  lastSubmit_ = VK_NULL_HANDLE;
}
void Context::resize() {
  int w, h;
  SDL_GetWindowSizeInPixels(window_, &w, &h);
  if (w <= 0 || h <= 0) {
    rebuild_ = true;
    return;
  }
  idle();
  pointerPixelPending_=false;
  VkPresentModeKHR modes[] = {throttle_ > 0 ? VK_PRESENT_MODE_FIFO_KHR
                                            : VK_PRESENT_MODE_IMMEDIATE_KHR,
                              VK_PRESENT_MODE_FIFO_KHR};
  swap_.PresentMode =
      ImGui_ImplVulkanH_SelectPresentMode(physical, swap_.Surface, modes, 2);
  ImGui_ImplVulkanH_CreateOrResizeWindow(
      instance, physical, device, &swap_, family, nullptr, w, h, 2,
      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
          VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
  rebuild_ = false;
}
void Context::setThrottle(int rate) {
  if ((rate > 0) != (throttle_ > 0))
    rebuild_ = true;
  throttle_ = rate;
}
void Context::initializeImGui() {
  ImGui_ImplVulkan_InitInfo i{};
  i.ApiVersion = VK_API_VERSION_1_1;
  i.Instance = instance;
  i.PhysicalDevice = physical;
  i.Device = device;
  i.QueueFamily = family;
  i.Queue = queue;
  i.DescriptorPool = descriptors;
  i.MinImageCount = 2;
  i.ImageCount = swap_.ImageCount;
  i.PipelineInfoMain.RenderPass = swap_.RenderPass;
  i.CheckVkResultFn = check;
  imgui_ = ImGui_ImplVulkan_Init(&i);
  if (!imgui_)
    throw std::runtime_error("ImGui Vulkan initialization failed");
}
void Context::shutdownImGui() {
  if (imgui_) {
    idle();
    ImGui_ImplVulkan_Shutdown();
    imgui_ = false;
  }
}
bool Context::beginFrame() {
  int w, h;
  SDL_GetWindowSizeInPixels(window_, &w, &h);
  if (w <= 0 || h <= 0)
    return false;
  if (w != swap_.Width || h != swap_.Height)
    rebuild_ = true;
  if (rebuild_)
    resize();
  // The scene targets are shared between swapchain images. Finish the previous
  // submission before reusing them or their mapped geometry; no per-draw waits.
  if (lastSubmit_)
    check(vkWaitForFences(device, 1, &lastSubmit_, VK_TRUE, UINT64_MAX));
#ifdef NIJIEXPOSE_DYNAMIC_MOUSE_PASSTHROUGH
#ifdef __linux__
  if (!render::isWaylandWindow())
#endif
  {
    if (render::transparentWindow) {
      int x=0, y=0;
      const bool inside=render::windowPointerPixel(window_,swap_.Width,swap_.Height,x,y);
      const bool valid=pointerPixelPending_ && x==pointerX_ && y==pointerY_;
      const bool transparent=!inside || (valid && static_cast<uint8_t*>(pointerPixel_.mapped)[3]<8);
      // Retain only drags begun in this window. Consume the single-pixel
      // sample after the existing frame fence; no additional GPU wait/readback.
      render::updateWindowMousePassthrough(window_,transparent,!inside || valid);
    } else {
      render::updateWindowMousePassthrough(window_,false);
    }
  }
#endif
  pointerPixelPending_=false;
#ifdef _WIN32
  if (spoutBridge_ && !spoutBridge_->beginFrame())
    return false;
#endif
  auto &sync = swap_.FrameSemaphores[swap_.SemaphoreIndex];
  auto result = vkAcquireNextImageKHR(device, swap_.Swapchain, UINT64_MAX,
                                      sync.ImageAcquiredSemaphore,
                                      VK_NULL_HANDLE, &swap_.FrameIndex);
  if (result == VK_ERROR_OUT_OF_DATE_KHR) {
#ifdef _WIN32
    if (spoutBridge_)
      spoutBridge_->cancelFrame();
#endif
    rebuild_ = true;
    return false;
  }
  if (result == VK_SUBOPTIMAL_KHR)
    rebuild_ = true;
  else
    check(result);
  auto &f = swap_.Frames[swap_.FrameIndex];
  check(vkWaitForFences(device, 1, &f.Fence, VK_TRUE, UINT64_MAX));
  check(vkResetCommandPool(device, f.CommandPool, 0));
  command = f.CommandBuffer;
  VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  b.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  check(vkBeginCommandBuffer(command, &b));
  return true;
}
void Context::makePresentationOpaque() {
  if (!opaqueAlphaPipeline_) {
    if (!opaqueAlphaLayout_) {
      VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
      VkPushConstantRange matte{VK_SHADER_STAGE_FRAGMENT_BIT,0,4*sizeof(float)};
      layout.pushConstantRangeCount=1;
      layout.pPushConstantRanges=&matte;
      check(vkCreatePipelineLayout(device, &layout, nullptr, &opaqueAlphaLayout_));
    }
    VkShaderModule modules[2]{};
    auto createShader = [&](const auto &code, VkShaderModule &module) {
      VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
      info.codeSize = sizeof(code);
      info.pCode = code;
      check(vkCreateShaderModule(device, &info, nullptr, &module));
    };
    try {
      createShader(opaque_alpha_vert, modules[0]);
      createShader(opaque_alpha_frag, modules[1]);
      VkPipelineShaderStageCreateInfo stages[2]{};
      for (int i = 0; i < 2; ++i) {
        stages[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[i].stage = i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
        stages[i].module = modules[i];
        stages[i].pName = "main";
      }
      VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
      VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
      assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
      VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
      viewport.viewportCount = viewport.scissorCount = 1;
      VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
      raster.polygonMode = VK_POLYGON_MODE_FILL;
      raster.cullMode = VK_CULL_MODE_NONE;
      raster.lineWidth = 1;
      VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
      samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
      VkPipelineColorBlendAttachmentState attachment{};
      attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                  VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
      attachment.blendEnable=VK_TRUE;
      attachment.srcColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
      attachment.dstColorBlendFactor=VK_BLEND_FACTOR_ONE;
      attachment.colorBlendOp=VK_BLEND_OP_ADD;
      attachment.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;
      attachment.dstAlphaBlendFactor=VK_BLEND_FACTOR_ZERO;
      attachment.alphaBlendOp=VK_BLEND_OP_ADD;
      VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
      blend.attachmentCount = 1;
      blend.pAttachments = &attachment;
      VkDynamicState states[]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
      VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
      dynamic.dynamicStateCount = 2;
      dynamic.pDynamicStates = states;
      VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
      info.stageCount = 2;
      info.pStages = stages;
      info.pVertexInputState = &vertex;
      info.pInputAssemblyState = &assembly;
      info.pViewportState = &viewport;
      info.pRasterizationState = &raster;
      info.pMultisampleState = &samples;
      info.pColorBlendState = &blend;
      info.pDynamicState = &dynamic;
      info.layout = opaqueAlphaLayout_;
      info.renderPass = swap_.RenderPass;
      check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &opaqueAlphaPipeline_));
    } catch (...) {
      for (auto module : modules) vkDestroyShaderModule(device, module, nullptr);
      throw;
    }
    for (auto module : modules) vkDestroyShaderModule(device, module, nullptr);
  }
  VkViewport viewport{0, 0, float(swap_.Width), float(swap_.Height), 0, 1};
  VkRect2D scissor{{0, 0}, {uint32_t(swap_.Width), uint32_t(swap_.Height)}};
  vkCmdSetViewport(command, 0, 1, &viewport);
  vkCmdSetScissor(command, 0, 1, &scissor);
  vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, opaqueAlphaPipeline_);
  vkCmdPushConstants(command,opaqueAlphaLayout_,VK_SHADER_STAGE_FRAGMENT_BIT,0,
                     4*sizeof(float),render::backgroundColor.data());
  vkCmdDraw(command, 3, 1, 0, 0);
}
void Context::present(ImDrawData *data, Image &scene) {
  auto &f = swap_.Frames[swap_.FrameIndex];
  auto &sync = swap_.FrameSemaphores[swap_.SemaphoreIndex];
  // Copy the finished scene without applying ImGui's straight-alpha blending
  // a second time. The UI render pass then loads and overlays this image.
  Image back;
  back.handle = f.Backbuffer;
  transition(command, back, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  transition(command, scene, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
  VkImageBlit blit{};
  blit.srcSubresource =
      blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  blit.srcOffsets[1] = {int32_t(scene.width), int32_t(scene.height), 1};
  blit.dstOffsets[1] = {swap_.Width, swap_.Height, 1};
  vkCmdBlitImage(command, scene.handle, scene.layout, back.handle, back.layout,
                 1, &blit, VK_FILTER_NEAREST);
  transition(command, scene, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  transition(command, back, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
  VkRenderPassBeginInfo r{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
  r.renderPass = swap_.RenderPass;
  r.framebuffer = f.Framebuffer;
  r.renderArea.extent = {uint32_t(swap_.Width), uint32_t(swap_.Height)};
  r.clearValueCount = 1;
  r.pClearValues = &swap_.ClearValue;
  vkCmdBeginRenderPass(command, &r, VK_SUBPASS_CONTENTS_INLINE);
  // Keep scene/export alpha intact. Composite the opaque preview only when
  // desktop alpha was not explicitly requested.
  if (!render::usesDesktopAlpha())
    makePresentationOpaque();
  ImGui_ImplVulkan_RenderDrawData(data, command);
  vkCmdEndRenderPass(command);
#ifdef NIJIEXPOSE_DYNAMIC_MOUSE_PASSTHROUGH
#ifdef __linux__
  bool updateWaylandRegion = false;
  if (render::isWaylandWindow()) {
    const auto format=swap_.SurfaceFormat.format;
    if(render::canUpdateWaylandInputRegion(window_) &&
       (format==VK_FORMAT_B8G8R8A8_UNORM || format==VK_FORMAT_R8G8B8A8_UNORM ||
        format==VK_FORMAT_B8G8R8A8_SRGB || format==VK_FORMAT_R8G8B8A8_SRGB)) {
      ensureBuffer(pointerPixel_, VkDeviceSize(swap_.Width) * swap_.Height * 4,
                   VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
      back.layout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
      transition(command,back,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
      VkBufferImageCopy copy{};
      copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
      copy.imageExtent={uint32_t(swap_.Width),uint32_t(swap_.Height),1};
      vkCmdCopyImageToBuffer(command,back.handle,back.layout,pointerPixel_.handle,1,&copy);
      transition(command,back,VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
      updateWaylandRegion = true;
    }
  } else
#endif
  if (render::transparentWindow && render::windowPointerPixel(window_,swap_.Width,swap_.Height,pointerX_,pointerY_)) {
    ensureBuffer(pointerPixel_,4,VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    // Sample the final image, including any panel opened from the tray.
    back.layout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    transition(command,back,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy copy{};
    copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    copy.imageOffset={pointerX_,pointerY_,0};
    copy.imageExtent={1,1,1};
    vkCmdCopyImageToBuffer(command,back.handle,back.layout,pointerPixel_.handle,1,&copy);
    transition(command,back,VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    pointerPixelPending_=true;
  }
#endif
#ifdef _WIN32
  if (spoutBridge_)
    spoutBridge_->releaseImage(command, scene);
#endif
  check(vkEndCommandBuffer(command));
  VkPipelineStageFlags wait = VK_PIPELINE_STAGE_TRANSFER_BIT;
  VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  s.waitSemaphoreCount = 1;
  s.pWaitSemaphores = &sync.ImageAcquiredSemaphore;
  s.pWaitDstStageMask = &wait;
  s.commandBufferCount = 1;
  s.pCommandBuffers = &command;
  s.signalSemaphoreCount = 1;
  s.pSignalSemaphores =
      &swap_.FrameSemaphores[swap_.FrameIndex].RenderCompleteSemaphore;
  check(vkResetFences(device, 1, &f.Fence));
  check(vkQueueSubmit(queue, 1, &s, f.Fence));
  lastSubmit_ = f.Fence;
#if defined(__linux__) && defined(NIJIEXPOSE_DYNAMIC_MOUSE_PASSTHROUGH)
  if (updateWaylandRegion) {
    // wl_surface input regions take effect with the next buffer commit.
    // Publish the mask for this frame before WSI presents its buffer.
    check(vkWaitForFences(device, 1, &f.Fence, VK_TRUE, UINT64_MAX));
    lastSubmit_ = VK_NULL_HANDLE;
    auto *pixels = static_cast<const unsigned char *>(pointerPixel_.mapped);
    if (!(pointerPixel_.memoryFlags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT)) {
      // Some drivers only expose uncached coherent memory. Copy it in bulk
      // before scanning individual alpha bytes or revisiting scaled pixels.
      waylandReadbackScratch_.resize(size_t(swap_.Width) * swap_.Height * 4);
      std::memcpy(waylandReadbackScratch_.data(), pixels, waylandReadbackScratch_.size());
      pixels = waylandReadbackScratch_.data();
    }
    render::updateWaylandInputRegion(window_, pixels, swap_.Width, swap_.Height, false);
  }
#endif
  VkPresentInfoKHR p{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
  p.waitSemaphoreCount = 1;
  p.pWaitSemaphores =
      &swap_.FrameSemaphores[swap_.FrameIndex].RenderCompleteSemaphore;
  p.swapchainCount = 1;
  p.pSwapchains = &swap_.Swapchain;
  p.pImageIndices = &swap_.FrameIndex;
  auto result = vkQueuePresentKHR(queue, &p);
  if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR)
    rebuild_ = true;
  else
    check(result);
  swap_.SemaphoreIndex = (swap_.SemaphoreIndex + 1) % swap_.SemaphoreCount;
  command = VK_NULL_HANDLE;
}
uint32_t Context::memoryType(uint32_t bits, VkMemoryPropertyFlags flags,
                             VkMemoryPropertyFlags preferred,
                             VkMemoryPropertyFlags *selected) const {
  VkPhysicalDeviceMemoryProperties p;
  vkGetPhysicalDeviceMemoryProperties(physical, &p);
  uint32_t index = p.memoryTypeCount;
  for (uint32_t i = 0; i < p.memoryTypeCount; ++i) {
    const auto properties = p.memoryTypes[i].propertyFlags;
    if (!(bits & (1u << i)) || (properties & flags) != flags)
      continue;
    if ((properties & preferred) == preferred) {
      index = i;
      break;
    }
    if (index == p.memoryTypeCount)
      index = i;
  }
  if (index == p.memoryTypeCount)
    throw std::runtime_error("No suitable Vulkan memory type");
  if (selected)
    *selected = p.memoryTypes[index].propertyFlags;
  return index;
}
void Context::destroy(Buffer &b) {
  if (b.mapped)
    vkUnmapMemory(device, b.memory);
  if (b.handle)
    vkDestroyBuffer(device, b.handle, nullptr);
  if (b.memory)
    vkFreeMemory(device, b.memory, nullptr);
  b = {};
}
void Context::ensureBuffer(Buffer &b, VkDeviceSize bytes,
                           VkBufferUsageFlags usage,
                           VkMemoryPropertyFlags preferredMemory) {
  if (bytes <= b.capacity)
    return;
  destroy(b);
  b.capacity = std::max<VkDeviceSize>(4096, bytes * 2);
  VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  ci.size = b.capacity;
  ci.usage = usage;
  check(vkCreateBuffer(device, &ci, nullptr, &b.handle));
  VkMemoryRequirements req;
  vkGetBufferMemoryRequirements(device, b.handle, &req);
  VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  a.allocationSize = req.size;
  a.memoryTypeIndex =
      memoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                         VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 preferredMemory, &b.memoryFlags);
  check(vkAllocateMemory(device, &a, nullptr, &b.memory));
  check(vkBindBufferMemory(device, b.handle, b.memory, 0));
  check(vkMapMemory(device, b.memory, 0, VK_WHOLE_SIZE, 0, &b.mapped));
}
VkSampler Context::createSampler(VkFilter filter, VkSamplerAddressMode address,
                                 float anisotropy,bool mipmaps) {
  VkSamplerCreateInfo s{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  s.magFilter = s.minFilter = filter;
  s.addressModeU = s.addressModeV = s.addressModeW = address;
  s.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
  s.maxAnisotropy = 1.f;
  if (filter == VK_FILTER_LINEAR) {
    s.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    s.maxLod = mipmaps ? VK_LOD_CLAMP_NONE : 0.f;
    s.maxAnisotropy = std::clamp(anisotropy, 1.f, maxSamplerAnisotropy_);
    s.anisotropyEnable = s.maxAnisotropy > 1.f;
  }
  VkSampler result{};
  check(vkCreateSampler(device, &s, nullptr, &result));
  return result;
}
Image Context::createImage(uint32_t w, uint32_t h, VkFormat format,
                           VkImageUsageFlags usage, VkImageAspectFlags aspect,
                           uint32_t mipLevels) {
  Image t;
  t.width = w;
  t.height = h;
  t.format = format;
  t.mipLevels = mipLevels;
  VkImageCreateInfo i{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  i.imageType = VK_IMAGE_TYPE_2D;
  i.format = format;
  i.extent = {w, h, 1};
  i.mipLevels = mipLevels;
  i.arrayLayers = 1;
  i.samples = VK_SAMPLE_COUNT_1_BIT;
  i.tiling = VK_IMAGE_TILING_OPTIMAL;
  i.usage = usage;
  check(vkCreateImage(device, &i, nullptr, &t.handle));
  try {
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, t.handle, &req);
    VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    a.allocationSize = req.size;
    a.memoryTypeIndex =
        memoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    check(vkAllocateMemory(device, &a, nullptr, &t.memory));
    check(vkBindImageMemory(device, t.handle, t.memory, 0));
    VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    v.image = t.handle;
    v.viewType = VK_IMAGE_VIEW_TYPE_2D;
    v.format = format;
    v.subresourceRange = {aspect, 0, 1, 0, 1};
    check(vkCreateImageView(device, &v, nullptr, &t.view));
    if (mipLevels > 1) {
      v.subresourceRange.levelCount = mipLevels;
      check(vkCreateImageView(device, &v, nullptr, &t.mipView));
    }
  } catch (...) {
    destroy(t);
    throw;
  }
  return t;
}
void Context::destroy(Image &t) {
  if (t.ui && imgui_)
    ImGui_ImplVulkan_RemoveTexture(t.ui);
  if (t.mipView)
    vkDestroyImageView(device, t.mipView, nullptr);
  if (t.view)
    vkDestroyImageView(device, t.view, nullptr);
  if (t.handle)
    vkDestroyImage(device, t.handle, nullptr);
  if (t.memory)
    vkFreeMemory(device, t.memory, nullptr);
  t = {};
}
void Context::transition(VkCommandBuffer cmd, Image &t, VkImageLayout layout,
                         VkImageAspectFlags aspect) {
  if (t.layout == layout && !t.externalOwned)
    return;
  VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  b.oldLayout = t.layout;
  b.newLayout = layout;
  b.srcQueueFamilyIndex =
      t.externalOwned ? VK_QUEUE_FAMILY_EXTERNAL : VK_QUEUE_FAMILY_IGNORED;
  b.dstQueueFamilyIndex = t.externalOwned ? family : VK_QUEUE_FAMILY_IGNORED;
  b.image = t.handle;
  b.subresourceRange = {aspect, 0, 1, 0, 1};
  b.srcAccessMask =
      (t.externalOwned || t.layout == VK_IMAGE_LAYOUT_UNDEFINED)
          ? 0
          : VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
  b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                       VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0,
                       nullptr, 1, &b);
  t.layout = layout;
  t.externalOwned = false;
}
void Context::finishTexture(VkCommandBuffer cmd, Image &t) {
  if (t.mipLevels == 1) {
    transition(cmd, t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return;
  }

  auto barrier = [&](uint32_t first, uint32_t count, VkImageLayout oldLayout,
                     VkImageLayout newLayout, VkPipelineStageFlags srcStage,
                     VkAccessFlags srcAccess, VkPipelineStageFlags dstStage,
                     VkAccessFlags dstAccess) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.oldLayout = oldLayout;
    b.newLayout = newLayout;
    b.srcAccessMask = srcAccess;
    b.dstAccessMask = dstAccess;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = t.handle;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, first, count, 0, 1};
    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
  };

  constexpr auto transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
  constexpr auto sample = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
  constexpr auto src = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
  constexpr auto dst = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  constexpr auto sampled = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  transition(cmd, t, src);
  const bool firstUpload = t.mipLayout == VK_IMAGE_LAYOUT_UNDEFINED;
  barrier(1, t.mipLevels - 1, t.mipLayout, dst,
          firstUpload ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : sample,
          firstUpload ? 0 : VK_ACCESS_SHADER_READ_BIT,
          transfer, VK_ACCESS_TRANSFER_WRITE_BIT);

  int32_t width = int32_t(t.width), height = int32_t(t.height);
  for (uint32_t level = 1; level < t.mipLevels; ++level) {
    if (level > 1)
      barrier(level - 1, 1, dst, src, transfer, VK_ACCESS_TRANSFER_WRITE_BIT,
              transfer, VK_ACCESS_TRANSFER_READ_BIT);
    const int32_t nextWidth = std::max(1, width / 2);
    const int32_t nextHeight = std::max(1, height / 2);
    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, 1};
    blit.srcOffsets[1] = {width, height, 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
    blit.dstOffsets[1] = {nextWidth, nextHeight, 1};
    vkCmdBlitImage(cmd, t.handle, src, t.handle, dst, 1, &blit, VK_FILTER_LINEAR);
    width = nextWidth;
    height = nextHeight;
  }
  barrier(0, t.mipLevels - 1, src, sampled, transfer, VK_ACCESS_TRANSFER_READ_BIT,
          sample, VK_ACCESS_SHADER_READ_BIT);
  barrier(t.mipLevels - 1, 1, dst, sampled, transfer, VK_ACCESS_TRANSFER_WRITE_BIT,
          sample, VK_ACCESS_SHADER_READ_BIT);
  t.layout = t.mipLayout = sampled;
}
void Context::immediate(const std::function<void(VkCommandBuffer)> &fn) {
  VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  a.commandPool = uploadPool_;
  a.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  a.commandBufferCount = 1;
  VkCommandBuffer cmd;
  check(vkAllocateCommandBuffers(device, &a, &cmd));
  VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  b.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  check(vkBeginCommandBuffer(cmd, &b));
  fn(cmd);
  check(vkEndCommandBuffer(cmd));
  VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  s.commandBufferCount = 1;
  s.pCommandBuffers = &cmd;
  check(vkQueueSubmit(queue, 1, &s, VK_NULL_HANDLE));
  check(vkQueueWaitIdle(queue));
  vkFreeCommandBuffers(device, uploadPool_, 1, &cmd);
}
void Context::upload(Image &t, const std::vector<uint8_t> &pixels) {
  if (pixels.size() != size_t(t.width) * t.height * 4)
    throw std::runtime_error("Invalid Vulkan RGBA texture size");
  Buffer staging;
  ensureBuffer(staging, pixels.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
  std::memcpy(staging.mapped, pixels.data(), pixels.size());
  immediate([&](VkCommandBuffer cmd) {
    transition(cmd, t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy c{};
    c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.imageExtent = {t.width, t.height, 1};
    vkCmdCopyBufferToImage(cmd, staging.handle, t.handle, t.layout, 1, &c);
    finishTexture(cmd, t);
  });
  destroy(staging);
}
std::vector<uint8_t> Context::read(Image &t) {
#ifdef _WIN32
  const bool sharedRead = t.externalOwned;
  // beginFrame already holds the sender mutex when a viewport dump is
  // requested from the application's update callbacks.
  const bool acquireForRead = sharedRead && !command;
  if (acquireForRead && (!spoutBridge_ || !spoutBridge_->beginFrame()))
    throw std::runtime_error("Shared render target is busy");
  struct Unlock {
    SpoutBridge *bridge;
    ~Unlock() {
      if (bridge)
        bridge->cancelFrame();
    }
  } unlock{acquireForRead ? spoutBridge_ : nullptr};
#endif
  Buffer b;
  auto bytes = size_t(t.width) * t.height * 4;
  ensureBuffer(b, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
  immediate([&](VkCommandBuffer cmd) {
    auto old = t.layout;
    transition(cmd, t, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy c{};
    c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.imageExtent = {t.width, t.height, 1};
    vkCmdCopyImageToBuffer(cmd, t.handle, t.layout, b.handle, 1, &c);
    transition(cmd, t, old);
#ifdef _WIN32
    if (sharedRead)
      spoutBridge_->releaseImage(cmd, t);
#endif
  });
  std::vector<uint8_t> result(bytes);
  std::memcpy(result.data(), b.mapped, bytes);
  destroy(b);
  return result;
}
ImTextureID Context::texture(Image &t) {
  if (!t.ui)
    t.ui = ImGui_ImplVulkan_AddTexture(
        t.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  return reinterpret_cast<ImTextureID>(t.ui);
}
} // namespace nijiexpose::vulkan
