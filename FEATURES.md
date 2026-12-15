# Cash Control 0.1.27 features and test checklist

Use saved single-player test maps. Use a map without an existing wallet to test **Starting cash**. The starting amount is applied when that wallet is first created.

| Feature | How to test |
| --- | --- |
| **Opt in per map** | Open a saved map in the editor and click **Cash Control**. Check **Enable Cash Control for this map**, set a starting amount such as 1,500, and click **Save cash settings**. Load the map and check the new balance. Open an unconfigured map and check the player's regular profile balance. |
| **Wallet persistence** | Earn a mission payout or spend money in the Shop. Save or leave the site normally, then reopen it and check that the new balance persisted. Change **Starting cash** and reopen the map to check that the existing wallet resumes at its saved balance. |
| **Disable and re-enable** | Uncheck **Enable Cash Control for this map** and save the cash settings. Reload and check the regular profile balance. Re-enable it and check that the map's saved wallet returns. |
| **Separate map wallets** | Enable Cash Control on two maps with different starting amounts. Change the balance on the first map and reopen the second. Check that each map keeps its own balance. |
| **Paid Vehicles integration** | On a Cash Control map, buy a vehicle from the Forward Station Shop, deploy it, then sell it. Check both transactions against that map's balance. |
| **Editor toolbar compatibility** | With both modules installed, open a saved map in the editor. Check that **Cash Control** and **Pricing** each appear once and that each opens its own panel. |
| **Steam Workshop map settings** | On a map you own, click **Save cash settings** before publishing. Confirm that `# cash-control:` comments appear at the top of the map's `.toml`. Subscribe through Workshop on a test installation with Cash Control present and check that the subscribed map has its own wallet initialized from those comments. |
| **Migration from an older release** | Open a local map that has a `<map>.cash-control.toml` companion. Check that its settings appear in the editor. Save once and check that the map's native `.toml` now carries those settings for its next Workshop update. |

Automated tests covered Workshop-style cached map files. A live Workshop publish and subscription round trip is still a manual test.
