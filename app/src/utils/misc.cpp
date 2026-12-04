#include "utils/misc.hpp"
#include <borealis/core/application.hpp>
#include <borealis/core/logger.hpp>
#include <borealis/core/touch/tap_gesture.hpp>
#include <borealis/views/label.hpp>
#include <borealis/core/i18n.hpp>
#include <nanovg.h>
#include <fmt/chrono.h>
#include <fmt/ranges.h>
#include <random>
#include <sstream>
#include <iomanip>

using namespace brls::literals;  // for _i18n

#if defined(__APPLE__) || defined(__linux__)
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/un.h>
#endif

#ifdef __PSV__
#include <psp2/appmgr.h>
#endif

#if defined(_WIN32) && !defined(_WINRT_)

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dbghelp.h>

LONG WINAPI createMiniDump(_EXCEPTION_POINTERS* pep) {
    MEMORY_BASIC_INFORMATION memInfo;
    PEXCEPTION_RECORD xcpt = pep->ExceptionRecord;
    HANDLE hProcess = ::GetCurrentProcess();
    HANDLE hThread = ::GetCurrentThread();
    brls::Logger::error("Exception code {:#x}", xcpt->ExceptionCode);

    if (::VirtualQuery(xcpt->ExceptionAddress, &memInfo, sizeof(memInfo))) {
        char modulePath[MAX_PATH] = "Unknown Module";
        HMODULE hModule = (HMODULE)memInfo.AllocationBase;
        if (!memInfo.AllocationBase) hModule = GetModuleHandleA(nullptr);
        ::GetModuleFileNameA(hModule, modulePath, sizeof(modulePath));
        brls::Logger::error("Fault address {} {}", fmt::ptr(xcpt->ExceptionAddress), modulePath);
    }

    // Get handles to kernel32 and dbghelp
    HMODULE dbghelp = ::LoadLibraryA("dbghelp.dll");
    if (!dbghelp) return EXCEPTION_CONTINUE_SEARCH;

    auto fnMiniDumpWriteDump = (WINBOOL(WINAPI*)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
        CONST PMINIDUMP_EXCEPTION_INFORMATION, CONST PMINIDUMP_USER_STREAM_INFORMATION,
        CONST PMINIDUMP_CALLBACK_INFORMATION))::GetProcAddress(dbghelp, "MiniDumpWriteDump");
    auto fnSymInitialize = (WINBOOL(WINAPI*)(HANDLE, PCSTR, WINBOOL))::GetProcAddress(dbghelp, "SymInitialize");
    auto fnSymCleanup = (WINBOOL(WINAPI*)(HANDLE))::GetProcAddress(dbghelp, "SymCleanup");
    auto fnStackWalk64 = (WINBOOL(WINAPI*)(DWORD, HANDLE, HANDLE, LPSTACKFRAME64, PVOID, PREAD_PROCESS_MEMORY_ROUTINE64,
        PFUNCTION_TABLE_ACCESS_ROUTINE64, PGET_MODULE_BASE_ROUTINE64,
        PTRANSLATE_ADDRESS_ROUTINE64))::GetProcAddress(dbghelp, "StackWalk64");
    auto fnSymGetSymFromAddr64 = (WINBOOL(WINAPI*)(HANDLE, DWORD64, PDWORD64, PIMAGEHLP_SYMBOL64))::GetProcAddress(
        dbghelp, "SymGetSymFromAddr64");
    auto fnSymGetModuleInfo64 =
        (WINBOOL(WINAPI*)(HANDLE, DWORD64, PIMAGEHLP_MODULE64))::GetProcAddress(dbghelp, "SymGetModuleInfo64");
    auto fnSymFTA64 = (PFUNCTION_TABLE_ACCESS_ROUTINE64)::GetProcAddress(dbghelp, "SymFunctionTableAccess64");
    auto fnSymGMB64 = (PGET_MODULE_BASE_ROUTINE64)::GetProcAddress(dbghelp, "SymGetModuleBase64");

    STACKFRAME64 s;
    DWORD imageType;
    CONTEXT ctx = *pep->ContextRecord;

    ZeroMemory(&s, sizeof(s));
    s.AddrPC.Mode = AddrModeFlat;
    s.AddrFrame.Mode = AddrModeFlat;
    s.AddrStack.Mode = AddrModeFlat;
#ifdef _M_IX86
    imageType = IMAGE_FILE_MACHINE_I386;
    s.AddrPC.Offset = ctx.Eip;
    s.AddrFrame.Offset = ctx.Ebp;
    s.AddrStack.Offset = ctx.Esp;
#elif _M_X64
    imageType = IMAGE_FILE_MACHINE_AMD64;
    s.AddrPC.Offset = ctx.Rip;
    s.AddrFrame.Offset = ctx.Rsp;
    s.AddrStack.Offset = ctx.Rsp;
#elif _M_ARM64
    imageType = IMAGE_FILE_MACHINE_ARM64;
    s.AddrPC.Offset = ctx.Pc;
    s.AddrFrame.Offset = ctx.Fp;
    s.AddrStack.Offset = ctx.Sp;
#else
#error "Platform not supported!"
#endif

    std::vector<char> buf(sizeof(IMAGEHLP_SYMBOL64) + MAX_SYM_NAME);
    PIMAGEHLP_SYMBOL64 symbol = reinterpret_cast<PIMAGEHLP_SYMBOL64>(buf.data());
    symbol->SizeOfStruct = sizeof(IMAGEHLP_SYMBOL64);
    symbol->MaxNameLength = MAX_SYM_NAME;
    int n = 0;

    if (!fnSymInitialize(hProcess, nullptr, TRUE)) {
        brls::Logger::warning("SymInitialize failed {}", ::GetLastError());
    }
    while (fnStackWalk64(imageType, hProcess, hThread, &s, &ctx, nullptr, fnSymFTA64, fnSymGMB64, nullptr)) {
        IMAGEHLP_MODULE64 mi = {sizeof(IMAGEHLP_MODULE64)};
        DWORD64 funcOffset = 0;

        if (!fnSymGetModuleInfo64(hProcess, s.AddrPC.Offset, &mi)) {
            strcpy(mi.ImageName, "???");
        }
        if (fnSymGetSymFromAddr64(hProcess, s.AddrPC.Offset, &funcOffset, symbol)) {
            brls::Logger::error("[{}]: {}!{} + {:#x}", n, mi.ImageName, symbol->Name, funcOffset);
        } else {
            brls::Logger::error("[{}]: {} + {:#x}", n, mi.ImageName, s.AddrPC.Offset);
        }
        n++;
    }
    fnSymCleanup(hProcess);

    SYSTEMTIME lt;
    CHAR tempPath[MAX_PATH];
    DWORD cbTemp = ::GetTempPathA(sizeof(tempPath), tempPath);
    ::GetLocalTime(&lt);

    snprintf(tempPath + cbTemp, sizeof(tempPath) - cbTemp, "switchfin-%04d%02d%02d-%02d%02d%02d.dmp", lt.wYear,
        lt.wMonth, lt.wDay, lt.wHour, lt.wMinute, lt.wSecond);
    HANDLE hDump = ::CreateFileA(tempPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

    MINIDUMP_EXCEPTION_INFORMATION info;
    info.ThreadId = ::GetCurrentThreadId();
    info.ExceptionPointers = pep;
    info.ClientPointers = TRUE;
    fnMiniDumpWriteDump(hProcess, ::GetCurrentProcessId(), hDump, MiniDumpNormal, &info, nullptr, nullptr);
    ::CloseHandle(hDump);

    return EXCEPTION_CONTINUE_SEARCH;
}

void misc::initCrashDump() { SetUnhandledExceptionFilter(createMiniDump); }

#else

void misc::initCrashDump() {}

#endif

inline std::string pre0(size_t num, size_t length) {
    std::string str = std::to_string(num);
    if (length <= str.length()) {
        return str;
    }
    return std::string(length - str.length(), '0') + str;
}

std::string misc::sec2Time(int64_t t) {
    size_t hour = t / 3600;
    size_t minute = t / 60 % 60;
    size_t sec = t % 60;
    if (hour == 0) {
        return pre0(minute, 2) + ":" + pre0(sec, 2);
    }
    return pre0(hour, 2) + ":" + pre0(minute, 2) + ":" + pre0(sec, 2);
}

std::string misc::formatMediaDuration(uint64_t seconds) {
    const uint64_t minutes = std::max<uint64_t>(1, seconds / 60 + (seconds % 60 >= 30));
    if (minutes < 60) {
        return fmt::format(fmt::runtime("main/media/duration_minutes"_i18n), minutes);
    }
    return fmt::format(fmt::runtime("main/media/duration_hours_minutes"_i18n), minutes / 60, minutes % 60);
}

std::string misc::formatSize(uint64_t s) {
    if (s == 0) return "-";
    if (s < (1 << 20)) return fmt::format("{}KB", s / 1024);
    if (s < (1 << 30)) return fmt::format("{:.2f}MB", (s >> 10) / 1024.0f);
    return fmt::format("{:.2f}GB", (s >> 20) / 1024.0f);
}

bool misc::getSpaceInfo(const std::string& path, uint64_t& capacity, uint64_t& available) {
#ifdef __PSV__
    // fs::space() is a stub on ux0:, use sceAppMgrGetDevInfo("ux0:", ...) instead
    std::string dev = path.substr(0, path.find(':') + 1);
    uint64_t max_size = 0, free_size = 0;
    if (sceAppMgrGetDevInfo(dev.c_str(), &max_size, &free_size) < 0 || max_size == 0) return false;
    capacity = max_size;
    available = free_size;
#else
    std::error_code ec;
    auto space = fs::space(path, ec);
    if (ec || space.capacity == 0) return false;
    capacity = space.capacity;
    available = space.available;
#endif
    return true;
}

std::string misc::joinNames(const std::vector<std::string>& list) {
    return fmt::format("{}", fmt::join(list, ", "));
}

brls::Label* misc::providerLink(const std::string& key, const std::string& id, bool isSeries) {
    std::string url;
    if (!id.empty()) {
        if (key == "Imdb") {
            url = "https://www.imdb.com/title/" + id;
        } else if (key == "Tvdb") {
            url = "https://www.thetvdb.com/series/" + id;
        } else if (key == "Tmdb") {
            url = fmt::format("https://www.themoviedb.org/{}/{}", isSeries ? "tv" : "movie", id);
        } else if (key == "TmdbCollection") {
            url = "https://www.themoviedb.org/collection/" + id;
        }
    }

    auto* link = new brls::Label();
    link->setText(key);
    link->setFontSize(14);
    link->setMarginRight(8);
    link->setTextColor(brls::Application::getTheme().getColor(url.empty() ? "font/grey" : "color/app"));
    if (url.empty()) return link;

    link->setFocusable(true);
    link->registerClickAction([url](brls::View*) {
        brls::Application::getPlatform()->openBrowser(url);
        return true;
    });
    link->addGestureRecognizer(new brls::TapGestureRecognizer(link));
    return link;
}

std::string misc::formatTime(const std::string& str) {
    std::tm t = {};
    char tz[20];
    std::istringstream ss(str);
    ss >> std::get_time(&t, "%Y-%m-%dT%H:%M:%S");
    std::time_t tt = std::time(nullptr);
    std::time_t gt = std::mktime(std::gmtime(&tt));

    int64_t diff = int64_t(std::difftime(gt, std::mktime(&t)));
    if (diff < 60) {
        return "main/dashboard/within_minute"_i18n;
    }
    if (diff < 30 * 60) {
        return fmt::format(fmt::runtime("main/dashboard/minute_ago"_i18n), diff / 60);
    }

    std::time_t lt = tt - diff;
    std::strftime(tz, sizeof(tz), "%Y-%m-%d %H:%M:%S", std::localtime(&lt));
    return tz;
}

std::string misc::randHex(const int len) {
    std::stringstream ss;
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<> dis(0, 255);

    for (int i = 0; i < len; i++) {
        ss << std::hex << std::setw(2) << std::setfill('0') << dis(gen);
    }
    return ss.str();
}

std::string misc::hexEncode(const unsigned char* data, size_t len) {
    std::stringstream ss;
    for (size_t i = 0; i < len; i++) {
        ss << std::hex << std::setw(2) << std::setfill('0') << (int)data[i];
    }
    return ss.str();
}

std::string misc::colorHex(const NVGcolor& color) {
    std::stringstream ss;
    ss << '#' << std::hex << std::uppercase << std::setw(2) << std::setfill('0')
       << (int)(color.r * 255.0f + 0.5f) << std::setw(2) << (int)(color.g * 255.0f + 0.5f) << std::setw(2)
       << (int)(color.b * 255.0f + 0.5f);
    return ss.str();
}

void misc::split(const std::string& data, std::vector<std::string>& result, char seq) {
    std::string s;
    std::stringstream ss(data);
    while (std::getline(ss, s, seq)) result.push_back(s);
}

std::string misc::codec2Ext(const std::string& codec) {
    if (codec.empty() || codec == "subrip") return "srt";
    std::string ext = codec;
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
    return ext;
}

std::string misc::buildSubtitleUrl(const std::string& serverUrl, const std::string& itemId,
    const std::string& sourceId, long index, const std::string& codec, bool isExternal,
    const std::string& deliveryUrl) {
    if (!deliveryUrl.empty()) return serverUrl + deliveryUrl;
    if (!isExternal && codec.empty()) return {};
    return fmt::format("{}/Videos/{}/{}/Subtitles/{}/0/Stream.{}", serverUrl, itemId, sourceId, index,
        codec2Ext(codec));
}

bool misc::sendIPC(const std::string& sock, const std::string& payload) {
#ifdef _WIN32
    HANDLE hPipe = CreateFile(sock.c_str(), GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (hPipe == INVALID_HANDLE_VALUE) return false;

    if (!WriteFile(hPipe, payload.c_str(), payload.size(), NULL, NULL)) {
        brls::Logger::warning("sendIPC `{}` failed: {}", payload, GetLastError());
    }

    CloseHandle(hPipe);
    return true;
#elif defined(__APPLE__) || defined(__linux__)
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd == -1) return false;

    struct sockaddr_un addr;
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, sock.c_str(), sizeof(addr.sun_path) - 1);

    if ((connect(fd, (struct sockaddr*)&addr, sizeof(addr))) == -1) {
        close(fd);
        return false;
    }

    if (write(fd, payload.c_str(), payload.size()) == -1) {
        brls::Logger::warning("sendIPC `{}` failed: {}", payload, errno);
    }

    close(fd);
    return true;
#else
    return false;
#endif
}

namespace base64 {

const char kEncodeLookup[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
const char kPadCharacter = '=';

using byte = std::uint8_t;

std::string encode(const std::string& input) {
    std::string encoded;
    encoded.reserve(((input.size() / 3) + (input.size() % 3 > 0)) * 4);

    std::uint32_t temp{};
    auto it = input.begin();

    for (std::size_t i = 0; i < input.size() / 3; ++i) {
        temp = (*it++) << 16;
        temp += (*it++) << 8;
        temp += (*it++);
        encoded.append(1, kEncodeLookup[(temp & 0x00FC0000) >> 18]);
        encoded.append(1, kEncodeLookup[(temp & 0x0003F000) >> 12]);
        encoded.append(1, kEncodeLookup[(temp & 0x00000FC0) >> 6]);
        encoded.append(1, kEncodeLookup[(temp & 0x0000003F)]);
    }

    switch (input.size() % 3) {
    case 1:
        temp = (*it++) << 16;
        encoded.append(1, kEncodeLookup[(temp & 0x00FC0000) >> 18]);
        encoded.append(1, kEncodeLookup[(temp & 0x0003F000) >> 12]);
        encoded.append(2, kPadCharacter);
        break;
    case 2:
        temp = (*it++) << 16;
        temp += (*it++) << 8;
        encoded.append(1, kEncodeLookup[(temp & 0x00FC0000) >> 18]);
        encoded.append(1, kEncodeLookup[(temp & 0x0003F000) >> 12]);
        encoded.append(1, kEncodeLookup[(temp & 0x00000FC0) >> 6]);
        encoded.append(1, kPadCharacter);
        break;
    }

    return encoded;
}

}  // namespace base64