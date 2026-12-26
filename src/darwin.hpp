#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

// Only the Intel engine in the pinned macOS distribution is supported.
// All foreign code runs in a disposable child. The desktop never loads it.
struct Import {
    uint32_t slot; int32_t addend;
    const char *library, *name;
};
struct Image {
    unsigned char *base = nullptr;
    explicit Image(const char *path);
    void initialize();
    template<class Function> auto at(size_t offset) const {
        return reinterpret_cast<Function *>(base + offset);
    }
};
void restrictEngine(const char *dict);
