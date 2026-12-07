#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace launcher {

struct LauncherPaths {
    std::filesystem::path exe_dir;
    std::filesystem::path tools_root;
    std::filesystem::path data_dir;
    std::filesystem::path build_dir;
    std::filesystem::path remaster_exe;
    std::filesystem::path authentic_exe;
    std::filesystem::path legacy_exe;
    std::filesystem::path prefs_file;
    std::string app_version;
    bool is_appimage = false;
};

struct RomValidation {
    bool valid = false;
    bool is_ghost_babel = false;
    std::string title;
    std::string mode;
    std::string cartridge;
    uint64_t size_bytes = 0;
    std::string summary;
    std::string error;
};

struct LauncherPrefs {
    bool auto_launch = false;
    std::string last_rom;
};

LauncherPaths resolve_paths(const char* argv0);
LauncherPrefs load_prefs(const LauncherPaths& paths);
void save_prefs(const LauncherPaths& paths, const LauncherPrefs& prefs);

RomValidation validate_rom_file(const std::filesystem::path& path);
std::string find_rom_in_dir(const std::filesystem::path& dir);

/* Native OS file picker for .gbc/.gb ROM files. Returns empty string if cancelled or unavailable. */
std::string pick_rom_dialog(const std::filesystem::path& initial_dir);

/* Launch compiled game executable detached from the launcher. */
bool launch_game_executable(const LauncherPaths& paths, bool authentic, std::string& err_out);

/* Open the saves/build folder in the system file manager. */
bool open_folder_in_file_manager(const std::filesystem::path& dir);

/* Create a 1-click Desktop / Application Menu shortcut pointing to the launcher with --play. */
bool create_desktop_shortcut(const LauncherPaths& paths, std::string& msg_out);

/* Clean temporary build intermediates (build/project and build/work) while preserving executables & saves. */
void clean_build_intermediates(const LauncherPaths& paths);

class BuildRunner {
  public:
    BuildRunner() = default;
    ~BuildRunner();

    BuildRunner(const BuildRunner&) = delete;
    BuildRunner& operator=(const BuildRunner&) = delete;

    bool start(const LauncherPaths& paths, const std::filesystem::path& rom_path);
    void cancel();
    bool is_running() const { return running_.load(); }
    bool has_finished() const { return finished_.load(); }
    int exit_code() const { return exit_code_.load(); }
    void acknowledge_finish() { finished_.store(false); }

    std::vector<std::string> drain_lines();

  private:
    void worker_main(LauncherPaths paths, std::filesystem::path rom_path);
    void push_line(const std::string& line);

    std::thread worker_;
    std::atomic<bool> running_{false};
    std::atomic<bool> finished_{false};
    std::atomic<bool> cancel_requested_{false};
    std::atomic<int> exit_code_{0};
    std::mutex mu_;
    std::vector<std::string> lines_;

#ifdef _WIN32
    std::mutex proc_mu_;
    void* child_handle_ = nullptr;
    unsigned long child_pid_ = 0;
#else
    std::mutex proc_mu_;
    int child_pid_ = -1;
#endif
};

}  // namespace launcher
