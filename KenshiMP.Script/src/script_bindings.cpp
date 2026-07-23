// Native bindings for the `kmp` and `console` globals exposed to server
// scripts. Kept separate from script_engine.cpp so the QuickJS C-function
// glue (all `JSValue fn(JSContext*, JSValueConst, int, JSValueConst*)`
// signatures) doesn't clutter the engine's lifecycle/dispatch logic.
#include "kmp/script/script_engine.h"
#include <spdlog/spdlog.h>
#include <sstream>

namespace kmp::script {

namespace {

ScriptEngine* EngineFromContext(JSContext* ctx) {
    return static_cast<ScriptEngine*>(JS_GetContextOpaque(ctx));
}

IScriptHost* HostFromContext(JSContext* ctx) {
    ScriptEngine* engine = EngineFromContext(ctx);
    return engine ? engine->Host() : nullptr;
}

std::string ToStdString(JSContext* ctx, JSValueConst v) {
    const char* s = JS_ToCString(ctx, v);
    std::string result = s ? s : "";
    if (s) JS_FreeCString(ctx, s);
    return result;
}

bool ToUint32Arg(JSContext* ctx, JSValueConst v, uint32_t& out) {
    int64_t tmp = 0;
    if (JS_ToInt64(ctx, &tmp, v) < 0) return false;
    out = static_cast<uint32_t>(tmp);
    return true;
}

JSValue BuildPlayerObject(JSContext* ctx, const ScriptPlayerInfo& p) {
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "id", JS_NewInt64(ctx, p.id));
    JS_SetPropertyStr(ctx, obj, "name", JS_NewString(ctx, p.name.c_str()));
    JS_SetPropertyStr(ctx, obj, "x", JS_NewFloat64(ctx, p.posX));
    JS_SetPropertyStr(ctx, obj, "y", JS_NewFloat64(ctx, p.posY));
    JS_SetPropertyStr(ctx, obj, "z", JS_NewFloat64(ctx, p.posZ));
    JS_SetPropertyStr(ctx, obj, "ping", JS_NewInt64(ctx, p.ping));
    return obj;
}

JSValue BuildEntityObject(JSContext* ctx, const ScriptEntityInfo& e) {
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "id", JS_NewInt64(ctx, e.id));
    JS_SetPropertyStr(ctx, obj, "owner", JS_NewInt64(ctx, e.owner));
    JS_SetPropertyStr(ctx, obj, "type", JS_NewInt32(ctx, e.type));
    JS_SetPropertyStr(ctx, obj, "x", JS_NewFloat64(ctx, e.posX));
    JS_SetPropertyStr(ctx, obj, "y", JS_NewFloat64(ctx, e.posY));
    JS_SetPropertyStr(ctx, obj, "z", JS_NewFloat64(ctx, e.posZ));
    JS_SetPropertyStr(ctx, obj, "health", JS_NewFloat64(ctx, e.health));
    JS_SetPropertyStr(ctx, obj, "alive", JS_NewBool(ctx, e.alive));
    return obj;
}

// ── console.* ──

JSValue ConsoleLogImpl(JSContext* ctx, JSValueConst /*this_val*/, int argc, JSValueConst* argv,
                        spdlog::level::level_enum level) {
    std::ostringstream oss;
    for (int i = 0; i < argc; i++) {
        if (i > 0) oss << ' ';
        oss << ToStdString(ctx, argv[i]);
    }
    spdlog::log(level, "[script] {}", oss.str());
    return JS_UNDEFINED;
}

JSValue js_console_log(JSContext* ctx, JSValueConst t, int argc, JSValueConst* argv) {
    return ConsoleLogImpl(ctx, t, argc, argv, spdlog::level::info);
}
JSValue js_console_warn(JSContext* ctx, JSValueConst t, int argc, JSValueConst* argv) {
    return ConsoleLogImpl(ctx, t, argc, argv, spdlog::level::warn);
}
JSValue js_console_error(JSContext* ctx, JSValueConst t, int argc, JSValueConst* argv) {
    return ConsoleLogImpl(ctx, t, argc, argv, spdlog::level::err);
}

// ── kmp.* ──

JSValue js_kmp_on(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 2 || !JS_IsString(argv[0]) || !JS_IsFunction(ctx, argv[1]))
        return JS_ThrowTypeError(ctx, "kmp.on(eventName: string, callback: function)");
    EngineFromContext(ctx)->On(ToStdString(ctx, argv[0]), argv[1]);
    return JS_UNDEFINED;
}

JSValue js_kmp_registerCommand(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 3 || !JS_IsString(argv[0]) || !JS_IsString(argv[1]) || !JS_IsFunction(ctx, argv[2]))
        return JS_ThrowTypeError(ctx, "kmp.registerCommand(name: string, description: string, callback: function)");
    EngineFromContext(ctx)->RegisterCommand(ToStdString(ctx, argv[0]), ToStdString(ctx, argv[1]), argv[2]);
    return JS_UNDEFINED;
}

JSValue js_kmp_broadcast(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_ThrowTypeError(ctx, "kmp.broadcast(message: string)");
    IScriptHost* host = HostFromContext(ctx);
    if (host) host->Broadcast(ToStdString(ctx, argv[0]));
    return JS_UNDEFINED;
}

JSValue js_kmp_sendToPlayer(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 2) return JS_ThrowTypeError(ctx, "kmp.sendToPlayer(playerId: number, message: string)");
    uint32_t playerId;
    if (!ToUint32Arg(ctx, argv[0], playerId)) return JS_EXCEPTION;
    IScriptHost* host = HostFromContext(ctx);
    bool ok = host && host->SendToPlayer(playerId, ToStdString(ctx, argv[1]));
    return JS_NewBool(ctx, ok);
}

JSValue js_kmp_kickPlayer(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_ThrowTypeError(ctx, "kmp.kickPlayer(playerId: number, reason?: string)");
    uint32_t playerId;
    if (!ToUint32Arg(ctx, argv[0], playerId)) return JS_EXCEPTION;
    std::string reason = (argc >= 2) ? ToStdString(ctx, argv[1]) : "Kicked by script";
    IScriptHost* host = HostFromContext(ctx);
    bool ok = host && host->KickPlayer(playerId, reason);
    return JS_NewBool(ctx, ok);
}

JSValue js_kmp_getPlayers(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    IScriptHost* host = HostFromContext(ctx);
    JSValue arr = JS_NewArray(ctx);
    if (!host) return arr;
    auto players = host->GetPlayers();
    for (size_t i = 0; i < players.size(); i++) {
        JS_SetPropertyUint32(ctx, arr, static_cast<uint32_t>(i), BuildPlayerObject(ctx, players[i]));
    }
    return arr;
}

JSValue js_kmp_getPlayer(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_ThrowTypeError(ctx, "kmp.getPlayer(playerId: number)");
    uint32_t playerId;
    if (!ToUint32Arg(ctx, argv[0], playerId)) return JS_EXCEPTION;
    IScriptHost* host = HostFromContext(ctx);
    if (!host) return JS_NULL;
    auto info = host->GetPlayer(playerId);
    return info ? BuildPlayerObject(ctx, *info) : JS_NULL;
}

JSValue js_kmp_getEntity(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_ThrowTypeError(ctx, "kmp.getEntity(entityId: number)");
    uint32_t entityId;
    if (!ToUint32Arg(ctx, argv[0], entityId)) return JS_EXCEPTION;
    IScriptHost* host = HostFromContext(ctx);
    if (!host) return JS_NULL;
    auto info = host->GetEntity(entityId);
    return info ? BuildEntityObject(ctx, *info) : JS_NULL;
}

JSValue js_kmp_teleportEntity(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 4) return JS_ThrowTypeError(ctx, "kmp.teleportEntity(entityId, x, y, z)");
    uint32_t entityId;
    if (!ToUint32Arg(ctx, argv[0], entityId)) return JS_EXCEPTION;
    double x, y, z;
    if (JS_ToFloat64(ctx, &x, argv[1]) < 0 || JS_ToFloat64(ctx, &y, argv[2]) < 0 ||
        JS_ToFloat64(ctx, &z, argv[3]) < 0)
        return JS_EXCEPTION;
    IScriptHost* host = HostFromContext(ctx);
    bool ok = host && host->TeleportEntity(entityId, static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
    return JS_NewBool(ctx, ok);
}

JSValue js_kmp_giveItem(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 2) return JS_ThrowTypeError(ctx, "kmp.giveItem(entityId, itemTemplateId, quantity?)");
    uint32_t entityId, itemTemplateId, quantity = 1;
    if (!ToUint32Arg(ctx, argv[0], entityId)) return JS_EXCEPTION;
    if (!ToUint32Arg(ctx, argv[1], itemTemplateId)) return JS_EXCEPTION;
    if (argc >= 3 && !ToUint32Arg(ctx, argv[2], quantity)) return JS_EXCEPTION;
    IScriptHost* host = HostFromContext(ctx);
    bool ok = host && host->GiveItem(entityId, itemTemplateId, quantity);
    return JS_NewBool(ctx, ok);
}

void SetFn(JSContext* ctx, JSValue obj, const char* name, JSCFunction* fn, int length) {
    JS_SetPropertyStr(ctx, obj, name, JS_NewCFunction(ctx, fn, name, length));
}

} // namespace

void InstallBindings(JSContext* ctx) {
    JSValue global = JS_GetGlobalObject(ctx);

    JSValue console = JS_NewObject(ctx);
    SetFn(ctx, console, "log", js_console_log, 0);
    SetFn(ctx, console, "warn", js_console_warn, 0);
    SetFn(ctx, console, "error", js_console_error, 0);
    JS_SetPropertyStr(ctx, global, "console", console);

    JSValue kmp = JS_NewObject(ctx);
    SetFn(ctx, kmp, "on", js_kmp_on, 2);
    SetFn(ctx, kmp, "registerCommand", js_kmp_registerCommand, 3);
    SetFn(ctx, kmp, "broadcast", js_kmp_broadcast, 1);
    SetFn(ctx, kmp, "sendToPlayer", js_kmp_sendToPlayer, 2);
    SetFn(ctx, kmp, "kickPlayer", js_kmp_kickPlayer, 1);
    SetFn(ctx, kmp, "getPlayers", js_kmp_getPlayers, 0);
    SetFn(ctx, kmp, "getPlayer", js_kmp_getPlayer, 1);
    SetFn(ctx, kmp, "getEntity", js_kmp_getEntity, 1);
    SetFn(ctx, kmp, "teleportEntity", js_kmp_teleportEntity, 4);
    SetFn(ctx, kmp, "giveItem", js_kmp_giveItem, 2);
    JS_SetPropertyStr(ctx, global, "kmp", kmp);

    JS_FreeValue(ctx, global);
}

} // namespace kmp::script
