#include "chromafilm_metal.h"

#include <mach/mach.h>
#include <filesystem>
#include <mach-o/dyld.h>
#include <sys/resource.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static double peak_rss_mb() {
    struct rusage ru{};
    getrusage(RUSAGE_SELF, &ru);
    // On macOS ru_maxrss is in bytes
    return static_cast<double>(ru.ru_maxrss) / (1024.0 * 1024.0);
}

static int parse_output_mode(const std::string& m) {
    if (m == "narrow") return CF_OUTPUT_SCAN_NARROW;
    if (m == "broad") return CF_OUTPUT_SCAN_BROAD;
    if (m == "ra4_glossy") return CF_OUTPUT_RA4_GLOSSY;
    if (m == "ra4_pearl") return CF_OUTPUT_RA4_PEARL;
    if (m == "baryta_matte") return CF_OUTPUT_BARYTA_MATTE;
    return m == "scanner" ? CF_OUTPUT_SCANNER : -1;
}

int main(int argc, char** argv) {
    uint32_t n = 0;
    _NSGetExecutablePath(nullptr, &n);
    std::vector<char> executable(n);
    if (_NSGetExecutablePath(executable.data(), &n)) return 1;
    auto engine = std::filesystem::canonical(executable.data()).parent_path().parent_path();
    std::string shader_path = (engine / "shaders/metal/chromafilm_kernels.metal").string();
    std::string recipes_dir = (engine.parent_path() / "assets/recipes/v1").string();

    if (argc < 2) {
        std::printf(
            "ChromaFilm Stage 3 Apple Silicon Metal 3 CLI\n"
            "Usage:\n"
            "  chromafilm-cli --bench-4k [recipe_id]\n"
            "  chromafilm-cli --bench-50mp [recipe_id]\n"
            "  chromafilm-cli --render <in_photo> <out_png> <recipe_id> [scanner|narrow|broad|ra4_glossy|ra4_pearl|baryta_matte] [max_edge=2048]\n"
        );
        return 0;
    }

    char err[512]{};
    CFEngineRef eng = cf_engine_create(shader_path.c_str(), recipes_dir.c_str(), err, sizeof(err));
    if (!eng) {
        std::fprintf(stderr, "Engine init failed: %s\n", err);
        return 1;
    }
    std::printf("[Metal] GPU: %s\n", cf_engine_gpu_name(eng));

    std::string cmd = argv[1];
    if (cmd == "--bench-4k") {
        std::string rid = (argc >= 3) ? argv[2] : "portra400_documentary";
        if (cf_engine_load_recipe(eng, rid.c_str(), err, sizeof(err)) != 0) {
            std::fprintf(stderr, "Load recipe failed: %s\n", err);
            cf_engine_destroy(eng);
            return 2;
        }
        const uint32_t W = 3840, H = 2160;
        std::vector<float> img(static_cast<size_t>(W) * H * 4);
        for (uint32_t y = 0; y < H; ++y) {
            float fy = static_cast<float>(y) / H;
            for (uint32_t x = 0; x < W; ++x) {
                float fx = static_cast<float>(x) / W;
                size_t idx = (static_cast<size_t>(y) * W + x) * 4;
                img[idx + 0] = 0.04f + 0.65f * fx;
                img[idx + 1] = 0.04f + 0.55f * (1.0f - fy);
                img[idx + 2] = 0.05f + 0.50f * (0.5f * fx + 0.5f * fy);
                img[idx + 3] = 1.0f;
            }
        }
        CFDevelopOptions dev{};
        dev.format_width_mm = 36.0f;
        dev.crop_fraction = 1.0f;
        dev.enable_grain = 1;
        dev.seed = 42;
        CFDarkroomOptions dark{};
        dark.output_mode = CF_OUTPUT_SCANNER;

        // Warmup
        double ms = 0.0;
        cf_engine_develop_negative(eng, img.data(), W, H, &dev, &ms);
        cf_engine_output_darkroom(eng, &dark, nullptr, nullptr, &ms);

        // Timed full negative develop (3 runs)
        double dev_sum = 0.0;
        for (int i = 0; i < 3; ++i) {
            cf_engine_develop_negative(eng, img.data(), W, H, &dev, &ms);
            dev_sum += ms;
        }
        // Timed cached interactive darkroom slider updates (20 runs, Scanner & RA-4 Glossy)
        double scan_sum = 0.0;
        for (int i = 0; i < 20; ++i) {
            dark.output_mode = CF_OUTPUT_SCANNER;
            dark.user_warmth = -0.5f + 0.05f * i;
            cf_engine_output_darkroom(eng, &dark, nullptr, nullptr, &ms);
            scan_sum += ms;
        }
        double ra4_sum = 0.0;
        for (int i = 0; i < 20; ++i) {
            dark.output_mode = CF_OUTPUT_RA4_GLOSSY;
            dark.print_exposure_ev = -0.3f + 0.03f * i;
            cf_engine_output_darkroom(eng, &dark, nullptr, nullptr, &ms);
            ra4_sum += ms;
        }

        double dev_avg = dev_sum / 3.0;
        double scan_avg = scan_sum / 20.0;
        double ra4_avg = ra4_sum / 20.0;
        std::printf("[4K 3840x2160 | %s]\n", rid.c_str());
        std::printf("  Full Negative Develop (Stages 1.2-1.5) : %6.2f ms  (%5.1f fps)\n", dev_avg, 1000.0 / dev_avg);
        std::printf("  Cached Interactive Scanner (81-band)   : %6.2f ms  (%5.1f fps)\n", scan_avg, 1000.0 / scan_avg);
        std::printf("  Cached Interactive RA-4 WC (81-band)   : %6.2f ms  (%5.1f fps)\n", ra4_avg, 1000.0 / ra4_avg);
        std::printf("  Peak Process RSS                       : %6.1f MB\n", peak_rss_mb());
    } else if (cmd == "--bench-50mp") {
        std::string rid = (argc >= 3) ? argv[2] : "cinestill800t_cinema";
        if (cf_engine_load_recipe(eng, rid.c_str(), err, sizeof(err)) != 0) {
            std::fprintf(stderr, "Load recipe failed: %s\n", err);
            cf_engine_destroy(eng);
            return 2;
        }
        // 50.3 MP (8688 x 5792) full-frame export via 1536x1536 seamless overlap-halo tiling!
        const uint32_t W = 8688, H = 5792;
        std::vector<float> img(static_cast<size_t>(W) * H * 4, 0.184f);
        std::vector<float> out(static_cast<size_t>(W) * H * 4, 0.0f);
        CFDevelopOptions dev{};
        dev.format_width_mm = 36.0f;
        dev.crop_fraction = 1.0f;
        dev.enable_grain = 1;
        dev.seed = 42;
        CFDarkroomOptions dark{};
        dark.output_mode = CF_OUTPUT_SCANNER;

        double total_ms = 0.0;
        int rc = cf_engine_render_tiled(eng, img.data(), W, H, 1536, &dev, &dark, out.data(), &total_ms);
        double rss = peak_rss_mb();
        std::printf("[50.3MP 8688x5792 Tiled Export | %s] rc=%d | wall=%.1f ms | Peak RSS=%.1f MB\n",
                    rid.c_str(), rc, total_ms, rss);
        if (rc != 0) {
            cf_engine_destroy(eng);
            return 3;
        }
    } else if (cmd == "--render" && argc >= 5) {
        std::string in_path = argv[2];
        std::string out_path = argv[3];
        std::string rid = argv[4];
        std::string mode_str = (argc >= 6) ? argv[5] : "scanner";
        uint32_t max_edge = (argc >= 7) ? static_cast<uint32_t>(std::atoi(argv[6])) : 2048;

        if (parse_output_mode(mode_str) < 0 || std::filesystem::exists(out_path)) {
            std::fprintf(stderr, "Unknown mode or output already exists.\n");
            cf_engine_destroy(eng);
            return 2;
        }
        if (cf_engine_load_recipe(eng, rid.c_str(), err, sizeof(err)) != 0) {
            std::fprintf(stderr, "Load recipe failed: %s\n", err);
            cf_engine_destroy(eng);
            return 2;
        }
        float* lin = nullptr;
        uint32_t w = 0, h = 0;
        int is_raw = 0;
        if (cf_load_image_linear(in_path.c_str(), max_edge, &lin, &w, &h, &is_raw) != 0) {
            std::fprintf(stderr, "Failed to load image: %s\n", in_path.c_str());
            cf_engine_destroy(eng);
            return 3;
        }
        float auto_ev = cf_compute_scene_metering_ev(lin, w, h, is_raw);
        cf_engine_set_source(eng, CF_RENDER_VERSION,
            is_raw ? 0.0f : cf_measure_jpeg_strength(in_path.c_str(), lin, w, h));
        CFDevelopOptions dev{};
        dev.base_exposure_ev = auto_ev;
        dev.format_width_mm = 36.0f;
        dev.crop_fraction = 1.0f;
        dev.enable_grain = 1;
        dev.seed = 202;
        CFDarkroomOptions dark{};
        dark.output_mode = parse_output_mode(mode_str);

        double dev_ms = 0.0, dark_ms = 0.0;
        std::vector<float> out_srgb(static_cast<size_t>(w) * h * 4);
        if (cf_engine_develop_negative(eng, lin, w, h, &dev, &dev_ms) != 0 ||
            cf_engine_output_darkroom(eng, &dark, nullptr, nullptr, &dark_ms) != 0 ||
            cf_engine_output_transform(eng, 0, CF_COLOR_SPACE_SRGB, CF_SOFT_PROOF_NONE, out_srgb.data(), nullptr) != 0) {
            cf_free_image(lin);
            cf_engine_destroy(eng);
            return 4;
        }
        int bits = (out_path.size() >= 4 && (out_path.substr(out_path.size() - 4) == ".tif" ||
                    out_path.substr(out_path.size() - 4) == "tiff")) ? 16 : 8;
        int src = cf_save_image_srgb(out_path.c_str(), out_srgb.data(), w, h, bits);
        cf_free_image(lin);
        std::printf("[Render] %s (%ux%u, autoEV=%+.2f) -> %s | dev=%.2f ms, darkroom=%.2f ms (rc=%d)\n",
                    in_path.c_str(), w, h, auto_ev, out_path.c_str(), dev_ms, dark_ms, src);
        if (src != 0) { cf_engine_destroy(eng); return 5; }
    }

    cf_engine_destroy(eng);
    return 0;
}
