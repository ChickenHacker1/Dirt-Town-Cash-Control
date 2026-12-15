#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <modloader.h>

#include "editor.hpp"
#include "wallets.hpp"
#include "package/cash_control/cash_control_api.h"
#include "framework/session_log.hpp"
#include "framework/site_register.hpp"
#include "framework/release_features.hpp"
#include "framework/native_build.hpp"
#include "framework/native_site.hpp"

#include <atomic>
#include <cmath>
#include <cstring>
#include <functional>
#include <stdexcept>

#pragma comment(lib, "User32.lib")

namespace {
namespace fs = std::filesystem;
using framework::LogLevel;
constexpr char mod_id[] = "cash_control";
constexpr uintptr_t money_offset = 0x10FE8;
constexpr uint32_t profile_directory_rva = 0x797040;
constexpr size_t max_native_payload = 8 * 1024 * 1024;

struct NativeString { const char* data; size_t size; char small[16]; };
using Run = int (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
                    uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
                    uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
using LoadSite = void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t);
using LoadCredits = double (*)();
using ProfileDirectory = const NativeString* (*)();
using WriteProfile = bool (*)(const NativeString*, const char*, size_t);
using WriteBytes = size_t (*)(const void*, size_t, size_t, void*);

void* original_run[2];
void* original_site;
void* original_credits;
void* original_write;
void* original_bytes;
ProfileDirectory profile_directory;
bool use_vehicle_groups = true;
std::atomic<bool> installed{false};

enum class Mode { unmanaged, loading, active, failed };
struct Session {
    uintptr_t site = 0;
    Mode mode = Mode::unmanaged;
    fs::path profile_file;
    std::string key;
    std::optional<double> saved_balance;
};
thread_local Session* session;

struct PendingWrite {
    const char* source;
    size_t size;
    std::string_view replacement;
    bool wrote = false;
};
thread_local PendingWrite* pending;

class ProfileLock {
public:
    explicit ProfileLock(const fs::path& file) {
        auto path = file.native();
        CharLowerBuffW(path.data(), static_cast<DWORD>(path.size()));
        const auto name = L"Local\\DirtTown.CashControl." + std::to_wstring(std::hash<std::wstring>{}(path));
        mutex_ = CreateMutexW(nullptr, FALSE, name.c_str());
        if (!mutex_) throw std::runtime_error("Could not open the profile lock");
        const auto result = WaitForSingleObject(mutex_, 1000);
        if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED) {
            CloseHandle(mutex_);
            throw std::runtime_error("The Cash Control profile is busy");
        }
    }
    ~ProfileLock() { ReleaseMutex(mutex_); CloseHandle(mutex_); }
    ProfileLock(const ProfileLock&) = delete;
    ProfileLock& operator=(const ProfileLock&) = delete;
private:
    HANDLE mutex_;
};

bool manageable_site(uintptr_t site) {
    return site && !*reinterpret_cast<const uint8_t*>(site + native_build::online_offset) &&
           !*reinterpret_cast<const uint8_t*>(site + native_build::editor_mode_offset) &&
           !*reinterpret_cast<const uint8_t*>(site + native_build::read_only_world_offset);
}

std::string linked_vehicle_run(uintptr_t site) {
    using GetRun = int32_t (*)(uintptr_t, char*, size_t);
    auto module = GetModuleHandleW(L"paid_vehicles.dll");
    if (!module) module = GetModuleHandleW(L"paid_vehicles.1.dll");
    const auto get_run = module ? reinterpret_cast<GetRun>(GetProcAddress(module, "PVGetLinkedRun")) : nullptr;
    char id[33]{};
    if (!get_run || !get_run(site, id, sizeof(id))) return {};
    std::string result(id, 32);
    return result.find_first_not_of("0123456789abcdef") == result.npos ? result : std::string{};
}

fs::path native_path(const NativeString* value) {
    if (!value || !value->data || !value->size || value->size > 32767) return {};
    const std::string_view path(value->data, value->size);
    if (path.find('\0') != path.npos) return {};
    return fs::u8path(path).lexically_normal();
}

template<size_t index>
int run_site(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e, uintptr_t f,
             uintptr_t g, uintptr_t h, uintptr_t i, uintptr_t j, uintptr_t k, uintptr_t l,
             uintptr_t m, uintptr_t n, uintptr_t o, uintptr_t p, uintptr_t q) {
    const auto run = reinterpret_cast<Run>(original_run[index]);
    if (!installed || session) return run(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q);
    Session current;
    session = &current;
    struct ResetSession { ~ResetSession() { session = nullptr; } } reset;
    return run(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q);
}

void load_site(uintptr_t site, uintptr_t settings, uintptr_t source, uintptr_t progress) {
    reinterpret_cast<LoadSite>(original_site)(site, settings, source, progress);
    if (installed && session) {
        *session = {};
        session->site = site;
        if (manageable_site(site)) session->mode = Mode::loading;
    }
}

double load_credits() {
    const double legacy = reinterpret_cast<LoadCredits>(original_credits)();
    if (!installed || !session || session->mode != Mode::loading) return legacy;
    fs::path root, local_map;
    cash_control::MapCash map_cash;
    try {
        root = pricing_site::local_root();
        local_map = cash_control::cash_map_path(pricing_site::native_filename(session->site), root);
        map_cash = cash_control::read_map_cash(local_map);
    } catch (const std::exception& error) {
        framework::log(LogLevel::warning, "cash", "Could not read the map's cash settings: %s", error.what());
    }
    if (!map_cash.enabled) {
        session->mode = Mode::unmanaged;
        return legacy;
    }
    try {
        const auto player = fs::canonical(native_path(profile_directory()));
        if (!fs::is_directory(player) || _wcsicmp(player.filename().c_str(), L"player") != 0 ||
            !fs::equivalent(player.parent_path().parent_path(), root))
            throw std::runtime_error("Could not identify this game's player profile");
        session->profile_file = player / L"owned.toml";
        if constexpr (framework::release_features::linked_maps) {
            auto vehicle_group = use_vehicle_groups && map_cash.group.empty()
                ? cash_control::vehicle_cash_group(session->site) : std::string{};
            if (use_vehicle_groups && vehicle_group.empty()) vehicle_group = map_cash.workshop_vehicle_group;
            const auto group = cash_control::group_key(map_cash.group, vehicle_group);
            session->key = cash_control::wallet_key(local_map, group);
            if (!vehicle_group.empty() && map_cash.group.empty()) {
                if (const auto run = linked_vehicle_run(session->site); !run.empty()) session->key += "/run/" + run;
            }
        } else {
            session->key = cash_control::wallet_key(local_map, {});
        }
        const ProfileLock lock(session->profile_file);
        const double balance = cash_control::open_wallet(session->profile_file, session->key, local_map, map_cash.starting_cash);
        session->saved_balance = balance;
        session->mode = Mode::active;
        return balance;
    } catch (const std::exception& error) {
        session->mode = Mode::failed;
        framework::log(LogLevel::error, "cash", "Could not open the wallet: %s", error.what());
        return 0;
    }
}

size_t write_scoped_bytes(const void* buffer, size_t element, size_t count, void* file) {
    const auto write = reinterpret_cast<WriteBytes>(original_bytes);
    if (!pending || buffer != pending->source || element != 1 || count != pending->size)
        return write(buffer, element, count, file);
    if (pending->wrote) return 0;
    const auto data = pending->replacement;
    pending->wrote = write(data.data(), 1, data.size(), file) == data.size();
    return pending->wrote ? count : 0;
}

bool save_profile(const NativeString* path, const char* native_data, size_t size) {
    const auto write = reinterpret_cast<WriteProfile>(original_write);
    if (!installed || !session || session->mode == Mode::unmanaged)
        return write(path, native_data, size);
    if (session->mode != Mode::active || pending) return false;
    try {
        const auto destination = native_path(path);
        if (!native_data || !size || size > max_native_payload || !destination.is_absolute() ||
            _wcsicmp(destination.filename().c_str(), L"owned.toml") != 0 ||
            !fs::equivalent(destination.parent_path(), session->profile_file.parent_path()))
            throw std::runtime_error("Unexpected native wallet save destination");

        const ProfileLock lock(session->profile_file);
        auto current = cash_control::read_cash(session->profile_file);
        if (current.balance(session->key) != session->saved_balance)
            throw std::runtime_error("Another session changed this wallet");
        const auto contents = cash_control::profile_payload({native_data, size}, current, session->key);
        PendingWrite receipt{native_data, size, contents};
        bool committed;
        {
            pending = &receipt;
            struct ResetWrite { ~ResetWrite() { pending = nullptr; } } reset;
            // Let other profile hooks validate the native payload before substituting the staged bytes.
            committed = write(path, native_data, size) && receipt.wrote;
        }
        if (!committed) throw std::runtime_error("The native profile writer did not commit the wallet");
        session->saved_balance = current.balance(session->key);
        cash_control::write_wallet_backup(session->profile_file, current.balances);
        return true;
    } catch (const std::exception& error) {
        framework::log(LogLevel::error, "cash", "Could not commit the wallet: %s", error.what());
        return false;
    }
}

int32_t balance_slot(uintptr_t site, double** balance) {
    if (!balance) return CC_CASH_UNAVAILABLE;
    *balance = nullptr;
    if (!installed || !session || session->site != site || session->mode == Mode::unmanaged) return CC_CASH_UNMANAGED;
    if (session->mode != Mode::active || !manageable_site(site)) return CC_CASH_UNAVAILABLE;
    auto* amount = reinterpret_cast<double*>(site + money_offset);
    if (!std::isfinite(*amount)) return CC_CASH_UNAVAILABLE;
    *balance = amount;
    return CC_CASH_ACTIVE;
}

constexpr CCCashApi cash_api{CC_CASH_API_V1, sizeof(CCCashApi), &balance_slot};

std::string register_group(const fs::path& path, std::string_view vehicle_group) {
    const auto map = cash_control::cash_map_path(path, pricing_site::local_root());
    const auto settings = cash_control::read_map_cash(map);
    if (!settings.enabled) return {};
    if (!use_vehicle_groups) vehicle_group = {};
    else if (vehicle_group.empty()) vehicle_group = settings.workshop_vehicle_group;
    return cash_control::group_key(settings.group, vehicle_group);
}

bool show_cash_register() {
    using RegisterEnabled = int32_t (*)();
    auto other = GetModuleHandleW(L"paid_vehicles.dll");
    if (!other) other = GetModuleHandleW(L"paid_vehicles.1.dll");
    const auto enabled = other ? reinterpret_cast<RegisterEnabled>(GetProcAddress(other, "PVShowsRegisterGroups")) : nullptr;
    return !enabled || !enabled();
}

bool initialize(const MLApi& api) {
    if (!native_build::supported(api)) return false;
    constexpr uint8_t directory_signature[]{0x53,0x48,0x83,0xEC,0x30,0x0F,0xB6,0x05};
    constexpr uint8_t balance_store[]{0xC4,0xC1,0x7B,0x11,0x84,0x24,0xE8,0x0F,0x01,0x00};
    if (std::memcmp(api.game + profile_directory_rva, directory_signature, sizeof directory_signature) ||
        std::memcmp(api.game + 0x9095A7, balance_store, sizeof balance_store)) return false;
    profile_directory = reinterpret_cast<ProfileDirectory>(api.game + profile_directory_rva);
    if constexpr (framework::release_features::linked_maps) {
        char setting[16]{};
        api.Setting(mod_id, "use vehicle ownership groups", setting, sizeof setting);
        use_vehicle_groups = std::strcmp(setting, "off") != 0;
    }

    installed = api.HookCall(mod_id, 0x930614, 0x909040, reinterpret_cast<void*>(&run_site<0>), &original_run[0]) &&
        api.HookCall(mod_id, 0x933B5A, 0x909040, reinterpret_cast<void*>(&run_site<1>), &original_run[1]) &&
        api.HookCall(mod_id, 0x9091DF, 0xF5D1B0, reinterpret_cast<void*>(&load_site), &original_site) &&
        api.HookCall(mod_id, 0x909591, 0xB112D0, reinterpret_cast<void*>(&load_credits), &original_credits) &&
        api.HookCall(mod_id, 0xB0F899, 0x846C50, reinterpret_cast<void*>(&save_profile), &original_write) &&
        api.HookCall(mod_id, 0x846CA5, 0x1956C50, reinterpret_cast<void*>(&write_scoped_bytes), &original_bytes);
    return installed;
}
} // namespace

extern "C" __declspec(dllexport) const CCCashApi* CCGetCashApi(uint32_t version) {
    return version == CC_CASH_API_V1 ? &cash_api : nullptr;
}

extern "C" __declspec(dllexport) int32_t CCGetRegisterGroup(const wchar_t* map, const char* vehicle_group,
                                                          char* key, size_t capacity) {
    if (!framework::release_features::linked_maps || !installed || !map || !key || !capacity) return 0;
    try {
        const auto group = register_group(map, vehicle_group ? vehicle_group : "");
        if (group.empty() || group.size() >= capacity) return 0;
        std::memcpy(key, group.c_str(), group.size() + 1);
        return 1;
    } catch (const std::exception&) {
        return 0;
    }
}

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        if (const auto* api = MLBind(); api && native_build::supported(*api)) {
            framework::start_session_log(*api, mod_id, "0.1.27");
            if (!initialize(*api)) framework::log(LogLevel::error, "startup", "Required cash hooks are unavailable");
            else {
                if (!cash_control::initialize_editor(*api, use_vehicle_groups))
                    framework::log(LogLevel::error, "startup", "Cash Control editor hooks are unavailable");
                if constexpr (framework::release_features::linked_maps) {
                    if (!framework::site_register::initialize(*api, mod_id, [](const fs::path& path) {
                            try { return framework::site_register::GroupKeys{register_group(path, {}), {}}; }
                            catch (const std::exception&) { return framework::site_register::GroupKeys{}; }
                        }, &show_cash_register))
                        framework::log(LogLevel::error, "startup", "Cash Control Site Register markers are unavailable");
                }
            }
        }
    } else if (reason == DLL_PROCESS_DETACH && !reserved) {
        framework::close_session_log();
    }
    return TRUE;
}
