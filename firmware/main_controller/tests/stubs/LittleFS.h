#pragma once
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct FakeSerial {
    void println(const char *) {}
    template<class... T> void printf(const char *, T...) {}
};
inline FakeSerial Serial;

class File {
    std::vector<uint8_t> *bytes = nullptr;
    bool *failWrite = nullptr;
public:
    File() = default;
    File(std::vector<uint8_t> *data, bool *failure): bytes(data), failWrite(failure) {}
    explicit operator bool() const { return bytes != nullptr; }
    size_t size() const { return bytes ? bytes->size() : 0; }
    size_t read(uint8_t *out, size_t n) {
        if (!bytes) return 0;
        n = std::min(n, bytes->size());
        memcpy(out, bytes->data(), n); return n;
    }
    size_t write(const uint8_t *data, size_t n) {
        if (!bytes) return 0;
        if (failWrite && *failWrite) n /= 2;
        bytes->assign(data, data+n); return n;
    }
    void close() { bytes = nullptr; }
};

struct FakeLittleFS {
    std::map<std::string, std::vector<uint8_t>> files;
    bool failWrite = false, failRename = false;
    bool begin(bool, const char *, int, const char *) { return true; }
    bool mkdir(const char *) { return true; }
    bool exists(const char *name) { return files.count(name) > 0; }
    File open(const char *name, const char *mode) {
        if (strcmp(mode,"w") == 0) { files[name].clear(); return File(&files[name], &failWrite); }
        auto it = files.find(name);
        return it == files.end() ? File() : File(&it->second, &failWrite);
    }
    bool rename(const char *from, const char *to) {
        if (failRename || !exists(from)) return false;
        files[to] = files[from]; files.erase(from); return true;
    }
};
inline FakeLittleFS LittleFS;
