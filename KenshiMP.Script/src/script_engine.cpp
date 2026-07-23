#include "kmp/script/script_engine.h"
#include <spdlog/spdlog.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace kmp::script {

// Implemented in script_bindings.cpp — installs `kmp.*` and `console.*`
// into the context's global object.
void InstallBindings(JSContext* ctx);

ScriptEngine& ScriptEngine::Get() {
    static ScriptEngine instance;
    return instance;
}

ScriptEngine::~ScriptEngine() {
    Shutdown();
}

bool ScriptEngine::Initialize(IScriptHost* host, const std::string& scriptsDir) {
    if (m_ctx) {
        spdlog::warn("ScriptEngine: Initialize() called while already initialized — call Shutdown() first");
        return false;
    }

    m_host = host;
    m_scriptsDir = scriptsDir;

    m_rt = JS_NewRuntime();
    if (!m_rt) {
        spdlog::error("ScriptEngine: JS_NewRuntime() failed");
        return false;
    }
    JS_SetMemoryLimit(m_rt, 256ull * 1024 * 1024); // 256MB ceiling — a runaway script can't take the server down with it
    JS_SetMaxStackSize(m_rt, 1024 * 1024);

    m_ctx = JS_NewContext(m_rt);
    if (!m_ctx) {
        spdlog::error("ScriptEngine: JS_NewContext() failed");
        JS_FreeRuntime(m_rt);
        m_rt = nullptr;
        return false;
    }

    JS_SetContextOpaque(m_ctx, this);
    SetupGlobals();

    if (!fs::exists(scriptsDir)) {
        spdlog::info("ScriptEngine: scripts directory '{}' does not exist yet — creating it", scriptsDir);
        std::error_code ec;
        fs::create_directories(scriptsDir, ec);
    }

    bool ok = LoadDirectory(scriptsDir);
    EmitServerStart();
    return ok;
}

void ScriptEngine::Shutdown() {
    if (!m_ctx) return;
    ClearRegistrations();
    JS_FreeContext(m_ctx);
    m_ctx = nullptr;
    JS_FreeRuntime(m_rt);
    m_rt = nullptr;
    m_host = nullptr;
}

bool ScriptEngine::Reload() {
    if (!m_ctx) {
        spdlog::warn("ScriptEngine: Reload() called before Initialize()");
        return false;
    }
    IScriptHost* host = m_host;
    std::string dir = m_scriptsDir;
    Shutdown();
    spdlog::info("ScriptEngine: Reloading scripts from '{}'", dir);
    return Initialize(host, dir);
}

void ScriptEngine::SetupGlobals() {
    InstallBindings(m_ctx);
}

void ScriptEngine::ClearRegistrations() {
    for (auto& [event, callbacks] : m_listeners) {
        for (JSValue cb : callbacks) JS_FreeValue(m_ctx, cb);
    }
    m_listeners.clear();

    for (auto& [name, def] : m_commands) {
        JS_FreeValue(m_ctx, def.callback);
    }
    m_commands.clear();
}

bool ScriptEngine::LoadDirectory(const std::string& scriptsDir) {
    std::vector<fs::path> files;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(scriptsDir, ec)) {
        if (entry.is_regular_file() && entry.path().extension() == ".js") {
            files.push_back(entry.path());
        }
    }
    if (ec) {
        spdlog::error("ScriptEngine: Failed to iterate '{}': {}", scriptsDir, ec.message());
        return false;
    }

    std::sort(files.begin(), files.end());

    int loaded = 0, failed = 0;
    for (const auto& path : files) {
        if (LoadFile(path.string())) loaded++;
        else failed++;
    }

    spdlog::info("ScriptEngine: Loaded {} script(s) from '{}' ({} failed)", loaded, scriptsDir, failed);
    return failed == 0;
}

bool ScriptEngine::LoadFile(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        spdlog::error("ScriptEngine: Could not open '{}'", path);
        return false;
    }
    std::ostringstream ss;
    ss << file.rdbuf();
    std::string source = ss.str();

    JSValue result = JS_Eval(m_ctx, source.c_str(), source.size(), path.c_str(), JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(result)) {
        JSValue exc = JS_GetException(m_ctx);
        const char* msg = JS_ToCString(m_ctx, exc);
        spdlog::error("ScriptEngine: Error loading '{}': {}", path, msg ? msg : "<unknown error>");
        if (msg) JS_FreeCString(m_ctx, msg);
        JS_FreeValue(m_ctx, exc);
        JS_FreeValue(m_ctx, result);
        return false;
    }
    JS_FreeValue(m_ctx, result);
    return true;
}

void ScriptEngine::On(const std::string& event, JSValue callback) {
    m_listeners[event].push_back(JS_DupValue(m_ctx, callback));
}

void ScriptEngine::RegisterCommand(const std::string& name, const std::string& description, JSValue callback) {
    auto it = m_commands.find(name);
    if (it != m_commands.end()) {
        JS_FreeValue(m_ctx, it->second.callback);
    }
    m_commands[name] = ScriptCommandDef{name, description, JS_DupValue(m_ctx, callback)};
}

bool ScriptEngine::Dispatch(const std::string& event, int argc, JSValueConst* argv) {
    auto it = m_listeners.find(event);
    if (it == m_listeners.end()) return true;

    bool allowed = true;
    // Copy the listener list: a listener may call kmp.on() again (e.g. during
    // /reload-adjacent logic) and invalidate iterators on the live vector.
    std::vector<JSValue> callbacks = it->second;
    for (JSValue cb : callbacks) {
        JSValue ret = JS_Call(m_ctx, cb, JS_UNDEFINED, argc, argv);
        if (JS_IsException(ret)) {
            JSValue exc = JS_GetException(m_ctx);
            const char* msg = JS_ToCString(m_ctx, exc);
            spdlog::error("ScriptEngine: Exception in '{}' listener: {}", event, msg ? msg : "<unknown error>");
            if (msg) JS_FreeCString(m_ctx, msg);
            JS_FreeValue(m_ctx, exc);
        } else if (JS_IsBool(ret) && !JS_ToBool(m_ctx, ret)) {
            allowed = false;
        }
        JS_FreeValue(m_ctx, ret);
    }
    return allowed;
}

void ScriptEngine::EmitServerStart() {
    if (!m_ctx) return;
    Dispatch("serverStart", 0, nullptr);
}

void ScriptEngine::EmitPlayerJoin(uint32_t playerId, const std::string& name) {
    if (!m_ctx) return;
    JSValue args[2] = {
        JS_NewInt64(m_ctx, playerId),
        JS_NewString(m_ctx, name.c_str()),
    };
    Dispatch("playerJoin", 2, args);
    for (auto v : args) JS_FreeValue(m_ctx, v);
}

void ScriptEngine::EmitPlayerLeave(uint32_t playerId, const std::string& name, uint8_t reason) {
    if (!m_ctx) return;
    JSValue args[3] = {
        JS_NewInt64(m_ctx, playerId),
        JS_NewString(m_ctx, name.c_str()),
        JS_NewInt32(m_ctx, reason),
    };
    Dispatch("playerLeave", 3, args);
    for (auto v : args) JS_FreeValue(m_ctx, v);
}

bool ScriptEngine::EmitChatMessage(uint32_t playerId, const std::string& name, std::string& message) {
    if (!m_ctx) return true;
    JSValue args[3] = {
        JS_NewInt64(m_ctx, playerId),
        JS_NewString(m_ctx, name.c_str()),
        JS_NewString(m_ctx, message.c_str()),
    };
    bool allowed = Dispatch("chatMessage", 3, args);
    for (auto v : args) JS_FreeValue(m_ctx, v);
    return allowed;
}

void ScriptEngine::EmitCombatHit(uint32_t attackerId, uint32_t targetId, float resultHealth,
                                  bool wasBlocked, bool wasKO, bool wasDeath) {
    if (!m_ctx) return;
    JSValue args[6] = {
        JS_NewInt64(m_ctx, attackerId),
        JS_NewInt64(m_ctx, targetId),
        JS_NewFloat64(m_ctx, resultHealth),
        JS_NewBool(m_ctx, wasBlocked),
        JS_NewBool(m_ctx, wasKO),
        JS_NewBool(m_ctx, wasDeath),
    };
    Dispatch("combatHit", 6, args);
    for (auto v : args) JS_FreeValue(m_ctx, v);
}

void ScriptEngine::EmitItemPickup(uint32_t playerId, uint32_t entityId, uint32_t itemTemplateId) {
    if (!m_ctx) return;
    JSValue args[3] = {
        JS_NewInt64(m_ctx, playerId),
        JS_NewInt64(m_ctx, entityId),
        JS_NewInt64(m_ctx, itemTemplateId),
    };
    Dispatch("itemPickup", 3, args);
    for (auto v : args) JS_FreeValue(m_ctx, v);
}

void ScriptEngine::EmitItemDrop(uint32_t playerId, uint32_t entityId, uint32_t itemTemplateId) {
    if (!m_ctx) return;
    JSValue args[3] = {
        JS_NewInt64(m_ctx, playerId),
        JS_NewInt64(m_ctx, entityId),
        JS_NewInt64(m_ctx, itemTemplateId),
    };
    Dispatch("itemDrop", 3, args);
    for (auto v : args) JS_FreeValue(m_ctx, v);
}

void ScriptEngine::EmitTick(float deltaTime, uint32_t serverTick) {
    if (!m_ctx) return;
    JSValue args[2] = {
        JS_NewFloat64(m_ctx, deltaTime),
        JS_NewInt64(m_ctx, serverTick),
    };
    Dispatch("tick", 2, args);
    for (auto v : args) JS_FreeValue(m_ctx, v);
}

bool ScriptEngine::TryExecuteCommand(const std::string& line, std::string& outputText) {
    if (!m_ctx) return false;

    std::istringstream iss(line);
    std::string name;
    iss >> name;
    if (name.empty()) return false;

    auto it = m_commands.find(name);
    if (it == m_commands.end()) return false;

    std::vector<std::string> tokens;
    std::string tok;
    while (iss >> tok) tokens.push_back(tok);

    std::vector<JSValue> jsArgs;
    jsArgs.reserve(tokens.size());
    for (const auto& t : tokens) jsArgs.push_back(JS_NewString(m_ctx, t.c_str()));
    JSValue argsArray = JS_NewArray(m_ctx);
    for (size_t i = 0; i < jsArgs.size(); i++) {
        JS_SetPropertyUint32(m_ctx, argsArray, static_cast<uint32_t>(i), jsArgs[i]);
    }
    JSValue callArgs[2] = { argsArray, JS_NewString(m_ctx, line.c_str()) };

    JSValue ret = JS_Call(m_ctx, it->second.callback, JS_UNDEFINED, 2, callArgs);
    JS_FreeValue(m_ctx, argsArray);
    JS_FreeValue(m_ctx, callArgs[1]);

    if (JS_IsException(ret)) {
        JSValue exc = JS_GetException(m_ctx);
        const char* msg = JS_ToCString(m_ctx, exc);
        outputText = std::string("Command error: ") + (msg ? msg : "<unknown error>");
        if (msg) JS_FreeCString(m_ctx, msg);
        JS_FreeValue(m_ctx, exc);
    } else if (JS_IsString(ret)) {
        const char* msg = JS_ToCString(m_ctx, ret);
        outputText = msg ? msg : "";
        if (msg) JS_FreeCString(m_ctx, msg);
    } else {
        outputText = "OK";
    }
    JS_FreeValue(m_ctx, ret);
    return true;
}

std::vector<std::pair<std::string, std::string>> ScriptEngine::GetCommands() const {
    std::vector<std::pair<std::string, std::string>> out;
    out.reserve(m_commands.size());
    for (const auto& [name, def] : m_commands) out.emplace_back(name, def.description);
    return out;
}

} // namespace kmp::script
