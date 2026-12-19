#include "model_io.hpp"
#include <core/compat/range_error.hpp>
#include <core/nodes/projectable.hpp>
#include <fmt/fmt.hpp>
#include <fstream>
#include <filesystem>
#include <cstring>
namespace nijiexpose::model_io {
namespace {
namespace core=nicxlive::core;
class LoadedPuppet final : public Puppet {
public:
    LoadedPuppet():Puppet(DeferredConstruction{}) {}
    static std::shared_ptr<LoadedPuppet> create() {
        auto puppet=std::allocate_shared<LoadedPuppet>(core::d_runtime::SourceAllocator<LoadedPuppet>{});
        puppet->constructOwned();
        return puppet;
    }
    core::serde::ReadError deserializeFromFghj(core::serde::TypedJsonView data) override {
        const auto type=data.findFirst("nodes").findFirst("type");
        if (type.kind()==core::serde::JsonKind::String && type.stringBytes()!="Node") {
            // Legacy INP models can use a Part or Composite as their root.
            const auto name=core::d_runtime::RetainedString(type.stringBytes());
            if (core::nodes::Node::inHasNodeTypeRetained(name))
                setRootNode(core::nodes::Node::inInstantiateNodeRetained(name));
        }
        return Puppet::deserializeFromFghj(data);
    }
};
constexpr std::string_view magic{"TRNSRTS\0",8},textures="TEX_SECT",extensions="EXT_SECT";
void enforce(bool condition,const char* message) { if(!condition) throw std::runtime_error(message); }
struct Reader {
    std::span<const uint8_t> bytes;
    size_t offset=0;
    std::span<const uint8_t> read(size_t size) {
        if(size>bytes.size()-offset) throw std::out_of_range("INP data range out of bounds");
        auto result=bytes.subspan(offset,size); offset+=size; return result;
    }
    uint32_t u32() { uint32_t result=0; for(auto byte:read(4)) result=(result<<8)|byte; return result; }
    bool section(std::string_view value) {
        auto slice=read(value.size()); return std::memcmp(slice.data(),value.data(),value.size())==0;
    }
};
std::vector<uint8_t> readFile(const std::string& file) {
    std::ifstream stream(std::filesystem::u8path(file),std::ios::binary);
    if(!stream) throw std::runtime_error("Cannot read "+file);
    return {(std::istreambuf_iterator<char>(stream)),std::istreambuf_iterator<char>()};
}
std::shared_ptr<Puppet> prepareForPresentation(std::shared_ptr<Puppet> puppet) {
    for (const auto& texture : puppet->textureSlots)
        if (texture && texture->width()>0 && texture->height()>0)
            texture->setAnisotropy(8.f);
    // Same pre-update initialization as nicxlive::njgLoadPuppet used by nijimi.
    if(auto root=puppet->actualRoot()) {
        auto markProjectablesIgnorePuppet=[&](auto&& self,const std::shared_ptr<nicxlive::core::nodes::Node>& node)->void {
            if(!node)return;
            if(auto projectable=std::dynamic_pointer_cast<nicxlive::core::nodes::Projectable>(node))
                projectable->setIgnorePuppet(true);
            for(const auto& child:node->childrenList())self(self,child);
        };
        markProjectablesIgnorePuppet(markProjectablesIgnorePuppet,root);
        puppet->rescanNodes();
        root->build(true);
    }
    return puppet;
}
std::shared_ptr<Puppet> loadBuffer(std::vector<uint8_t> bytes) {
    try {
        return prepareForPresentation(core::fmt::inLoadPuppetFromMemory<LoadedPuppet>(
            core::common::SharedArray<uint8_t>(std::move(bytes))));
    } catch (const core::d_runtime::RangeError& error) {
        throw std::out_of_range(std::string(error.message()));
    }
}
void appendU32(std::vector<uint8_t>& out,uint32_t value) {
    for(int shift:{24,16,8,0}) out.push_back(static_cast<uint8_t>(value>>shift));
}
void appendExtensions(std::vector<uint8_t>& out,const std::shared_ptr<Puppet>& puppet) {
    if(puppet->extData.empty()) return;
    out.insert(out.end(),extensions.begin(),extensions.end()); appendU32(out,static_cast<uint32_t>(puppet->extData.size()));
    for(const auto& [name,payload]:puppet->extData) {
        appendU32(out,static_cast<uint32_t>(name.size())); out.insert(out.end(),name.view().begin(),name.view().end());
        appendU32(out,static_cast<uint32_t>(payload.size())); out.insert(out.end(),payload.begin(),payload.end());
    }
}
}
bool inIsINPMode() { return core::fmt::inIsINPMode(); }

std::shared_ptr<Puppet> inLoadPuppetFromMemory(std::span<const uint8_t> data) {
    return loadBuffer({data.begin(),data.end()});
}

std::shared_ptr<Puppet> inLoadJSONPuppet(const std::string& data) {
    return prepareForPresentation(core::fmt::inLoadJSONPuppet<LoadedPuppet>(data));
}

std::shared_ptr<Puppet> inLoadPuppet(const std::string& file) {
    const auto ext=std::filesystem::u8path(file).extension().string();
    if (ext!=".inp" && ext!=".inx")
        throw std::runtime_error("Invalid file format of "+ext+" at path "+file);
    auto bytes=readFile(file);
    enforce(core::fmt::inVerifyMagicBytes(bytes),"Invalid data format for INP/INX puppet");
    return loadBuffer(std::move(bytes));
}

std::shared_ptr<Puppet> inLoadINPPuppet(std::span<const uint8_t> buffer) {
    enforce(core::fmt::inVerifyMagicBytes(buffer),"Invalid data format for INP puppet");
    return inLoadPuppetFromMemory(buffer);
}

void inWriteINPExtensions(const std::shared_ptr<Puppet>& puppet,const std::string& file) {
    auto input=readFile(file); Reader reader{input};
    enforce(reader.section(magic),"Invalid data format for INP puppet");
    auto jsonLength=reader.u32(); reader.read(jsonLength);
    enforce(reader.section(textures),"Expected Texture Blob section, got nothing!");
    auto count=reader.u32(); for(uint32_t i=0;i<count;++i) { auto length=reader.u32(); reader.read(size_t(length)+1); }
    size_t extStart=reader.offset,extEnd=reader.offset; bool found=false;
    if(input.size()-reader.offset>=8 && reader.section(extensions)) {
        found=true; auto payloadCount=reader.u32();
        for(uint32_t i=0;i<payloadCount;++i) { auto nameLength=reader.u32(); reader.read(nameLength); auto length=reader.u32(); reader.read(length); }
        extEnd=reader.offset;
    }
    std::vector<uint8_t> output=input;
    if(found) {
        output.assign(input.begin(),input.begin()+extStart); appendExtensions(output,puppet);
        output.insert(output.end(),input.begin()+extEnd,input.end());
    } else appendExtensions(output,puppet);
    std::ofstream stream(std::filesystem::u8path(file),std::ios::binary|std::ios::trunc);
    if(!stream) throw std::runtime_error("Cannot write "+file);
    stream.write(reinterpret_cast<const char*>(output.data()),static_cast<std::streamsize>(output.size()));
    if(!stream) throw std::runtime_error("Cannot complete write to "+file);
}
}
