#pragma once

#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>

namespace konodoki::voice_dialog {

inline void load_character_manifest_file(nlohmann::json &session,
                                         std::filesystem::path const &base_dir)
{
    auto dialog = session.find("dialog");
    if (dialog == session.end() || !dialog->is_object())
        return;
    auto file = dialog->find("character_manifest_file");
    if (file == dialog->end())
        return;
    if (!file->is_string() || file->get<std::string>().empty())
        throw std::runtime_error("dialog.character_manifest_file must be a nonempty path");
    if (dialog->contains("character_manifest"))
        throw std::runtime_error("use character_manifest_file or character_manifest, not both");

    auto path = std::filesystem::path(file->get<std::string>());
    if (path.is_relative())
        path = base_dir / path;
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
        throw std::runtime_error("failed to open character manifest file: " + path.string());
    std::string text((std::istreambuf_iterator<char>(stream)),
                      std::istreambuf_iterator<char>());
    if (stream.bad() || text.find_first_not_of(" \t\r\n") == std::string::npos)
        throw std::runtime_error("empty or unreadable character manifest file: " + path.string());
    dialog->erase("character_manifest_file");
    (*dialog)["character_manifest"] = std::move(text);
}

} // namespace konodoki::voice_dialog
