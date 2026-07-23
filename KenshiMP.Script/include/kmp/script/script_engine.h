#pragma once
#include "script_types.h"
#include <quickjs.h>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace kmp::script {

struct ScriptCommandDef {
    std::string name;
    std::string description;
    JSValue     callback = JS_UNDEFINED;
};

// Embeds a QuickJS-ng runtime on the server, loads .js files from a
// directory, and dispatches typed server events into them. Mirrors the
// server-side scripting model SkyMP uses: modders write event listeners
// and commands in JS instead of recompiling the server.
//
// Not thread-safe — call only from the single-threaded server tick loop,
// same as GameServer::Update().
class ScriptEngine {
public:
    static ScriptEngine& Get();

    // host must outlive the engine. scriptsDir is scanned non-recursively
    // for *.js files, loaded in alphabetical order.
    bool Initialize(IScriptHost* host, const std::string& scriptsDir);
    void Shutdown();

    // Discards the JS context and re-runs Initialize() with the same
    // host/scriptsDir. Backs the `/reload` server command.
    bool Reload();

    bool IsInitialized() const { return m_ctx != nullptr; }

    // ── Event dispatch (called by GameServer at integration points) ──
    void EmitServerStart();
    void EmitPlayerJoin(uint32_t playerId, const std::string& name);
    void EmitPlayerLeave(uint32_t playerId, const std::string& name, uint8_t reason);
    // Returns false if a listener vetoed the message (it should not be broadcast).
    // `message` may be rewritten in place by a listener.
    bool EmitChatMessage(uint32_t playerId, const std::string& name, std::string& message);
    void EmitCombatHit(uint32_t attackerId, uint32_t targetId, float resultHealth,
                        bool wasBlocked, bool wasKO, bool wasDeath);
    void EmitItemPickup(uint32_t playerId, uint32_t entityId, uint32_t itemTemplateId);
    void EmitItemDrop(uint32_t playerId, uint32_t entityId, uint32_t itemTemplateId);
    void EmitTick(float deltaTime, uint32_t serverTick);

    // ── Commands (kmp.registerCommand in JS) ──
    // Returns true and fills outputText if `line` (without leading '/')
    // matched a script-registered command.
    bool TryExecuteCommand(const std::string& line, std::string& outputText);
    std::vector<std::pair<std::string, std::string>> GetCommands() const;

    // Internal — used by script_bindings.cpp during JS_NewCFunction setup.
    JSContext* Context() { return m_ctx; }
    IScriptHost* Host() { return m_host; }
    void RegisterCommand(const std::string& name, const std::string& description, JSValue callback);
    void On(const std::string& event, JSValue callback);

private:
    ScriptEngine() = default;
    ~ScriptEngine();
    ScriptEngine(const ScriptEngine&) = delete;
    ScriptEngine& operator=(const ScriptEngine&) = delete;

    bool LoadDirectory(const std::string& scriptsDir);
    bool LoadFile(const std::string& path);
    void SetupGlobals();
    void ClearRegistrations();

    // Calls every listener for `event`. Logs + swallows JS exceptions so a
    // buggy script can never bring down the server tick loop. Returns false
    // if any listener explicitly returned `false` (used for cancelable
    // events like chatMessage).
    bool Dispatch(const std::string& event, int argc, JSValueConst* argv);

    JSRuntime* m_rt = nullptr;
    JSContext* m_ctx = nullptr;
    IScriptHost* m_host = nullptr;
    std::string m_scriptsDir;

    std::unordered_map<std::string, std::vector<JSValue>> m_listeners;
    std::unordered_map<std::string, ScriptCommandDef> m_commands;
};

} // namespace kmp::script
