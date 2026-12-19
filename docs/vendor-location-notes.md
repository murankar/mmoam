# Vendor ID → in-game location: research notes

Recorded 2026-12-19. Context: mmoam's TTC trader-listing search shows the guild
name, NPC trader name(s), kiosk ID and price, but not the zone/city. These are
leads for adding that location later.

## In game (works today)
- Zoom into a city's local map and hover the market/vendor icons; the tooltip
  names the merchant and what they sell.
- Guild traders: Guild panel (`G`) → History → Trader sub-filter shows your
  guild's current kiosk location.

## ESO-Hub vendor database
- https://eso-hub.com/en/vendors lets you filter by vendor type, zone or
  currency; each vendor page links to the interactive map.
- No local copy; scraping/bundling would need a maintenance story and a check
  of their terms. mmoam currently links to the page from the TTC view.

## UESP data (UNVERIFIED - check before relying on it)
An AI-generated answer suggested a "UESP ESO Data API":

- https://esoapi.uesp.net/index.html and https://esodata.uesp.net/ returned
  **HTTP 403** from this machine on 2026-12-19 (both with and without a browser
  user-agent), so their contents could not be confirmed.
- The suggested per-record viewer
  `https://chat.uesp.net/esolog/viewlog.php?...` is suspect: `chat.uesp.net`
  **does not resolve** in DNS here.
- Claimed JSON dumps (all unconfirmed): `npcs.json` (~30k records),
  `npcZones.json` (~129k), `locations.json` (~52M). If these exist, the plan
  would be to download once per version and index locally (SQLite) rather than
  querying per lookup.
- No documented rate limits were claimed; treat that as unknown, and be polite
  with any UESP service regardless.
- ESO-Database API (`https://api.eso-database.com/v2/api/`) and ESO-Hub API
  (`https://eso-hub.com/api/`) were said not to expose NPC/vendor locations
  (also unverified).

## What mmoam can already do locally
- `SavedVariables/TamrielTradeCentre.lua` stores, per visited guild trader:
  guild name, `KioskLocationID`, and listing entries (item, price, amount).
- NPC trader names can be resolved from the add-on's `KioskIDNPCsTable`
  (`TamrielTradeCentreInit.lua`) plus `TTC_NPC_*` strings (`lang/en.lua`).
- The add-on ships no kiosk-ID → zone/city table.

## Practical options
1. Ship guild + NPC + kiosk ID + price, with a "Look up on ESO-Hub" button
   (implemented).
2. Curate a kiosk-ID → zone/city table for NA/EU from a verifiable source and
   bundle it (needs a refresh story after ESO updates).
3. Fetch location data at runtime - only if a stable, permitted endpoint is
   confirmed; it breaks offline use.
