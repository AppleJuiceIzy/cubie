// Host shim: NVS as an in-memory map, saved to a file between simulated boots.
#pragma once
#include <map>
#include <string>
#include <vector>
#include <cstdint>
#include <cstring>
extern std::map<std::string, std::vector<uint8_t>> nvs;
struct Preferences {
  bool begin(const char *, bool) { return true; }
  size_t getBytesLength(const char *k) { auto i = nvs.find(k); return i == nvs.end() ? 0 : i->second.size(); }
  size_t getBytes(const char *k, void *b, size_t n) { auto &v = nvs[k]; memcpy(b, v.data(), std::min(n, v.size())); return v.size(); }
  size_t putBytes(const char *k, const void *b, size_t n) { nvs[k].assign((const uint8_t *)b, (const uint8_t *)b + n); return n; }
  uint32_t getUInt(const char *k, uint32_t d) { auto i = nvs.find(k); if (i == nvs.end()) return d; uint32_t v; memcpy(&v, i->second.data(), 4); return v; }
  size_t putUInt(const char *k, uint32_t v) { return putBytes(k, &v, 4); }
  bool remove(const char *k) { return nvs.erase(k) > 0; }
};
