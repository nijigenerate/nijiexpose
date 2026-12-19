#pragma once
#include <core/render/common.hpp>
#include <span>

namespace nijiexpose {

// Map nicxlive II's texture objects to the texture IDs owned by each renderer.
class TextureBackend : public nicxlive::core::RenderBackend {
    using Bytes=nicxlive::core::SourceTextureBytes;
    using TextureFiltering=nicxlive::core::Filtering;
    using TextureWrapping=nicxlive::core::Wrapping;
    using TextureHandle=std::shared_ptr<nicxlive::core::RenderTextureHandle>;

    struct TextureResource final : nicxlive::core::RenderTextureHandle {
        explicit TextureResource(TextureBackend* backend):owner(backend) {}
        TextureBackend* owner;
        uint32_t id=0;
        int width=0,height=0,channels=0;
        bool stencil=false;
        bool mipmaps=true;
        TextureFiltering filtering=TextureFiltering::Linear;
        TextureWrapping wrapping=TextureWrapping::Clamp;
        float anisotropy=1;
    };

    TextureResource& resource(const TextureHandle& handle) {
        auto value=std::dynamic_pointer_cast<TextureResource>(handle);
        if (!value || value->owner!=this) throw std::invalid_argument("Invalid renderer texture handle");
        return *value;
    }

    static std::vector<uint8_t> convertPixels(std::span<const uint8_t> pixels,int in,int out) {
        if (in<1 || in>4 || out<1 || out>4 || pixels.size()%in!=0)
            throw std::invalid_argument("Invalid texture pixel format");
        if (in==out) return {pixels.begin(),pixels.end()};
        std::vector<uint8_t> result(pixels.size()/in*out);
        for (size_t i=0;i<pixels.size()/in;++i) {
            const auto* from=pixels.data()+i*in;
            auto* to=result.data()+i*out;
            const uint8_t alpha=in==2 ? from[1] : in==4 ? from[3] : 255;
            if (out<=2) {
                to[0]=in<=2 ? from[0] : uint8_t((77*from[0]+150*from[1]+29*from[2])>>8);
                if (out==2) to[1]=alpha;
            } else {
                for (int c=0;c<3;++c) to[c]=in<=2 ? from[0] : from[c];
                if (out==4) to[3]=alpha;
            }
        }
        return result;
    }

    void applySampler(const TextureResource& value) {
        if (value.id) setTextureParams(value.id,value.filtering,value.wrapping,value.anisotropy);
    }

public:
    using RenderBackend::generateTextureMipmap;
    using RenderBackend::uploadDrawableIndices;
    virtual std::vector<uint8_t> readTexture(uint32_t)=0;

    TextureHandle createTextureHandle() override { return std::make_shared<TextureResource>(this); }
    void destroyTextureHandle(TextureHandle handle) override {
        auto& value=resource(handle);
        if (value.id) disposeTexture(std::exchange(value.id,0));
    }
    std::size_t textureNativeHandle(TextureHandle handle) override { return resource(handle).id; }
    std::size_t textureNativeHandle(uint32_t id) override { return id; }

    void uploadTextureData(TextureHandle handle,int w,int h,int in,int out,bool stencil,Bytes data) override {
        auto& value=resource(handle);
        if (value.id && value.width==w && value.height==h && value.channels==out && value.stencil==stencil) {
            if (w>0 && h>0) uploadTextureData(value.id,w,h,in,out,stencil,data);
            return;
        }
        const auto pixels=convertPixels({data.data(),data.size()},in,out);
        const auto id=w==0 && h==0 && pixels.empty()
            ? createTexture({0,0,0,0},1,1,4,false) : createTexture(pixels,w,h,out,stencil);
        if (value.id) disposeTexture(value.id);
        value.id=id;
        value.width=w;
        value.height=h;
        value.channels=out;
        value.stencil=stencil;
        setTextureMipmapSampling(id,value.mipmaps);
        applySampler(value);
    }
    void uploadTextureData(uint32_t id,int w,int h,int in,int out,bool,const std::vector<uint8_t>& data) override {
        updateTexture(id,convertPixels(data,in,out),w,h,out);
    }
    void uploadTextureData(uint32_t id,int w,int h,int in,int out,bool stencil,Bytes data) override {
        uploadTextureData(id,w,h,in,out,stencil,std::vector<uint8_t>(data.begin(),data.end()));
    }

    void readTextureData(uint32_t id,int channels,bool,std::vector<uint8_t>& out) override {
        if (channels<1 || channels>4) throw std::invalid_argument("Invalid texture readback channels");
        const auto rgba=readTexture(id);
        out.resize(rgba.size()/4*channels);
        for(size_t i=0;i<rgba.size()/4;++i)
            std::copy_n(rgba.data()+i*4,channels,out.data()+i*channels);
    }
    void readTextureData(uint32_t id,int channels,bool stencil,Bytes out) override {
        if (out.empty()) return;
        std::vector<uint8_t> pixels;
        readTextureData(id,channels,stencil,pixels);
        if (out.size()!=pixels.size()) throw std::invalid_argument("Texture readback dimensions do not match");
        std::copy(pixels.begin(),pixels.end(),out.begin());
    }
    void readTextureData(TextureHandle handle,int channels,bool stencil,Bytes out) override {
        readTextureData(resource(handle).id,channels,stencil,out);
    }

    void updateTextureRegion(TextureHandle handle,int x,int y,int w,int h,int channels,Bytes data) override {
        const auto& value=resource(handle);
        if (x<0 || y<0 || w<0 || h<0 || x>value.width-w || y>value.height-h ||
            channels<1 || channels>4 || data.size()!=size_t(w)*h*channels)
            throw std::invalid_argument("Invalid texture update region");
        if (!w || !h) return;
        std::vector<uint8_t> pixels;
        readTextureData(value.id,value.channels,value.stencil,pixels);
        const auto region=convertPixels({data.data(),data.size()},channels,value.channels);
        for(int row=0;row<h;++row)
            std::copy_n(region.data()+size_t(row)*w*value.channels,size_t(w)*value.channels,
                        pixels.data()+(size_t(y+row)*value.width+x)*value.channels);
        updateTexture(value.id,pixels,value.width,value.height,value.channels);
    }

    void generateTextureMipmap(TextureHandle handle) override {
        if (const auto id=resource(handle).id) generateTextureMipmap(id);
    }
    void applyTextureFiltering(TextureHandle handle,TextureFiltering filter,bool mipmaps) override {
        auto& value=resource(handle);
        value.filtering=filter;
        value.mipmaps=mipmaps;
        if (value.id) setTextureMipmapSampling(value.id,mipmaps);
        applySampler(value);
    }
    void applyTextureWrapping(TextureHandle handle,TextureWrapping wrapping) override {
        auto& value=resource(handle); value.wrapping=wrapping; applySampler(value);
    }
    void applyTextureAnisotropy(TextureHandle handle,float anisotropy) override {
        auto& value=resource(handle); value.anisotropy=anisotropy; applySampler(value);
    }

    void uploadDrawableIndices(nicxlive::core::RenderResourceHandle id,
                               nicxlive::core::common::SharedArray<uint16_t> indices) override {
        uploadDrawableIndices(id,std::vector<uint16_t>(indices.begin(),indices.end()));
    }
protected:
    virtual void setTextureMipmapSampling(uint32_t,bool) {}
};

} // namespace nijiexpose
