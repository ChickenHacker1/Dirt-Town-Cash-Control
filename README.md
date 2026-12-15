# Cash Control

Cash Control gives saved single-player maps the option to use a separate cash balance. Dirt Town uses the player's normal profile balance until a map opts in.

## Install or update

Cash Control 0.1.27 supports Windows x64, Dirt Town 0.2.0 Steam build 27366926 (`25c710534b58`), and Dirt Town Mod Loader 4.0.1. Close Dirt Town, remove any older Cash Control ZIP or unpacked copy from `mods`, then place `Cash-Control-0.1.27.zip` in that folder and leave it zipped. [Dirt Town Mod Loader 4.0.1](https://github.com/veilednet/DirtTownModLoader/releases/tag/v4.0.1)

Version 0.1.27 fixes a duplicate **Cash Control** button and an ImGui ID warning when Paid Vehicles adds **Pricing** to the same editor toolbar. [Changelog](CHANGELOG.md) · [Features and test checklist](FEATURES.md)

## Enable Cash Control on a map

1. Open a saved local map in the map editor. Save a new map once to make the **Cash Control** toolbar button available.
2. Open **Cash Control** and check **Enable Cash Control for this map**.
3. Set **Starting cash** and click **Save cash settings**. The default is zero. The amount applies when the player's wallet is first created.

Mission payouts, Shop orders, and other native transactions use the map's wallet. Dirt Town saves that wallet with its normal player profile writes. A saved wallet keeps its balance when you change **Starting cash**. Uncheck **Enable Cash Control for this map** and save to use the normal profile balance again. Re-enabling it restores the map's saved wallet. This release uses one wallet per opted-in map. Prerelease group balances remain stored in the profile.

## Publish a map on Steam Workshop

Click **Save cash settings** in the map editor before publishing the map or updating its Workshop item. Cash Control writes its settings as `# cash-control:` comments at the top of the native `<map>.toml` file. Subscribed maps use those settings from Dirt Town's Workshop cache. Players install Cash Control and subscribe to each map through the usual Workshop flow.

The editor writes a header like this for an opted-in map.

```toml
# cash-control: version = 1
# cash-control: enabled = true
# cash-control: starting_cash = 1500.00
```

For maps authored with older releases, open the map's Cash Control panel and save once to copy its settings from `<map>.cash-control.toml` into the map file. Embedded settings take precedence over the older companion.

## Paid Vehicles compatibility

Both modules can run on their own. With both installed, Paid Vehicles purchases and sales use the current map's wallet when Cash Control is enabled on that map.

The exported `CCGetCashApi(1)` returns the table declared in `cash_control_api.h`. On the gameplay thread, `balance_slot` returns `CC_CASH_ACTIVE` and the game's live balance address when the site wallet is available. Use the address only within the current callback. `CC_CASH_UNMANAGED` allows a caller to use native behavior. `CC_CASH_UNAVAILABLE` means the requested wallet could not be used for a transaction.

## Build and test

Use an x64 Visual Studio Developer Command Prompt and the Mod Loader 4.0.1 SDK folder containing `modloader.h`. The shared GUI headers, Dear ImGui, and toml++ are included in the checkout. The build writes `package\cash_control\cash_control.dll`.

```bat
build.cmd "C:\path\to\mod_loader\sdk"
tests\run.cmd "C:\path\to\mod_loader\sdk" "C:\path\to\Dirt Town\dirttown.exe"
```

The test command also requires Python. It checks native bindings, editor controls, and wallet persistence. [Project license](LICENSE)
