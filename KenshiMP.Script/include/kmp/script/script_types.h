#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kmp::script {

// Plain snapshot structs handed to scripts. Deliberately decoupled from
// KenshiMP.Common/KenshiMP.Server types (PlayerID/EntityID/Vec3/etc.) so
// KenshiMP.Script has no dependency on the rest of the codebase and can be
// unit-tested against a mock host without linking ENet, the protocol, or
// GameServer.

struct ScriptPlayerInfo {
    uint32_t    id = 0;
    std::string name;
    float       posX = 0.f, posY = 0.f, posZ = 0.f;
    uint32_t    ping = 0;
};

struct ScriptEntityInfo {
    uint32_t    id = 0;
    uint32_t    owner = 0;
    uint8_t     type = 0;
    float       posX = 0.f, posY = 0.f, posZ = 0.f;
    float       health = 0.f;
    bool        alive = true;
};

// Native actions a script can trigger, implemented by whatever embeds the
// engine (GameServer in production, a mock in KenshiMP.Script.Test).
class IScriptHost {
public:
    virtual ~IScriptHost() = default;

    virtual void Broadcast(const std::string& message) = 0;
    virtual bool SendToPlayer(uint32_t playerId, const std::string& message) = 0;
    virtual bool KickPlayer(uint32_t playerId, const std::string& reason) = 0;

    virtual std::vector<ScriptPlayerInfo> GetPlayers() = 0;
    virtual std::optional<ScriptPlayerInfo> GetPlayer(uint32_t playerId) = 0;
    virtual std::optional<ScriptEntityInfo> GetEntity(uint32_t entityId) = 0;

    virtual bool TeleportEntity(uint32_t entityId, float x, float y, float z) = 0;
    virtual bool GiveItem(uint32_t entityId, uint32_t itemTemplateId, uint32_t quantity) = 0;
};

} // namespace kmp::script
