#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"

R=$'\e[31m'; G=$'\e[32m'; Y=$'\e[33m'; C=$'\e[36m'; N=$'\e[0m'
say(){ printf '%s▸%s %s\n' "$C" "$N" "$*"; }
ok(){  printf '%s✓%s %s\n' "$G" "$N" "$*"; }
warn(){ printf '%s!%s %s\n' "$Y" "$N" "$*" >&2; }
die(){ printf '%s✗%s %s\n' "$R" "$N" "$*" >&2; exit 1; }

UCRT="${UCRT_PREFIX:-/ucrt64}"
[ -d "$UCRT" ] || die "UCRT prefix not found: $UCRT"
command -v g++     >/dev/null || die "g++ not on PATH"
command -v objcopy >/dev/null || die "objcopy not on PATH"

EXE_ARG="MelRomsInstaller.exe"; INSTALL_FOLDER_ARG="MelRoms-Player"; SHORTCUT_ARG="MelRoms-Player"; DEBUG=0; STRIP=1
for a in "$@"; do
    case "$a" in
        -d|--debug) DEBUG=1; STRIP=0 ;;
        -k|--keep-symbols) STRIP=0 ;;
        --install-folder=*) INSTALL_FOLDER_ARG="${a#*=}" ;;
        --shortcut-name=*)  SHORTCUT_ARG="${a#*=}" ;;
        -h|--help) 
            cat <<EOF
Usage: $0 [installer-name] [--install-folder=NAME] [--shortcut-name=NAME] [-d|--debug] [-k]

Every .cpp in this folder is compiled together into the program.
Every loose file (except .cpp/.h/.dll/.o/.exe and other build artifacts)
and every top-level folder becomes a bundled payload.

  bin/ and melroms_bin/ -> %LOCALAPPDATA%\\MelRoms\\<InstallFolder>\\ (tools beside player)
  everything else -> %LOCALAPPDATA%\\MelRoms\\<InstallFolder>\\<file or folder>\\

The installer source is generated automatically — no bootstrap.cpp needed.
EOF
            exit 0 ;;
        *) EXE_ARG="$a" ;;
    esac
done

PLAYER_SRCS=()
while IFS= read -r f; do
    PLAYER_SRCS+=("$f")
done < <(find . -maxdepth 1 -type f -name '*.cpp' | sort)

[ ${#PLAYER_SRCS[@]} -gt 0 ] || die "No .cpp files found in $(pwd)"
say "Sources: ${#PLAYER_SRCS[@]} file(s)"

MAIN_COUNT=0
MAIN_FILE=""
for f in "${PLAYER_SRCS[@]}"; do
    if grep -qE '(^|[^A-Za-z0-9_])main[[:space:]]*\(' "$f"; then
        MAIN_COUNT=$((MAIN_COUNT+1))
        MAIN_FILE="$f"
    fi
done
if   [ "$MAIN_COUNT" -eq 0 ]; then warn "No main() detected — proceeding (linker will decide)"
elif [ "$MAIN_COUNT" -gt 1 ]; then warn "$MAIN_COUNT files declare main() — linker will fail"
else                               say "Entry point: $MAIN_FILE"
fi

DEFNAME=$(basename "$(pwd)")
PROG_BASENAME="$DEFNAME"
EXE="$EXE_ARG"
if [ -z "$EXE" ]; then
    if [ -t 0 ]; then read -rp "Installer exe name [$DEFNAME]: " a || true; EXE="${a:-$DEFNAME}"
    else EXE="$DEFNAME"; fi
fi
[[ "$EXE" =~ \.exe$ ]] || EXE="${EXE}.exe"

INSTALL_FOLDER="$INSTALL_FOLDER_ARG"
if [ -z "$INSTALL_FOLDER" ]; then
    if [ -t 0 ]; then
        read -rp "Install folder name under MelRoms/ [$DEFNAME]: " a || true
        INSTALL_FOLDER="${a:-$DEFNAME}"
    else
        INSTALL_FOLDER="$DEFNAME"
    fi
fi

SHORTCUT_NAME="$SHORTCUT_ARG"
if [ -z "$SHORTCUT_NAME" ]; then
    if [ -t 0 ]; then
        read -rp "Start Menu shortcut name [$INSTALL_FOLDER]: " a || true
        SHORTCUT_NAME="${a:-$INSTALL_FOLDER}"
    else
        SHORTCUT_NAME="$INSTALL_FOLDER"
    fi
fi

EXTRA_FOLDERS=()
if [ -t 0 ]; then
    read -rp "Add extra folders to bundle? [y/N]: " a || true
    if [[ "$a" =~ ^[Yy]$ ]]; then
        say "Enter folder paths one at a time (empty to finish)."
        while :; do
            read -rp "  folder: " fp || true
            [ -z "$fp" ] && break
            if [ -d "$fp" ]; then
                EXTRA_FOLDERS+=("$fp"); ok "  added $fp"
            else
                warn "  not a folder: $fp"
            fi
        done
    fi
fi

declare -a EMBED=()

EMBED+=("$PROG_BASENAME.exe|${INSTALL_FOLDER}/${PROG_BASENAME}.exe")

for f in *; do
    [ -f "$f" ] || continue         
    case "$f" in
        *.cpp|*.cc|*.cxx|*.c|*.h|*.hpp|*.hh|*.inl) continue ;;
        *.o|*.obj|*.a|*.lib|*.exp|*.pdb|*.ilk) continue ;;
        *.dll) continue ;;
        *.bak|*.orig|*~) continue ;;
        build.sh|build.bat|Makefile|makefile|CMakeLists.txt) continue ;;
        *.exe) continue ;;
        .*) continue ;;
    esac
    EMBED+=("$f|${INSTALL_FOLDER}/${f}")
done

for d in */; do
    d="${d%/}"
    case "$d" in bin|melroms_bin|.build|.*|__pycache__|node_modules) continue ;; esac
    [ -d "$d" ] || continue
    while IFS= read -r f; do
        rel="${f#./}"
        EMBED+=("$f|${INSTALL_FOLDER}/${rel}")
    done < <(find "$d" -type f \
                -not -path '*/.git/*' \
                -not -path '*/.vscode/*' \
                -not -path '*/__pycache__/*' 2>/dev/null | sort)
done

declare -A BUNDLED_BIN_NAMES=()
for d in melroms_bin bin; do
    [ -d "$d" ] || continue
    while IFS= read -r f; do
        name=$(basename "$f")
        [[ ${BUNDLED_BIN_NAMES[$name]+yes} ]] && continue
        BUNDLED_BIN_NAMES[$name]=1
        EMBED+=("$f|${INSTALL_FOLDER}/${name}")
    done < <(find "$d" -type f 2>/dev/null | sort)
done

for d in "${EXTRA_FOLDERS[@]}"; do
    dname=$(basename "$d")
    while IFS= read -r f; do
        rel="${f#${d}/}"
        EMBED+=("$f|${INSTALL_FOLDER}/${dname}/${rel}")
    done < <(find "$d" -type f 2>/dev/null | sort)
done

IS_WIN=0
case "${MSYSTEM:-}" in MINGW*|UCRT*|CLANG*|MSYS*) IS_WIN=1 ;; esac
case "$(g++ -dumpmachine 2>/dev/null || true)" in *mingw*|*w64*) IS_WIN=1 ;; esac

if [ "$IS_WIN" = 1 ] && pkg-config --exists SDL2_mixer 2>/dev/null; then
    command -v ldd >/dev/null || die "ldd is required to bundle SDL2_mixer runtime dependencies"
    declare -A RUNTIME_DLLS=()
    add_runtime_dll() {
        local src="$1" name
        name=$(basename "$src")
        [[ ${RUNTIME_DLLS[$name]+yes} ]] && return
        RUNTIME_DLLS[$name]=1
        EMBED+=("$src|${INSTALL_FOLDER}/${name}")
    }
    add_runtime_dll "$UCRT/bin/SDL2.dll"
    add_runtime_dll "$UCRT/bin/SDL2_mixer.dll"
    while IFS= read -r line; do
        case "$line" in
            *' => '*)
                dep="${line#* => }"
                dep="${dep%% (*}"
                case "$dep" in "$UCRT"/bin/*) [ -f "$dep" ] && add_runtime_dll "$dep" ;; esac
                ;;
        esac
    done < <(ldd "$UCRT/bin/SDL2_mixer.dll")
fi
say "Manifest: ${#EMBED[@]} file(s)"

CF=(-std=c++17 -O2 -I. -ffunction-sections -fdata-sections)
[ "$IS_WIN" = 1 ] && CF+=(-D_WIN32_WINNT=0x0601 -DWINVER=0x0601 -DWIN32_LEAN_AND_MEAN -DNOMINMAX -DUNICODE -D_UNICODE -DSDL_MAIN_HANDLED -DTAGLIB_STATIC -DZIP_STATIC -DGLIB_STATIC_COMPILATION -DGIO_STATIC_COMPILATION -DGOBJECT_STATIC_COMPILATION -DCURL_STATICLIB)

if [ "$DEBUG" = 1 ]; then WIN=""; say "Debug console"; else WIN="-mwindows"; say "GUI subsystem"; fi

declare -A PAT=(
    [sdl2]='SDL_Init|SDL_CreateWindow|SDL_PollEvent|SDL_RenderCopy|SDL\.h'
    [SDL2_ttf]='TTF_Init|TTF_OpenFont|TTF_RenderText|SDL_ttf\.h'
    [SDL2_image]='IMG_Init|IMG_Load|IMG_SavePNG|SDL_image\.h'
    [SDL2_mixer]='Mix_OpenAudio|Mix_LoadWAV|Mix_PlayChannel'
    [libcurl]='curl_easy_init|curl_easy_perform'
    [taglib]='TagLib::|taglib/'
    [libzip]='zip_open|zip_read|zip_fopen'
)
PKG_LIBS=""
if command -v pkg-config >/dev/null; then
    for lib in "${!PAT[@]}"; do
        pkg-config --exists "$lib" 2>/dev/null || continue
        for f in "${PLAYER_SRCS[@]}"; do
            grep -qE "${PAT[$lib]}" "$f" && { PKG_LIBS="$PKG_LIBS $lib"; break; }
        done
    done
fi
PKGCF=(); PKGL=()
if [ -n "$PKG_LIBS" ]; then
    say "pkg-config (static):$PKG_LIBS"
    for a in $(pkg-config --static --cflags $PKG_LIBS 2>/dev/null || pkg-config --cflags $PKG_LIBS); do
        case "$a" in -mwindows|-mconsole) continue ;; -Dmain=SDL_main) continue ;; esac
        [ -n "$a" ] && PKGCF+=("$a")
    done
    for a in $(pkg-config --static --libs $PKG_LIBS 2>/dev/null || pkg-config --libs $PKG_LIBS); do
        case "$a" in -lSDL2|-lSDL2main|-lSDL2_mixer|-lSDL3|-mwindows|-mconsole) continue ;; esac
        [ -n "$a" ] && PKGL+=("$a")
    done
fi

WL=()
if [ "$IS_WIN" = 1 ]; then
    WIN_MAP=(
        'winsock2\.h|ws2tcpip\.h|WSAStartup|closesocket|getaddrinfo::ws2_32'
        'iphlpapi\.h|GetAdaptersAddresses|GetExtendedTcpTable::iphlpapi'
        'pdh\.h|PdhOpenQuery::pdh'
        'crypt32\.h|wincrypt\.h|CertOpenStore|CryptAcquireContext::crypt32'
        'bcrypt\.h|BCrypt::bcrypt'
        'ncrypt\.h|NCrypt::ncrypt'
        'psapi\.h|EnumProcesses|GetProcessMemoryInfo::psapi'
        'shellapi\.h|shlobj\.h|ShellExecuteW|SHGetKnownFolderPath::shell32'
        'shlwapi\.h|PathFileExistsW|PathCombineW::shlwapi'
        'setupapi\.h|SetupDi::setupapi'
        'userenv\.h|GetUserProfileDirectoryW::userenv'
        'objbase\.h|objidl\.h|CoInitializeEx|CoCreateInstance::ole32'
        'oleauto\.h|SysAllocString|VariantInit::oleaut32'
        'mmsystem\.h|timeGetTime|PlaySoundW::winmm'
        'commctrl\.h|comctl32\.h|InitCommonControlsEx|ImageList_Create::comctl32'
        'commdlg\.h|GetOpenFileNameW|GetSaveFileNameW::comdlg32'
    )
    HITS=()
    for entry in "${WIN_MAP[@]}"; do
        pat="${entry%%::*}"; lib="${entry##*::}"
        for f in "${PLAYER_SRCS[@]}"; do
            grep -qE "$pat" "$f" && { HITS+=("$lib"); WL+=("-l$lib"); break; }
        done
    done
    [ ${#HITS[@]} -gt 0 ] && say "WinAPI: ${HITS[*]}"
fi

say "Stage 1/3: compiling ${PROG_BASENAME}.exe"
g++ "${CF[@]}" "${PKGCF[@]}" $WIN "${PLAYER_SRCS[@]}" \
    -o "${PROG_BASENAME}.exe" \
    -Wl,-Bstatic "${PKGL[@]}" "${WL[@]}" \
    -Wl,-Bdynamic -lSDL2_mixer -lSDL2 -Wl,-Bstatic \
    -lwinmm -limm32 -lole32 -loleaut32 -lversion -luuid -lsetupapi -lcfgmgr32 \
    -lcomdlg32 -lshell32 -lgdi32 -lshlwapi -lws2_32 -lcrypt32 -lwldap32 \
    -lnormaliz -ladvapi32 -luser32 -lkernel32 \
    -Wl,--gc-sections \
    -static-libgcc -static-libstdc++ \
    -Wl,-Bstatic -lstdc++ -lpthread -lwinpthread -Wl,-Bdynamic \
    -lm

[ -f "${PROG_BASENAME}.exe" ] || die "program link failed"
ok "${PROG_BASENAME}.exe built"
if [ "$STRIP" = 1 ] && command -v strip >/dev/null; then
    strip --strip-all "${PROG_BASENAME}.exe" 2>/dev/null || true
fi

say "Stage 2/3: embedding ${#EMBED[@]} payload(s)"
case "$(g++ -dumpmachine 2>/dev/null || echo x86_64-w64-mingw32)" in
    x86_64*)     OBFMT="pe-x86-64"; OBARCH="i386:x86-64" ;;
    i686*|i386*) OBFMT="pe-i386";   OBARCH="i386"        ;;
    *)           OBFMT="pe-x86-64"; OBARCH="i386:x86-64" ;;
esac

TMP=".build"
rm -rf "$TMP"
mkdir -p "$TMP"

MAN="$TMP/gen_manifest.cpp"
cat > "$MAN" <<'HDR'
#include <vector>
#include <string>
struct EmbeddedFile { const unsigned char* data; const unsigned char* end; const char* install_path; };
extern const std::vector<EmbeddedFile> g_embedded_files;
extern const char* g_install_folder_name;
extern const char* g_shortcut_name;

extern "C" {
HDR

OBJS=()
i=0
for spec in "${EMBED[@]}"; do
    IFS='|' read -r src install_path <<< "$spec"
    [ -f "$src" ] || die "manifest references missing file: $src"
    stem="blob_$(printf '%s' "$install_path" | tr -c 'A-Za-z0-9' '_')_$i"
    cp "$src" "$TMP/$stem"
    ( cd "$TMP" && objcopy -I binary -O "$OBFMT" -B "$OBARCH" "$stem" "$stem.o" )
    OBJS+=("$TMP/$stem.o")
    printf '    extern const unsigned char _binary_%s_start[];\n' "$stem" >> "$MAN"
    printf '    extern const unsigned char _binary_%s_end[];\n'   "$stem" >> "$MAN"
    i=$((i+1))
done

cat >> "$MAN" <<'GEN'
}

GEN
printf 'const char* g_install_folder_name = "%s";\n'  "$INSTALL_FOLDER" >> "$MAN"
printf 'const char* g_shortcut_name       = "%s";\n'  "$SHORTCUT_NAME"  >> "$MAN"
printf '\nconst std::vector<EmbeddedFile> g_embedded_files = {\n' >> "$MAN"

i=0
for spec in "${EMBED[@]}"; do
    IFS='|' read -r src install_path <<< "$spec"
    stem="blob_$(printf '%s' "$install_path" | tr -c 'A-Za-z0-9' '_')_$i"
    printf '    { _binary_%s_start, _binary_%s_end, "%s" },\n' \
        "$stem" "$stem" "$install_path" >> "$MAN"
    i=$((i+1))
done
cat >> "$MAN" <<'GEN'
};
GEN

ok "manifest: ${#OBJS[@]} object(s)"

INST="$TMP/gen_installer.cpp"
cat > "$INST" <<'SRC'
#include <windows.h>
#include <shlobj.h>
#include <objbase.h>
#include <string>
#include <vector>
#include <filesystem>
#include <fstream>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace fs = std::filesystem;

struct EmbeddedFile { const unsigned char* data; const unsigned char* end; const char* install_path; };
extern const std::vector<EmbeddedFile> g_embedded_files;
extern const char* g_install_folder_name;
extern const char* g_shortcut_name;

static std::string self_path() {
    char buf[MAX_PATH] = {0};
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
    return buf;
}
static std::string env_str(const char* n) {
    const char* v = std::getenv(n); return v ? v : "";
}
static std::string install_root() {
    std::string la = env_str("LOCALAPPDATA");
    if (la.empty()) la = env_str("TEMP");
    if (la.empty()) la = ".";
    return la + "\\MelRoms";
}
static bool write_blob(const uint8_t* s, const uint8_t* e, const fs::path& out) {
    if (!s || !e || e <= s) return false;
    size_t size = (size_t)(e - s);
    if (size == 0) return true;
    std::error_code ec;
    if (fs::exists(out, ec) && fs::file_size(out, ec) == (uintmax_t)size) {
        std::ifstream existing(out, std::ios::binary);
        char buffer[8192];
        size_t offset = 0;
        bool same = (bool)existing;
        while (same && offset < size) {
            size_t count = size - offset < sizeof(buffer) ? size - offset : sizeof(buffer);
            existing.read(buffer, (std::streamsize)count);
            same = existing.gcount() == (std::streamsize)count &&
                   std::memcmp(buffer, s + offset, count) == 0;
            offset += count;
        }
        if (same) return true;
    }
    fs::create_directories(out.parent_path(), ec);
    fs::path tmp = out; tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary);
        if (!f) return false;
        f.write((const char*)s, (std::streamsize)size);
        if (!f) { f.close(); fs::remove(tmp, ec); return false; }
    }
    fs::remove(out, ec);
    fs::rename(tmp, out, ec);
    if (ec) { fs::remove(tmp, ec); return false; }
    return true;
}
static std::string start_menu_programs() {
    char buf[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathA(nullptr, CSIDL_PROGRAMS, nullptr, 0, buf)))
        return buf;
    std::string ad = env_str("APPDATA");
    if (!ad.empty()) return ad + "\\Microsoft\\Windows\\Start Menu\\Programs";
    return "";
}
static bool create_shortcut(const std::string& lnk, const std::string& target,
                            const std::string& wd, const std::string& icon,
                            const std::string& desc) {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool we = SUCCEEDED(hr);
    if (hr == RPC_E_CHANGED_MODE) we = false;
    IShellLinkA* sl = nullptr;
    hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                          IID_IShellLinkA, (void**)&sl);
    if (FAILED(hr)) { if (we) CoUninitialize(); return false; }
    sl->SetPath(target.c_str());
    sl->SetWorkingDirectory(wd.c_str());
    sl->SetDescription(desc.c_str());
    if (!icon.empty()) sl->SetIconLocation(icon.c_str(), 0);
    IPersistFile* pf = nullptr;
    hr = sl->QueryInterface(IID_IPersistFile, (void**)&pf);
    if (FAILED(hr)) { sl->Release(); if (we) CoUninitialize(); return false; }
    int wl = MultiByteToWideChar(CP_UTF8, 0, lnk.c_str(), -1, nullptr, 0);
    std::wstring w(wl, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, lnk.c_str(), -1, w.data(), wl);
    hr = pf->Save(w.c_str(), TRUE);
    pf->Release(); sl->Release();
    if (we) CoUninitialize();
    return SUCCEEDED(hr);
}

int main() {
    std::string root = install_root();
    std::string prog = root + "\\" + g_install_folder_name;
    std::error_code ec;
    fs::create_directories(prog, ec);

    int okc = 0, failc = 0;
    std::string main_exe, icon_path;

    for (auto& f : g_embedded_files) {
        std::string rel = f.install_path;
        for (auto& c : rel) if (c == '/') c = '\\';
        fs::path full = fs::path(root + "\\" + rel);
        if (write_blob(f.data, f.end, full)) {
            ++okc;
            if (main_exe.empty() && full.extension() == ".exe" &&
                full.string().rfind(prog, 0) == 0) main_exe = full.string();
            if (icon_path.empty() && full.filename() == "icon.ico") icon_path = full.string();
        } else ++failc;
    }

    if (main_exe.empty()) {
        MessageBoxA(nullptr, "No launchable exe in manifest.", "Installer", MB_OK | MB_ICONERROR);
        return 1;
    }

    std::string sm = start_menu_programs();
    bool s_ok = false;
    if (!sm.empty()) {
        std::string name = (g_shortcut_name && *g_shortcut_name)
                         ? g_shortcut_name
                         : fs::path(main_exe).stem().string();
        s_ok = create_shortcut((fs::path(sm) / (name + ".lnk")).string(),
                               main_exe, fs::path(main_exe).parent_path().string(),
                               icon_path, name);
    }

    STARTUPINFOA si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    std::string cmd = "\"" + main_exe + "\"";
    std::vector<char> cb(cmd.begin(), cmd.end()); cb.push_back('\0');
    BOOL launched = CreateProcessA(nullptr, cb.data(), nullptr, nullptr, FALSE,
                                   DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP,
                                   nullptr, fs::path(main_exe).parent_path().string().c_str(),
                                   &si, &pi);
    if (launched) { CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }

    if (!launched)
        MessageBoxA(nullptr, "Installed but could not launch.", "Installer", MB_OK | MB_ICONWARNING);
    else if (failc > 0 || !s_ok)
        MessageBoxA(nullptr, "Installed with minor warnings.", "Installer", MB_OK | MB_ICONWARNING);

    std::string self = self_path();
    std::string del  = "/c timeout /t 1 /nobreak >nul & del /f /q \"" + self + "\"";
    std::string cmdline = "cmd.exe " + del;
    STARTUPINFOA si2 = { sizeof(si2) };
    si2.dwFlags = STARTF_USESHOWWINDOW; si2.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi2 = {};
    CreateProcessA(nullptr, cmdline.data(), nullptr, nullptr, FALSE,
                   CREATE_NO_WINDOW, nullptr, nullptr, &si2, &pi2);
    if (pi2.hProcess) CloseHandle(pi2.hProcess);
    if (pi2.hThread)  CloseHandle(pi2.hThread);
    return 0;
}
SRC

say "Stage 3/3: linking installer -> $EXE"
g++ -std=c++17 -O2 $WIN "$INST" "$MAN" "${OBJS[@]}" \
    -o "$EXE" \
    -lole32 -luuid -lshell32 -luser32 -lgdi32 -ladvapi32 -lkernel32 \
    -static -static-libgcc -static-libstdc++ \
    -Wl,-Bstatic -lstdc++ -lpthread -lwinpthread -Wl,-Bdynamic

[ -f "$EXE" ] || die "installer link failed"
if [ "$STRIP" = 1 ] && command -v strip >/dev/null; then
    strip --strip-all "$EXE" 2>/dev/null || true
fi

rm -rf "$TMP"

SZ=$(du -h "$EXE" | cut -f1)
ok "INSTALLER: $EXE ($SZ)"
say "  installs to  %LOCALAPPDATA%\\MelRoms\\${INSTALL_FOLDER}\\"
say "  tools        %LOCALAPPDATA%\\MelRoms\\${INSTALL_FOLDER}\\"
say "  shortcut     Start Menu -> Programs -> ${SHORTCUT_NAME}"
say "  self-deletes after launching"