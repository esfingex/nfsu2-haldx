// SPDX-License-Identifier: MIT
#include <cstdlib>
// Linux host: advertise the virtual pad only when configured or connected.
bool virtualPadAvailable(){
    if(std::getenv("NFSU2_VIRTUAL_PAD"))return true;
    return inputPadConnected;
}
