// nijimi OpenGL host: resource operations and playback of nicxlive command queues.
#include "backend.hpp"
#include "probes.hpp"
#include "runtime.hpp"
#include "drawable.hpp"
#include "debug.hpp"
#include "part.hpp"
#include "mask.hpp"
#include "blending.hpp"
#include "draw_texture.hpp"
#include <core/render/backend_queue.hpp>
#include <core/render/shared_deform_buffer.hpp>
#include "difference.hpp"
#include <algorithm>
#include <stdexcept>
namespace nijiexpose::ogl {
void Backend::initializeRenderer() {
    resourceCallbacks.userData=this;
    resourceCallbacks.createTexture=[](int w,int h,int channels,int,int,bool,bool stencil,void* user)->size_t {
        auto& self=*static_cast<Backend*>(user);
        GLuint id{}; oglCreateTextureHandle(id);
        self.textures.emplace(id,TextureInfo{w,h,channels,stencil});
        oglUploadTextureData(id,w,h,channels,channels,stencil,{});
        self.setTextureParams(id,nicxlive::core::Filtering::Linear,nicxlive::core::Wrapping::Clamp,
                              self.maxAnisotropy/2.0f);
        return id;
    };
    resourceCallbacks.updateTexture=[](size_t handle,const uint8_t* data,size_t length,int w,int h,int channels,void* user) {
        auto& self=*static_cast<Backend*>(user);
        auto it=self.textures.find(static_cast<uint32_t>(handle));
        if(it==self.textures.end() || !data || w<=0 || h<=0 || channels<1 || channels>4)return;
        const auto expected=static_cast<size_t>(w)*h*channels;
        if(length<expected)return;
        std::vector<uint8_t> pixels(data,data+expected);
        const auto& info=it->second;
        oglUploadTextureData(static_cast<uint32_t>(handle),w,h,channels,info.channels,info.stencil,pixels);
        if(info.mipmaps) oglGenerateTextureMipmap(static_cast<uint32_t>(handle));
        oglRecordCpuTexture(static_cast<uint32_t>(handle),w,h,channels,pixels);
    };
    resourceCallbacks.releaseTexture=[](size_t handle,void* user) {
        auto& self=*static_cast<Backend*>(user);
        auto id=static_cast<uint32_t>(handle);
        if(self.textures.erase(id)) { oglReleaseCpuTexture(id); oglDeleteTextureHandle(id); }
    };
    loadApi();
    if(SDL_GL_ExtensionSupported("GL_ARB_texture_filter_anisotropic") ||
       SDL_GL_ExtensionSupported("GL_EXT_texture_filter_anisotropic"))
        maxAnisotropy=oglMaxTextureAnisotropy();
    oglInitRenderer();
    oglInitDrawableBackend();
    oglInitPartBackendResources();
    oglInitMaskBackend();
}
void Backend::initializeDrawableResources() {
    // nicxlive initializes drawable resources before calling initializeRenderer.
    if (!glGenVertexArrays) loadApi();
    oglInitDrawableBackend();
}
void Backend::bindDrawableVao() { oglBindDrawableVao(); }
void Backend::createDrawableBuffers(nicxlive::core::RenderResourceHandle& id) { uint32_t buffer=0; oglCreateDrawableBuffers(buffer); id=buffer; }
void Backend::disposeDrawableBuffers(nicxlive::core::RenderResourceHandle id) { oglDisposeDrawableBuffers(id); }
void Backend::uploadDrawableIndices(nicxlive::core::RenderResourceHandle id, const std::vector<uint16_t>& data) { oglUploadDrawableIndices(id,data); }
void Backend::uploadSharedVertexBuffer(const Vec2Array& data) { oglUploadSharedVertexBuffer(data); }
void Backend::uploadSharedUvBuffer(const Vec2Array& data) { oglUploadSharedUvBuffer(data); }
void Backend::uploadSharedDeformBuffer(const Vec2Array& data) { oglUploadSharedDeformBuffer(data); }
void Backend::drawDrawableElements(nicxlive::core::RenderResourceHandle id, size_t count) { oglDrawDrawableElements(id,count); }
void Backend::setDebugPointSize(float value) { oglSetDebugPointSize(value); }
void Backend::setDebugLineWidth(float value) { oglSetDebugLineWidth(value); }
void Backend::uploadDebugBuffer(const std::vector<vec3>& points, const std::vector<uint16_t>& indices) { oglUploadDebugBuffer(points,indices); }
void Backend::drawDebugPoints(const vec4& color, const mat4& matrix) { oglDrawDebugPoints(color,matrix); }
void Backend::drawDebugLines(const vec4& color, const mat4& matrix) { oglDrawDebugLines(color,matrix); }
void Backend::beginMask(bool stencil) { oglBeginMask(stencil); }
void Backend::applyMask(const MaskApplyPacket& packet) { oglExecuteMaskApplyPacket(packet); }
void Backend::beginMaskContent() { oglBeginMaskContent(); }
void Backend::endMask() { oglEndMask(); }
uint32_t Backend::createTexture(const std::vector<uint8_t>& data,int w,int h,int channels,bool stencil) {
    auto id=static_cast<uint32_t>(resourceCallbacks.createTexture(w,h,channels,1,0,false,stencil,resourceCallbacks.userData));
    updateTexture(id,data,w,h,channels);
    return id;
}
void Backend::updateTexture(uint32_t id,const std::vector<uint8_t>& data,int w,int h,int channels) {
    resourceCallbacks.updateTexture(id,data.data(),data.size(),w,h,channels,resourceCallbacks.userData);
}

void Backend::setTextureParams(uint32_t id,nicxlive::core::Filtering filter,nicxlive::core::Wrapping wrap,float anisotropy) {
    auto& info=textures.at(id);
    info.filtering=filter;
    const bool linear=filter==nicxlive::core::Filtering::Linear;
    oglApplyTextureFiltering(id,linear ? Filtering::Linear : Filtering::Nearest,linear && info.mipmaps && info.samplerMipmaps);
    oglApplyTextureWrapping(id,static_cast<Wrapping>(wrap));
    if(maxAnisotropy>1.f)
        oglApplyTextureAnisotropy(id,linear ? std::clamp(anisotropy,1.f,maxAnisotropy) : 1.f);
}
void Backend::refreshTextureMipmaps(uint32_t id) {
    auto found=textures.find(id);
    if(found==textures.end()) return;
    auto& info=found->second;
    if(info.stencil || info.width<=0 || info.height<=0 || std::max(info.width,info.height)==1) return;
    GLint previous{};
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&previous);
    oglGenerateTextureMipmap(id);
    if(!info.mipmaps && info.samplerMipmaps && info.filtering==nicxlive::core::Filtering::Linear)
        oglApplyTextureFiltering(id,Filtering::Linear,true);
    info.mipmaps=true;
    glBindTexture(GL_TEXTURE_2D,static_cast<GLuint>(previous));
}
void enableTextureMipmaps(const nicxlive::core::Texture& texture) {
    if(auto backend=std::dynamic_pointer_cast<Backend>(nicxlive::core::getCurrentRenderBackend()))
        backend->refreshTextureMipmaps(texture.backendId());
}
std::vector<uint8_t> Backend::readTexture(uint32_t id) {
    const auto& info=textures.at(id);
    std::vector<uint8_t> data(static_cast<size_t>(info.width)*info.height*info.channels);
    oglReadTextureData(id,info.channels,info.stencil,data);
    return data;
}
void Backend::generateTextureMipmap(uint32_t id) { refreshTextureMipmaps(id); }
float Backend::maxTextureAnisotropy() { return maxAnisotropy; }
void Backend::setTextureMipmapSampling(uint32_t id,bool enabled) { textures.at(id).samplerMipmaps=enabled; }
bool Backend::supportsAdvancedBlend() { return SDL_GL_ExtensionSupported("GL_KHR_blend_equation_advanced"); }
bool Backend::supportsAdvancedBlendCoherent() { return SDL_GL_ExtensionSupported("GL_KHR_blend_equation_advanced_coherent"); }
void Backend::setAdvancedBlendCoherent(bool enabled) {
    // nicxlive applies blend capabilities before initializing drawable resources.
    if (!glEnable || !glDisable) loadApi();
    oglSetAdvancedBlendCoherent(enabled);
}
void Backend::setLegacyBlendMode(BlendMode mode) { oglSetLegacyBlendMode(mode); }
void Backend::setAdvancedBlendEquation(BlendMode mode) { oglSetAdvancedBlendEquation(mode); }
void Backend::issueBlendBarrier() {
    const auto barrier=reinterpret_cast<PFNGLBLENDBARRIERKHRPROC>(SDL_GL_GetProcAddress("glBlendBarrierKHR"));
    if(!barrier)throw std::runtime_error("Missing glBlendBarrierKHR");
    barrier();
}
void Backend::bindTextureId(uint32_t id,uint32_t unit) { oglBindTextureHandle(id,unit); }
void Backend::bindTextureHandle(std::shared_ptr<nicxlive::core::RenderTextureHandle> texture,unsigned unit) {
    oglBindTextureHandle(static_cast<uint32_t>(textureNativeHandle(std::move(texture))),unit);
}
void Backend::readTextureData(uint32_t id,int channels,bool stencil,std::vector<uint8_t>& data) {
    const auto& info=textures.at(id);
    data.resize(size_t(info.width)*info.height*channels);
    oglReadTextureData(id,channels,stencil,data);
}
void Backend::disposeTexture(uint32_t id) { resourceCallbacks.releaseTexture(id,resourceCallbacks.userData); }
void Backend::drawPuppet(nicxlive::core::Puppet& puppet) {
    using namespace nicxlive::core;
    using namespace nicxlive::core::render;
    // The core produces its standard command queue; OpenGL only consumes it,
    // as renderCommands does in nijimi/source/render/opengl/opengl_backend.d.
    auto host=getCurrentRenderBackend();
    auto queue=std::make_shared<QueueRenderBackend>();
    puppet.setRenderBackend(queue);
    setCurrentRenderBackend(host);
    puppet.draw();
    uploadSharedVertexBuffer(sharedVertexBufferData());
    uploadSharedUvBuffer(sharedUvBufferData());
    uploadSharedDeformBuffer(sharedDeformBufferData());
    sharedVertexMarkUploaded(); sharedUvMarkUploaded(); sharedDeformMarkUploaded();
    for(auto& cmd:queue->queue) {
        switch(cmd.kind) {
            case RenderCommandKind::DrawPart: drawPartPacket(cmd.partPacket); break;
            case RenderCommandKind::BeginMask: beginMask(cmd.usesStencil); break;
            case RenderCommandKind::ApplyMask: applyMask(cmd.maskApplyPacket); break;
            case RenderCommandKind::BeginMaskContent: beginMaskContent(); break;
            case RenderCommandKind::EndMask: endMask(); break;
            case RenderCommandKind::BeginDynamicComposite: beginDynamicComposite(cmd.dynamicPass); break;
            case RenderCommandKind::EndDynamicComposite: endDynamicComposite(cmd.dynamicPass); break;
        }
    }
    queue->clear();
}
void Backend::beginDynamicComposite(DynamicCompositePass& pass) {
    composites.push_back(pass);
    oglBeginDynamicComposite(composites.back());
}
void Backend::endDynamicComposite(DynamicCompositePass& pass) {
    if (composites.empty() || composites.back().surface != pass.surface)
        throw std::logic_error("Unbalanced dynamic composite pass");
    oglEndDynamicComposite(composites.back());
    composites.pop_back();
    // GL commands are ordered, so parent draws see the regenerated levels.
    if(pass.surface && pass.surface->textureCount && pass.surface->textures[0]) {
        for(size_t i=0;i<pass.surface->textureCount;++i)
            if(const auto& texture=pass.surface->textures.at(i))
                refreshTextureMipmaps(texture->backendId());
    }
}
void Backend::destroyDynamicComposite(const std::shared_ptr<DynamicCompositeSurface>& surface) { oglDestroyDynamicComposite(surface); }
void Backend::drawPartPacket(const PartDrawPacket& packet) { oglDrawPartPacket(packet); }
void Backend::resizeViewportTargets(int w,int h) { oglResizeViewport(w,h); }
void Backend::dumpViewport(std::vector<uint8_t>& data,int w,int h) { oglDumpViewport(data,w,h); }
nicxlive::core::RenderResourceHandle Backend::renderImageHandle() { return oglGetRenderImage(); }
nicxlive::core::RenderResourceHandle Backend::framebufferHandle() { return oglGetFramebuffer(); }
nicxlive::core::RenderResourceHandle Backend::mainAlbedoHandle() { return oglGetMainAlbedo(); }
nicxlive::core::RenderResourceHandle Backend::mainEmissiveHandle() { return oglGetMainEmissive(); }
nicxlive::core::RenderResourceHandle Backend::mainBumpHandle() { return oglGetMainBump(); }
nicxlive::core::RenderResourceHandle Backend::blendFramebufferHandle() { return oglGetBlendFramebuffer(); }
nicxlive::core::RenderResourceHandle Backend::blendAlbedoHandle() { return oglGetBlendAlbedo(); }
nicxlive::core::RenderResourceHandle Backend::blendEmissiveHandle() { return oglGetBlendEmissive(); }
nicxlive::core::RenderResourceHandle Backend::blendBumpHandle() { return oglGetBlendBump(); }
void Backend::beginScene() { oglBeginScene(); }
void Backend::endScene() { oglEndScene(); }
void Backend::postProcessScene() { oglPostProcessScene(); }
void Backend::addBasicLightingPostProcess() { oglAddBasicLightingPostProcess(); }
void Backend::setDifferenceAggregationEnabled(bool value) { oglSetDifferenceAggregationEnabled(value); }
bool Backend::isDifferenceAggregationEnabled() { return oglIsDifferenceAggregationEnabled(); }
void Backend::setDifferenceAggregationRegion(const DifferenceEvaluationRegion& region) { oglSetDifferenceAggregationRegion(region); }
DifferenceEvaluationRegion Backend::getDifferenceAggregationRegion() { return oglGetDifferenceAggregationRegion(); }
bool Backend::evaluateDifferenceAggregation(nicxlive::core::RenderResourceHandle texture,int w,int h) { return oglEvaluateDifferenceAggregation(texture,w,h); }
bool Backend::fetchDifferenceAggregationResult(DifferenceEvaluationResult& result) { return oglFetchDifferenceAggregationResult(result); }
void Backend::drawTextureAtPart(const Texture& tex,const std::shared_ptr<Part>& part) { oglDrawTextureAtPart(&tex,part); }
void Backend::drawTextureAtPosition(const Texture& tex,const vec2& pos,float opacity,const vec3& color,const vec3& screen) { oglDrawTextureAtPosition(&tex,pos,opacity,color,screen); }
void Backend::drawTextureAtRect(const Texture& tex,const Rect& area,const Rect& uv,float opacity,const vec3& color,const vec3& screen,void* shader,void* camera) {
    oglDrawTextureAtRect(&tex,area,uv,opacity,color,screen,shader ? *static_cast<Shader*>(shader) : Shader{},static_cast<Camera*>(camera));
}
}
