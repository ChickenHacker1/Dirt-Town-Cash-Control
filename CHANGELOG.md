# Cash Control changelog

## 0.1.27

- Fixed the duplicate **Cash Control** button and the ImGui conflicting-ID warning when Paid Vehicles adds **Pricing** to the map editor toolbar. Each button opens its own panel. The fix works in either mod load order.

## 0.1.25

- This beta uses one wallet per opted-in map. Cash Control is off by default, so unconfigured maps use the player's regular profile balance.
- Map authors can enable Cash Control and set starting cash in the editor. The starting amount applies when the wallet is first created. Settings are saved in the map's `.toml` and travel with it through Steam Workshop.
- Cash Control works standalone. With Paid Vehicles installed, purchases and sales use the active map wallet on opted-in maps.
