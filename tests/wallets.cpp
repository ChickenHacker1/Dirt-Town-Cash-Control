#include <array>
#include <cassert>
#include <fstream>
#include <iterator>
#include "../mod.cpp"

namespace {
constexpr std::string_view stock = "start = 1\ncredits = 4500.25\nclasses = ['native', 'paid_vehicles:group1:x:dozer:1']\n";
fs::path player;
std::string player_utf8, staged;
bool reject_write;

void write_text(const fs::path& file, std::string_view data) {
    std::ofstream stream(file, std::ios::binary | std::ios::trunc);
    stream << data;
    stream.close();
    assert(stream);
}

std::string read_text(const fs::path& file) {
    std::ifstream stream(file, std::ios::binary);
    assert(stream);
    return {std::istreambuf_iterator<char>(stream), {}};
}

const NativeString* test_directory() {
    static NativeString path;
    path = {player_utf8.c_str(), player_utf8.size(), {}};
    return &path;
}

size_t test_bytes(const void* data, size_t element, size_t count, void*) {
    assert(element == 1);
    staged.assign(static_cast<const char*>(data), count);
    return count;
}

bool test_write(const NativeString* file, const char* data, size_t size) {
    // Another mod in the profile hook chain still sees the current native credits and classes.
    assert(std::string_view(data, size).find("[cash_control]") == std::string_view::npos);
    if (write_scoped_bytes(data, 1, size, nullptr) != size || reject_write) return false;
    write_text(native_path(file), staged);
    return true;
}

struct TestSite {
    alignas(double) std::array<uint8_t, native_build::online_offset + 8> memory{};
    std::string filename;
    uintptr_t site() { return reinterpret_cast<uintptr_t>(memory.data()); }
    double& cash() { return *reinterpret_cast<double*>(site() + money_offset); }
    void open(const fs::path& map) {
        filename = map.u8string();
        *reinterpret_cast<NativeString*>(site() + pricing_site::filename_offset) = {filename.c_str(), filename.size(), {}};
        load_site(site(), 0, 0, 0);
        cash() = load_credits();
    }
};

fs::path make_map(const fs::path& sites, std::wstring_view name) {
    auto path = sites / name / name;
    path += L".toml";
    fs::create_directories(path.parent_path());
    write_text(path, "name = 'Fixture'\n");
    return path;
}

fs::path make_map(std::wstring_view name) { return make_map(player.parent_path() / L"sites", name); }

fs::path install_map(const fs::path& source, const fs::path& sites) {
    const auto folder = sites / source.parent_path().filename();
    fs::create_directories(folder);
    fs::copy_file(source, folder / source.filename());
    return folder / source.filename();
}

fs::path subscribe_to_map(const fs::path& source, std::wstring_view id, bool add_author = false) {
    const auto folder = player.parent_path() / L"workshop" / id;
    fs::create_directories(folder);
    const auto installed = folder / source.filename();
    if (add_author) {
        const auto text = read_text(source);
        const auto begin = text.compare(0, 3, "\xef\xbb\xbf") == 0 ? 3 : 0;
        write_text(installed, "author = \"Publisher\"\n" + text.substr(begin));
    } else {
        fs::copy_file(source, installed);
    }
    return installed;
}

void configure_cash(fs::path map, std::string_view settings) {
    map.replace_extension(L".cash-control.toml");
    write_text(map, settings);
}

struct GameImage {
    HANDLE file;
    HANDLE mapping;
    uint8_t* base;

    explicit GameImage(const wchar_t* filename) {
        file = CreateFileW(filename, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        assert(file != INVALID_HANDLE_VALUE);
        mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY | SEC_IMAGE, 0, 0, nullptr);
        assert(mapping);
        base = static_cast<uint8_t*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
        assert(base);
    }

    ~GameImage() {
        UnmapViewOfFile(base);
        CloseHandle(mapping);
        CloseHandle(file);
    }

    template<class T> void write(uintptr_t rva, const T& value) const {
        DWORD before = 0;
        assert(VirtualProtect(base + rva, sizeof(value), PAGE_EXECUTE_WRITECOPY, &before));
        std::memcpy(base + rva, &value, sizeof(value));
        DWORD ignored = 0;
        assert(VirtualProtect(base + rva, sizeof(value), before, &ignored));
    }

    void prepare() const {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        const auto* pe = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        const auto& directories = pe->OptionalHeader.DataDirectory;
        const auto preferred = pe->OptionalHeader.ImageBase;
        const auto actual = reinterpret_cast<uintptr_t>(base);
        const auto& relocations = directories[IMAGE_DIRECTORY_ENTRY_BASERELOC];
        for (size_t offset = 0; actual != preferred && offset < relocations.Size;) {
            const auto* block = reinterpret_cast<const IMAGE_BASE_RELOCATION*>(base + relocations.VirtualAddress + offset);
            if (!block->SizeOfBlock) break;
            const auto* entries = reinterpret_cast<const WORD*>(block + 1);
            for (size_t i = 0; i < (block->SizeOfBlock - sizeof(*block)) / sizeof(WORD); ++i) {
                if (entries[i] >> 12 != IMAGE_REL_BASED_DIR64) continue;
                const auto rva = block->VirtualAddress + (entries[i] & 0xfff);
                const auto old = *reinterpret_cast<const uintptr_t*>(base + rva);
                if (old >= preferred && old < preferred + pe->OptionalHeader.SizeOfImage)
                    write(rva, actual + (old - preferred));
            }
            offset += block->SizeOfBlock;
        }

        auto* imports = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + directories[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
        for (; imports->Name; ++imports) {
            const char* name = reinterpret_cast<const char*>(base + imports->Name);
            if (std::strncmp(name, "api-ms-win-crt-", 15) && _stricmp(name, "KERNEL32.dll")) continue;
            const auto module = GetModuleHandleA(name) ? GetModuleHandleA(name) : LoadLibraryA(name);
            assert(module);
            auto* thunk = reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + imports->OriginalFirstThunk);
            auto slot = imports->FirstThunk;
            for (; thunk->u1.AddressOfData; ++thunk, slot += sizeof(IMAGE_THUNK_DATA64)) {
                const auto* by_name = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + thunk->u1.AddressOfData);
                const auto symbol = IMAGE_SNAP_BY_ORDINAL64(thunk->u1.Ordinal)
                    ? GetProcAddress(module, MAKEINTRESOURCEA(IMAGE_ORDINAL64(thunk->u1.Ordinal)))
                    : GetProcAddress(module, by_name->Name);
                if (symbol) write(slot, symbol);
            }
        }

        // Route the native writer's fwrite through the hook in this private game image only.
        constexpr uintptr_t call = 0x846CA5;
        constexpr uintptr_t relay = 0x19F1B20;
        write<uint8_t>(0x19F1B10, 0xC3); // Stub the game-loop logger.
        std::array<uint8_t, 12> jump{0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0};
        const auto target = reinterpret_cast<uintptr_t>(&write_scoped_bytes);
        std::memcpy(jump.data() + 2, &target, sizeof(target));
        write(relay, jump);
        write(call + 1, static_cast<int32_t>(relay - (call + 5)));
        assert(FlushInstructionCache(GetCurrentProcess(), nullptr, 0));
    }
};
} // namespace

int wmain(int argc, wchar_t** argv) {
    assert(argc == 2);
    constexpr bool sharing = framework::release_features::linked_maps;
    wchar_t executable[MAX_PATH]{};
    assert(GetModuleFileNameW(nullptr, executable, MAX_PATH));
    const auto fixture = fs::path(executable).parent_path() / (L"cash-wallets-" + std::to_wstring(GetCurrentProcessId()));
    assert(SetEnvironmentVariableW(L"APPDATA", fixture.c_str()));
    player = fixture / L"Dirt Town/123/player";
    fs::create_directories(player);
    player_utf8 = player.u8string();
    const auto file = player / L"owned.toml";
    const auto file_utf8 = file.u8string();
    const NativeString destination{file_utf8.c_str(), file_utf8.size(), {}};
    write_text(file, stock);

    original_site = reinterpret_cast<void*>(+[](uintptr_t, uintptr_t, uintptr_t, uintptr_t) {});
    original_credits = reinterpret_cast<void*>(+[] { return 4500.25; });
    original_write = reinterpret_cast<void*>(&test_write);
    original_bytes = reinterpret_cast<void*>(&test_bytes);
    profile_directory = &test_directory;
    installed = true;
    Session live;
    session = &live;
    TestSite game;
    const auto valley = make_map(L"Valley");
    const auto quarry = make_map(L"Quarry");
    const auto depot = make_map(L"Depot");
    const auto port = make_map(L"Port");
    const auto unconfigured = make_map(L"Unconfigured");
    const auto old_group = make_map(L"Old Group");
    const auto invalid = make_map(L"Invalid Settings");
    configure_cash(valley, "version = 1\nenabled = true\nstarting_cash = 500.25\n");
    configure_cash(quarry, "version = 1\nenabled = true\n");
    configure_cash(depot, "version = 1\nenabled = true\ngroup = 'rail-career'\nstarting_cash = 120.50\n");
    configure_cash(port, "version = 1\nenabled = true\ngroup = 'rail-career'\nstarting_cash = 900\n");
    configure_cash(old_group, "version = 1\ngroup = 'rail-career'\n");
    configure_cash(invalid, "version = 1\nenabled = true\nstarting_cash = -10\n");
    const auto key = cash_control::group_key("rail-career", "0123456789abcdef0123456789abcdef");
    assert(key == "group/rail-career");
    assert(cash_control::group_key({}, "0123456789abcdef0123456789abcdef") == "paid-vehicles/0123456789abcdef0123456789abcdef");

    const auto save = [&](const char* amount) {
        const auto data = std::string("start = 1\ncredits = ") + amount +
            "\nclasses = ['native', 'paid_vehicles:group1:x:dozer:1']\n";
        return save_profile(&destination, data.data(), data.size());
    };
    const auto* api = CCGetCashApi(CC_CASH_API_V1);
    assert(api && api->size == sizeof(CCCashApi) && !CCGetCashApi(2));
    double* balance = nullptr;
    for (const auto& map : {unconfigured, old_group, invalid}) {
        game.open(map);
        assert(game.cash() == 4500.25 && api->balance_slot(game.site(), &balance) == CC_CASH_UNMANAGED && !balance);
    }

    // Another profile installs each map from its own directory, without the author's registry.
    const auto author_sites = fixture / L"Dirt Town/author/sites";
    const auto west = make_map(author_sites, L"West Harbor");
    const auto wharf = make_map(author_sites, L"Wharf");
    const auto old_dock = make_map(author_sites, L"Old Dock");
    const std::string west_native = "\xef\xbb\xbf# Author's comment\r\nname = 'West Harbor'\r\n"
                                    "description = '''\r\n# cash-control: enabled = false\r\n'''\r\n";
    write_text(west, west_native);
    configure_cash(west, "version = 1\nenabled = true\ngroup = 'harbor-career'\nstarting_cash = 725\n");
    configure_cash(wharf, "version = 1\nenabled = true\ngroup = 'harbor-career'\nstarting_cash = 825\n");
    configure_cash(old_dock, "version = 1\nenabled = true\ngroup = 'harbor-career'\nstarting_cash = 925\n");
    const auto harbor_key = cash_control::group_key("harbor-career", {});
    const auto west_settings = cash_control::read_map_cash(west);
    cash_control::save_map_cash(west, west_settings, west_settings,
                                {harbor_key, cash_control::read_group_cash(west, harbor_key), 1750});
    const auto integrated = read_text(west);
    assert(integrated.find("\xef\xbb\xbf# cash-control:") == 0);
    assert(integrated.find("# cash-control: enabled = true\r\n") != std::string::npos);
    assert(integrated.compare(integrated.size() - west_native.size() + 3, std::string::npos, west_native.substr(3)) == 0);
    const auto archived_dock = install_map(old_dock, fixture / L"downloads");
    const auto player_sites = player.parent_path() / L"sites";
    const auto player_west = subscribe_to_map(west, L"4200000001", true);
    assert(!fs::exists(player_sites / L"Wharf") && !fs::exists(player_sites / L"Old Dock"));
    assert(!fs::exists(player_sites / L"cash-control-groups.toml"));
    game.open(player_west);
    assert(game.cash() == (sharing ? 1750 : 725) && save("1234"));

    const auto wharf_settings = cash_control::read_map_cash(wharf);
    cash_control::save_map_cash(wharf, wharf_settings, wharf_settings, {harbor_key, 1750, 2600});
    const auto player_wharf = subscribe_to_map(wharf, L"4200000002");
    game.open(player_wharf);
    assert(game.cash() == (sharing ? 1234 : 825) && cash_control::read_group_cash(player_west, harbor_key) == 2600);
    const auto player_old_dock = subscribe_to_map(archived_dock, L"4200000003");
    game.open(player_old_dock);
    assert(game.cash() == (sharing ? 1234 : 925) && cash_control::read_group_cash(player_old_dock, harbor_key) == 2600);
    game.open(player_west);
    assert(game.cash() == 1234);

    const auto separately_installed_west = install_map(west, fixture / L"Dirt Town/other-player/sites");
    assert(cash_control::read_group_cash(separately_installed_west, harbor_key) == 2600);

    const auto workshop_solo = make_map(author_sites, L"Solo");
    const auto solo_settings = cash_control::read_map_cash(workshop_solo);
    cash_control::save_map_cash(workshop_solo, solo_settings, {true, {}, 720});
    const auto subscribed_solo = subscribe_to_map(workshop_solo, L"4200000004");
    const auto subscribed_same_name = subscribe_to_map(workshop_solo, L"4200000005");
    game.open(subscribed_solo);
    assert(game.cash() == 720 && save("123"));
    game.open(subscribed_same_name);
    assert(game.cash() == 720);

    cash_control::save_map_cash(workshop_solo, cash_control::read_map_cash(workshop_solo), {false, {}, 720});
    configure_cash(workshop_solo, "version = 1\nenabled = true\nstarting_cash = 999\n");
    const auto subscribed_disabled = subscribe_to_map(workshop_solo, L"4200000006");
    game.open(subscribed_disabled);
    assert(game.cash() == 4500.25 && !cash_control::read_map_cash(workshop_solo).enabled);

    game.open(valley);
    assert(game.cash() == 500.25 && api->balance_slot(game.site(), &balance) == CC_CASH_ACTIVE && balance == &game.cash());
    {
        std::ifstream seeded(file, std::ios::binary);
        const std::string contents((std::istreambuf_iterator<char>(seeded)), {});
        assert(contents.find("paid_vehicles:group1:x:dozer:1") != std::string::npos);
    }
    *balance = 625.5;
    reject_write = true;
    assert(!save("625.50") && cash_control::read_cash(file).balance("local/Valley") == 500.25);
    reject_write = false;
    assert(save("625.50"));
    assert(cash_control::read_cash(file).legacy == 4500.25);
    assert(staged.find("paid_vehicles:group1:x:dozer:1") != std::string::npos);
    game.open(quarry);
    assert(game.cash() == 0);
    assert(save("15"));
    configure_cash(valley, "version = 1\nenabled = true\nstarting_cash = 1800\n");
    game.open(valley);
    assert(game.cash() == 625.5);
    game.open(port);
    assert(game.cash() == (sharing ? 120.5 : 900));
    if constexpr (!sharing) assert(!cash_control::read_cash(file).balance(key));
    game.open(depot);
    assert(game.cash() == 120.5);
    assert(save("0"));
    const auto settings = cash_control::read_map_cash(port);
    cash_control::save_map_cash(port, settings, settings, {key, 120.5, 450});
    assert(cash_control::read_group_cash(depot, key) == 450 && cash_control::read_group_cash(port, key) == 450);
    const auto fresh = fixture / L"new-player" / L"owned.toml";
    fs::create_directories(fresh.parent_path());
    assert(cash_control::open_wallet(fresh, key, depot, 120.5) == 450);
    assert(cash_control::open_wallet(fresh, key, port, 900) == 450);
    const auto run_one_key = key + "/run/11111111111111111111111111111111";
    const auto run_two_key = key + "/run/22222222222222222222222222222222";
    assert(cash_control::open_wallet(fresh, run_one_key, depot, 120.5) == 450);
    auto wallets = cash_control::read_cash(fresh);
    std::ofstream(fresh) << cash_control::profile_payload("start = 1\ncredits = 275\n", wallets, run_one_key);
    assert(cash_control::open_wallet(fresh, run_one_key, port, 900) == 275);
    assert(cash_control::open_wallet(fresh, run_two_key, port, 900) == 450);
    assert(cash_control::read_cash(fresh).balance(key) == 450);
    game.open(depot);
    assert(game.cash() == 0 && save("320"));
    game.open(port);
    assert(game.cash() == (sharing ? 320 : 900));

    // A failed group write must leave the map's membership and shared amount as they were.
    const auto registry = port.parent_path().parent_path() / L"cash-control-groups.toml";
    const auto locked = CreateFileW(registry.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    assert(locked != INVALID_HANDLE_VALUE);
    bool rejected_change = false;
    try {
        cash_control::save_map_cash(port, settings, {false, settings.group, settings.starting_cash}, {key, 450, 500});
    } catch (const std::system_error&) {
        rejected_change = true;
    }
    CloseHandle(locked);
    assert(rejected_change && cash_control::read_map_cash(port).enabled && cash_control::read_group_cash(port, key) == 450);

    const auto vehicle_map_a = make_map(L"Vehicle Depot");
    const auto vehicle_map_b = make_map(L"Vehicle Port");
    configure_cash(vehicle_map_a, "version = 1\nenabled = true\nstarting_cash = 725\n");
    configure_cash(vehicle_map_b, "version = 1\nenabled = true\nstarting_cash = 999\n");
    const std::string_view vehicle_id = "0123456789abcdef0123456789abcdef";
    for (auto map : {vehicle_map_a, vehicle_map_b}) {
        map.replace_extension(L".paid-vehicles.toml");
        write_text(map, "version = 1\nmap_only_ownership = true\nownership_group = '" + std::string(vehicle_id) + "'\n");
    }
    const auto linked = cash_control::group_key({}, vehicle_id);
    assert(cash_control::read_group_cash(vehicle_map_b, linked) == 725);
    const auto linked_map = cash_control::read_map_cash(vehicle_map_b);
    cash_control::save_map_cash(vehicle_map_b, linked_map, linked_map, {linked, 725, 1850});
    assert(cash_control::read_group_cash(vehicle_map_a, linked) == 1850);
    const auto published_vehicle_map = subscribe_to_map(vehicle_map_b, L"4200000007");
    game.open(published_vehicle_map);
    assert(game.cash() == (sharing ? 1850 : 999));

    // A native balance save on an opted-out map can omit the wallet table.
    configure_cash(valley, "version = 1\nenabled = false\n");
    game.open(valley);
    assert(game.cash() == 4500.25 && api->balance_slot(game.site(), &balance) == CC_CASH_UNMANAGED && !balance);
    assert(save("4500.25") && staged == stock);
    configure_cash(valley, "version = 1\nenabled = true\n");
    game.open(valley);
    assert(game.cash() == 625.5);
    game.open(port);
    assert(game.cash() == (sharing ? 320 : 900));

    const GameImage image(argv[1]);
    image.prepare();
    original_write = image.base + 0x846C50;
    original_bytes = image.base + 0x1956C50;
    game.cash() = 287.25;
    assert(save("287.25"));
    game.open(depot);
    assert(game.cash() == (sharing ? 287.25 : 320));
    game.open(port);
    assert(game.cash() == 287.25);
    std::ifstream input(file, std::ios::binary);
    const std::string written((std::istreambuf_iterator<char>(input)), {});
    const NativeString contents{written.c_str(), written.size(), {}};
    using ReadBalance = double (*)(const NativeString*);
    assert(reinterpret_cast<ReadBalance>(image.base + 0xD6130)(&contents) == 4500.25);

    game.memory[native_build::online_offset] = 1;
    game.open(port);
    assert(game.cash() == 4500.25 && api->balance_slot(game.site(), &balance) == CC_CASH_UNMANAGED && !balance);
    std::puts("Map opt-in, isolated local and Workshop wallets, legacy metadata, native profile I/O, and recovery passed.");
}
