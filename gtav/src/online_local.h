// gtav - GTA Online on this device alone (--xlive_local); see online_local.cpp.
#pragma once

#include <filesystem>

namespace gtav::online {

// Before anything is set up, where no launcher passes arguments (the phone): --xlive_local as soon as the online
// files are in place. `user`: the folder the game saves to.
void SwitchOnIfInstalled(const std::filesystem::path& user);
// After the image is loaded: the service address strings (only with --xlive_local).
void ApplyImagePatches();
// Before the game starts: the downloads it has kept (only with --xlive_local).
void ForgetDownloads(const std::filesystem::path& cache);
// Before the game starts: the app's own online services (only with --xlive_local, and when
// --xlive_local_http_port does not name a server outside). `user`: the folder the game saves to.
void StartServer(const std::filesystem::path& user);
void StopServer();

}  // namespace gtav::online
