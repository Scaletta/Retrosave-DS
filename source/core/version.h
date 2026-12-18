// Compares app versions such as "v0.5.0-beta" and "0.6.0" (semver rules:
// numbers first, then a release sorts above its pre-releases).
#pragma once

#include <string>

// <0 if a is older than b, 0 if the same, >0 if a is newer.
int version_compare(const std::string &a, const std::string &b);
