// SPDX-License-Identifier: MIT
#include <cstdlib>
inline bool platformRustResourcesEnabled(){
    const char* env=std::getenv("NFSU2_USE_RUST_RESOURCES");
    return env!=nullptr&&env[0]=='1';
}
