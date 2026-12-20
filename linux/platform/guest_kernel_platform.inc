// SPDX-License-Identifier: MIT
#include <cstdlib>
#include <cstring>
#include <strings.h>
// Linux registry policy: repair the values clamped by earlier Android builds
// once, keep retail-like desktop defaults, and do not force options at runtime.
inline void platformMigrateRegistry(){
    // The Android runtime forced crowd/overbright/bleach to 0 when the
    // game queried or saved its display options. Repair that once on
    // desktop so the original post-processing and trackside crowd match
    // the retail game; later user changes are respected.
    if(gameRegistry.find("desktop_visual_defaults_v1")==gameRegistry.end()){
        for(const char* key:{"g_bleachbypassenable","g_overbrightenable","g_crowdenable"}){
            uint32_t val=1;
            const uint8_t* p=reinterpret_cast<const uint8_t*>(&val);
            gameRegistry[key]=RegistryValue{4,{p,p+4}};
        }
        uint32_t migrated=1;
        const uint8_t* p=reinterpret_cast<const uint8_t*>(&migrated);
        gameRegistry["desktop_visual_defaults_v1"]=RegistryValue{4,{p,p+4}};
        savePersistedRegistry();
    }
}
inline uint32_t platformDefaultCrowdEnable(){
    const char* envCrowd=std::getenv("NFSU2_CROWD");
    return (envCrowd&&(std::strcmp(envCrowd,"0")==0||strcasecmp(envCrowd,"off")==0))?0:1;
}
inline uint32_t platformDefaultOverbrightEnable(){ return 1; }
inline void platformClampRegistryRead(const std::string&, RegistryValue&) {}
inline void platformClampRegistryWrite(const std::string&, RegistryValue&) {}
