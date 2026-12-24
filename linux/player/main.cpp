// SPDX-License-Identifier: MIT
#include <cstdio>
#include <cstdlib>
#include <string>

#include "player_config.h"

int nfsu2_linux_run(const char* executable);

int main(int argc, char** argv) {
    nfsu2_prepare_player_environment(argv[0]);

    std::string executable;
    if (argc >= 2) {
        executable = argv[1];
    } else {
        const char* root = std::getenv("NFSU2_GAME_ROOT");
        if (root == nullptr || root[0] == '\0') {
            std::fprintf(stderr,
                         "usage: %s /path/to/SPEED2.EXE\n"
                         "   or: set game_root= in nfsu2-player.conf\n"
                         "   or: NFSU2_GAME_ROOT=\"/path/to/game\" %s\n",
                         argv[0], argv[0]);
            return 2;
        }
        executable = std::string(root) + "/SPEED2.EXE";
    }
    return nfsu2_linux_run(executable.c_str());
}
