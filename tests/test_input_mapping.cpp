// SPDX-License-Identifier: MIT
// Unit tests for the shared platform-independent input-mapping model.
#include "input_mapping.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {

int failures = 0;

void check(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

std::string readFile(const std::filesystem::path& path) {
    std::ifstream input(path);
    return std::string((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
}

} // namespace

int main() {
    const auto dir = std::filesystem::temp_directory_path() / "nfsu2-input-mapping-test";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    const auto config = dir / "nfsu2-player.conf";
    {
        std::ofstream out(config);
        out << "# keep this comment\n"
            << "language = Spanish\n"
            << "padmap = return:A, tab:BACK\n"
            << "keymap = e:1c, z:32\n";
    }

    auto bindings = nfsu2::defaultInputBindings();
    check(bindings.size() == nfsu2::inputTargets().size(), "default binding count matches targets");
    nfsu2::loadInputBindings(config.string(), bindings);
    check(bindings[5].dik == 0x1C && bindings[5].physicalKey == "e", "custom Enter binding loaded");
    check(bindings[9].dik == 0x32 && bindings[9].physicalKey == "z", "custom map binding loaded");
    check(bindings[0].dik == 0xC8 && bindings[0].physicalKey == "Up", "unmentioned binding keeps default");

    bindings[5].physicalKey = "Return";
    bindings[6].physicalKey = "F2";
    check(nfsu2::saveInputBindings(config.string(), bindings), "save succeeds");
    const std::string saved = readFile(config);
    check(saved.find("language = Spanish") != std::string::npos, "unrelated config key preserved");
    check(saved.find("padmap = return:A, tab:BACK") != std::string::npos, "padmap preserved");
    check(saved.find("# keep this comment") != std::string::npos, "comment preserved");
    check(saved.find("keymap = Up:c8,Down:d0,Left:cb,Right:cd,Space:39,Return:1c,F2:3b") != std::string::npos,
          "saved keymap updated");

    auto reloaded = nfsu2::defaultInputBindings();
    nfsu2::loadInputBindings(config.string(), reloaded);
    check(reloaded[5].physicalKey == "Return" && reloaded[6].physicalKey == "F2",
          "saved keymap round-trips");

    std::filesystem::remove_all(dir, ec);
    if (failures) return 1;
    std::printf("input_mapping: all checks passed\n");
    return 0;
}
