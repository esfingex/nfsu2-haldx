// SPDX-License-Identifier: MIT
#include <cstdlib>
#include <cstring>
#include <strings.h>
// Android registry policy: mobile defaults and the crowd/overbright clamps.
inline void platformMigrateRegistry(){}
inline uint32_t platformDefaultCrowdEnable(){
    const char* envCrowd=std::getenv("NFSU2_CROWD");
    return (envCrowd&&(std::strcmp(envCrowd,"1")==0||strcasecmp(envCrowd,"on")==0))?1:0;
}
inline uint32_t platformDefaultOverbrightEnable(){ return 0; }
inline void platformClampRegistryRead(const std::string& name, RegistryValue& value){
    if(name=="g_crowdenable"&&value.bytes.size()>=4){
        const char* envCrowd=std::getenv("NFSU2_CROWD");
        bool allowCrowd=(envCrowd&&(std::strcmp(envCrowd,"1")==0||strcasecmp(envCrowd,"on")==0));
        if(!allowCrowd){
            uint32_t val=0;std::memcpy(value.bytes.data(),&val,4);
        }
    }
    if(name=="g_overbrightenable"&&value.bytes.size()>=4){
        uint32_t val=0;std::memcpy(value.bytes.data(),&val,4);
    }
}
inline void platformClampRegistryWrite(const std::string& name, RegistryValue& value){
    if(name=="g_crowdenable"&&value.bytes.size()>=4){
        const char* envCrowd=std::getenv("NFSU2_CROWD");
        bool allowCrowd=(envCrowd&&(std::strcmp(envCrowd,"1")==0||strcasecmp(envCrowd,"on")==0));
        if(!allowCrowd){
            uint32_t val=0;std::memcpy(value.bytes.data(),&val,4);
        }
    }
}
