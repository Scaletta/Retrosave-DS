#pragma once

#include <string>

bool file_read(const std::string &path, std::string &data);

// Writes to "<path>.tmp" first and then replaces the file, so a failed write
// never leaves a half-written save behind.
bool file_write_safe(const std::string &path, const std::string &data);

bool file_stat(const std::string &path, long long &size, long long &mtime);

std::string path_basename(const std::string &path);
std::string path_join(const std::string &dir, const std::string &name);
