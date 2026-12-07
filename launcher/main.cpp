#include "platform_exec.h"

#include <SDL.h>
#include "imgui.h"
#include "backends/imgui_impl_sdl2.h"
#include "backends/imgui_impl_sdlrenderer2.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

constexpr int kWinW = 720;
constexpr int kWinH = 544;
constexpr float kPi = 3.14159265f;

/* ── Semantic Design Tokens (ui-ux-pro-max: >=4.5:1 dark contrast, 8px rhythm) ── */
struct Theme {
    /* Surfaces */
    static constexpr ImVec4 bg               = ImVec4(0.027f, 0.055f, 0.039f, 1.00f); /* #070E0A */
    static constexpr ImVec4 surface          = ImVec4(0.043f, 0.090f, 0.063f, 0.96f); /* #0B1710 */
    static constexpr ImVec4 surface_elevated = ImVec4(0.063f, 0.133f, 0.094f, 1.00f); /* #102218 */
    static constexpr ImVec4 surface_hover    = ImVec4(0.086f, 0.184f, 0.129f, 1.00f); /* #162F21 */

    /* Typography (>=4.5:1 on surface) */
    static constexpr ImVec4 text_primary     = ImVec4(0.902f, 0.976f, 0.933f, 1.00f); /* #E6F9EE */
    static constexpr ImVec4 text_secondary   = ImVec4(0.557f, 0.733f, 0.639f, 1.00f); /* #8EBBA3 */
    static constexpr ImVec4 text_on_accent   = ImVec4(0.016f, 0.082f, 0.043f, 1.00f); /* #04150B */

    /* Brand / Semantic Accents */
    static constexpr ImVec4 accent           = ImVec4(0.133f, 0.878f, 0.502f, 1.00f); /* #22E080 */
    static constexpr ImVec4 accent_hover     = ImVec4(0.220f, 0.945f, 0.580f, 1.00f); /* #38F194 */
    static constexpr ImVec4 accent_active    = ImVec4(0.090f, 0.710f, 0.396f, 1.00f); /* #17B565 */
    static constexpr ImVec4 border           = ImVec4(0.133f, 0.455f, 0.298f, 0.72f); /* #22744C */
    static constexpr ImVec4 border_subtle    = ImVec4(0.118f, 0.365f, 0.243f, 0.45f);
    static constexpr ImVec4 warning          = ImVec4(0.961f, 0.784f, 0.353f, 1.00f); /* #F5C85A */
    static constexpr ImVec4 error            = ImVec4(0.973f, 0.443f, 0.443f, 1.00f); /* #F87171 */
};

static ImU32 to_u32(ImVec4 c, float alpha_mul = 1.0f) {
    c.w = std::clamp(c.w * alpha_mul, 0.0f, 1.0f);
    return ImGui::ColorConvertFloat4ToU32(c);
}

static ImVec4 lerp_color(const ImVec4& a, const ImVec4& b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return ImVec4(a.x + (b.x - a.x) * t,
                  a.y + (b.y - a.y) * t,
                  a.z + (b.z - a.z) * t,
                  a.w + (b.w - a.w) * t);
}

enum class UiPhase {
    Idle,
    Setup,
    Translate,
    Compile,
    Link,
    Clean,
    Done,
    Error,
};

struct Fonts {
    ImFont* body = nullptr;
    ImFont* title = nullptr;
    ImFont* mono = nullptr;
    ImFont* small = nullptr;
};

static std::string find_first_existing(const std::vector<std::string>& candidates) {
    std::error_code ec;
    for (const auto& p : candidates) {
        if (fs::is_regular_file(p, ec)) return p;
    }
    return {};
}

static Fonts load_launcher_fonts(ImGuiIO& io, float dpi_scale) {
    Fonts f;
    const float sc = std::clamp(dpi_scale, 1.0f, 2.0f);

#ifdef _WIN32
    std::string sans_path = find_first_existing({
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "C:\\Windows\\Fonts\\arial.ttf",
    });
    std::string bold_path = find_first_existing({
        "C:\\Windows\\Fonts\\segoeuib.ttf",
        "C:\\Windows\\Fonts\\arialbd.ttf",
        sans_path,
    });
    std::string mono_path = find_first_existing({
        "C:\\Windows\\Fonts\\consola.ttf",
        "C:\\Windows\\Fonts\\lucon.ttf",
    });
#else
    std::string sans_path = find_first_existing({
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/liberation-sans/LiberationSans-Regular.ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
    });
    std::string bold_path = find_first_existing({
        "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
        "/usr/share/fonts/liberation-sans/LiberationSans-Bold.ttf",
        "/usr/share/fonts/noto/NotoSans-Bold.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf",
        sans_path,
    });
    std::string mono_path = find_first_existing({
        "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf",
        "/usr/share/fonts/noto/NotoSansMono-Regular.ttf",
    });
#endif

    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 2;
    cfg.PixelSnapH = true;

    if (!sans_path.empty()) {
        f.body  = io.Fonts->AddFontFromFileTTF(sans_path.c_str(), 16.0f * sc, &cfg);
        f.small = io.Fonts->AddFontFromFileTTF(sans_path.c_str(), 13.5f * sc, &cfg);
    }
    if (!bold_path.empty()) {
        f.title = io.Fonts->AddFontFromFileTTF(bold_path.c_str(), 21.0f * sc, &cfg);
    }
    if (!mono_path.empty()) {
        f.mono  = io.Fonts->AddFontFromFileTTF(mono_path.c_str(), 13.5f * sc, &cfg);
    }
    if (!f.body) {
        f.body = io.Fonts->AddFontDefault();
    }
    if (!f.title) f.title = f.body;
    if (!f.small) f.small = f.body;
    if (!f.mono)  f.mono  = f.body;

    io.FontGlobalScale = 1.0f / sc;
    return f;
}

struct LauncherApp {
    launcher::LauncherPaths paths;
    launcher::LauncherPrefs prefs;
    launcher::BuildRunner runner;
    Fonts fonts;

    bool force_setup_view = false;
    bool auto_play_after_build = true;
    bool show_tech_log = false;
    bool reduced_motion = false;

    std::string rom_path;
    launcher::RomValidation rom_info;
    std::string toast_msg;
    bool toast_is_error = false;
    double toast_until = 0.0;

    UiPhase phase = UiPhase::Idle;
    float target_progress = 0.0f;
    float display_progress = 0.0f;
    float dropzone_hover_t = 0.0f;
    std::string progress_label = "Ready";
    int compile_done = 0;
    int compile_total = 0;
    std::vector<std::string> log_lines;
    bool log_scroll_bottom = false;

    bool has_built_game() const {
        std::error_code ec;
        return fs::exists(paths.remaster_exe, ec) ||
               fs::exists(paths.authentic_exe, ec) ||
               fs::exists(paths.legacy_exe, ec);
    }

    bool has_remaster() const {
        std::error_code ec;
        return fs::exists(paths.remaster_exe, ec);
    }

    bool has_authentic() const {
        std::error_code ec;
        return fs::exists(paths.authentic_exe, ec) || fs::exists(paths.legacy_exe, ec);
    }

    int current_step_index() const {
        switch (phase) {
            case UiPhase::Setup:     return 1;
            case UiPhase::Translate: return 2;
            case UiPhase::Compile:   return 3;
            case UiPhase::Link:
            case UiPhase::Clean:
            case UiPhase::Done:      return 4;
            default:                 return 0;
        }
    }

    void set_toast(const std::string& msg, bool is_err, double now) {
        toast_msg = msg;
        toast_is_error = is_err;
        toast_until = now + (is_err ? 7.0 : 4.5);
    }

    void select_rom(const std::string& p, double now) {
        rom_path = p;
        rom_info = launcher::validate_rom_file(p);
        if (rom_info.valid) {
            prefs.last_rom = p;
            launcher::save_prefs(paths, prefs);
            phase = UiPhase::Idle;
            toast_msg.clear();
        } else if (!p.empty()) {
            set_toast(rom_info.error, true, now);
        }
    }

    void start_build(double now) {
        if (!rom_info.valid) {
            set_toast("Select a valid .gbc ROM file to begin.", true, now);
            return;
        }
        log_lines.clear();
        phase = UiPhase::Setup;
        target_progress = 0.04f;
        display_progress = 0.02f;
        compile_done = 0;
        compile_total = 0;
        progress_label = "Preparing bundled toolchain...";
        show_tech_log = false;
        if (!runner.start(paths, rom_path)) {
            phase = UiPhase::Error;
            set_toast("Could not start build process.", true, now);
        }
    }

    void process_runner_events(double now, float dt, bool& should_quit) {
        auto lines = runner.drain_lines();
        for (const auto& raw : lines) {
            if (raw.rfind("GBPHASE ", 0) == 0) {
                std::string p = raw.substr(8);
                while (!p.empty() && (p.back() == ' ' || p.back() == '\r')) p.pop_back();
                if (p == "translate") {
                    phase = UiPhase::Translate;
                    target_progress = 0.14f;
                    progress_label = "Translating ROM into native C...";
                } else if (p == "compile") {
                    phase = UiPhase::Compile;
                    target_progress = 0.20f;
                    progress_label = "Compiling native executable...";
                } else if (p == "link") {
                    phase = UiPhase::Link;
                    target_progress = 0.92f;
                    progress_label = "Linking executable & running quick verification...";
                } else if (p == "clean") {
                    phase = UiPhase::Clean;
                    target_progress = 0.97f;
                    progress_label = "Cleaning temporary build files...";
                } else if (p == "done") {
                    phase = UiPhase::Done;
                    target_progress = 1.0f;
                    progress_label = "Ready to play!";
                }
                continue;
            }
            if (raw.rfind("GBPROGRESS ", 0) == 0) {
                int d = 0, t = 0;
                if (std::sscanf(raw.c_str() + 11, "%d %d", &d, &t) == 2 && t > 0) {
                    compile_done = d;
                    compile_total = t;
                    phase = UiPhase::Compile;
                    float frac = std::clamp(static_cast<float>(d) / static_cast<float>(t), 0.0f, 1.0f);
                    target_progress = 0.20f + frac * 0.70f;
                    char buf[96];
                    std::snprintf(buf, sizeof(buf), "Compiling native code  (%d / %d units)", d, t);
                    progress_label = buf;
                }
                continue;
            }
            if (!raw.empty()) {
                log_lines.push_back(raw);
                if (log_lines.size() > 1200) {
                    log_lines.erase(log_lines.begin(), log_lines.begin() + 200);
                }
                log_scroll_bottom = true;
            }
        }

        /* Smooth progress interpolation (respects reduced_motion) */
        if (reduced_motion) {
            display_progress = target_progress;
        } else {
            float k = std::clamp(dt * 8.0f, 0.0f, 1.0f);
            display_progress += (target_progress - display_progress) * k;
        }

        if (runner.has_finished()) {
            int rc = runner.exit_code();
            runner.acknowledge_finish();
            if (rc == 0) {
                phase = UiPhase::Done;
                target_progress = 1.0f;
                display_progress = 1.0f;
                progress_label = "Build complete!";
                force_setup_view = false;
                set_toast("Build succeeded! Your native game is ready.", false, now);
                if (auto_play_after_build && has_built_game()) {
                    std::string err;
                    if (launcher::launch_game_executable(paths, false, err)) {
                        should_quit = true;
                    } else {
                        set_toast(err, true, now);
                    }
                }
            } else if (rc == -1) {
                phase = UiPhase::Idle;
                target_progress = 0.0f;
                display_progress = 0.0f;
                progress_label = "Cancelled.";
                set_toast("Build cancelled.", false, now);
            } else {
                phase = UiPhase::Error;
                target_progress = 0.0f;
                display_progress = 0.0f;
                progress_label = "Build failed — expand Technical Details below.";
                show_tech_log = true;
                set_toast("Build failed (exit " + std::to_string(rc) + "). Check Technical Details.", true, now);
            }
        }
    }
};

void apply_tactical_style() {
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding    = 0.0f;
    st.FrameRounding     = 6.0f;
    st.ChildRounding     = 8.0f;
    st.PopupRounding     = 6.0f;
    st.ScrollbarRounding = 4.0f;
    st.GrabRounding      = 4.0f;
    st.WindowBorderSize  = 0.0f;
    st.FrameBorderSize   = 1.0f;
    st.ChildBorderSize   = 1.0f;
    st.WindowPadding     = ImVec2(28.0f, 22.0f);
    st.FramePadding      = ImVec2(16.0f, 10.0f);
    st.ItemSpacing       = ImVec2(12.0f, 10.0f);

    ImVec4* c = st.Colors;
    c[ImGuiCol_WindowBg]       = Theme::bg;
    c[ImGuiCol_ChildBg]        = Theme::surface;
    c[ImGuiCol_PopupBg]        = Theme::surface;
    c[ImGuiCol_Border]         = Theme::border;
    c[ImGuiCol_Text]           = Theme::text_primary;
    c[ImGuiCol_TextDisabled]   = Theme::text_secondary;
    c[ImGuiCol_FrameBg]        = Theme::surface_elevated;
    c[ImGuiCol_FrameBgHovered] = Theme::surface_hover;
    c[ImGuiCol_FrameBgActive]  = ImVec4(0.114f, 0.243f, 0.169f, 1.00f);
    c[ImGuiCol_Button]         = Theme::surface_elevated;
    c[ImGuiCol_ButtonHovered]  = Theme::surface_hover;
    c[ImGuiCol_ButtonActive]   = ImVec4(0.055f, 0.145f, 0.098f, 1.00f);
    c[ImGuiCol_CheckMark]      = Theme::accent;
    c[ImGuiCol_PlotHistogram]  = Theme::accent;
    c[ImGuiCol_Header]         = Theme::surface_elevated;
    c[ImGuiCol_HeaderHovered]  = Theme::surface_hover;
    c[ImGuiCol_HeaderActive]   = Theme::accent_active;
    c[ImGuiCol_Separator]      = Theme::border_subtle;
    c[ImGuiCol_NavHighlight]   = Theme::accent;
}

void draw_tactical_backdrop(ImDrawList* dl, float w, float h, float t, bool reduced_motion) {
    /* Subtle radial ambient glow behind top header */
    dl->AddRectFilledMultiColor(
        ImVec2(0.0f, 0.0f), ImVec2(w, 120.0f),
        IM_COL32(34, 224, 128, 16), IM_COL32(34, 224, 128, 16),
        IM_COL32(34, 224, 128, 0),  IM_COL32(34, 224, 128, 0));

    /* Subtle CRT scanlines */
    const ImU32 scan_col = IM_COL32(0, 0, 0, 22);
    for (float y = 0.0f; y < h; y += 3.0f) {
        dl->AddLine(ImVec2(0.0f, y), ImVec2(w, y), scan_col, 1.0f);
    }

    /* Slow vertical phosphor refresh sweep (paused in reduced_motion) */
    if (!reduced_motion) {
        float sweep_y = std::fmod(t * 42.0f, h + 140.0f) - 70.0f;
        dl->AddRectFilledMultiColor(
            ImVec2(0.0f, sweep_y - 36.0f), ImVec2(w, sweep_y),
            IM_COL32(34, 224, 128, 0),  IM_COL32(34, 224, 128, 0),
            IM_COL32(34, 224, 128, 12), IM_COL32(34, 224, 128, 12));
        dl->AddRectFilledMultiColor(
            ImVec2(0.0f, sweep_y), ImVec2(w, sweep_y + 18.0f),
            IM_COL32(34, 224, 128, 12), IM_COL32(34, 224, 128, 12),
            IM_COL32(34, 224, 128, 0),  IM_COL32(34, 224, 128, 0));
    }

    /* Outer tactical frame + corner brackets */
    const float m = 12.0f;
    const float c = 18.0f;
    const float pulse = reduced_motion ? 0.85f : (0.68f + 0.32f * std::sin(t * 2.0f));
    const ImU32 brk_col = IM_COL32(34, 224, 128, static_cast<int>(165 + 75 * pulse));
    const ImU32 border_col = to_u32(Theme::border_subtle, 0.75f);
    dl->AddRect(ImVec2(m, m), ImVec2(w - m, h - m), border_col, 2.0f, 0, 1.0f);

    dl->AddLine(ImVec2(m, m), ImVec2(m + c, m), brk_col, 2.0f);
    dl->AddLine(ImVec2(m, m), ImVec2(m, m + c), brk_col, 2.0f);
    dl->AddLine(ImVec2(w - m - c, m), ImVec2(w - m, m), brk_col, 2.0f);
    dl->AddLine(ImVec2(w - m, m), ImVec2(w - m, m + c), brk_col, 2.0f);
    dl->AddLine(ImVec2(m, h - m), ImVec2(m + c, h - m), brk_col, 2.0f);
    dl->AddLine(ImVec2(m, h - m - c), ImVec2(m, h - m), brk_col, 2.0f);
    dl->AddLine(ImVec2(w - m - c, h - m), ImVec2(w - m, h - m), brk_col, 2.0f);
    dl->AddLine(ImVec2(w - m, h - m - c), ImVec2(w - m, h - m), brk_col, 2.0f);
}

/* Original procedural vector radar/signal emblem (1.8px consistent stroke, zero copyright). */
void draw_signal_emblem(ImDrawList* dl, ImVec2 center, float r, float t, bool active, bool reduced_motion) {
    dl->AddCircleFilled(center, r + 4.0f, IM_COL32(34, 224, 128, 16), 32);
    dl->AddCircle(center, r, to_u32(Theme::accent, 0.85f), 32, 1.8f);
    dl->AddCircle(center, r * 0.58f, to_u32(Theme::accent, 0.30f), 24, 1.0f);
    dl->AddLine(ImVec2(center.x - r - 3.0f, center.y), ImVec2(center.x + r + 3.0f, center.y),
                to_u32(Theme::accent, 0.28f), 1.0f);
    dl->AddLine(ImVec2(center.x, center.y - r - 3.0f), ImVec2(center.x, center.y + r + 3.0f),
                to_u32(Theme::accent, 0.28f), 1.0f);

    float ang = reduced_motion ? -0.65f : (active ? (t * 3.6f) : (t * 0.95f));
    /* Subtle phosphor sweep trail */
    for (int i = 1; i <= 4; ++i) {
        float ta = ang - static_cast<float>(i) * 0.14f;
        ImVec2 tp(center.x + std::cos(ta) * (r * 0.88f), center.y + std::sin(ta) * (r * 0.88f));
        dl->AddLine(center, tp, to_u32(Theme::accent, 0.35f - i * 0.07f), 1.4f);
    }
    ImVec2 tip(center.x + std::cos(ang) * (r * 0.88f), center.y + std::sin(ang) * (r * 0.88f));
    dl->AddLine(center, tip, to_u32(Theme::accent, 0.95f), 1.8f);
    dl->AddCircleFilled(center, 2.5f, to_u32(Theme::text_primary, 1.0f));
}

/* Vector cartridge/upload icon for drop zone (consistent 1.8px outline). */
void draw_cartridge_icon(ImDrawList* dl, ImVec2 center, bool valid) {
    const ImU32 col = valid ? to_u32(Theme::accent, 0.95f) : to_u32(Theme::text_secondary, 0.90f);
    const float w = 22.0f, h = 24.0f;
    ImVec2 tl(center.x - w * 0.5f, center.y - h * 0.5f);
    ImVec2 br(center.x + w * 0.5f, center.y + h * 0.5f);
    dl->AddRect(tl, br, col, 3.0f, 0, 1.8f);
    /* Top grip lines */
    dl->AddLine(ImVec2(tl.x + 4.0f, tl.y + 4.5f), ImVec2(br.x - 4.0f, tl.y + 4.5f), col, 1.4f);
    if (valid) {
        /* Crisp checkmark inside cartridge */
        dl->AddLine(ImVec2(center.x - 5.0f, center.y + 2.0f),
                    ImVec2(center.x - 1.5f, center.y + 5.5f), col, 2.0f);
        dl->AddLine(ImVec2(center.x - 1.5f, center.y + 5.5f),
                    ImVec2(center.x + 5.5f, center.y - 2.0f), col, 2.0f);
    } else {
        /* Crisp drop-down arrow inside cartridge */
        dl->AddLine(ImVec2(center.x, center.y - 2.5f), ImVec2(center.x, center.y + 6.0f), col, 1.8f);
        dl->AddLine(ImVec2(center.x - 4.0f, center.y + 2.5f), ImVec2(center.x, center.y + 6.5f), col, 1.8f);
        dl->AddLine(ImVec2(center.x + 4.0f, center.y + 2.5f), ImVec2(center.x, center.y + 6.5f), col, 1.8f);
    }
}

/* Vector dashed rectangle for drop zone border. */
void draw_dashed_rect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float thickness) {
    const float dash = 8.0f, gap = 5.0f;
    auto seg_h = [&](float y) {
        for (float x = a.x + 4.0f; x < b.x - 4.0f; x += dash + gap) {
            dl->AddLine(ImVec2(x, y), ImVec2(std::min(x + dash, b.x - 4.0f), y), col, thickness);
        }
    };
    auto seg_v = [&](float x) {
        for (float y = a.y + 4.0f; y < b.y - 4.0f; y += dash + gap) {
            dl->AddLine(ImVec2(x, y), ImVec2(x, std::min(y + dash, b.y - 4.0f)), col, thickness);
        }
    };
    seg_h(a.y); seg_h(b.y);
    seg_v(a.x); seg_v(b.x);
}

void draw_signal_bars(ImDrawList* dl, ImVec2 origin, float w, float h, float t, bool animated, bool reduced_motion) {
    const int n = 8;
    const float gap = 4.0f;
    const float bw = (w - gap * (n - 1)) / static_cast<float>(n);
    for (int i = 0; i < n; ++i) {
        float frac = (animated && !reduced_motion)
            ? (0.28f + 0.68f * std::fabs(std::sin(t * 4.5f + static_cast<float>(i) * 0.65f)))
            : (0.25f + 0.12f * static_cast<float>((i + 1) % 4));
        float bh = h * frac;
        float x0 = origin.x + static_cast<float>(i) * (bw + gap);
        dl->AddRectFilled(
            ImVec2(x0, origin.y + h - bh), ImVec2(x0 + bw, origin.y + h),
            animated ? to_u32(Theme::accent, 0.85f) : to_u32(Theme::accent, 0.28f), 2.0f);
    }
}

/* Vector step pill (color + icon shape — never relies on color alone). */
void draw_step_badge(ImDrawList* dl, ImVec2 pos, const char* label, int state) {
    /* state: 0 = pending, 1 = active, 2 = done */
    const float r = 6.5f;
    ImVec2 c(pos.x + r, pos.y + 8.0f);
    if (state == 2) {
        dl->AddCircleFilled(c, r, to_u32(Theme::accent, 0.92f), 16);
        dl->AddLine(ImVec2(c.x - 3.0f, c.y), ImVec2(c.x - 0.8f, c.y + 2.5f),
                    to_u32(Theme::text_on_accent, 1.0f), 1.8f);
        dl->AddLine(ImVec2(c.x - 0.8f, c.y + 2.5f), ImVec2(c.x + 3.2f, c.y - 2.2f),
                    to_u32(Theme::text_on_accent, 1.0f), 1.8f);
    } else if (state == 1) {
        dl->AddCircle(c, r, to_u32(Theme::warning, 1.0f), 16, 1.8f);
        dl->AddCircleFilled(c, 3.0f, to_u32(Theme::warning, 1.0f), 12);
    } else {
        dl->AddCircle(c, r, to_u32(Theme::text_secondary, 0.45f), 16, 1.4f);
    }
    ImU32 tcol = (state == 2) ? to_u32(Theme::accent, 0.95f)
               : (state == 1) ? to_u32(Theme::warning, 1.0f)
                              : to_u32(Theme::text_secondary, 0.72f);
    dl->AddText(ImVec2(pos.x + r * 2.0f + 6.0f, pos.y), tcol, label);
}

bool primary_cta_button(const char* label, ImVec2 size, bool enabled, ImFont* bold_font) {
    if (!enabled) ImGui::BeginDisabled();
    if (bold_font) ImGui::PushFont(bold_font);
    ImGui::PushStyleColor(ImGuiCol_Button,        Theme::accent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Theme::accent_hover);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,  Theme::accent_active);
    ImGui::PushStyleColor(ImGuiCol_Text,          Theme::text_on_accent);
    ImGui::PushStyleColor(ImGuiCol_Border,        ImVec4(0.45f, 0.98f, 0.70f, 0.95f));
    bool clicked = ImGui::Button(label, size);
    if (ImGui::IsItemHovered() && enabled) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    ImGui::PopStyleColor(5);
    if (bold_font) ImGui::PopFont();
    if (!enabled) ImGui::EndDisabled();
    return clicked;
}

bool secondary_button(const char* label, ImVec2 size) {
    bool clicked = ImGui::Button(label, size);
    if (ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    return clicked;
}

}  // namespace

int main(int argc, char** argv) {
    LauncherApp app;
    app.paths = launcher::resolve_paths(argc > 0 ? argv[0] : nullptr);
    app.prefs = launcher::load_prefs(app.paths);
    if (const char* rm = std::getenv("REDUCED_MOTION"); rm && rm[0] == '1') {
        app.reduced_motion = true;
    }

    bool cli_play = false;
    bool cli_authentic = false;
    bool cli_menu = false;
    std::string cli_rom;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--play") cli_play = true;
        else if (arg == "--authentic") { cli_play = true; cli_authentic = true; }
        else if (arg == "--menu") cli_menu = true;
        else if (!arg.empty() && arg[0] != '-') cli_rom = arg;
    }

    /* Instant-play path: --play or saved auto_launch (unless --menu). */
    bool should_auto_launch = !cli_menu && cli_rom.empty() &&
                              (cli_play || app.prefs.auto_launch) && app.has_built_game();
    if (should_auto_launch) {
        std::string err;
        if (launcher::launch_game_executable(app.paths, cli_authentic, err)) {
            return 0;
        }
    }

    /* Pre-populate ROM from CLI arg, auto-detect in same folder, or last_rom. */
    if (!cli_rom.empty()) {
        app.select_rom(cli_rom, 0.0);
        app.force_setup_view = true;
    } else if (!app.has_built_game()) {
        std::string found = launcher::find_rom_in_dir(app.paths.exe_dir);
        if (found.empty() && !app.prefs.last_rom.empty() && fs::exists(app.prefs.last_rom)) {
            found = app.prefs.last_rom;
        }
        if (!found.empty()) {
            app.select_rom(found, 0.0);
        }
    }

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    SDL_EventState(SDL_DROPFILE, SDL_ENABLE);
    std::string win_title = "Ghost Babel Recomp  v" + app.paths.app_version;
    SDL_Window* window = SDL_CreateWindow(
        win_title.c_str(),
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        kWinW, kWinH,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!window) {
        std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_SetWindowMinimumSize(window, 600, 460);

    SDL_Renderer* renderer = SDL_CreateRenderer(
        window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!renderer) {
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!renderer) {
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    int win_w = kWinW, win_h = kWinH, out_w = kWinW, out_h = kWinH;
    SDL_GetWindowSize(window, &win_w, &win_h);
    SDL_GetRendererOutputSize(renderer, &out_w, &out_h);
    const float dpi_scale = (win_w > 0) ? (static_cast<float>(out_w) / static_cast<float>(win_w)) : 1.0f;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr; /* Keep user folder clean: no stray imgui.ini */
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    apply_tactical_style();
    app.fonts = load_launcher_fonts(io, dpi_scale);

    ImGui_ImplSDL2_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer2_Init(renderer);

    bool running = true;
    Uint64 start_ticks = SDL_GetPerformanceCounter();
    Uint64 prev_ticks = start_ticks;
    const double freq = static_cast<double>(SDL_GetPerformanceFrequency());

    while (running) {
        Uint64 cur_ticks = SDL_GetPerformanceCounter();
        const double now = static_cast<double>(cur_ticks - start_ticks) / freq;
        const float dt = std::clamp(static_cast<float>(cur_ticks - prev_ticks) / static_cast<float>(freq),
                                    0.001f, 0.1f);
        prev_ticks = cur_ticks;

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            ImGui_ImplSDL2_ProcessEvent(&ev);
            if (ev.type == SDL_QUIT) {
                running = false;
            } else if (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_ESCAPE && !app.runner.is_running()) {
                running = false;
            } else if (ev.type == SDL_DROPFILE) {
                if (ev.drop.file) {
                    if (!app.runner.is_running()) {
                        app.force_setup_view = true;
                        app.select_rom(ev.drop.file, now);
                    }
                    SDL_free(ev.drop.file);
                }
            }
        }

        bool quit_after_launch = false;
        app.process_runner_events(now, dt, quit_after_launch);
        if (quit_after_launch) {
            running = false;
            break;
        }

        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();

        int dw = 0, dh = 0;
        SDL_GetWindowSize(window, &dw, &dh);
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(static_cast<float>(dw), static_cast<float>(dh)));

        ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                                 ImGuiWindowFlags_NoBringToFrontOnFocus;
        ImGui::Begin("LauncherRoot", nullptr, flags);
        draw_tactical_backdrop(ImGui::GetWindowDrawList(), static_cast<float>(dw), static_cast<float>(dh),
                               static_cast<float>(now), app.reduced_motion);

        const float content_w = ImGui::GetContentRegionAvail().x;
        const bool is_building = app.runner.is_running();
        const bool show_ready_view = app.has_built_game() && !app.force_setup_view && !is_building;

        /* ── Header Bar ───────────────────────────────────────────── */
        {
            ImVec2 cursor = ImGui::GetCursorScreenPos();
            draw_signal_emblem(ImGui::GetWindowDrawList(),
                               ImVec2(cursor.x + 22.0f, cursor.y + 22.0f),
                               17.0f, static_cast<float>(now), is_building, app.reduced_motion);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 54.0f);
            ImGui::BeginGroup();
            ImGui::PushFont(app.fonts.title);
            ImGui::TextColored(Theme::accent, "GHOST BABEL // RECOMP");
            ImGui::PopFont();
            ImGui::PushFont(app.fonts.small);
            ImGui::TextColored(Theme::text_secondary, "Native Widescreen Recompilation Launcher  ·  v%s",
                               app.paths.app_version.c_str());
            ImGui::PopFont();
            ImGui::EndGroup();

            /* Right-aligned status pill with indicator dot */
            const char* badge = is_building ? "BUILDING" : (show_ready_view ? "READY" : "SETUP");
            ImGui::PushFont(app.fonts.small);
            ImVec2 bsz = ImGui::CalcTextSize(badge);
            const float pill_w = bsz.x + 30.0f;
            const float pill_h = bsz.y + 12.0f;
            ImVec2 pill_pos(cursor.x + content_w - pill_w, cursor.y + 8.0f);
            ImVec4 pill_col = is_building ? Theme::warning : (show_ready_view ? Theme::accent : Theme::text_secondary);
            ImGui::GetWindowDrawList()->AddRectFilled(
                pill_pos, ImVec2(pill_pos.x + pill_w, pill_pos.y + pill_h), to_u32(pill_col, 0.16f), 12.0f);
            ImGui::GetWindowDrawList()->AddRect(
                pill_pos, ImVec2(pill_pos.x + pill_w, pill_pos.y + pill_h), to_u32(pill_col, 0.85f), 12.0f, 0, 1.2f);
            ImGui::GetWindowDrawList()->AddCircleFilled(
                ImVec2(pill_pos.x + 12.0f, pill_pos.y + pill_h * 0.5f), 3.5f, to_u32(pill_col, 1.0f));
            ImGui::GetWindowDrawList()->AddText(
                ImVec2(pill_pos.x + 21.0f, pill_pos.y + 6.0f), to_u32(pill_col, 1.0f), badge);
            ImGui::PopFont();
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        /* ── Main Card ────────────────────────────────────────────── */
        if (show_ready_view) {
            /* STATE B: GAME ALREADY BUILT -> 1-CLICK PLAY */
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.0f, 18.0f));
            ImGui::BeginChild("ReadyCard", ImVec2(content_w, 276.0f), true);
            const float bw = ImGui::GetContentRegionAvail().x;

            ImGui::PushFont(app.fonts.title);
            ImGui::TextColored(Theme::text_primary, "Ready to Play");
            ImGui::PopFont();
            ImGui::PushFont(app.fonts.small);
            ImGui::TextColored(Theme::text_secondary,
                               "Your native executable is built locally. Saves stay in your user folder.");
            ImGui::PopFont();
            ImGui::Spacing();
            ImGui::Spacing();

            if (primary_cta_button("PLAY REMASTER  (WIDESCREEN)", ImVec2(bw, 56.0f),
                                   app.has_remaster(), app.fonts.title)) {
                std::string err;
                if (launcher::launch_game_executable(app.paths, false, err)) {
                    running = false;
                } else {
                    app.set_toast(err, true, now);
                }
            }

            ImGui::Spacing();
            if (secondary_button("Play Authentic  (160x144 Original)", ImVec2(bw, 40.0f))) {
                std::string err;
                if (launcher::launch_game_executable(app.paths, true, err)) {
                    running = false;
                } else {
                    app.set_toast(err, true, now);
                }
            }

            ImGui::Spacing();
            if (ImGui::Checkbox("Launch game directly next time (pass --menu to return here)",
                                &app.prefs.auto_launch)) {
                launcher::save_prefs(app.paths, app.prefs);
            }

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            const float third = (bw - 24.0f) / 3.0f;
            if (secondary_button("Create Shortcut", ImVec2(third, 36.0f))) {
                std::string msg;
                bool ok = launcher::create_desktop_shortcut(app.paths, msg);
                app.set_toast(msg, !ok, now);
            }
            ImGui::SameLine();
            if (secondary_button("Open Saves Folder", ImVec2(third, 36.0f))) {
                launcher::open_folder_in_file_manager(app.paths.build_dir);
            }
            ImGui::SameLine();
            if (secondary_button("Change / Rebuild ROM", ImVec2(third, 36.0f))) {
                app.force_setup_view = true;
                app.phase = UiPhase::Idle;
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
        } else {
            /* STATE A: FIRST-TIME SETUP / BUILD & PLAY (1 CLICK) */
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.0f, 18.0f));
            ImGui::BeginChild("SetupCard", ImVec2(content_w, is_building ? 268.0f : 292.0f), true);
            const float cw = ImGui::GetContentRegionAvail().x;

            if (!is_building) {
                /* Interactive Drag & Drop + Click Zone with smooth 150ms hover transition */
                ImVec2 dz_pos = ImGui::GetCursorScreenPos();
                const float dz_h = 120.0f;
                ImGui::InvisibleButton("RomDropZone", ImVec2(cw, dz_h));
                bool hovered = ImGui::IsItemHovered();
                bool clicked = ImGui::IsItemClicked();
                if (hovered) {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                }

                float target_h = hovered ? 1.0f : 0.0f;
                if (app.reduced_motion) {
                    app.dropzone_hover_t = target_h;
                } else {
                    app.dropzone_hover_t += (target_h - app.dropzone_hover_t) * std::clamp(dt * 12.0f, 0.0f, 1.0f);
                }

                ImDrawList* dl = ImGui::GetWindowDrawList();
                ImVec4 bg_col = lerp_color(Theme::surface_elevated, Theme::surface_hover, app.dropzone_hover_t);
                ImVec4 br_col = app.rom_info.valid
                                    ? Theme::accent
                                    : lerp_color(Theme::border, Theme::accent, app.dropzone_hover_t);
                dl->AddRectFilled(dz_pos, ImVec2(dz_pos.x + cw, dz_pos.y + dz_h), to_u32(bg_col, 0.88f), 8.0f);
                if (app.rom_info.valid) {
                    dl->AddRect(dz_pos, ImVec2(dz_pos.x + cw, dz_pos.y + dz_h), to_u32(br_col, 0.90f), 8.0f, 0, 1.8f);
                } else {
                    draw_dashed_rect(dl, dz_pos, ImVec2(dz_pos.x + cw, dz_pos.y + dz_h), to_u32(br_col, 0.85f), 1.6f);
                }

                draw_cartridge_icon(dl, ImVec2(dz_pos.x + cw * 0.5f, dz_pos.y + 26.0f), app.rom_info.valid);

                if (app.rom_info.valid) {
                    std::string fname = fs::path(app.rom_path).filename().string();
                    ImVec2 t1 = ImGui::CalcTextSize(fname.c_str());
                    dl->AddText(ImVec2(dz_pos.x + (cw - t1.x) * 0.5f, dz_pos.y + 46.0f),
                                to_u32(Theme::accent, 1.0f), fname.c_str());
                    ImGui::PushFont(app.fonts.small);
                    ImVec2 t2 = ImGui::CalcTextSize(app.rom_info.summary.c_str());
                    const char* hint = "Click here or drop another .gbc file to change ROM";
                    ImVec2 t3 = ImGui::CalcTextSize(hint);
                    dl->AddText(ImVec2(dz_pos.x + (cw - t2.x) * 0.5f, dz_pos.y + 70.0f),
                                to_u32(Theme::text_primary, 0.92f), app.rom_info.summary.c_str());
                    dl->AddText(ImVec2(dz_pos.x + (cw - t3.x) * 0.5f, dz_pos.y + 92.0f),
                                to_u32(Theme::text_secondary, 0.88f), hint);
                    ImGui::PopFont();
                } else {
                    const char* l1 = "Drop your .gbc ROM here, or click to browse";
                    ImVec2 t1 = ImGui::CalcTextSize(l1);
                    dl->AddText(ImVec2(dz_pos.x + (cw - t1.x) * 0.5f, dz_pos.y + 52.0f),
                                to_u32(Theme::text_primary, 1.0f), l1);
                    ImGui::PushFont(app.fonts.small);
                    const char* l2 = "100% local recompilation — your ROM never leaves your PC.";
                    ImVec2 t2 = ImGui::CalcTextSize(l2);
                    dl->AddText(ImVec2(dz_pos.x + (cw - t2.x) * 0.5f, dz_pos.y + 80.0f),
                                to_u32(Theme::text_secondary, 0.92f), l2);
                    ImGui::PopFont();
                }

                if (clicked) {
                    std::string picked = launcher::pick_rom_dialog(app.paths.exe_dir);
                    if (!picked.empty()) {
                        app.select_rom(picked, now);
                    }
                }

                ImGui::Spacing();
                ImGui::Spacing();

                const char* cta = app.rom_info.valid ? "BUILD & PLAY" : "SELECT .GBC ROM";
                if (primary_cta_button(cta, ImVec2(cw, 54.0f), true, app.fonts.title)) {
                    if (app.rom_info.valid) {
                        app.start_build(now);
                    } else {
                        std::string picked = launcher::pick_rom_dialog(app.paths.exe_dir);
                        if (!picked.empty()) {
                            app.select_rom(picked, now);
                        }
                    }
                }

                ImGui::Spacing();
                ImGui::Checkbox("Launch game automatically when finished", &app.auto_play_after_build);
                if (app.has_built_game()) {
                    ImGui::SameLine(cw - 124.0f);
                    if (secondary_button("Back to Play", ImVec2(124.0f, 0.0f))) {
                        app.force_setup_view = false;
                    }
                }
            } else {
                /* Active build progress view */
                ImVec2 bar_pos = ImGui::GetCursorScreenPos();
                const int step_num = std::max(1, app.current_step_index());
                ImGui::PushFont(app.fonts.small);
                ImGui::TextColored(Theme::warning, "STEP %d OF 4", step_num);
                ImGui::PopFont();
                ImGui::TextColored(Theme::text_primary, "%s", app.progress_label.c_str());
                draw_signal_bars(ImGui::GetWindowDrawList(),
                                 ImVec2(bar_pos.x + cw - 88.0f, bar_pos.y + 4.0f),
                                 84.0f, 24.0f, static_cast<float>(now), true, app.reduced_motion);
                ImGui::Spacing();

                float shown_prog = app.display_progress;
                if (!app.reduced_motion && (app.phase == UiPhase::Setup || app.phase == UiPhase::Translate)) {
                    shown_prog = std::max(shown_prog,
                        0.06f + 0.06f * (0.5f + 0.5f * std::sin(static_cast<float>(now) * 2.4f)));
                }
                char overlay[32];
                std::snprintf(overlay, sizeof(overlay), "%d%%", static_cast<int>(shown_prog * 100.0f));
                ImGui::ProgressBar(shown_prog, ImVec2(cw, 26.0f), overlay);

                ImGui::Spacing();
                ImGui::Spacing();
                /* 4-step indicator with shape + color semantics */
                ImVec2 sp = ImGui::GetCursorScreenPos();
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const float col_w = cw / 4.0f;
                auto step_state = [&](UiPhase target) -> int {
                    if (static_cast<int>(app.phase) > static_cast<int>(target)) return 2;
                    if (app.phase == target) return 1;
                    return 0;
                };
                ImGui::PushFont(app.fonts.small);
                draw_step_badge(dl, ImVec2(sp.x + col_w * 0.0f, sp.y), "Toolchain", step_state(UiPhase::Setup));
                draw_step_badge(dl, ImVec2(sp.x + col_w * 1.0f, sp.y), "Translate", step_state(UiPhase::Translate));
                draw_step_badge(dl, ImVec2(sp.x + col_w * 2.0f, sp.y), "Compile",   step_state(UiPhase::Compile));
                draw_step_badge(dl, ImVec2(sp.x + col_w * 3.0f, sp.y), "Verify",    step_state(UiPhase::Link));
                ImGui::PopFont();
                ImGui::Dummy(ImVec2(cw, 24.0f));

                ImGui::Spacing();
                ImGui::PushFont(app.fonts.small);
                ImGui::TextColored(Theme::text_secondary,
                                   "This happens only once — future launches start instantly.");
                ImGui::PopFont();
                ImGui::Spacing();
                if (secondary_button("Cancel Build", ImVec2(148.0f, 36.0f))) {
                    app.runner.cancel();
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
        }

        /* ── Semantic Toast Banner ────────────────────────────────── */
        if (!app.toast_msg.empty() && now < app.toast_until) {
            ImGui::Spacing();
            ImVec2 tp = ImGui::GetCursorScreenPos();
            ImVec4 tcol = app.toast_is_error ? Theme::error : Theme::accent;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float bh = 34.0f;
            dl->AddRectFilled(tp, ImVec2(tp.x + content_w, tp.y + bh), to_u32(tcol, 0.13f), 6.0f);
            dl->AddRectFilled(tp, ImVec2(tp.x + 4.0f, tp.y + bh), to_u32(tcol, 0.95f), 2.0f);
            dl->AddRect(tp, ImVec2(tp.x + content_w, tp.y + bh), to_u32(tcol, 0.45f), 6.0f, 0, 1.0f);
            ImGui::PushFont(app.fonts.small);
            dl->AddText(ImVec2(tp.x + 14.0f, tp.y + 9.0f), to_u32(Theme::text_primary, 1.0f), app.toast_msg.c_str());
            ImGui::PopFont();
            ImGui::Dummy(ImVec2(content_w, bh));
        }

        /* ── Footer Controls (Technical Log + Reduced Motion) ─────── */
        ImGui::Spacing();
        ImGui::PushFont(app.fonts.small);
        if (ImGui::SmallButton(app.show_tech_log ? "v Technical Details" : "> Technical Details")) {
            app.show_tech_log = !app.show_tech_log;
        }
        if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

        if (app.show_tech_log) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Copy Log")) {
                std::string all;
                for (const auto& l : app.log_lines) {
                    all += l;
                    all.push_back('\n');
                }
                SDL_SetClipboardText(all.c_str());
                app.set_toast("Log copied to clipboard.", false, now);
            }
            if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }

        ImGui::SameLine(content_w - 118.0f);
        if (ImGui::SmallButton(app.reduced_motion ? "Motion: Off" : "Motion: On")) {
            app.reduced_motion = !app.reduced_motion;
        }
        if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::PopFont();

        if (app.show_tech_log) {
            float avail_h = std::max(72.0f, ImGui::GetContentRegionAvail().y - 10.0f);
            ImGui::PushFont(app.fonts.mono);
            ImGui::BeginChild("TechLog", ImVec2(content_w, avail_h), true,
                              ImGuiWindowFlags_HorizontalScrollbar);
            for (const auto& line : app.log_lines) {
                ImGui::TextUnformatted(line.c_str());
            }
            if (app.log_scroll_bottom) {
                ImGui::SetScrollHereY(1.0f);
                app.log_scroll_bottom = false;
            }
            ImGui::EndChild();
            ImGui::PopFont();
        }

        ImGui::End();

        ImGui::Render();
        SDL_SetRenderDrawColor(renderer, 7, 14, 10, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData());
        SDL_RenderPresent(renderer);
    }

    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
