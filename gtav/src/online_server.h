// gtav - the game's online services, answered inside the app (--xlive_local); see online_server.cpp.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace gtav::online::server {

struct Options {
  std::filesystem::path data;  // everything the server reads and writes is below this folder
  std::string secret;          // what the game's image holds its two keys in, 88 characters of Base64
  uint16_t port = 0;           // on 127.0.0.1; 0 = any free one
  bool packs = true;           // the add-on packs are installed: jobs keep the vehicles and things they ask for
};

// Answers on its own thread from now on. Returns the port, 0 when it could not start.
uint16_t Start(const Options& options);
// Finishes the request it is at and ends the thread.
void Stop();

}  // namespace gtav::online::server
