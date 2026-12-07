#include "platform_exec.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#else
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace launcher {

namespace {

std::string trim(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

std::string read_pins_version(const fs::path& pins_path) {
    std::ifstream in(pins_path);
    if (!in) return "0.10.0";
    bool in_tools = false;
    std::string line;
    while (std::getline(in, line)) {
        std::string t = trim(line);
        if (t.empty() || t[0] == '#') continue;
        if (t[0] == '[') {
            in_tools = (t == "[tools]");
            continue;
        }
        if (in_tools && t.rfind("version", 0) == 0) {
            auto eq = t.find('=');
            if (eq != std::string::npos) {
                std::string v = trim(t.substr(eq + 1));
                if (!v.empty()) return v;
            }
        }
    }
    return "0.10.0";
}

fs::path get_self_exe_path(const char* argv0) {
#ifdef _WIN32
    wchar_t buf[MAX_PATH * 4];
    DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])));
    if (len > 0) {
        return fs::path(std::wstring(buf, len));
    }
#else
    char buf[PATH_MAX];
    ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len > 0) {
        buf[len] = '\0';
        return fs::path(buf);
    }
#endif
    if (argv0 && *argv0) {
        std::error_code ec;
        auto p = fs::weakly_canonical(fs::path(argv0), ec);
        if (!ec) return p;
    }
    return fs::current_path();
}

#ifdef _WIN32
std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), needed);
    return out;
}

std::string wide_to_utf8(const std::wstring& s) {
    if (s.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), -1, out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring quote_win_arg(const std::wstring& arg) {
    std::wstring q = L"\"";
    for (wchar_t c : arg) {
        if (c == L'"') q += L"\\\"";
        else q += c;
    }
    q += L"\"";
    return q;
}
#endif

}  // namespace

LauncherPaths resolve_paths(const char* argv0) {
    LauncherPaths p;
    fs::path self = get_self_exe_path(argv0);
    p.exe_dir = self.parent_path();

#ifdef _WIN32
    if (fs::exists(p.exe_dir / "data" / "windows" / "build.ps1")) {
        p.tools_root = p.exe_dir / "data";
        p.data_dir = p.tools_root;
    } else if (fs::exists(p.exe_dir / "windows" / "build.ps1")) {
        p.tools_root = p.exe_dir;
        p.data_dir = p.exe_dir;
    } else if (fs::exists(p.exe_dir.parent_path() / "windows" / "build.ps1")) {
        p.tools_root = p.exe_dir.parent_path();
        p.data_dir = p.tools_root;
    } else {
        p.tools_root = p.exe_dir;
        p.data_dir = p.exe_dir;
    }
    p.build_dir = p.data_dir / "build";
    p.remaster_exe = p.build_dir / "ghost-babel-remaster.exe";
    p.authentic_exe = p.build_dir / "ghost-babel-authentic.exe";
    p.legacy_exe = p.build_dir / "ghost-babel.exe";
#else
    const char* appdir_env = std::getenv("GB_APPDIR");
    if (!appdir_env || !*appdir_env) {
        appdir_env = std::getenv("APPDIR");
    }
    if (appdir_env && *appdir_env &&
        fs::exists(fs::path(appdir_env) / "usr" / "share" / "ghost-babel" / "build.sh")) {
        p.is_appimage = true;
        p.tools_root = fs::path(appdir_env) / "usr" / "share" / "ghost-babel";
        const char* data_env = std::getenv("GB_DATA_DIR");
        if (data_env && *data_env) {
            p.data_dir = fs::path(data_env);
        } else {
            const char* xdg = std::getenv("XDG_DATA_HOME");
            const char* home = std::getenv("HOME");
            if (xdg && *xdg) {
                p.data_dir = fs::path(xdg) / "GhostBabelRecomp";
            } else if (home && *home) {
                p.data_dir = fs::path(home) / ".local" / "share" / "GhostBabelRecomp";
            } else {
                p.data_dir = fs::current_path() / "GhostBabelRecomp";
            }
        }
        const char* appimage_file = std::getenv("APPIMAGE");
        if (appimage_file && *appimage_file) {
            p.exe_dir = fs::path(appimage_file).parent_path();
        }
    } else if (fs::exists(p.exe_dir / "build.sh")) {
        p.tools_root = p.exe_dir;
        p.data_dir = p.exe_dir;
    } else if (fs::exists(p.exe_dir.parent_path() / "build.sh")) {
        p.tools_root = p.exe_dir.parent_path();
        p.data_dir = p.tools_root;
    } else {
        p.tools_root = fs::current_path();
        p.data_dir = p.tools_root;
    }
    p.build_dir = p.data_dir / "build";
    p.remaster_exe = p.build_dir / "ghost-babel-remaster";
    p.authentic_exe = p.build_dir / "ghost-babel-authentic";
    p.legacy_exe = p.build_dir / "ghost-babel";
#endif

    p.prefs_file = p.data_dir / "launcher_prefs.ini";
    p.app_version = read_pins_version(p.tools_root / "pins.lock");
    return p;
}

LauncherPrefs load_prefs(const LauncherPaths& paths) {
    LauncherPrefs prefs;
    std::ifstream in(paths.prefs_file);
    if (!in) return prefs;
    std::string line;
    while (std::getline(in, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trim(line.substr(0, eq));
        std::string v = trim(line.substr(eq + 1));
        if (k == "auto_launch") {
            prefs.auto_launch = (v == "1" || v == "true");
        } else if (k == "last_rom") {
            prefs.last_rom = v;
        }
    }
    return prefs;
}

void save_prefs(const LauncherPaths& paths, const LauncherPrefs& prefs) {
    std::error_code ec;
    fs::create_directories(paths.data_dir, ec);
    std::ofstream out(paths.prefs_file, std::ios::trunc);
    if (!out) return;
    out << "auto_launch=" << (prefs.auto_launch ? "1" : "0") << "\n";
    out << "last_rom=" << prefs.last_rom << "\n";
}

RomValidation validate_rom_file(const fs::path& path) {
    RomValidation res;
    std::error_code ec;
    if (path.empty() || !fs::exists(path, ec)) {
        res.error = "File not found.";
        return res;
    }
    if (fs::is_directory(path, ec)) {
        res.error = "Please select a .gbc ROM file, not a folder.";
        return res;
    }
    uint64_t fsize = fs::file_size(path, ec);
    if (ec || fsize < 0x150) {
        res.error = "File is too small to be a Game Boy ROM.";
        return res;
    }
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        res.error = "Unable to open file for reading.";
        return res;
    }
    uint8_t hdr[0x150];
    f.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
    if (f.gcount() < static_cast<std::streamsize>(sizeof(hdr))) {
        res.error = "Unable to read Game Boy ROM header.";
        return res;
    }

    static const uint8_t kNintendoLogo[16] = {
        0xCE, 0xED, 0x66, 0x66, 0xCC, 0x0D, 0x00, 0x0B,
        0x03, 0x73, 0x00, 0x83, 0x00, 0x0C, 0x00, 0x0D,
    };
    bool is_nintendo = (std::memcmp(hdr + 0x104, kNintendoLogo, 16) == 0);
    bool is_unsigned = true;
    for (int i = 0; i < 16; ++i) {
        if (hdr[0x104 + i] != 0xFF) {
            is_unsigned = false;
            break;
        }
    }
    if (!is_nintendo && !is_unsigned) {
        res.error = "Not a valid Game Boy / Game Boy Color ROM header.";
        return res;
    }

    uint8_t size_code = hdr[0x148];
    if (size_code > 0x08) {
        res.error = "Unsupported ROM size code in header.";
        return res;
    }
    uint64_t declared = (32ULL << size_code) * 1024ULL;
    if (fsize != declared || (fsize % 0x4000ULL) != 0) {
        res.error = "ROM file size does not match its header (possibly corrupted or zipped).";
        return res;
    }

    std::string raw_title;
    for (int i = 0x134; i < 0x144; ++i) {
        if (hdr[i] == 0) break;
        if (hdr[i] >= 32 && hdr[i] < 127) raw_title.push_back(static_cast<char>(hdr[i]));
    }
    res.title = trim(raw_title);
    if (res.title.empty()) res.title = "(untitled)";
    res.size_bytes = fsize;

    uint8_t cgb = hdr[0x143];
    if (cgb == 0xC0) res.mode = "GBC Only";
    else if (cgb == 0x80) res.mode = "GBC";
    else res.mode = "DMG";

    uint8_t cart = hdr[0x147];
    if (cart >= 0x19 && cart <= 0x1E) res.cartridge = "MBC5";
    else if (cart >= 0x10 && cart <= 0x13) res.cartridge = "MBC3";
    else if (cart >= 0x01 && cart <= 0x03) res.cartridge = "MBC1";
    else res.cartridge = "ROM";

    res.is_ghost_babel = (res.title == "METALGEARGB" && fsize == 2097152ULL);
    res.valid = true;

    std::ostringstream oss;
    oss << res.title << "  |  " << (fsize / 1024ULL) << " KB  |  " << res.mode << " (" << res.cartridge << ")";
    if (res.is_ghost_babel) {
        oss << "  |  Widescreen Remaster";
    }
    res.summary = oss.str();
    return res;
}

std::string find_rom_in_dir(const fs::path& dir) {
    std::error_code ec;
    if (dir.empty() || !fs::exists(dir, ec)) return {};
    std::string fallback;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::string ext = entry.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ext != ".gbc" && ext != ".gb") continue;
        auto v = validate_rom_file(entry.path());
        if (!v.valid) continue;
        if (v.is_ghost_babel) return entry.path().string();
        if (fallback.empty()) fallback = entry.path().string();
    }
    return fallback;
}

std::string pick_rom_dialog(const fs::path& initial_dir) {
#ifdef _WIN32
    wchar_t file_buf[MAX_PATH * 4] = {};
    std::wstring init_w = initial_dir.wstring();
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = L"Game Boy Color ROMs (*.gbc;*.gb)\0*.gbc;*.gb\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = static_cast<DWORD>(sizeof(file_buf) / sizeof(file_buf[0]));
    ofn.lpstrInitialDir = init_w.empty() ? nullptr : init_w.c_str();
    ofn.lpstrTitle = L"Select your Game Boy Color ROM (.gbc)";
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        return wide_to_utf8(file_buf);
    }
    return {};
#else
    auto run_picker = [](const char* cmd) -> std::string {
        FILE* fp = popen(cmd, "r");
        if (!fp) return {};
        char buf[PATH_MAX] = {};
        std::string out;
        if (fgets(buf, sizeof(buf), fp) != nullptr) {
            out = trim(buf);
        }
        int rc = pclose(fp);
        return (rc == 0) ? out : std::string();
    };

    if (system("command -v zenity >/dev/null 2>&1") == 0) {
        std::string cmd =
            "zenity --file-selection --title='Select Game Boy Color ROM (.gbc)' "
            "--file-filter='Game Boy ROMs | *.gbc *.GBC *.gb *.GB' --file-filter='All files | *' 2>/dev/null";
        (void)initial_dir;
        return run_picker(cmd.c_str());
    }
    if (system("command -v kdialog >/dev/null 2>&1") == 0) {
        std::string start = initial_dir.empty() ? "." : initial_dir.string();
        std::string cmd = "kdialog --getopenfilename '" + start + "' '*.gbc *.gb|Game Boy ROMs' 2>/dev/null";
        return run_picker(cmd.c_str());
    }
    return {};
#endif
}

bool launch_game_executable(const LauncherPaths& paths, bool authentic, std::string& err_out) {
    fs::path target;
    bool pass_widescreen = false;
    if (authentic) {
        if (fs::exists(paths.authentic_exe)) target = paths.authentic_exe;
        else if (fs::exists(paths.legacy_exe)) target = paths.legacy_exe;
    } else {
        if (fs::exists(paths.remaster_exe)) {
            target = paths.remaster_exe;
            pass_widescreen = true;
        } else if (fs::exists(paths.authentic_exe)) {
            target = paths.authentic_exe;
        } else if (fs::exists(paths.legacy_exe)) {
            target = paths.legacy_exe;
        }
    }
    if (target.empty()) {
        err_out = "Game executable not found. Please build from your ROM first.";
        return false;
    }

#ifdef _WIN32
    std::wstring exe_w = target.wstring();
    std::wstring args_w = pass_widescreen ? L"--widescreen" : L"";
    std::wstring cwd_w = paths.build_dir.wstring();
    HINSTANCE res = ShellExecuteW(nullptr, L"open", exe_w.c_str(),
                                  args_w.empty() ? nullptr : args_w.c_str(),
                                  cwd_w.c_str(), SW_SHOWNORMAL);
    if (reinterpret_cast<intptr_t>(res) <= 32) {
        err_out = "Windows could not start the game executable.";
        return false;
    }
    return true;
#else
    pid_t pid = fork();
    if (pid < 0) {
        err_out = "fork() failed while launching the game.";
        return false;
    }
    if (pid == 0) {
        setsid();
        if (chdir(paths.build_dir.c_str()) != 0) {
            (void)chdir(paths.data_dir.c_str());
        }
        std::string t_str = target.string();
        if (pass_widescreen) {
            execl(t_str.c_str(), t_str.c_str(), "--widescreen", static_cast<char*>(nullptr));
        } else {
            execl(t_str.c_str(), t_str.c_str(), static_cast<char*>(nullptr));
        }
        _exit(127);
    }
    return true;
#endif
}

bool open_folder_in_file_manager(const fs::path& dir) {
    std::error_code ec;
    fs::create_directories(dir, ec);
#ifdef _WIN32
    std::wstring w = dir.wstring();
    return reinterpret_cast<intptr_t>(
               ShellExecuteW(nullptr, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
#else
    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        std::string d = dir.string();
        execlp("xdg-open", "xdg-open", d.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    return pid > 0;
#endif
}

bool create_desktop_shortcut(const LauncherPaths& paths, std::string& msg_out) {
#ifdef _WIN32
    fs::path self = get_self_exe_path(nullptr);
    std::wstring self_w = self.wstring();
    std::wstring work_w = paths.exe_dir.wstring();
    std::wstring ps =
        L"$ws = New-Object -ComObject WScript.Shell; "
        L"$lnk = $ws.CreateShortcut([Environment]::GetFolderPath('Desktop') + '\\Metal Gear Ghost Babel.lnk'); "
        L"$lnk.TargetPath = '" + self_w + L"'; "
        L"$lnk.Arguments = '--play'; "
        L"$lnk.WorkingDirectory = '" + work_w + L"'; "
        L"$lnk.IconLocation = '" + self_w + L",0'; "
        L"$lnk.Save()";
    std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -Command " +
                       quote_win_arg(ps);
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &si, &pi)) {
        msg_out = "Could not create Desktop shortcut.";
        return false;
    }
    WaitForSingleObject(pi.hProcess, 8000);
    DWORD rc = 1;
    GetExitCodeProcess(pi.hProcess, &rc);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    if (rc == 0) {
        msg_out = "Desktop shortcut created!";
        return true;
    }
    msg_out = "Failed to create Desktop shortcut.";
    return false;
#else
    const char* home = std::getenv("HOME");
    if (!home || !*home) {
        msg_out = "HOME environment variable is not set.";
        return false;
    }
    fs::path exec_target = get_self_exe_path(nullptr);
    const char* appimage_env = std::getenv("APPIMAGE");
    if (appimage_env && *appimage_env) {
        exec_target = fs::path(appimage_env);
    }
    std::error_code ec;
    fs::path apps_dir = fs::path(home) / ".local" / "share" / "applications";
    fs::path icons_dir = fs::path(home) / ".local" / "share" / "icons" / "hicolor" / "256x256" / "apps";
    fs::create_directories(apps_dir, ec);
    fs::create_directories(icons_dir, ec);

    fs::path icon_src = paths.tools_root / "tools" / "gui" / "icon.png";
    if (!fs::exists(icon_src)) {
        icon_src = paths.tools_root / "icon.png";
    }
    fs::path icon_dst = icons_dir / "ghost-babel-recomp.png";
    if (fs::exists(icon_src)) {
        fs::copy_file(icon_src, icon_dst, fs::copy_options::overwrite_existing, ec);
    }

    fs::path desktop_file = apps_dir / "ghost-babel-recomp.desktop";
    std::ofstream out(desktop_file, std::ios::trunc);
    if (!out) {
        msg_out = "Could not write desktop entry.";
        return false;
    }
    out << "[Desktop Entry]\n"
        << "Type=Application\n"
        << "Name=Metal Gear: Ghost Babel Recomp\n"
        << "Comment=Native Widescreen Recompilation Launcher\n"
        << "Exec=\"" << exec_target.string() << "\" --play\n"
        << "Icon=ghost-babel-recomp\n"
        << "Categories=Game;\n"
        << "Terminal=false\n";
    out.close();
    chmod(desktop_file.c_str(), 0755);
    msg_out = "Added to Application Menu (ghost-babel-recomp.desktop)!";
    return true;
#endif
}

void clean_build_intermediates(const LauncherPaths& paths) {
    std::error_code ec;
    fs::remove_all(paths.build_dir / "project", ec);
    fs::remove_all(paths.build_dir / "work", ec);
}

BuildRunner::~BuildRunner() {
    cancel();
    if (worker_.joinable()) {
        worker_.join();
    }
}

void BuildRunner::push_line(const std::string& line) {
    std::lock_guard<std::mutex> lk(mu_);
    lines_.push_back(line);
}

std::vector<std::string> BuildRunner::drain_lines() {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<std::string> out;
    out.swap(lines_);
    return out;
}

bool BuildRunner::start(const LauncherPaths& paths, const fs::path& rom_path) {
    if (running_.load()) return false;
    if (worker_.joinable()) worker_.join();
    cancel_requested_.store(false);
    finished_.store(false);
    exit_code_.store(0);
    {
        std::lock_guard<std::mutex> lk(mu_);
        lines_.clear();
    }
    running_.store(true);
    worker_ = std::thread(&BuildRunner::worker_main, this, paths, rom_path);
    return true;
}

void BuildRunner::cancel() {
    cancel_requested_.store(true);
    std::lock_guard<std::mutex> lk(proc_mu_);
#ifdef _WIN32
    if (child_pid_ != 0) {
        std::wstring cmd = L"taskkill.exe /PID " + std::to_wstring(child_pid_) + L" /T /F";
        STARTUPINFOW si = {};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi = {};
        if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                           nullptr, nullptr, &si, &pi)) {
            WaitForSingleObject(pi.hProcess, 4000);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
        }
    }
#else
    if (child_pid_ > 0) {
        kill(-child_pid_, SIGTERM);
    }
#endif
}

void BuildRunner::worker_main(LauncherPaths paths, fs::path rom_path) {
    int rc = 1;
#ifdef _WIN32
    SECURITY_ATTRIBUTES sa = {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE h_read = nullptr, h_write = nullptr;
    if (!CreatePipe(&h_read, &h_write, &sa, 0)) {
        push_line("ERROR: Failed to create output pipe.");
        exit_code_.store(1);
        running_.store(false);
        finished_.store(true);
        return;
    }
    SetHandleInformation(h_read, HANDLE_FLAG_INHERIT, 0);

    fs::path build_ps1 = paths.tools_root / "windows" / "build.ps1";
    std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File " +
                       quote_win_arg(build_ps1.wstring()) + L" -NoPrompt -RomPath " +
                       quote_win_arg(rom_path.wstring());

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = h_write;
    si.hStdError = h_write;
    PROCESS_INFORMATION pi = {};
    std::wstring cwd_w = paths.tools_root.wstring();

    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                        nullptr, cwd_w.c_str(), &si, &pi)) {
        CloseHandle(h_read);
        CloseHandle(h_write);
        push_line("ERROR: Failed to launch Windows build script.");
        exit_code_.store(1);
        running_.store(false);
        finished_.store(true);
        return;
    }
    CloseHandle(h_write);
    {
        std::lock_guard<std::mutex> lk(proc_mu_);
        child_handle_ = pi.hProcess;
        child_pid_ = pi.dwProcessId;
    }

    char buf[1024];
    std::string pending;
    DWORD nread = 0;
    while (ReadFile(h_read, buf, sizeof(buf) - 1, &nread, nullptr) && nread > 0) {
        buf[nread] = '\0';
        pending.append(buf, nread);
        size_t pos = 0;
        while ((pos = pending.find('\n')) != std::string::npos) {
            std::string ln = pending.substr(0, pos);
            if (!ln.empty() && ln.back() == '\r') ln.pop_back();
            push_line(ln);
            pending.erase(0, pos + 1);
        }
    }
    if (!pending.empty()) push_line(pending);
    CloseHandle(h_read);

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_dw = 1;
    GetExitCodeProcess(pi.hProcess, &exit_dw);
    rc = static_cast<int>(exit_dw);
    {
        std::lock_guard<std::mutex> lk(proc_mu_);
        child_handle_ = nullptr;
        child_pid_ = 0;
    }
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
#else
    int pipefd[2];
    if (pipe(pipefd) != 0) {
        push_line("ERROR: pipe() failed.");
        exit_code_.store(1);
        running_.store(false);
        finished_.store(true);
        return;
    }
    fs::path build_sh = paths.tools_root / "build.sh";
    std::string build_str = build_sh.string();
    std::string rom_str = rom_path.string();
    std::string data_str = paths.data_dir.string();

    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        push_line("ERROR: fork() failed.");
        exit_code_.store(1);
        running_.store(false);
        finished_.store(true);
        return;
    }
    if (pid == 0) {
        setpgid(0, 0);
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);
        setenv("GB_DATA_DIR", data_str.c_str(), 1);
        if (chdir(paths.tools_root.c_str()) != 0) _exit(127);
        execl("/bin/bash", "bash", build_str.c_str(), rom_str.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    close(pipefd[1]);
    {
        std::lock_guard<std::mutex> lk(proc_mu_);
        child_pid_ = static_cast<int>(pid);
    }

    char buf[1024];
    std::string pending;
    ssize_t nread = 0;
    while ((nread = read(pipefd[0], buf, sizeof(buf) - 1)) > 0) {
        pending.append(buf, static_cast<size_t>(nread));
        size_t pos = 0;
        while ((pos = pending.find('\n')) != std::string::npos) {
            std::string ln = pending.substr(0, pos);
            if (!ln.empty() && ln.back() == '\r') ln.pop_back();
            push_line(ln);
            pending.erase(0, pos + 1);
        }
    }
    if (!pending.empty()) push_line(pending);
    close(pipefd[0]);

    int status = 0;
    waitpid(pid, &status, 0);
    if (WIFEXITED(status)) rc = WEXITSTATUS(status);
    else rc = 1;
    {
        std::lock_guard<std::mutex> lk(proc_mu_);
        child_pid_ = -1;
    }
#endif

    if (rc == 0 && !cancel_requested_.load()) {
        push_line("GBPHASE clean");
        clean_build_intermediates(paths);
        push_line("GBPHASE done");
    }
    exit_code_.store(cancel_requested_.load() ? -1 : rc);
    running_.store(false);
    finished_.store(true);
}

}  // namespace launcher
