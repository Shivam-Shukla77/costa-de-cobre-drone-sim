#include "game/game_world.hpp"

#include <raylib.h>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

namespace {

bool hasAssetsFolder(const fs::path& candidate) {
    std::error_code ec;
    return fs::exists(candidate / "assets" / "terrain" / "las_negras_dem.bin", ec) ||
           fs::exists(candidate / "assets" / "drones", ec);
}

std::string resolveWorkspaceRoot(const std::string& cliRoot, const char* argv0) {
    if (!cliRoot.empty()) {
        return cliRoot;
    }

    std::error_code ec;
    const fs::path cwd = fs::current_path(ec);
    if (!ec) {
        if (hasAssetsFolder(cwd)) return cwd.generic_string();
        if (hasAssetsFolder(cwd.parent_path())) return cwd.parent_path().generic_string();
        if (hasAssetsFolder(cwd.parent_path().parent_path())) {
            return cwd.parent_path().parent_path().generic_string();
        }
    }

    if (argv0 && argv0[0] != '\0') {
        fs::path exeDir = fs::path(argv0).parent_path();
        for (int depth = 0; depth < 4 && !exeDir.empty(); ++depth) {
            if (hasAssetsFolder(exeDir)) {
                return exeDir.generic_string();
            }
            exeDir = exeDir.parent_path();
        }
    }

    return "D:/3d moddeling";
}

} // namespace

int main(int argc, char** argv) {
    quad::QualityPreset initialPreset = quad::QualityPreset::BALANCED;
    std::string cliRoot;
    int smokeFrames = 0;
    bool hiddenWindow = false;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--pi" || arg == "--turbo" || arg == "--low-spec") {
            initialPreset = quad::QualityPreset::PI_3A_TURBO;
        } else if (arg == "--balanced") {
            initialPreset = quad::QualityPreset::BALANCED;
        } else if (arg == "--high") {
            initialPreset = quad::QualityPreset::HIGH_PBR;
        } else if (arg == "--hidden") {
            hiddenWindow = true;
        } else if (arg == "--root" && i + 1 < argc) {
            cliRoot = argv[++i];
        } else if (arg == "--smoke-frames" && i + 1 < argc) {
            smokeFrames = std::atoi(argv[++i]);
        }
    }

    const bool piMode = (initialPreset == quad::QualityPreset::PI_3A_TURBO);
    const int screenW = 1280;
    const int screenH = 720;

    unsigned int flags = FLAG_WINDOW_RESIZABLE;
    if (!piMode) {
        flags |= FLAG_MSAA_4X_HINT;
    }
    if (hiddenWindow) {
        flags |= FLAG_WINDOW_HIDDEN;
    }

    SetConfigFlags(flags);
    InitWindow(screenW, screenH, "COSTA DE COBRE // MICRO-QUAD FPV ARENA");
    SetExitKey(KEY_NULL);
    SetTargetFPS(60);

    const std::string workspaceRoot = resolveWorkspaceRoot(cliRoot, (argc > 0) ? argv[0] : nullptr);

    quad::GameWorld world;
    if (!world.init(screenW, screenH, workspaceRoot, initialPreset, smokeFrames)) {
        CloseWindow();
        return 1;
    }

    while (world.tick(GetFrameTime())) {
    }

    world.shutdown();
    CloseWindow();
    return 0;
}
