#pragma once
#include <SDL3/SDL.h>
#include <cstdint>
#include <functional>
#include <imgui.h>
#include <imgui_impl_vulkan.h>
#include <memory>
#include <vector>
#include <vulkan/vulkan.h>

namespace nijiexpose::vulkan {
class Backend;
class SpoutBridge;
void check(VkResult result);
struct Buffer {
  VkBuffer handle{};
  VkDeviceMemory memory{};
  VkDeviceSize capacity{};
  void *mapped{};
  VkMemoryPropertyFlags memoryFlags{};
};
struct Image {
  VkImage handle{};
  VkDeviceMemory memory{};
  VkImageView view{};
  VkImageView mipView{};
  VkDescriptorSet ui{};
  VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
  VkImageLayout mipLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
  uint32_t width{}, height{};
  uint32_t mipLevels = 1;
  // Keeps an imported platform allocation alive until its Vulkan image is
  // freed.
  std::shared_ptr<void> externalOwner;
  void *sharedHandle{};
  bool externalOwned = false;
};
// Owns the SDL surface, Vulkan device, swapchain and ImGui renderer. All GPU
// objects are used and retired on the window's rendering thread.
class Context {
  friend class Backend;
  friend class SpoutBridge;
  SpoutBridge *spoutBridge_{};
  Backend *renderBackend_{};
  SDL_Window *window_{};
  ImGui_ImplVulkanH_Window swap_{};
  VkCommandPool uploadPool_{};
  VkFence lastSubmit_{};
  Buffer pointerPixel_{};
#ifdef __linux__
  std::vector<unsigned char> waylandReadbackScratch_;
#endif
  bool pointerPixelPending_ = false;
  int pointerX_ = 0, pointerY_ = 0;
  bool rebuild_ = false, imgui_ = false;
  int throttle_ = 1;
  VkPipeline opaqueAlphaPipeline_{};
  VkPipelineLayout opaqueAlphaLayout_{};
  float maxSamplerAnisotropy_ = 1.f;
  void makePresentationOpaque();
  void release();

public:
  VkInstance instance{};
  VkPhysicalDevice physical{};
  VkDevice device{};
  VkQueue queue{};
  uint32_t family{};
  VkDescriptorPool descriptors{};
  VkSampler sampler{};
  VkSampler textureSampler{};
  VkCommandBuffer command{};
  bool advancedBlendSupported = false;
  bool advancedBlendCoherent = false;
  bool externalWin32Supported = false;
  explicit Context(SDL_Window *window);
  ~Context();
  Context(const Context &) = delete;
  Context &operator=(const Context &) = delete;
  void initializeImGui();
  void shutdownImGui();
  void resize();
  void setThrottle(int rate);
  bool beginFrame();
  void present(ImDrawData *data, Image &scene);
  void idle();
  uint32_t memoryType(uint32_t bits, VkMemoryPropertyFlags flags,
                      VkMemoryPropertyFlags preferred = 0,
                      VkMemoryPropertyFlags *selected = nullptr) const;
  void ensureBuffer(Buffer &, VkDeviceSize, VkBufferUsageFlags,
                    VkMemoryPropertyFlags preferredMemory = 0);
  void destroy(Buffer &);
  Image createImage(uint32_t, uint32_t, VkFormat, VkImageUsageFlags,
                    VkImageAspectFlags = VK_IMAGE_ASPECT_COLOR_BIT,
                    uint32_t mipLevels = 1);
  void destroy(Image &);
  VkSampler createSampler(VkFilter, VkSamplerAddressMode, float anisotropy = 1.f,
                          bool mipmaps = true);
  void transition(VkCommandBuffer, Image &, VkImageLayout,
                  VkImageAspectFlags = VK_IMAGE_ASPECT_COLOR_BIT);
  void finishTexture(VkCommandBuffer, Image &);
  void immediate(const std::function<void(VkCommandBuffer)> &);
  void upload(Image &, const std::vector<uint8_t> &);
  std::vector<uint8_t> read(Image &);
  ImTextureID texture(Image &);
  int width() const { return swap_.Width; }
  int height() const { return swap_.Height; }
};
Context &context();
} // namespace nijiexpose::vulkan
