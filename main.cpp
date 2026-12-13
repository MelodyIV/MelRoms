#include "melroms.h"
#include <ctime>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

std::filesystem::path player_log_path() {
#ifdef _WIN32
    std::vector<wchar_t> buffer(32768, L'\0');
    DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
                                      static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size())
        throw std::runtime_error("Unable to resolve the player executable path.");
    std::filesystem::path executable(std::wstring(buffer.data(), length));
#else
    std::filesystem::path executable = std::filesystem::current_path() / "player";
#endif

    std::time_t now = std::time(nullptr);
    const std::tm* local = std::localtime(&now);
    if (!local) throw std::runtime_error("Unable to determine the local time.");
    std::tm local_time = *local;

    char timestamp[32];
    if (std::strftime(timestamp, sizeof(timestamp), "%d-%m-%y-%H-%M-%S",
                       &local_time) == 0)
        throw std::runtime_error("Unable to format the log timestamp.");

    return executable.parent_path() / (std::string(timestamp) + ".txt.log");
}

}

int main(int argc, char** argv) {
    (void)argc; (void)argv;
    std::ofstream log_file;
    try {
        log_file.open(player_log_path(), std::ios::out | std::ios::app);
        if (!log_file) throw std::runtime_error("Unable to create the player log file.");
    } catch (const std::exception& ex) {
#ifdef _WIN32
        MessageBoxA(nullptr, ex.what(), "MelRoms Player", MB_OK | MB_ICONERROR);
#endif
        return 1;
    }

    std::streambuf* old_cout = std::cout.rdbuf(log_file.rdbuf());
    std::streambuf* old_cerr = std::cerr.rdbuf(log_file.rdbuf());
    std::streambuf* old_clog = std::clog.rdbuf(log_file.rdbuf());
    int result = 0;
    try {
        App app;
        app.run();
    } catch (const std::exception& ex) {
        std::cerr << "Fatal: " << ex.what() << "\n";
        FileDialog::message_box("Fatal Error", ex.what(), true);
        result = 1;
    }
    std::cout.flush();
    std::cerr.flush();
    std::clog.flush();
    std::cout.rdbuf(old_cout);
    std::cerr.rdbuf(old_cerr);
    std::clog.rdbuf(old_clog);
    return result;
}