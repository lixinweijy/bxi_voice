#include "CharacterManifestFile.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <unistd.h>

int main()
{
    namespace fs = std::filesystem;
    using nlohmann::json;
    using konodoki::voice_dialog::load_character_manifest_file;
    const auto root = fs::temp_directory_path() /
        ("bxi-manifest-test-" + std::to_string(getpid()));
    fs::create_directories(root / "prompts");
    const std::string text = "我叫 seemun。\n保留原始换行。";
    std::ofstream(root / "prompts/persona.txt") << text;
    for (const auto &path : {std::string("prompts/persona.txt"),
                             (root / "prompts/persona.txt").string()}) {
        json session = {{"dialog", {{"character_manifest_file", path}, {"bot_name", "keep"}}}};
        load_character_manifest_file(session, root);
        assert(session["dialog"]["character_manifest"] == text);
        assert(session["dialog"]["bot_name"] == "keep");
        assert(!session["dialog"].contains("character_manifest_file"));
    }
    json inline_session = {{"dialog", {{"character_manifest", text}}}};
    const auto before = inline_session;
    load_character_manifest_file(inline_session, root);
    assert(inline_session == before);
    json absent = json::object();
    load_character_manifest_file(absent, root);
    assert(absent.empty());
    auto rejects = [&](json session) {
        bool rejected = false;
        try { load_character_manifest_file(session, root); }
        catch (std::runtime_error const &) { rejected = true; }
        assert(rejected);
    };
    rejects({{"dialog", {{"character_manifest_file", "missing.txt"}}}});
    rejects({{"dialog", {{"character_manifest_file", ""}}}});
    rejects({{"dialog", {{"character_manifest_file", 42}}}});
    rejects({{"dialog", {{"character_manifest_file", "prompts/persona.txt"},
                           {"character_manifest", "ambiguous"}}}});
    std::ofstream(root / "empty.txt") << " \n\t";
    rejects({{"dialog", {{"character_manifest_file", "empty.txt"}}}});
    fs::remove_all(root);
}
