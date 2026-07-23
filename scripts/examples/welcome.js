// Example server script — demonstrates the three building blocks of
// KenshiMP.Script: events, actions, and commands. See
// docs/docs_serverside_scripting_reference.md for the full API.
//
// Copy or symlink this file (or your own) directly into the top-level
// scripts/ folder next to KenshiMP.Server.exe — files inside scripts/examples
// are not loaded automatically, only *.js directly under scripts/.

kmp.on("playerJoin", function (playerId, name) {
    kmp.broadcast("Welcome to the server, " + name + "! Type /roll to test your luck.");
    console.log("welcome.js: player " + name + " (#" + playerId + ") joined");
});

kmp.on("chatMessage", function (playerId, name, message) {
    // Returning false here would cancel the message instead of just logging it.
    if (message.indexOf("gg") !== -1) {
        console.log(name + " said gg");
    }
});

kmp.registerCommand("roll", "Roll a d20", function (args) {
    var roll = Math.floor(Math.random() * 20) + 1;
    return "You rolled a " + roll + "!";
});
