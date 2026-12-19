#pragma once
#include "render/texture_backend.hpp"
#include <core/puppet.hpp>
#include <core/unity_native.hpp>
#include "dynamic_composite.hpp"
#include <unordered_map>
namespace nijiexpose::ogl {
class Backend final : public TextureBackend {
    struct TextureInfo {
        int width, height, channels;
        bool stencil;
        bool mipmaps = false;
        bool samplerMipmaps = true;
        nicxlive::core::Filtering filtering = nicxlive::core::Filtering::Linear;
    };
    std::unordered_map<uint32_t, TextureInfo> textures;
    std::vector<DynamicCompositePass> composites;
    UnityResourceCallbacks resourceCallbacks{};
    float maxAnisotropy = 1.f;
    void setTextureMipmapSampling(uint32_t,bool) override;
public:
    void initializeRenderer() override;
    void initializeDrawableResources() override;
    void bindDrawableVao() override;
    void createDrawableBuffers(nicxlive::core::RenderResourceHandle&) override;
    void disposeDrawableBuffers(nicxlive::core::RenderResourceHandle) override;
    void uploadDrawableIndices(nicxlive::core::RenderResourceHandle, const std::vector<uint16_t>&) override;
    void uploadSharedVertexBuffer(const nicxlive::core::common::Vec2Array&) override;
    void uploadSharedUvBuffer(const nicxlive::core::common::Vec2Array&) override;
    void uploadSharedDeformBuffer(const nicxlive::core::common::Vec2Array&) override;
    void drawDrawableElements(nicxlive::core::RenderResourceHandle, size_t) override;
    void setDebugPointSize(float) override;
    void setDebugLineWidth(float) override;
    void uploadDebugBuffer(const std::vector<vec3>&, const std::vector<uint16_t>&) override;
    void drawDebugPoints(const vec4&, const mat4&) override;
    void drawDebugLines(const vec4&, const mat4&) override;
    void beginMask(bool) override;
    void applyMask(const MaskApplyPacket&) override;
    void beginMaskContent() override;
    void endMask() override;
    uint32_t createTexture(const std::vector<uint8_t>&, int, int, int, bool) override;
    void updateTexture(uint32_t, const std::vector<uint8_t>&, int, int, int) override;
    void setTextureParams(uint32_t, nicxlive::core::Filtering, nicxlive::core::Wrapping, float) override;
    void refreshTextureMipmaps(uint32_t);
    void disposeTexture(uint32_t) override;
    std::vector<uint8_t> readTexture(uint32_t) override;
    void generateTextureMipmap(uint32_t) override;
    float maxTextureAnisotropy() override;
    bool supportsAdvancedBlend() override;
    bool supportsAdvancedBlendCoherent() override;
    void setAdvancedBlendCoherent(bool) override;
    void setLegacyBlendMode(BlendMode) override;
    void setAdvancedBlendEquation(BlendMode) override;
    void issueBlendBarrier() override;
    void bindTextureId(uint32_t,uint32_t) override;
    void readTextureData(uint32_t,int,bool,std::vector<uint8_t>&) override;
    void bindTextureHandle(std::shared_ptr<nicxlive::core::RenderTextureHandle>,unsigned) override;
    void drawPuppet(nicxlive::core::Puppet&);
    void beginDynamicComposite(DynamicCompositePass&) override;
    void endDynamicComposite(DynamicCompositePass&) override;
    void destroyDynamicComposite(const std::shared_ptr<DynamicCompositeSurface>&) override;
    void drawPartPacket(const nicxlive::core::nodes::PartDrawPacket&) override;
    void resizeViewportTargets(int, int) override;
    void dumpViewport(std::vector<uint8_t>&, int, int) override;
    nicxlive::core::RenderResourceHandle renderImageHandle() override;
    nicxlive::core::RenderResourceHandle framebufferHandle() override;
    nicxlive::core::RenderResourceHandle mainAlbedoHandle() override;
    nicxlive::core::RenderResourceHandle mainEmissiveHandle() override;
    nicxlive::core::RenderResourceHandle mainBumpHandle() override;
    nicxlive::core::RenderResourceHandle blendFramebufferHandle() override;
    nicxlive::core::RenderResourceHandle blendAlbedoHandle() override;
    nicxlive::core::RenderResourceHandle blendEmissiveHandle() override;
    nicxlive::core::RenderResourceHandle blendBumpHandle() override;
    void beginScene() override;
    void endScene() override;
    void postProcessScene() override;
    void addBasicLightingPostProcess() override;
    void setDifferenceAggregationEnabled(bool) override;
    bool isDifferenceAggregationEnabled() override;
    void setDifferenceAggregationRegion(const nicxlive::core::DifferenceEvaluationRegion&) override;
    nicxlive::core::DifferenceEvaluationRegion getDifferenceAggregationRegion() override;
    bool evaluateDifferenceAggregation(nicxlive::core::RenderResourceHandle,int,int) override;
    bool fetchDifferenceAggregationResult(nicxlive::core::DifferenceEvaluationResult&) override;
    void drawTextureAtPart(const nicxlive::core::Texture&, const std::shared_ptr<nicxlive::core::nodes::Part>&) override;
    void drawTextureAtPosition(const nicxlive::core::Texture&, const vec2&, float, const vec3&, const vec3&) override;
    void drawTextureAtRect(const nicxlive::core::Texture&, const nicxlive::core::Rect&, const nicxlive::core::Rect&, float, const vec3&, const vec3&, void*, void*) override;
};
void enableTextureMipmaps(const nicxlive::core::Texture&);
}
