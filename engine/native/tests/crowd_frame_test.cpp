// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the crowd probe's frame (hl/math/CrowdFrame.h, the game's function at 0x820e2350) with no game. The oracle is a
// small interpreter of the guest's instructions (about sixty AArch64 / NEON instruction forms, each written from the Arm architecture's
// description of it, with plain float operations): it runs the DISASSEMBLY TEXT of 0x820e2350 and of its two callees 0x820e2520 and
// 0x820e1ae0, read at run time from the directory named by HL_B2P18_ASM (files 820e2350.s, 820e2520.s, 820e1ae0.s, lines "820e2350:
// fmul v2.4s, v1.4s, v0.4s"; made with Ghidra or any disassembler; nothing of the game is in this repository). Without the files the test
// runs only the checks that need no oracle (a decline, the degenerate segment) and says so.
//
// With the oracle: random calls shaped to reach every decision (the degenerate segment, the far point that returns 0, the zero axis, the
// large radius that calls the probe), each one run twice: the translated function (interpreted, its callees too), and the native frame
// (hl::math::crowd_frame) with the host's writes and the kernel the frame names (interpreted). The result and the whole guest data region
// must agree byte for byte. The instructions of 0x820e2350 that no run executed are listed (the test fails if any).
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "hl/math/CrowdFrame.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::math;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

uint64_t rng_state = 0x243f6a8885a308d3ull;
uint32_t rnd() {
    rng_state = rng_state * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(rng_state >> 33);
}
float frnd(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffffff) / 16777216.0f); }

// ---------------------------------------------------------------- the interpreter
struct Region { uint64_t base; std::vector<uint8_t> d; };
struct Insn { std::string mn; std::vector<std::string> ops; };

struct Arr { int n, esz; };   // lanes, bytes per lane

struct Cpu {
    uint64_t x[33] = {};   // 31 is sp, 32 the zero register
    uint8_t v[32][16] = {};
    bool N = false, Z = false, C = false, V = false;
    uint32_t fpsr = 0;
    std::vector<Region>* mem = nullptr;
    const std::map<uint64_t, Insn>* code = nullptr;
    std::set<uint64_t>* seen = nullptr;
    long steps = 0;

    uint8_t* at(uint64_t a, size_t n) {
        for (Region& r : *mem)
            if (a >= r.base && a + n <= r.base + r.d.size()) return r.d.data() + (a - r.base);
        std::fprintf(stderr, "interpreter: access %llx outside the regions\n", (unsigned long long)a);
        std::exit(2);
    }

    // ---- operand parsing
    static std::string trim(const std::string& s) {
        size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
        return a == std::string::npos ? "" : s.substr(a, b - a + 1);
    }
    static int64_t imm(const std::string& s) {
        CHECK(s[0] == '#');
        return (int64_t)std::strtoll(s.c_str() + 1, nullptr, 0);
    }
    static bool is_imm(const std::string& s) { return !s.empty() && s[0] == '#'; }
    static int regno(const std::string& s) {
        if (s == "sp") return 31;
        if (s == "xzr" || s == "wzr") return 32;
        return std::atoi(s.c_str() + 1);
    }
    uint64_t getx(const std::string& s) {
        const int r = regno(s);
        if (r == 32) return 0;
        return s[0] == 'w' ? (x[r] & 0xffffffffull) : x[r];
    }
    void setx(const std::string& s, uint64_t val) {
        const int r = regno(s);
        if (r == 32) return;
        x[r] = s[0] == 'w' ? (val & 0xffffffffull) : val;
    }
    static Arr arr(const std::string& s) {   // "v22.2s"
        const size_t dot = s.find('.');
        CHECK(dot != std::string::npos);
        const std::string a = s.substr(dot + 1);
        if (a == "2s") return {2, 4};
        if (a == "4s") return {4, 4};
        if (a == "8b") return {8, 1};
        if (a == "16b") return {16, 1};
        if (a == "8h") return {8, 2};
        if (a == "2d") return {2, 8};
        std::fprintf(stderr, "arrangement %s\n", a.c_str());
        std::exit(2);
    }
    static int vno(const std::string& s) { return std::atoi(s.c_str() + 1); }
    float getf(int r, int lane) const { float f; std::memcpy(&f, &v[r][4 * lane], 4); return f; }
    void setf(uint8_t* o, int lane, float f) { std::memcpy(o + 4 * lane, &f, 4); }
    uint32_t getu(int r, int lane) const { uint32_t u; std::memcpy(&u, &v[r][4 * lane], 4); return u; }
    // the destination: write the lanes of an arrangement, zero the rest of the register when the arrangement is 64-bit
    void put(const std::string& dst, const uint8_t* res16) {
        const int r = vno(dst);
        const Arr a = arr(dst);
        const int bytes = a.n * a.esz;
        std::memset(v[r], 0, 16);
        std::memcpy(v[r], res16, bytes);
    }
    // an element operand "v2.s[2]": register, byte offset, size
    void elem(const std::string& s, int& r, int& off, int& sz) {
        r = vno(s);
        const size_t dot = s.find('.');
        const char k = s[dot + 1];
        sz = k == 's' ? 4 : k == 'd' ? 8 : 4;
        const int idx = std::atoi(s.c_str() + s.find('[') + 1);
        off = idx * sz;
    }
    uint64_t addr(const std::string& m) {   // "[x5, #0x40]" "[x9, x11]" "[x10, x8, lsl #3]" "[x1]"
        std::string in = m.substr(1, m.size() - 2);
        std::vector<std::string> p;
        std::stringstream ss(in);
        std::string t;
        while (std::getline(ss, t, ',')) p.push_back(trim(t));
        uint64_t a = getx(p[0]);
        if (p.size() == 2) a += is_imm(p[1]) ? (uint64_t)imm(p[1]) : getx(p[1]);
        if (p.size() == 3) {
            const int sh = (int)std::atoi(p[2].c_str() + p[2].find('#') + 1);
            a += getx(p[1]) << sh;
        }
        return a;
    }
    static void split(const std::string& s, std::vector<std::string>& out) {
        int depth = 0;
        std::string cur;
        for (char c : s) {
            if (c == '[' || c == '{') depth++;
            if (c == ']' || c == '}') depth--;
            if (c == ',' && depth == 0) { out.push_back(trim(cur)); cur.clear(); }
            else cur += c;
        }
        if (!trim(cur).empty()) out.push_back(trim(cur));
    }
    int qsize(const std::string& r) const { return r[0] == 'q' ? 16 : (r[0] == 'd' || r[0] == 'x') ? 8 : 4; }
    void fcmp_flags(float a, float b) {
        if (std::isnan(a) || std::isnan(b)) { N = false; Z = false; C = true; V = true; fpsr |= 1; }
        else if (a == b) { N = false; Z = true; C = true; V = false; }
        else if (a < b) { N = true; Z = false; C = false; V = false; }
        else { N = false; Z = false; C = true; V = false; }
    }
    bool cond(const std::string& c) const {
        if (c == "eq") return Z;
        if (c == "ne") return !Z;
        if (c == "mi") return N;
        if (c == "pl") return !N;
        if (c == "gt") return !Z && N == V;
        std::fprintf(stderr, "condition %s\n", c.c_str());
        std::exit(2);
    }
    static float fmaxf_arm(float a, float b) {
        if (a == 0.0f && b == 0.0f) { uint32_t x, y; std::memcpy(&x, &a, 4); std::memcpy(&y, &b, 4); x &= y; float r; std::memcpy(&r, &x, 4); return r; }
        return a > b ? a : b;
    }
    static float fminf_arm(float a, float b) {
        if (a == 0.0f && b == 0.0f) { uint32_t x, y; std::memcpy(&x, &a, 4); std::memcpy(&y, &b, 4); x |= y; float r; std::memcpy(&r, &x, 4); return r; }
        return a < b ? a : b;
    }

    // run the function at pc until its return
    void exec(uint64_t pc) {
        for (;;) {
            const auto it = code->find(pc);
            if (it == code->end()) { std::fprintf(stderr, "interpreter: no instruction at %llx\n", (unsigned long long)pc); std::exit(2); }
            if (seen) seen->insert(pc);
            if (++steps > 20000000) { std::fprintf(stderr, "interpreter: runaway\n"); std::exit(2); }
            const Insn& I = it->second;
            const std::string& m = I.mn;
            const std::vector<std::string>& o = I.ops;
            uint64_t next = pc + 4;
            if (m == "pacibsp") {
            } else if (m == "ret" || m == "retab") {
                return;
            } else if (m == "bl") {
                x[30] = pc + 4;
                exec((uint64_t)imm(o[0]));
            } else if (m == "b") {
                next = (uint64_t)imm(o[0]);
            } else if (m.rfind("b.", 0) == 0) {
                if (cond(m.substr(2))) next = (uint64_t)imm(o[0]);
            } else if (m == "tbz") {
                if (!((getx(o[0]) >> imm(o[1])) & 1)) next = (uint64_t)imm(o[2]);
            } else if (m == "adrp") {
                setx(o[0], (uint64_t)imm(o[1]));
            } else if (m == "add" || m == "sub") {
                const uint64_t a = getx(o[1]);
                uint64_t b;
                if (is_imm(o[2])) b = (uint64_t)imm(o[2]);
                else { b = getx(o[2]); if (o.size() > 3) b <<= std::atoi(o[3].c_str() + o[3].find('#') + 1); }
                setx(o[0], m == "add" ? a + b : a - b);
            } else if (m == "lsl") {
                setx(o[0], getx(o[1]) << imm(o[2]));
            } else if (m == "cmp") {
                const uint64_t a = getx(o[0]), b = (uint64_t)imm(o[1]);
                Z = a == b; N = (int64_t)(a - b) < 0; C = a >= b; V = false;
            } else if (m == "tst") {
                Z = (getx(o[0]) & (uint64_t)imm(o[1])) == 0;
                N = false; C = false; V = false;
            } else if (m == "cset") {
                setx(o[0], cond(o[1]) ? 1 : 0);
            } else if (m == "movk") {
                const int sh = (int)std::atoi(o[2].c_str() + o[2].find('#') + 1);
                const uint64_t keep = getx(o[0]) & ~(0xffffull << sh);
                setx(o[0], keep | ((uint64_t)imm(o[1]) << sh));
            } else if (m == "mov") {
                if (o[0][0] == 'v' && o[0].find('[') != std::string::npos) {   // element insert
                    int rd, od, sd, rs, os, ss;
                    elem(o[0], rd, od, sd);
                    elem(o[1], rs, os, ss);
                    uint8_t tmp[8];
                    std::memcpy(tmp, v[rs] + os, sd);
                    std::memcpy(v[rd] + od, tmp, sd);
                } else if (o[0][0] == 'v') {   // ORR alias: the whole register
                    uint8_t tmp[16];
                    std::memcpy(tmp, v[vno(o[1])], 16);
                    std::memcpy(v[vno(o[0])], tmp, 16);
                } else if (is_imm(o[1])) {
                    setx(o[0], (uint64_t)imm(o[1]));
                } else {
                    setx(o[0], getx(o[1]));
                }
            } else if (m == "and" && o[0][0] != 'v') {
                setx(o[0], getx(o[1]) & (is_imm(o[2]) ? (uint64_t)imm(o[2]) : getx(o[2])));
            } else if (m == "fmov" && is_imm(o[1])) {
                const Arr a = arr(o[0]);
                uint8_t res[16] = {};
                const float f = std::strtof(o[1].c_str() + 1, nullptr);
                for (int i = 0; i < a.n; i++) setf(res, i, f);
                put(o[0], res);
            } else if (m == "fmov") {
                if (o[0][0] == 'w') {
                    setx(o[0], getu(vno(o[1]), 0));
                } else {   // fmov s20, w8
                    const int r = vno(o[0]);
                    std::memset(v[r], 0, 16);
                    const uint32_t w = (uint32_t)getx(o[1]);
                    std::memcpy(v[r], &w, 4);
                }
            } else if (m == "fcmp") {
                const float a = getf(vno(o[0]), 0);
                const float b = is_imm(o[1]) ? 0.0f : getf(vno(o[1]), 0);
                fcmp_flags(a, b);
            } else if (m == "ldr" || m == "str") {
                const int sz = qsize(o[0]);
                const uint64_t a = addr(o[1]);
                if (o[0][0] == 'x') {
                    if (m == "ldr") std::memcpy(&x[regno(o[0])], at(a, 8), 8);
                    else { uint64_t t = getx(o[0]); std::memcpy(at(a, 8), &t, 8); }
                } else {
                    const int r = vno(o[0]);
                    if (m == "ldr") { std::memset(v[r], 0, 16); std::memcpy(v[r], at(a, sz), sz); }
                    else std::memcpy(at(a, sz), v[r], sz);
                }
            } else if (m == "ldp" || m == "stp") {
                const int sz = qsize(o[0]);
                const uint64_t a = addr(o[2]);
                for (int k = 0; k < 2; k++) {
                    const std::string& rn = o[k];
                    uint8_t* p = at(a + k * sz, sz);
                    if (rn[0] == 'x') {
                        if (m == "ldp") { uint64_t t; std::memcpy(&t, p, 8); setx(rn, t); }
                        else { uint64_t t = getx(rn); std::memcpy(p, &t, 8); }
                    } else {
                        const int r = vno(rn);
                        if (m == "ldp") { std::memset(v[r], 0, 16); std::memcpy(v[r], p, sz); }
                        else std::memcpy(p, v[r], sz);
                    }
                }
            } else if (m == "ld1r") {
                std::string reg = o[0].substr(1, o[0].size() - 2);   // "{v17.2d}"
                const uint64_t a = addr(o[1]);
                uint8_t t[8];
                std::memcpy(t, at(a, 8), 8);
                std::memcpy(v[vno(reg)], t, 8);
                std::memcpy(v[vno(reg)] + 8, t, 8);
            } else if (m == "movi") {
                if (o[0][0] == 'd') std::memset(v[vno(o[0])], 0, 16);
                else { CHECK(imm(o[1]) == 0); std::memset(v[vno(o[0])], 0, 16); }
            } else if (m == "dup") {
                uint8_t res[16] = {};
                const Arr a = arr(o[0]);
                uint32_t val;
                if (o[1][0] == 'w') val = (uint32_t)getx(o[1]);
                else { int r, off, sz; elem(o[1], r, off, sz); std::memcpy(&val, v[r] + off, 4); }
                for (int i = 0; i < a.n; i++) std::memcpy(res + 4 * i, &val, 4);
                put(o[0], res);
            } else if (m == "ext") {
                uint8_t a[16], b[16], res[32], out[16];
                std::memcpy(a, v[vno(o[1])], 16);
                std::memcpy(b, v[vno(o[2])], 16);
                std::memcpy(res, a, 16);
                std::memcpy(res + 16, b, 16);
                std::memcpy(out, res + imm(o[3]), 16);
                put(o[0], out);
            } else if (m == "zip1" || m == "zip2") {
                const Arr a = arr(o[0]);
                uint8_t res[16] = {}, n[16], mm[16];
                std::memcpy(n, v[vno(o[1])], 16);
                std::memcpy(mm, v[vno(o[2])], 16);
                const int half = a.n / 2, base = m == "zip1" ? 0 : half;
                for (int i = 0; i < half; i++) {
                    std::memcpy(res + (2 * i) * a.esz, n + (base + i) * a.esz, a.esz);
                    std::memcpy(res + (2 * i + 1) * a.esz, mm + (base + i) * a.esz, a.esz);
                }
                put(o[0], res);
            } else if (m == "ucvtf") {
                uint8_t res[16] = {};
                const Arr a = arr(o[0]);
                for (int i = 0; i < a.n; i++) setf(res, i, (float)getu(vno(o[1]), i));
                put(o[0], res);
            } else if (m == "and" || m == "bic" || m == "bsl" || m == "bit" || m == "bif" || m == "mvn") {
                uint8_t d[16], n[16], mm[16], res[16];
                std::memcpy(d, v[vno(o[0])], 16);
                std::memcpy(n, v[vno(o[1])], 16);
                if (m != "mvn") std::memcpy(mm, v[vno(o[2])], 16);
                for (int i = 0; i < 16; i++) {
                    if (m == "and") res[i] = n[i] & mm[i];
                    else if (m == "bic") res[i] = n[i] & ~mm[i];
                    else if (m == "mvn") res[i] = ~n[i];
                    else if (m == "bsl") res[i] = (d[i] & n[i]) | (~d[i] & mm[i]);
                    else if (m == "bit") res[i] = (d[i] & ~mm[i]) | (n[i] & mm[i]);
                    else res[i] = (d[i] & mm[i]) | (n[i] & ~mm[i]);
                }
                put(o[0], res);
            } else if (m == "cmeq" && is_imm(o[2])) {
                uint8_t res[16] = {};
                const Arr a = arr(o[0]);
                for (int i = 0; i < a.n; i++) {
                    const uint32_t u = getu(vno(o[1]), i), mk = u == 0 ? 0xffffffffu : 0;
                    std::memcpy(res + 4 * i, &mk, 4);
                }
                put(o[0], res);
            } else if ((m == "fadd" || m == "fsub" || m == "fmul" || m == "fmaxnm" || m == "fminnm") && o[0].find('.') == std::string::npos) {
                const float p = getf(vno(o[1]), 0), q = getf(vno(o[2]), 0);
                const float r = m == "fadd" ? p + q : m == "fsub" ? p - q : m == "fmul" ? p * q : m == "fmaxnm" ? fmaxf_arm(p, q) : fminf_arm(p, q);
                const int d = vno(o[0]);
                std::memset(v[d], 0, 16);
                setf(v[d], 0, r);
            } else if (m == "fadd" || m == "fsub" || m == "fmul" || m == "fdiv" || m == "fmax" || m == "fabd" || m == "fminnm") {
                uint8_t res[16] = {};
                const Arr a = arr(o[0]);
                for (int i = 0; i < a.n; i++) {
                    const float p = getf(vno(o[1]), i), q = getf(vno(o[2]), i);
                    float r;
                    if (m == "fadd") r = p + q;
                    else if (m == "fsub") r = p - q;
                    else if (m == "fmul") r = p * q;
                    else if (m == "fmax") r = fmaxf_arm(p, q);
                    else if (m == "fminnm") r = fminf_arm(p, q);
                    else if (m == "fabd") r = std::fabs(p - q);
                    else {
                        if (q == 0.0f) fpsr |= (p == 0.0f || std::isnan(p)) ? 1u : 2u;
                        r = p / q;
                    }
                    setf(res, i, r);
                }
                put(o[0], res);
            } else if (m == "faddp") {
                uint8_t res[16] = {};
                setf(res, 0, getf(vno(o[1]), 0) + getf(vno(o[1]), 1));
                setf(res, 1, getf(vno(o[2]), 0) + getf(vno(o[2]), 1));
                put(o[0], res);
            } else if (m == "fsqrt" || m == "fneg") {
                uint8_t res[16] = {};
                const Arr a = arr(o[0]);
                for (int i = 0; i < a.n; i++) {
                    const float p = getf(vno(o[1]), i);
                    float r;
                    if (m == "fsqrt") { if (p < 0.0f) fpsr |= 1; r = std::sqrt(p); }
                    else { const uint32_t u = getu(vno(o[1]), i) ^ 0x80000000u; std::memcpy(&r, &u, 4); }
                    setf(res, i, r);
                }
                put(o[0], res);
            } else if (m == "fcmgt" || m == "fcmlt" || m == "fcmle" || m == "fcmeq") {
                uint8_t res[16] = {};
                const Arr a = arr(o[0]);
                for (int i = 0; i < a.n; i++) {
                    const float p = getf(vno(o[1]), i), q = is_imm(o[2]) ? 0.0f : getf(vno(o[2]), i);
                    bool t;
                    if (m == "fcmgt") t = p > q;
                    else if (m == "fcmlt") t = p < q;   // the zero form only
                    else if (m == "fcmle") t = p <= q;   // the zero form only
                    else t = p == q;
                    const uint32_t mk = t ? 0xffffffffu : 0;
                    std::memcpy(res + 4 * i, &mk, 4);
                }
                put(o[0], res);
            } else {
                std::fprintf(stderr, "interpreter: unknown instruction %s at %llx\n", m.c_str(), (unsigned long long)pc);
                std::exit(2);
            }
            pc = next;
        }
    }
};

bool load_code(const std::string& dir, const char* file, std::map<uint64_t, Insn>& code) {
    std::ifstream f(dir + "/" + file);
    if (!f) return false;
    std::string line;
    while (std::getline(f, line)) {
        const size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        const uint64_t a = std::strtoull(line.substr(0, colon).c_str(), nullptr, 16);
        std::string rest = Cpu::trim(line.substr(colon + 1));
        const size_t sp = rest.find(' ');
        Insn in;
        in.mn = sp == std::string::npos ? rest : rest.substr(0, sp);
        if (sp != std::string::npos) Cpu::split(rest.substr(sp + 1), in.ops);
        if (in.mn == "ldur") in.mn = "ldr";
        if (in.mn == "stur") in.mn = "str";
        code[a] = in;
    }
    return !code.empty();
}

// ---------------------------------------------------------------- the data of one call
// The guest's layout for the test: the point block (x0: P at +0x30, the floats at +0x60 and +0xa0), the capsule (x1: A, B at +0x10), the axis
// (x2), the amplitude pair (x3), the record (x4), the rows' pointer's pointer (x5), the accumulator (x7).
constexpr uint64_t HEAP = 0x10000000ull, CONSTS_PAGE = 0x84ca4000ull, STACK = 0x7ffe0000ull;
enum : uint64_t { BLK_ = 0x000, CAP_ = 0x100, AX_ = 0x200, E3_ = 0x240, REC_ = 0x260, TP_ = 0x2c0, OUT_ = 0x300, TBL_ = 0x320, ROWS_ = 0x500, HEAP_SIZE = 0x800 };

struct Call {
    std::vector<Region> mem;
    Call() {
        mem.push_back({HEAP, std::vector<uint8_t>(HEAP_SIZE)});
        mem.push_back({CONSTS_PAGE, std::vector<uint8_t>(0x1000)});
        mem.push_back({STACK, std::vector<uint8_t>(0x10000)});
    }
    uint8_t* h(uint64_t off) { return mem[0].d.data() + off; }
    uint8_t* at(uint64_t a) {
        for (Region& r : mem)
            if (a >= r.base && a < r.base + r.d.size()) return r.d.data() + (a - r.base);
        std::fprintf(stderr, "test: address %llx outside the regions\n", (unsigned long long)a);
        std::exit(2);
    }
};

void put_f(uint8_t* p, std::initializer_list<float> l) {
    for (float f : l) { std::memcpy(p, &f, 4); p += 4; }
}

// random inputs; `kind` shapes them toward a variant
void make(Call& k, int kind) {
    std::memset(k.mem[0].d.data(), 0, HEAP_SIZE);
    auto vec = [&](uint64_t off, float lo, float hi) { put_f(k.h(off), {frnd(lo, hi), frnd(lo, hi), frnd(lo, hi), frnd(lo, hi)}); };
    vec(BLK_ + 0x30, -3, 3);                                   // P
    put_f(k.h(BLK_ + 0x60), {frnd(0.0f, 2.0f)});               // k60
    put_f(k.h(BLK_ + 0xa0), {frnd(-2.0f, 2.0f)});              // ka
    vec(CAP_, -3, 3);                                          // A
    vec(CAP_ + 0x10, -3, 3);                                   // B
    put_f(k.h(CAP_ + 0xc), {frnd(-0.5f, 2.0f)});               // A's radius lane
    vec(AX_, -1.5f, 1.5f);                                     // V
    put_f(k.h(E3_), {frnd(0.1f, 2.0f), frnd(0.1f, 2.0f)});     // amplitude pair
    const uint64_t tbl = HEAP + TBL_, rows = HEAP + ROWS_;
    std::memcpy(k.h(REC_), &tbl, 8);                           // the record: the byte table's pointer
    vec(REC_ + 0x10, -1, 1);
    vec(REC_ + 0x20, -1, 1);
    vec(REC_ + 0x30, -2, 2);
    vec(REC_ + 0x40, -2, 2);
    put_f(k.h(REC_ + 0x50), {frnd(0.3f, 3.0f), frnd(0.3f, 3.0f)});
    std::memcpy(k.h(TP_), &rows, 8);
    for (int i = 0; i < 8 + 256; i++) k.h(TBL_)[i] = (uint8_t)rnd();
    for (int i = 0; i < 32; i++) put_f(k.h(ROWS_ + 16 * i), {frnd(0.0f, 5.0f), frnd(0.0f, 5.0f), frnd(0.0f, 5.0f), frnd(0.0f, 5.0f)});
    put_f(k.h(OUT_), {frnd(-1, 1), frnd(-1, 1), frnd(-1, 1), frnd(-1, 1)});
    if (kind == 1) {   // degenerate: B equals A in the first three lanes (the guest's segment kernel, zero second point)
        std::memcpy(k.h(CAP_ + 0x10), k.h(CAP_), 12);
    }
    if (kind == 2) {   // a point far from a thin capsule: the guest returns 0 at once, often
        put_f(k.h(BLK_ + 0xa0), {frnd(-3.0f, -2.5f)});
        vec(BLK_ + 0x30, 4, 9);
    }
    if (kind == 3) {   // zero axis: the projections are the points themselves
        put_f(k.h(AX_), {0, 0, 0, 0});
    }
    if (kind == 4) {   // a larger radius: the probe path with the point inside
        put_f(k.h(BLK_ + 0x60), {frnd(1.0f, 4.0f)});
        put_f(k.h(BLK_ + 0xa0), {frnd(1.0f, 4.0f)});
    }
    // the constants block (K at +0x40, ONE at +0x60, KK at +0x1e0) in the constants page, which +0x680 points to
    uint8_t* pg = k.mem[1].d.data();
    const uint64_t blk2 = CONSTS_PAGE + 0x800;
    std::memcpy(pg + 0x680, &blk2, 8);
    put_f(pg + 0x800 + 0x40, {frnd(-0.6f, 0.0f), frnd(-0.6f, 0.0f), frnd(-0.6f, 0.0f), frnd(-0.6f, 0.0f)});
    put_f(pg + 0x800 + 0x60, {1.0f, 1.0f, 1.0f, 1.0f});
    put_f(pg + 0x800 + 0x1e0, {frnd(0.002f, 0.02f), frnd(0.002f, 0.02f)});
}

// the guest frame's base in the emulated run: the translation's entry sp (the stack region's top), then the frame of 0x70 bytes below it
constexpr uint64_t ENTRY_SP = STACK + 0x8000;
constexpr uint64_t RET_MARK = 0xdead0000ull;

// the same frame the host writes (engine/host/hl_b2p18.c), then the translated kernel the guest calls, run by the interpreter
void host_plan(Call& k, const hl::math::CrowdFrameOut& o, Cpu& cpu) {
    const uint64_t sp = ENTRY_SP - 0x70;
    const uint64_t p_g = sp + 0x40, a_g = sp + 0x20, b_g = sp + 0x30;
    std::memcpy(k.at(p_g), o.point, 16);
    std::memcpy(k.at(a_g), o.a, 16);
    std::memcpy(k.at(b_g), o.b, 16);
    cpu.x[31] = sp;
    cpu.x[30] = RET_MARK;
    if (o.kind == hl::math::CrowdFrameKind::probe) {
        std::memcpy(k.at(sp + 0x50), o.radius, 8);
        const uint64_t out = HEAP + OUT_;
        std::memcpy(k.at(sp), &out, 8);
        cpu.x[0] = p_g; cpu.x[1] = b_g; cpu.x[2] = a_g; cpu.x[3] = sp + 0x50;
        cpu.x[4] = HEAP + E3_; cpu.x[5] = HEAP + REC_; cpu.x[6] = HEAP + TP_; cpu.x[7] = HEAP + OUT_;
        cpu.exec(0x820e2520ull);
    } else {
        const float zero[4] = {0, 0, 0, 0};
        std::memcpy(k.at(sp + 0x10), o.b, 16);
        std::memcpy(k.at(sp + 0x50), zero, 16);
        cpu.x[0] = p_g; cpu.x[1] = sp + 0x10; cpu.x[2] = sp + 0x50;
        cpu.x[3] = HEAP + E3_; cpu.x[4] = HEAP + REC_; cpu.x[5] = HEAP + TP_; cpu.x[6] = HEAP + TP_; cpu.x[7] = HEAP + OUT_;
        cpu.exec(0x820e1ae0ull);
    }
    cpu.x[0] &= 1;
}

}   // namespace

int main() {
    const char* dir_env = std::getenv("HL_B2P18_ASM");
    const std::string dir = dir_env && dir_env[0] ? dir_env : "";
    std::map<uint64_t, Insn> code;
    const bool have = !dir.empty() && load_code(dir, "820e2350.s", code) && load_code(dir, "820e2520.s", code) && load_code(dir, "820e1ae0.s", code);

    // ---- checks without the oracle
    {
        float P[4] = {0.5f, -1.0f, 2.0f, 1.0f}, V[4] = {0.25f, 0.5f, -0.75f, 0.0f}, A[4] = {1.0f, 0.0f, 0.0f, 0.5f}, B[4] = {-1.0f, 2.0f, 0.5f, 0.5f};
        alignas(16) float pa[4], va[4], aa[4], ba[4];
        std::memcpy(pa, P, 16); std::memcpy(va, V, 16); std::memcpy(aa, A, 16); std::memcpy(ba, B, 16);
        hl::math::CrowdFrameIn in{};
        in.point = (const uint8_t*)pa; in.axis = (const uint8_t*)va; in.a = (const uint8_t*)aa; in.b = (const uint8_t*)ba;
        in.k_radius = 0.25f; in.k_limit = 0.5f;
        hl::math::CrowdFrameOut o{};
        CHECK(hl::math::crowd_frame(in, o) == 0);
        // a NaN in the point: given up
        pa[1] = std::nanf("");
        CHECK(hl::math::crowd_frame(in, o) == 1);
        pa[1] = -1.0f;
        // a subnormal in the axis: given up
        va[2] = std::bit_cast<float>(1u);
        CHECK(hl::math::crowd_frame(in, o) == 1);
        va[2] = -0.75f;
        // the degenerate segment: B = A in lanes 0..2 gives the segment kernel
        std::memcpy(ba, aa, 12);
        CHECK(hl::math::crowd_frame(in, o) == 0 && o.kind == hl::math::CrowdFrameKind::segment);
    }
    if (!have) {
        std::printf("crowd_frame_test: no disassembly in HL_B2P18_ASM: only the oracle-free checks ran\n");
        return 0;
    }

    std::set<uint64_t> seen;
    long answered = 0, declined = 0, total = 0, kinds[3] = {};
    const int N = 60000;
    for (int it = 0; it < N; it++) {
        const int kind = it % 6;   // 0 random, 1 degenerate, 2 far, 3 zero axis, 4 big radius, 5 random
        Call base;
        make(base, kind == 0 || kind == 5 ? 0 : kind);
        // the translation: the guest's function with its callees, interpreted
        Call o_run = base;
        Cpu oc;
        oc.mem = &o_run.mem;
        oc.code = &code;
        std::set<uint64_t> cs;
        oc.seen = &cs;
        oc.x[31] = ENTRY_SP;
        oc.x[30] = RET_MARK;
        oc.x[0] = HEAP + BLK_;
        oc.x[1] = HEAP + CAP_;
        oc.x[2] = HEAP + AX_;
        oc.x[3] = HEAP + E3_;
        oc.x[4] = HEAP + REC_;
        oc.x[5] = HEAP + TP_;
        oc.x[6] = 0;
        oc.x[7] = HEAP + OUT_;
        oc.exec(0x820e2350ull);
        seen.insert(cs.begin(), cs.end());
        const uint32_t w_oracle = (uint32_t)oc.x[0];
        total++;
        // the native's frame and the kernels run by the interpreter on the native's plan
        Call n_run = base;
        hl::math::CrowdFrameIn in{};
        in.point = n_run.h(BLK_ + 0x30);
        in.axis = n_run.h(AX_);
        in.a = n_run.h(CAP_);
        in.b = n_run.h(CAP_ + 0x10);
        std::memcpy(&in.k_radius, n_run.h(BLK_ + 0xa0), 4);
        std::memcpy(&in.k_limit, n_run.h(BLK_ + 0x60), 4);
        hl::math::CrowdFrameOut o{};
        if (hl::math::crowd_frame(in, o)) { declined++; continue; }
        answered++;
        kinds[(int)o.kind]++;
        if (o.kind == hl::math::CrowdFrameKind::none) {
            CHECK(w_oracle == 0);
            CHECK(std::memcmp(o_run.h(0), base.h(0), HEAP_SIZE) == 0);
            continue;
        }
        Cpu nc;
        nc.mem = &n_run.mem;
        nc.code = &code;
        nc.seen = nullptr;
        host_plan(n_run, o, nc);
        if ((uint32_t)nc.x[0] != w_oracle) {
            std::fprintf(stderr, "result differs at call %d: translated %u native %u kind %d\n", it, w_oracle, (uint32_t)nc.x[0], (int)o.kind);
            std::exit(1);
        }
        if (std::memcmp(n_run.h(0), o_run.h(0), HEAP_SIZE) != 0) {
            std::fprintf(stderr, "memory differs at call %d (kind %d)\n", it, (int)o.kind);
            std::exit(1);
        }
    }
    std::printf("crowd_frame_test: %ld calls, %ld answered (%ld declined): none %ld, probe %ld, segment %ld\n", total, answered, declined,
                kinds[0], kinds[1], kinds[2]);
    CHECK(answered * 10 >= total * 8);   // at most one call in five declined
    // coverage of the frame's instructions
    std::set<uint64_t> missing;
    for (const auto& kv : code) if (kv.first >= 0x820e2350ull && kv.first < 0x820e2520ull && kv.second.mn != "udf" && !seen.count(kv.first)) missing.insert(kv.first);
    std::printf("crowd_frame_test: %zu instructions of the frame not executed\n", missing.size());
    for (uint64_t a : missing) std::printf("  not executed: %llx %s\n", (unsigned long long)a, code[a].mn.c_str());
    CHECK(missing.empty());
    std::printf("crowd_frame_test: ok\n");
    return 0;
}
