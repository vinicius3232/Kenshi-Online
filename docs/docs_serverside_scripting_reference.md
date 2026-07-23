# Server-side Scripting Reference

KenshiMP.Server embeds [QuickJS-ng](https://github.com/quickjs-ng/quickjs) and
loads every `*.js` file in a `scripts/` folder next to the server executable
at startup. This is the same idea SkyMP uses for its server-side TypeScript
API: instead of recompiling C++ to add mod logic, you write a script that
listens for events and reacts to them.

This is **server-only** for now. There is no client-side scripting layer yet
(SkyMP's `skyrim-platform` injects JS into the game client itself — doing the
same for Kenshi would mean running a JS runtime alongside the still-actively-
reverse-engineered memory hooks in `KenshiMP.Core`, which is a separate,
riskier project).

## Getting started

1. Build the server — `scripts/` is copied next to `KenshiMP.Server.exe` automatically.
2. Drop a `.js` file directly in `scripts/` (not a subfolder — loading is non-recursive).
3. Start the server. Loaded/failed script counts are logged on boot.
4. Edit your script and run `reload` in the server console (or the `/reload`-equivalent
   `reload` command) to pick up changes without restarting.

A working example lives at [`scripts/examples/welcome.js`](../scripts/examples/welcome.js) —
copy it into `scripts/` to try it.

```js
kmp.on("playerJoin", function (playerId, name) {
    kmp.broadcast("Welcome, " + name + "!");
});

kmp.registerCommand("roll", "Roll a d20", function (args) {
    return "You rolled a " + (Math.floor(Math.random() * 20) + 1) + "!";
});
```

## Events — `kmp.on(eventName, callback)`

| Event | Callback signature | Notes |
|---|---|---|
| `serverStart` | `()` | Fired once, right after scripts finish loading (and again on `/reload`). |
| `playerJoin` | `(playerId, name)` | After handshake completes and the player is fully registered. |
| `playerLeave` | `(playerId, name, reason)` | `reason`: `0`=disconnect, `1`=timeout, `2`=kicked. |
| `chatMessage` | `(playerId, name, message)` | **Cancelable** — return `false` to block the message from being broadcast. |
| `combatHit` | `(attackerId, targetId, resultHealth, wasBlocked, wasKO, wasDeath)` | Fired for every resolved attack, after the hit/death/KO packets are queued. |
| `itemPickup` | `(playerId, entityId, itemTemplateId)` | |
| `itemDrop` | `(playerId, entityId, itemTemplateId)` | |
| `tick` | `(deltaTime, serverTick)` | Once per server tick (20 Hz by default) — for timers, scheduled spawns, economy, etc. Keep handlers cheap. |

Multiple scripts can listen to the same event; all listeners run in
registration order. An exception thrown inside a listener is logged and
swallowed — it can never crash the server tick loop.

## Commands — `kmp.registerCommand(name, description, callback)`

```js
kmp.registerCommand("heal", "Heal yourself to full", function (args, rawLine) {
    // args: array of whitespace-split tokens after the command name
    // rawLine: the full input line, unparsed
    return "Healed!"; // returned string becomes the command's console/chat reply
});
```

Registered commands are currently reachable from the **server console**
(type the command name, no leading `/`). They are not yet wired into
in-game chat commands (`/name ...`) — that needs a small addition to
`HandleChatMessage` to route `/`-prefixed messages through
`ScriptEngine::TryExecuteCommand` instead of (or in addition to) the
built-in admin commands, tracked as follow-up work.

## Actions — `kmp.*`

| Function | Returns | Notes |
|---|---|---|
| `kmp.broadcast(message)` | — | System message to all players. |
| `kmp.sendToPlayer(playerId, message)` | `bool` | System message to one player. |
| `kmp.kickPlayer(playerId, reason?)` | `bool` | |
| `kmp.getPlayers()` | `Array<{id,name,x,y,z,ping}>` | |
| `kmp.getPlayer(playerId)` | object or `null` | |
| `kmp.getEntity(entityId)` | `{id,owner,type,x,y,z,health,alive}` or `null` | `health` is the average of the 7 body-part health values. |
| `kmp.teleportEntity(entityId, x, y, z)` | `bool` | **Partial** — updates the server's authoritative position, which every *other* player sees on the next position broadcast. The owning client's own game object does not move yet; that needs a new `S2C_*` message handled in `KenshiMP.Core`, which is out of scope for this server-only layer. |
| `kmp.giveItem(entityId, itemTemplateId, quantity?)` | `bool` | **Not implemented yet** — always returns `false` and logs a warning. There is no wire message for the server to grant inventory items; today `C2S_ItemPickup`/`C2S_ItemDrop` only flow client→server. Needs a new protocol message + client handler. |

`console.log`, `console.warn`, and `console.error` are available and write
to the same log (console + `KenshiOnline_Server.log`) as the rest of the
server, prefixed with `[script]`.

## Known limitations

- Server-only — no client-side scripting.
- `scripts/` is scanned one level deep, alphabetically. No `require`/import between script files yet.
- `teleportEntity` and `giveItem` are constrained by what the current wire protocol supports (see table above) — both are honest stubs, not silently faked.
- No sandboxing beyond QuickJS's own memory/stack limits (256MB heap, 1MB stack) — scripts are trusted, same as everything else on a dedicated server.
