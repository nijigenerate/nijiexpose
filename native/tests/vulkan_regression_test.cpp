#include "nijilive/model_io.hpp"
#include "render/vulkan/backend.hpp"
#include "render/settings.hpp"
#include <core/runtime_state.hpp>
#include <core/timing.hpp>
#include <core/nodes/part.hpp>
#include <imgui_impl_sdl3.h>
#include <iostream>
#include <functional>
#include <algorithm>
#include <cmath>
namespace core=nicxlive::core;
namespace vk=nijiexpose::vulkan;
void check(bool ok,const char* message) { if(!ok) throw std::runtime_error(message); }
int main() {
 try {
  check(SDL_Init(SDL_INIT_VIDEO),SDL_GetError());
  auto window=SDL_CreateWindow("Vulkan pixel regression",64,64,SDL_WINDOW_VULKAN|SDL_WINDOW_HIDDEN);
  check(window,SDL_GetError());
  ImGui::CreateContext(); ImGui::GetIO().IniFilename=nullptr;
  {
   vk::Context context(window); ImGui_ImplSDL3_InitForVulkan(window); context.initializeImGui();
   auto backend=std::make_shared<vk::Backend>(); core::inSetRenderBackend(backend);
   core::inInit([] { return double(SDL_GetTicks())/1000.; });
   core::inSetViewport(64,64); core::inSetClearColor(0,0,0,0);
   {
    auto empty=std::make_shared<core::Texture>(std::vector<uint8_t>{},0,0,4,4,false,false);
    check(backend->readTexture(empty->backendId())==std::vector<uint8_t>(4,0),"Empty slot placeholder not transparent");
    std::vector<uint8_t> red(16*16*4);
    for(size_t i=0;i<red.size();i+=4){red[i]=255;red[i+3]=255;}
    auto texture=std::make_shared<core::Texture>(red,16,16,4,4,false,false);
    // Keep the opacity and lighting checks independent of border filtering.
    texture->setWrapping(core::Wrapping::Repeat);
    auto part=core::nodes::Part::createSimple(texture,"Regression quad");
    auto puppet=std::make_shared<core::Puppet>(part); puppet->update();
    core::nodes::PartDrawPacket packet; part->fillDrawPacket(*part,packet,false);
    packet.modelMatrix=core::nodes::Mat4::identity();
    packet.renderMatrix=core::nodes::Mat4::scale({.1f,.1f,1});
    auto frame=[&](const std::function<void()>& draw,uint32_t read=0) {
     SDL_PumpEvents();check(context.beginFrame(),"Acquire failed");
     ImGui_ImplVulkan_NewFrame();ImGui_ImplSDL3_NewFrame();ImGui::NewFrame();ImGui::Render();
     backend->beginScene();draw();backend->endScene();backend->render();
     context.present(ImGui::GetDrawData(),backend->sceneImage());context.idle();
     return backend->readTexture(read?read:backend->renderImageHandle());
    };
    // The opaque presentation pass must not modify the scene/export target.
    // These are premultiplied clear values, matching the core rendering contract.
    for(float a:{0.f,.25f,.5f,1.f}) {
     core::inSetClearColor(.8f*a,.4f*a,.2f*a,a);
     const auto pixels=frame([]{});
     check(!pixels.empty(),"Empty Vulkan readback");
     const int expected[]={int(std::lround(.8f*a*255)),int(std::lround(.4f*a*255)),
                           int(std::lround(.2f*a*255)),int(std::lround(a*255))};
     for(size_t i=0;i<pixels.size();i+=4)
      for(int c=0;c<4;++c)
       check(std::abs(int(pixels[i+c])-expected[c])<=1,"Vulkan clear/presentation changed premultiplied scene alpha");
    }
    core::inSetClearColor(0,0,0,0);
    {
     auto edgeTexture=std::make_shared<core::Texture>(red,16,16,4,4,false,false);
     auto edgeMesh=part->mesh->copy();
     for(size_t i=0;i<edgeMesh.uvs.size();++i) {
      const auto uv=edgeMesh.uvs[i];
      edgeMesh.uvs.set(i,{2*uv.x-.5f,uv.y});
     }
     auto edgePart=std::make_shared<core::nodes::Part>(edgeMesh,
         std::array<std::shared_ptr<core::Texture>,3>{edgeTexture,nullptr,nullptr},0);
     auto edgePuppet=std::make_shared<core::Puppet>(edgePart); edgePuppet->update();
     auto edgePacket=packet;
     edgePart->fillDrawPacket(*edgePart,edgePacket,false);
     edgePacket.modelMatrix=packet.modelMatrix;
     edgePacket.renderMatrix=packet.renderMatrix;
     auto checkEdges=[&](uint8_t expected,const char* message) {
      auto image=frame([&]{backend->drawPartPacket(edgePacket);});
      auto alpha=[&](size_t x){return image[(32*64+x)*4+3];};
      check(alpha(32)==255,"UV border test quad center is not opaque");
      check(alpha(12)==expected && alpha(51)==expected,message);
     };
     checkEdges(0,"Default sampler stretches opaque texels outside the UV range");
     edgeTexture->setWrapping(core::Wrapping::Clamp);
     checkEdges(0,"Clamp sampler stretches opaque texels outside the UV range");
     edgeTexture->setWrapping(core::Wrapping::Repeat);
     checkEdges(255,"Repeat sampler clips UVs outside the texture");
    }
    packet.opacity=.5f;
    auto pixels=frame([&]{backend->drawPartPacket(packet);});
    bool visible=false;
    for(size_t i=0;i<pixels.size();i+=4) if(pixels[i+3]){visible=true;check(abs(int(pixels[i])-128)<=1 && abs(int(pixels[i+3])-128)<=1,"Opacity not premultiplied");}
    check(visible,"Quad invisible");packet.opacity=1;
    if(context.advancedBlendSupported) {
     const bool coherent=context.advancedBlendCoherent;
     for(bool useCoherent : {coherent,false}) {
      context.advancedBlendCoherent=useCoherent;
      pixels=frame([&]{
       backend->drawPartPacket(packet);
       auto overlap=packet;overlap.clampedTint={.5f,1,1};
       overlap.blendMode=core::nodes::BlendMode::Multiply;backend->drawPartPacket(overlap);
       overlap.blendMode=core::nodes::BlendMode::Screen;backend->drawPartPacket(overlap);
      });
      for(size_t i=0;i<pixels.size();i+=4)if(pixels[i+3])check(abs(int(pixels[i])-192)<=2 && pixels[i+3]==255,"Advanced blend ordering differs");
     }
     context.advancedBlendCoherent=coherent;
     std::cout<<"Advanced overlap pixels passed, coherent feature="<<coherent<<", explicit barrier path tested\n";
    }
    backend->addBasicLightingPostProcess();nijiexpose::render::inSceneAmbientLight={.25f,1,1};
    pixels=frame([&]{backend->drawPartPacket(packet);backend->postProcessScene();});
    for(size_t i=0;i<pixels.size();i+=4)if(pixels[i+3])check(abs(int(pixels[i])-64)<=1 && pixels[i+3]==255,"Ambient light/alpha differs");
    pixels=frame([&]{backend->drawPartPacket(packet);});
    for(size_t i=0;i<pixels.size();i+=4)if(pixels[i+3])check(pixels[i]==255,"Disabled postprocessing affected color");
    auto dimData=red, emissionData=red;
    for(size_t i=0;i<red.size();i+=4) {
     dimData[i]=64;
     emissionData[i]=0;emissionData[i+2]=128;
    }
    auto dimTexture=std::make_shared<core::Texture>(dimData,16,16,4,4,false,false);
    auto emissionTexture=std::make_shared<core::Texture>(emissionData,16,16,4,4,false,false);
    auto luminous=packet;luminous.node.reset();
    luminous.textureBackendIds[0]=dimTexture->backendId();
    luminous.textureBackendIds[1]=emissionTexture->backendId();
    luminous.emissionStrength=1;
    auto requirePixel=[&](const std::vector<uint8_t>& image,int r,int b,int a,const char* message) {
     const size_t center=(32*64+32)*4;
     check(abs(int(image[center])-r)<=2 && image[center+1]<=2 &&
           abs(int(image[center+2])-b)<=2 && abs(int(image[center+3])-a)<=2,message);
    };
    // Match nijimi's OpenGL screen-before-tint formula, independently of
    // ambient light. Check the retained emission plane as well as final RGB.
    auto colored=packet;colored.node.reset();colored.emissionStrength=0;
    colored.clampedTint={.5f,1,1};colored.clampedScreen={.5f,0,0};
    pixels=frame([&]{backend->drawPartPacket(colored);});
    requirePixel(pixels,128,0,255,"Albedo screen must precede tint");
    for(float opacity:{1.f,.5f})for(float tint:{0.f,.5f,1.f})for(float screen:{0.f,.5f}) {
     auto coloredEmission=luminous;
     coloredEmission.opacity=opacity;
     coloredEmission.clampedTint={tint,1,tint};
     coloredEmission.clampedScreen={screen,0,screen};
     nijiexpose::render::inSceneAmbientLight={0,0,0};
     pixels=frame([&]{backend->drawPartPacket(coloredEmission);backend->postProcessScene();});
     const int expectedR=int(255*screen*tint*opacity);
     const int expectedB=int((128+(255-128)*screen)*tint*opacity);
     requirePixel(pixels,expectedR,expectedB,int(255*opacity),"Emission screen/tint/opacity differs from OpenGL");
     requirePixel(backend->readTexture(backend->mainEmissiveHandle()),expectedR,expectedB,int(255*opacity),
                  "Retained emission screen/tint differs from OpenGL");
    }
    std::cout<<"OpenGL-compatible albedo screen/tint and emission screen/tint/opacity passed\n";
    for(float opacity:{1.f,.5f})for(bool post:{false,true})for(float light:{0.f,.25f,1.f}) {
     luminous.opacity=opacity;nijiexpose::render::inSceneAmbientLight={light,.75f,0.f};
     pixels=frame([&]{backend->drawPartPacket(luminous);if(post)backend->postProcessScene();});
     requirePixel(pixels,int(64*opacity*(post?light:1)),int(128*opacity),int(255*opacity),
                  "Emission was modulated by ambient light or opacity/alpha differs");
    }
    luminous.opacity=1;
    pixels=frame([&]{backend->drawPartPacket(luminous);backend->drawPartPacket(packet);backend->postProcessScene();});
    requirePixel(pixels,255,0,255,"Opaque foreground did not occlude emission");
    auto patternData=emissionData;
    for(size_t y=8;y<16;++y)for(size_t x=0;x<16;++x)patternData[(y*16+x)*4+2]=0;
    auto patternTexture=std::make_shared<core::Texture>(patternData,16,16,4,4,false,false);
    luminous.textureBackendIds[1]=patternTexture->backendId();
    nijiexpose::render::inSceneAmbientLight={0,0,0};
    pixels=frame([&]{backend->drawPartPacket(luminous);backend->postProcessScene();});
    auto emissionPixels=backend->readTexture(backend->mainEmissiveHandle());
    check(pixels==emissionPixels,"Emission composition flipped rows or changed alpha");
    luminous.textureBackendIds[1]=emissionTexture->backendId();
    pixels=frame([]{});
    check(std::all_of(pixels.begin(),pixels.end(),[](uint8_t v){return v==0;}),"Emission leaked into an empty frame");
    std::cout<<"Emission survives black/tinted ambient light, postprocessing toggle and opacity; occlusion passed\n";
    auto maskData=red;for(size_t i=0;i<maskData.size();i+=4) maskData[i+3]=64;
    auto maskTexture=std::make_shared<core::Texture>(maskData,16,16,4,4,false,false);
    maskTexture->setWrapping(core::Wrapping::Repeat);
    core::RenderBackend::MaskApplyPacket mask;mask.kind=core::RenderBackend::MaskDrawableKind::Part;mask.partPacket=packet;
    mask.partPacket.node.reset();mask.partPacket.textureBackendIds[0]=maskTexture->backendId();mask.partPacket.isMask=true;
    core::DynamicCompositePass composite;composite.surface=std::make_shared<core::DynamicCompositeSurface>();composite.surface->textureCount=3;
    for(auto& t:composite.surface->textures)t=std::make_shared<core::Texture>(64,64,4,false,false);
    auto compositePacket=packet;compositePacket.node.reset();compositePacket.emissionStrength=1;
    for(int i=0;i<3;++i)compositePacket.textureBackendIds[i]=composite.surface->textures[i]->backendId();
    compositePacket.opacity=.5f;luminous.opacity=.5f;
    core::DynamicCompositePass outer;outer.surface=std::make_shared<core::DynamicCompositeSurface>();outer.surface->textureCount=3;
    for(auto& t:outer.surface->textures)t=std::make_shared<core::Texture>(64,64,4,false,false);
    auto outerPacket=compositePacket;
    for(int i=0;i<3;++i)outerPacket.textureBackendIds[i]=outer.surface->textures[i]->backendId();
    for(bool nested:{false,true}) {
     pixels=frame([&]{
      backend->beginDynamicComposite(composite);backend->drawPartPacket(luminous);backend->endDynamicComposite(composite);
      if(nested) {
       backend->beginDynamicComposite(outer);backend->drawPartPacket(compositePacket);backend->endDynamicComposite(outer);
       backend->drawPartPacket(outerPacket);
      }else backend->drawPartPacket(compositePacket);
      backend->postProcessScene();
     });
     requirePixel(pixels,0,nested?16:32,nested?32:64,"Composite lost emission or applied coverage twice");
    }
    compositePacket.clampedTint={1,1,.5f};
    pixels=frame([&]{
     backend->beginDynamicComposite(composite);backend->drawPartPacket(luminous);backend->endDynamicComposite(composite);
     backend->drawPartPacket(compositePacket);backend->postProcessScene();
    });
    requirePixel(pixels,0,16,64,"Composite tint did not affect its retained emission");
    compositePacket.clampedScreen={0,0,.5f};
    pixels=frame([&]{
     backend->beginDynamicComposite(composite);backend->drawPartPacket(luminous);backend->endDynamicComposite(composite);
     backend->drawPartPacket(compositePacket);backend->postProcessScene();
    });
    requirePixel(pixels,0,28,64,"Composite screen/tint applied coverage twice or changed alpha");
    compositePacket.clampedScreen={0,0,0};
    backend->destroyDynamicComposite(outer.surface);luminous.opacity=1;
    for(bool offscreen:{false,true})for(bool dodge:{false,true})for(float threshold:{.1f,.5f}) {
     mask.isDodge=dodge;mask.partPacket.maskThreshold=threshold;
     pixels=frame([&]{
      if(offscreen)backend->beginDynamicComposite(composite);
      backend->beginMask(!dodge);backend->applyMask(mask);backend->beginMaskContent();backend->drawPartPacket(luminous);backend->endMask();
      if(offscreen)backend->endDynamicComposite(composite);
     },offscreen?composite.surface->textures[0]->backendId():0);
     bool drawn=false;for(size_t i=3;i<pixels.size();i+=4)drawn|=pixels[i]!=0;
     check(drawn==((threshold<.25f)!=dodge),"Mask threshold/dodge/composite coverage differs");
     emissionPixels=backend->readTexture(offscreen?composite.surface->textures[1]->backendId():backend->mainEmissiveHandle());
     bool emitted=false;for(size_t i=2;i<emissionPixels.size();i+=4)emitted|=emissionPixels[i]!=0;
     check(emitted==drawn,"Emission escaped root/composite stencil coverage");
    }
    std::cout<<"Emission orientation, empty-frame clearing, nested composite opacity and masks passed\n";
    backend->destroyDynamicComposite(composite.surface);
    {
     constexpr int size=256;
     std::vector<uint8_t> stripes(size*size*4);
     auto writeStripes=[&](uint8_t intensity) {
      for(int y=0;y<size;++y)for(int x=0;x<size;++x) {
       const size_t i=(y*size+x)*4;
       stripes[i]=(x%2)*intensity;
       stripes[i+2]=stripes[i];
       stripes[i+3]=255;
      }
     };
     writeStripes(255);
     auto stripedTexture=std::make_shared<core::Texture>(stripes,size,size,4,4,false,true);
     auto minified=packet;
     minified.node.reset();
     minified.textureBackendIds[0]=stripedTexture->backendId();
     auto checkStripeAverage=[&](const std::vector<uint8_t>& image,
                                 int red,int blue,const char* message) {
      for(int x=16;x<48;++x) {
       const size_t i=(32*64+x)*4;
       check(abs(int(image[i])-red)<=1 && abs(int(image[i+2])-blue)<=1 &&
             image[i+3]==255,message);
      }
     };
     auto drawMinified=[&]{return frame([&]{backend->drawPartPacket(minified);});};
     checkStripeAverage(drawMinified(),128,128,"Minified texture aliases with the default sampler");
     stripedTexture->setFiltering(core::Filtering::Nearest);
     auto nearest=drawMinified();
     for(int x=16;x<48;++x) {
      const uint8_t value=nearest[(32*64+x)*4];
      check(value==0 || value==255,"Nearest filtering did not preserve base texels");
     }
     writeStripes(128);
     stripedTexture->setData(stripes,4);
     stripedTexture->setFiltering(core::Filtering::Linear);
     checkStripeAverage(drawMinified(),64,64,"Updated texture sampled stale mip levels");

     core::DynamicCompositePass dynamic;
     dynamic.surface=std::make_shared<core::DynamicCompositeSurface>();
     dynamic.surface->textureCount=2;
     for(int plane=0;plane<2;++plane)
      dynamic.surface->textures[plane]=std::make_shared<core::Texture>(size,size);
     auto source=minified;
     source.renderMatrix=core::nodes::Mat4::scale({.125f,.125f,1});
     source.textureBackendIds[1]=stripedTexture->backendId();
     source.emissionStrength=1;
     stripedTexture->setFiltering(core::Filtering::Nearest);
     for(int plane=0;plane<2;++plane)
      minified.textureBackendIds[plane]=dynamic.surface->textures[plane]->backendId();
     minified.emissionStrength=1;
     auto redraw=[&](float tint) {
      source.clampedTint={tint,1,tint};
      return frame([&]{
       backend->beginDynamicComposite(dynamic);
       backend->drawPartPacket(source);
       backend->endDynamicComposite(dynamic);
       backend->drawPartPacket(minified);
      });
     };
     checkStripeAverage(redraw(1),128,128,"Composite mip levels unavailable within the frame");
     checkStripeAverage(backend->readTexture(backend->mainEmissiveHandle()),64,64,
                        "Composite emission plane was not downsampled");
     checkStripeAverage(redraw(.5f),64,64,"Composite sampled stale mip levels after redraw");
     checkStripeAverage(drawMinified(),64,64,"Cached composite lost its mip levels");
     backend->destroyDynamicComposite(dynamic.surface);
    }
    std::cout<<"Texture minification, nearest filtering, uploads and composite mip refresh passed\n";
   }
   core::inSetRenderBackend(nullptr);backend->shutdown();backend.reset();
   ImGui_ImplSDL3_Shutdown();
  }
  ImGui::DestroyContext();SDL_DestroyWindow(window);SDL_Quit();
  std::cout<<"Vulkan opacity, lighting toggle, empty slot and root/composite masks passed\n";
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
