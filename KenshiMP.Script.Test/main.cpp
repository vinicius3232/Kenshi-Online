// ═══════════════════════════════════════════════════════════════════════════
//  KenshiMP.Script.Test — Validates the server-side scripting engine
//  WITHOUT needing Kenshi, ENet, or GameServer.
// ═══════════════════════════════════════════════════════════════════════════
// A MockScriptHost stands in for GameServer's IScriptHost adapter. This is
// exactly the seam described in docs/docs_serverside_scripting_reference.md:
// KenshiMP.Script only depends on the IScriptHost interface, never on
// GameServer/ENet/the wire protocol, so it can be exercised in isolation.

#include "kmp/script/script_engine.h"
#include <spdlog/spdlog.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace kmp::script;

// ── Test framework (mirrors KenshiMP.UnitTest/main.cpp) ──
static int g_passed = 0;
static int g_failed = 0;

static void TestAssert(bool condition, const char* name) {
    if (condition) {
        printf("  [PASS] %s\n", name);
        g_passed++;
    } else {
        printf("  [FAIL] %s\n", name);
        g_failed++;
    }
}

// ── Mock host ──

class MockScriptHost : public IScriptHost {
public:
    std::vector<std::string> broadcasts;
    std::vector<ScriptPlayerInfo> players;

    void Broadcast(const std::string& message) override { broadcasts.push_back(message); }
    bool SendToPlayer(uint32_t, const std::string&) override { return true; }
    bool KickPlayer(uint32_t, const std::string&) override { return true; }
    std::vector<ScriptPlayerInfo> GetPlayers() override { return players; }
    std::optional<ScriptPlayerInfo> GetPlayer(uint32_t playerId) override {
        for (auto& p : players) if (p.id == playerId) return p;
        return std::nullopt;
    }
    std::optional<ScriptEntityInfo> GetEntity(uint32_t) override { return std::nullopt; }
    bool TeleportEntity(uint32_t, float, float, float) override { return true; }
    bool GiveItem(uint32_t, uint32_t, uint32_t) override { return false; }
};

// Writes `source` to <tempDir>/<filename> so ScriptEngine can load it as a
// real file (QuickJS reports errors with a filename, and LoadDirectory scans
// a real directory — no point mocking the filesystem too).
static fs::path WriteScript(const fs::path& dir, const std::string& filename, const std::string& source) {
    fs::create_directories(dir);
    fs::path path = dir / filename;
    std::ofstream out(path, std::ios::binary);
    out << source;
    return path;
}

int main() {
    auto console_sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    spdlog::set_default_logger(std::make_shared<spdlog::logger>("test", console_sink));
    spdlog::set_level(spdlog::level::warn); // keep test output focused on PASS/FAIL

    fs::path scriptsDir = fs::temp_directory_path() / "kmp_script_test";
    std::error_code ec;
    fs::remove_all(scriptsDir, ec);

    printf("=== ScriptEngine: event dispatch ===\n");
    {
        WriteScript(scriptsDir, "a_events.js", R"JS(
            kmp.on("playerJoin", function (playerId, name) {
                kmp.broadcast("joined:" + playerId + ":" + name);
            });
        )JS");

        MockScriptHost host;
        ScriptEngine& engine = ScriptEngine::Get();
        TestAssert(engine.Initialize(&host, scriptsDir.string()), "Initialize loads script directory");

        engine.EmitPlayerJoin(42, "Beep");
        TestAssert(!host.broadcasts.empty() && host.broadcasts.back() == "joined:42:Beep",
                   "EmitPlayerJoin reaches kmp.on listener with correct args");

        engine.Shutdown();
        TestAssert(!engine.IsInitialized(), "Shutdown tears down the context");
    }

    printf("=== ScriptEngine: exception isolation ===\n");
    {
        fs::remove_all(scriptsDir, ec);
        WriteScript(scriptsDir, "a_throws.js", R"JS(
            kmp.on("playerJoin", function () { throw new Error("boom"); });
            kmp.on("playerJoin", function (playerId) { kmp.broadcast("survived:" + playerId); });
        )JS");

        MockScriptHost host;
        ScriptEngine& engine = ScriptEngine::Get();
        engine.Initialize(&host, scriptsDir.string());

        engine.EmitPlayerJoin(7, "X");
        TestAssert(!host.broadcasts.empty() && host.broadcasts.back() == "survived:7",
                   "A throwing listener does not stop later listeners for the same event");

        engine.Shutdown();
    }

    printf("=== ScriptEngine: chatMessage cancellation ===\n");
    {
        fs::remove_all(scriptsDir, ec);
        WriteScript(scriptsDir, "a_chat.js", R"JS(
            kmp.on("chatMessage", function (playerId, name, message) {
                if (message === "blockme") return false;
            });
        )JS");

        MockScriptHost host;
        ScriptEngine& engine = ScriptEngine::Get();
        engine.Initialize(&host, scriptsDir.string());

        std::string msg1 = "hello";
        bool allowed1 = engine.EmitChatMessage(1, "P", msg1);
        TestAssert(allowed1, "Ordinary chat message is not cancelled");

        std::string msg2 = "blockme";
        bool allowed2 = engine.EmitChatMessage(1, "P", msg2);
        TestAssert(!allowed2, "Listener returning false cancels the chat message");

        engine.Shutdown();
    }

    printf("=== ScriptEngine: command registration ===\n");
    {
        fs::remove_all(scriptsDir, ec);
        WriteScript(scriptsDir, "a_cmd.js", R"JS(
            kmp.registerCommand("ping", "Replies pong", function (args) {
                return "pong:" + args.join(",");
            });
        )JS");

        MockScriptHost host;
        ScriptEngine& engine = ScriptEngine::Get();
        engine.Initialize(&host, scriptsDir.string());

        std::string output;
        bool matched = engine.TryExecuteCommand("ping a b", output);
        TestAssert(matched, "TryExecuteCommand finds a script-registered command");
        TestAssert(output == "pong:a,b", "Command receives parsed args and returns a string reply");

        std::string unused;
        TestAssert(!engine.TryExecuteCommand("doesnotexist", unused),
                   "TryExecuteCommand returns false for unknown commands");

        engine.Shutdown();
    }

    fs::remove_all(scriptsDir, ec);

    printf("\n=== %d passed, %d failed ===\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
