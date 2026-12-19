#include "render/texture_backend.hpp"
#include <core/runtime_state.hpp>
#include <iostream>
#include <map>

namespace core=nicxlive::core;
namespace {

struct MemoryBackend final : nijiexpose::TextureBackend {
    std::map<uint32_t,std::vector<uint8_t>> textures;
    uint32_t nextId=1;

    uint32_t createTexture(const std::vector<uint8_t>& bytes,int,int,int,bool) override {
        const auto id=nextId++;
        textures.emplace(id,bytes);
        return id;
    }
    void updateTexture(uint32_t id,const std::vector<uint8_t>& bytes,int,int,int) override {
        textures.at(id)=bytes;
    }
    std::vector<uint8_t> readTexture(uint32_t id) override { return textures.at(id); }
    void disposeTexture(uint32_t id) override { textures.erase(id); }
    float maxTextureAnisotropy() override { return 1; }
};

void check(bool value,const char* message) {
    if (!value) throw std::runtime_error(message);
}

}

int main() {
    auto backend=std::make_shared<MemoryBackend>();
    core::inSetRenderBackend(backend);
    try {
        for (int i=0;i<8;++i) {
            const std::vector<uint8_t> original{12,34,56,255, 78,90,123,128};
            auto texture=core::Texture::createSource(core::SourceTextureBytes(original),2,1,4,4,false,false);
            const auto id=texture->backendId();
            check(id!=0 && backend->textures.at(id)==original,"Opaque texture did not upload");

            texture->setDataRegion(core::SourceTextureBytes({7,8,9,10}),1,0,1,1,4);
            const std::vector<uint8_t> updated{12,34,56,255, 7,8,9,10};
            check(std::ranges::equal(texture->getSourceTextureData(),updated),"Region update or readback lost pixels");
            texture.reset();
            core::inDrainPendingTextureDisposals();
            check(backend->textures.empty(),"Opaque texture leaked its backend resource");
        }
        {
            auto texture=std::make_shared<core::Texture>(std::vector<uint8_t>{1,2,3},1,1,3,4,false,false);
            const auto id=texture->backendId();
            check(backend->textures.at(id)==std::vector<uint8_t>({1,2,3,255}),"Legacy RGB upload lost alpha");
            texture.reset();
            check(backend->textures.contains(id),"Legacy texture retired before the frame boundary");
            core::inDrainPendingTextureDisposals();
            check(backend->textures.empty(),"Legacy texture was not retired");
        }
        core::inSetRenderBackend(nullptr);
        std::cout<<"Source texture upload, region update, readback and resource retirement passed\n";
        return 0;
    } catch (const std::exception& error) {
        core::inSetRenderBackend(nullptr);
        std::cerr<<error.what()<<'\n';
        return 1;
    }
}
