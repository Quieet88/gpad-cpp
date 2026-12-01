#pragma once

#include <string>
#include <vector>

std::vector<std::string> list_event_devices();
std::string find_pad(const std::string& hint, bool verbose);
