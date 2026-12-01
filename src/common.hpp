#pragma once

#include <libevdev/libevdev.h>

#include <string>
#include <unordered_map>

std::string trim(const std::string& s);
std::string lower(std::string s);

struct Stick {
    double strength = 0.0;
    double dx = 0.0;
    double dy = 0.0;
};

Stick stick_vector(double x, double y, double deadzone, double curve);
double norm_axis(const input_absinfo* ai, int value);

const std::unordered_map<std::string, int>& key_map();
const std::unordered_map<std::string, int>& pad_map();
const std::unordered_map<int, std::string>& pad_code_names();
