// SPDX-License-Identifier: MIT
// Game-specific registry HLE: keys, defaults, clamps and persistence.
struct RegistryValue {uint32_t type;std::vector<uint8_t> bytes;};
std::map<std::string,RegistryValue> gameRegistry;
// The game keeps its video options in the registry (g_CarLodLevel,
// g_RoadReflectionEnable, ...): Windows keeps them across launches, so they
// are stored in the game folder. The launcher owns the install path and the
// language; the render resolution is restored (clamped to the selector's six
// rows); antialiasing is not restored, so a value that crashes a GPU cannot
// crash every following start.
std::string registryFile(){const auto& profile=haldx::runtime::gameProfile();return profile.host_game_root+"/"+profile.persisted_registry_file;}
bool registryPersisted(const std::string& name){
    const auto& profile=haldx::runtime::gameProfile();
    return profile.persist_registry?profile.persist_registry(profile.user,name):true;
}
bool registryEnvOverride(const std::string& name, RegistryValue& value){
    const char* env = nfsu2::registryOverrideEnv(name);
    if(!env) return false;
    const char* text = std::getenv(env);
    if(!text || !*text) return false;
    uint32_t parsed = 0;
    if(!nfsu2::parseRegistryBool(text, parsed)){
        NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2", "Registry override %s='%s' ignored (use 0/1)", env, text);
        return false;
    }
    value.type = 4;
    value.bytes.assign(4, 0);
    std::memcpy(value.bytes.data(), &parsed, 4);
    return true;
}
void loadPersistedRegistry(){
    const auto& profile = haldx::runtime::gameProfile();
    const std::string target = registryFile();
    const std::string legacy = profile.host_game_root + "/android_registry.dat";
    std::ifstream file(target,std::ios::binary);
    if(!file && legacy != target){
        std::ifstream legacyFile(legacy,std::ios::binary);
        if(legacyFile){
            legacyFile.close();
            if(std::rename(legacy.c_str(), target.c_str()) == 0){
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFS", "Registry: migrated android_registry.dat -> nfsu2_registry.dat");
            }else{
                NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFS", "Registry: could not rename legacy android_registry.dat");
            }
            file.open(target,std::ios::binary);
            if(!file) file.open(legacy,std::ios::binary);
        }
    }
    if(!file)return;
    auto read=[&](void* data,size_t bytes){return bool(file.read(static_cast<char*>(data),std::streamsize(bytes)));};
    uint32_t count=0,restored=0;if(!read(&count,4)||count>4096)return;
    for(uint32_t i=0;i<count;++i){
        uint32_t nameBytes=0,type=0,size=0;
        if(!read(&nameBytes,4)||nameBytes==0||nameBytes>256)return;
        std::string name(nameBytes,'\0');if(!read(name.data(),nameBytes)||!read(&type,4)||!read(&size,4)||size>65536)return;
        RegistryValue value{type,std::vector<uint8_t>(size)};if(size&&!read(value.bytes.data(),size))return;
        if(registryPersisted(name)){gameRegistry[name]=std::move(value);++restored;}
    }
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFS","Registry: restored %u saved game settings",restored);
}
void savePersistedRegistry(){
    std::string target=registryFile(),temporary=target+".tmp";
    {std::ofstream file(temporary,std::ios::binary|std::ios::trunc);if(!file)return;
        uint32_t count=0;for(auto& [name,value]:gameRegistry)if(registryPersisted(name))++count;
        file.write(reinterpret_cast<const char*>(&count),4);
        for(auto& [name,value]:gameRegistry){if(!registryPersisted(name))continue;
            uint32_t nameBytes=uint32_t(name.size()),size=uint32_t(value.bytes.size());
            file.write(reinterpret_cast<const char*>(&nameBytes),4);file.write(name.data(),nameBytes);
            file.write(reinterpret_cast<const char*>(&value.type),4);file.write(reinterpret_cast<const char*>(&size),4);
            if(size)file.write(reinterpret_cast<const char*>(value.bytes.data()),size);}
        if(!file)return;}
    std::rename(temporary.c_str(),target.c_str());
}
std::map<uint32_t,bool> registryHandles;
uint32_t nextRegistryHandle=0xf0050000;
#include "guest_kernel_platform.inc"
void initializeGameRegistry(){
    if(!gameRegistry.empty())return;
    const char path[]="C:\\nfsu2\\";gameRegistry.emplace("install dir",RegistryValue{1,{std::begin(path),std::end(path)}});
    auto language=guestLanguage;language.push_back('\0');gameRegistry.emplace("language",RegistryValue{1,{language.begin(),language.end()}});
    loadPersistedRegistry();
    platformMigrateRegistry();
    if(gameRegistry.find("g_worldlodlevel")==gameRegistry.end()){
            uint32_t val=2;
            const uint8_t* p=reinterpret_cast<const uint8_t*>(&val);
            gameRegistry.emplace("g_worldlodlevel",RegistryValue{4,{p,p+4}});
        }
        if(gameRegistry.find("g_roadreflectionenable")==gameRegistry.end()){
            uint32_t val=0;
            const uint8_t* p=reinterpret_cast<const uint8_t*>(&val);
            gameRegistry.emplace("g_roadreflectionenable",RegistryValue{4,{p,p+4}});
        }
        if(gameRegistry.find("g_carenvironmentmapenable")==gameRegistry.end()){
            uint32_t val=0;
            const uint8_t* p=reinterpret_cast<const uint8_t*>(&val);
            gameRegistry.emplace("g_carenvironmentmapenable",RegistryValue{4,{p,p+4}});
        }
        if(gameRegistry.find("g_motionblurenable")==gameRegistry.end()){
            uint32_t val=0;
            const uint8_t* p=reinterpret_cast<const uint8_t*>(&val);
            gameRegistry.emplace("g_motionblurenable",RegistryValue{4,{p,p+4}});
        }
        if(gameRegistry.find("g_carheadlightenable")==gameRegistry.end()){
            uint32_t val=1;
            const uint8_t* p=reinterpret_cast<const uint8_t*>(&val);
            gameRegistry.emplace("g_carheadlightenable",RegistryValue{4,{p,p+4}});
        }
        if(gameRegistry.find("g_crowdenable")==gameRegistry.end()){
            uint32_t val=platformDefaultCrowdEnable();
            const uint8_t* p=reinterpret_cast<const uint8_t*>(&val);
            gameRegistry.emplace("g_crowdenable",RegistryValue{4,{p,p+4}});
        }
        if(gameRegistry.find("g_overbrightenable")==gameRegistry.end()){
            uint32_t val=platformDefaultOverbrightEnable();
            const uint8_t* p=reinterpret_cast<const uint8_t*>(&val);
            gameRegistry.emplace("g_overbrightenable",RegistryValue{4,{p,p+4}});
        }
        if(gameRegistry.find("g_bleachbypassenable")==gameRegistry.end()){
            uint32_t val=1;
            const uint8_t* p=reinterpret_cast<const uint8_t*>(&val);
            gameRegistry.emplace("g_bleachbypassenable",RegistryValue{4,{p,p+4}});
        }
        if(gameRegistry.find("g_depthoffieldenable")==gameRegistry.end()){
            uint32_t val=0;
            const uint8_t* p=reinterpret_cast<const uint8_t*>(&val);
            gameRegistry.emplace("g_depthoffieldenable",RegistryValue{4,{p,p+4}});
        }
}
uint32_t persistedResolutionSlot(uint32_t fallback,uint32_t slots){
    auto value=gameRegistry.find("g_racingresolution");
    if(value==gameRegistry.end())return fallback;
    return resolutionSlotFromBytes(value->second.bytes.data(),value->second.bytes.size(),fallback,slots);
}
void registryOpen(uint32_t output,uint32_t argc){
    auto key=lower(guestString(arg(1)));
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Registry open %08x\\%s",arg(0),key.c_str());
    if(arg(0)!=0x80000002u||(key!="software\\ea games\\need for speed underground 2"&&key!="software\\electronic arts\\ea games\\need for speed underground 2")){
        if(output)write32(output,0);ret(2,argc);return;
    }
    initializeGameRegistry();
    uint32_t handle=nextRegistryHandle++;registryHandles.emplace(handle,true);write32(output,handle);ret(0,argc);
}
void regOpenKeyA(){registryOpen(arg(2),3);}void regOpenKeyExA(){registryOpen(arg(4),5);}
void regCloseKey(){ret(registryHandles.erase(arg(0))?0:6,1);}
void regQueryValueExA(){
    auto name=lower(guestString(arg(1)));NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Registry query %08x value=%s",arg(0),name.c_str());
    if(!registryHandles.count(arg(0))){ret(6,6);return;}
    auto value=gameRegistry.find(name);
    RegistryValue overrideValue;
    RegistryValue* current=nullptr;
    if(registryEnvOverride(name, overrideValue)) current=&overrideValue;
    else if(value!=gameRegistry.end()) current=&value->second;
    else {ret(2,6);return;}
    if(name=="g_carheadlightenable"&&current->bytes.size()>=4){
        uint32_t val=*reinterpret_cast<const uint32_t*>(current->bytes.data());
        if(val>1){val=1;std::memcpy(current->bytes.data(),&val,4);}
    }
    platformClampRegistryRead(name,*current);
    if(!arg(5)){ret(87,6);return;}uint32_t size=read32(arg(5));write32(arg(5),current->bytes.size());
    if(arg(3))write32(arg(3),current->type);
    if(arg(4)){if(size<current->bytes.size()){ret(234,6);return;}std::memcpy(ptr(arg(4),current->bytes.size()),current->bytes.data(),current->bytes.size());}
    ret(0,6);
}
void regSetValueExA(){
    if(!registryHandles.count(arg(0))){ret(6,6);return;}
    uint32_t size=arg(5);if(size>1048576){ret(87,6);return;}
    RegistryValue value{arg(3),std::vector<uint8_t>(size)};if(size)std::memcpy(value.bytes.data(),ptr(arg(4),size),size);
    auto name=lower(guestString(arg(1)));
    if(auto clamp=haldx::runtime::gameProfile().clamp_registry_write;clamp)clamp(haldx::runtime::gameProfile().user,name,value.bytes);
    platformClampRegistryWrite(name,value);
    gameRegistry[name]=std::move(value);
    if(registryPersisted(name))savePersistedRegistry();
    ret(0,6);
}
