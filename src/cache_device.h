#pragma once

#include <filesystem>

#include <rex/filesystem/file_system.h>

// The title's XAM mount task calls ObCreateSymbolicLink("cache:", "\Device\cache0"),
// so that device must exist before the game runs.
bool MountCacheDevice(rex::filesystem::IFileSystem& file_system, const std::filesystem::path& user_data_root);
