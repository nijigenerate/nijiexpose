// Adapted from nijigenerate. BSD-2-Clause; see LICENSE.
#pragma once
#include "context.hpp"
#include <array>
#include <core/puppet.hpp>
#include "render/texture_backend.hpp"
#include <map>
#include <memory>

namespace nijiexpose::metal {
class Backend final : public TextureBackend {
  struct Impl;
  std::unique_ptr<Impl> p;
  uint32_t allocateTexture(const std::vector<uint8_t> &, int, int, int, bool mipmapped);
  void flush();
  void setTextureMipmapSampling(uint32_t,bool) override;

public:
  Backend();
  ~Backend() override;
  void shutdown();
  void initializeRenderer() override;
  void createDrawableBuffers(nicxlive::core::RenderResourceHandle &) override;
  void disposeDrawableBuffers(nicxlive::core::RenderResourceHandle) override;
  void uploadDrawableIndices(nicxlive::core::RenderResourceHandle, const std::vector<uint16_t> &) override;
  uint32_t createTexture(const std::vector<uint8_t> &, int, int, int,
                         bool) override;
  void updateTexture(uint32_t, const std::vector<uint8_t> &, int, int,
                     int) override;
  void setTextureParams(uint32_t, nicxlive::core::Filtering,
                        nicxlive::core::Wrapping, float) override;
  void disposeTexture(uint32_t) override;
  std::vector<uint8_t> readTexture(uint32_t) override;
  void generateTextureMipmap(uint32_t) override;
  float maxTextureAnisotropy() override;
  bool supportsAdvancedBlend() override;
  bool supportsAdvancedBlendCoherent() override;
  void setAdvancedBlendCoherent(bool) override;
  void setLegacyBlendMode(nicxlive::core::nodes::BlendMode) override;
  void setAdvancedBlendEquation(nicxlive::core::nodes::BlendMode) override;
  void issueBlendBarrier() override;
  ImTextureID uiTexture(uint32_t);
  void drawPuppet(nicxlive::core::Puppet &);
  void drawPartPacket(const nicxlive::core::nodes::PartDrawPacket &) override;
  void beginMask(bool) override;
  void applyMask(const MaskApplyPacket &) override;
  void beginMaskContent() override;
  void endMask() override;
  void
  beginDynamicComposite(nicxlive::core::DynamicCompositePass &) override;
  void
  endDynamicComposite(nicxlive::core::DynamicCompositePass &) override;
  void destroyDynamicComposite(
      const std::shared_ptr<nicxlive::core::DynamicCompositeSurface> &)
      override;
  void resizeViewportTargets(int, int) override;
  void beginScene() override;
  void endScene() override;
  void postProcessScene() override;
  void addBasicLightingPostProcess() override;
  void dumpViewport(std::vector<uint8_t> &, int, int) override;
  nicxlive::core::RenderResourceHandle renderImageHandle() override;
  nicxlive::core::RenderResourceHandle mainAlbedoHandle() override;
  nicxlive::core::RenderResourceHandle mainEmissiveHandle() override;
  nicxlive::core::RenderResourceHandle mainBumpHandle() override;
  void render();
  Image &sceneImage();
  ImTextureID overlayBlurTexture();
  void drawSprites(uint32_t, const float *, size_t,
                   const nicxlive::core::nodes::Mat4 &);
};
Backend &backend();
ImTextureID uiTexture(uint32_t);
} // namespace nijiexpose::metal
