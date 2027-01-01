// Copyright (C) 2026 Sacrappy

// HeyListen native engine: a write overlay over guest memory for kernels that must answer reads from their own earlier writes (the record copy with a dirty
// mask of the rescue units: every byte written is "dirty" and read back from the copy; nothing is stored until the kernel has decided to answer). Reads and
// writes touching the function's own stack frame ([sp - frame, sp), 0x100 bytes unless the kernel says more) are refused (the kernel does not write that frame, and the guest's reads of it would see
// its own saved registers): `ok()` goes false and the kernel declines.
#ifndef HL_APP_OVERLAY_H
#define HL_APP_OVERLAY_H

#include <cstdint>
#include <map>

namespace hl::app {

class Overlay {
public:
    using ReadFn = int (*)(void* ctx, uint64_t addr, void* out, uint64_t n);
    Overlay(ReadFn read, void* ctx, uint64_t sp, uint64_t frame = 0x100) : read_(read), ctx_(ctx), lo_(sp - frame), hi_(sp) {}
    bool bad = false, frame = false;

    template <class T> T rd(uint64_t a) {
        T v{};
        if (touches_frame(a, sizeof(T))) { frame = true; return v; }
        if (!read_(ctx_, a, &v, sizeof v)) { bad = true; return T{}; }
        if (!ov_.empty()) {
            uint8_t* p = reinterpret_cast<uint8_t*>(&v);
            for (size_t i = 0; i < sizeof(T); i++) {
                const auto it = ov_.find(a + i);
                if (it != ov_.end()) p[i] = it->second;
            }
        }
        return v;
    }
    template <class T> void wr(uint64_t a, T v) {
        if (touches_frame(a, sizeof(T))) { frame = true; return; }
        const uint8_t* p = reinterpret_cast<const uint8_t*>(&v);
        for (size_t i = 0; i < sizeof(T); i++) ov_[a + i] = p[i];
    }
    bool ok() const { return !bad && !frame; }
    // the written bytes as runs of at most sixteen contiguous bytes (Run: addr, len, bytes[16]); false when they do not fit
    template <class Run> bool runs(Run* out, uint32_t& n, uint32_t cap) const {
        n = 0;
        auto it = ov_.begin();
        while (it != ov_.end()) {
            if (n >= cap) return false;
            Run& r = out[n++];
            r.addr = it->first; r.len = 0;
            uint64_t next = it->first;
            while (it != ov_.end() && it->first == next && r.len < 16) { r.bytes[r.len++] = it->second; ++next; ++it; }
        }
        return true;
    }

private:
    bool touches_frame(uint64_t a, uint64_t n) const { return a < hi_ && a + n > lo_; }
    ReadFn read_;
    void* ctx_;
    uint64_t lo_, hi_;
    std::map<uint64_t, uint8_t> ov_;
};

}   // namespace hl::app

#endif
