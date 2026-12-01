#pragma once

#include <string>

#include "config.hpp"

int run_daemon(Config cfg, bool verbose, const std::string& device_override,
               const std::string& cfg_path);
