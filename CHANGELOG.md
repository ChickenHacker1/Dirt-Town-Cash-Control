# Cash Control changelog

## 0.2.7 (staging)

- Introduced profile-backed wallets for single-player maps and named map groups. New wallets started at zero. Paid Vehicles could reuse its ownership groups for cash sharing and charge purchases or credit sales against the active wallet.

Cash Control's build history starts at `0.2.7`. The archived `0.2.1` through `0.2.6` packages from that period are Paid Vehicles builds. Cash Control's next six builds were packaged as `0.1.1` through `0.1.6`.

## 0.1.27

- Fixed the duplicate **Cash Control** button and the ImGui conflicting-ID warning when Paid Vehicles adds **Pricing** to the map editor toolbar. Each button opens its own panel. The fix works in either mod load order.

## 0.1.25

- This beta uses one wallet per opted-in map. Cash Control is off by default, so unconfigured maps use the player's regular profile balance.
- Map authors can enable Cash Control and set starting cash in the editor. The starting amount applies when the wallet is first created. Settings are saved in the map's `.toml` and travel with it through Steam Workshop.
- Cash Control works standalone. With Paid Vehicles installed, purchases and sales use the active map wallet on opted-in maps.

## 0.1.6

- Embedded cash settings in the map's `.toml` so they traveled with Steam Workshop subscriptions. Saving in the editor migrated settings from older companion files and could include inherited Paid Vehicles group settings.

## 0.1.5

- Made shared starting cash portable in each map's companion file. The first installed map could seed the group wallet, and maps installed later joined the same wallet by group name.

## 0.1.4

- Gave each linked group one starting amount, editable from any member map. The shared setting applied when creating a wallet, and existing wallets kept their balances.

## 0.1.3

- Added a **Starting cash** field to the editor. The amount applied when a wallet was first created. For shared wallets, the first map played supplied the amount.

## 0.1.2

- Added a **Cash Control** toolbar panel to the map editor for opting a map in, assigning a cash group, and saving its settings.

## 0.1.1

- Made Cash Control opt-in per map through a companion file. Disabling it switched back to the global profile balance. Re-enabling it restored the saved wallet.
