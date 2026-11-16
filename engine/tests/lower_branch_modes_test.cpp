// (heylisten-intel) BRA's .DIV/.CONV convergence modes and CALL.REL.NOINC in the capture, ported from Lichii's
// ampere_branch_modifiers tests (zortos293/Lichii, GPL-3.0). Before: a BRA with its mode in the offset's two low bits
// read as a misaligned target, so the capture dropped the program ("InvalidTarget") or the lowering failed with
// "native branch destination alignment"; and a NOINC callee placed after the main EXIT kept the capture going.
//   lower_branch_modes_test      (built and run by tests/test_lower_branch_modes.py)
#include <array>
#include <cstdio>
#include <string>
#include "shader_recompiler/frontend/ampere/program_capture.h"

using Shader::Ampere::Instruction;
using Shader::Ampere::ProgramCaptureState;

namespace {
constexpr Instruction Exit{{0x0000794d, 0, 0x03800000, 0x000fea00}};
constexpr Instruction Nop{{0x00007918, 0, 0, 0x000fc000}};
int failed = 0;
void check(bool ok, const std::string& what) {
    if (ok) return;
    std::fprintf(stderr, "lower_branch_modes: %s\n", what.c_str());
    failed++;
}
} // namespace

int main() {
    // A forward BRA with each convergence mode, then NOPs and the EXIT: captured whole, lowered.
    for (u32 modifier = 0; modifier < 4; ++modifier) {
        std::array<Instruction, 6> code;
        code.fill(Nop);
        code[0] = Instruction{{0xff007947, 0x40U | modifier, 0x03800000, 0x000fea00}};
        code.back() = Exit;
        ProgramCaptureState capture;
        for (u32 index = 0; index < code.size(); ++index) {
            const auto expected = index + 1 == code.size() ? ProgramCaptureState::Result::Complete
                                                          : ProgramCaptureState::Result::Continue;
            check(capture.Observe(code[index], index) == expected,
                  "capture of mode " + std::to_string(modifier) + " at " + std::to_string(index));
        }
        const auto lowered = Shader::Ampere::LowerToMaxwell(code);
        check(static_cast<bool>(lowered), "lowering of mode " + std::to_string(modifier) + ": " +
                                              std::string(lowered.error));
        if (!lowered) continue;
        if (modifier == 2) {
            check(lowered.instructions.size() == 5, ".DIV emits no branch");
        } else {
            check(lowered.instructions.front() == (0xe24000000007000fULL | (0x30ULL << 20)),
                  "branch target of mode " + std::to_string(modifier));
        }
    }
    // .CONV with a uniform register's mask (bit 91): captured to its direct target.
    {
        const Instruction branch{{0x06007947, 0x00000043, 0x0b800000, 0x000fea00}};
        ProgramCaptureState capture;
        check(capture.Observe(branch, 0x3f0 / 16) == ProgramCaptureState::Result::Continue, "conv mask branch");
        check(capture.Observe(Exit, 0x400 / 16) == ProgramCaptureState::Result::Continue, "exit before target");
        check(capture.Observe(Exit, 0x440 / 16) == ProgramCaptureState::Result::Complete, "exit at target");
    }
    // Unaligned and negative targets are still invalid with the mode bits masked off.
    for (u32 modifier = 0; modifier < 4; ++modifier) {
        ProgramCaptureState before_start;
        check(before_start.Observe(Instruction{{0xff007947, 0xffffffe0U | modifier, 0x0383ffff, 0x000fea00}}, 0) ==
                  ProgramCaptureState::Result::InvalidTarget,
              "branch before the start");
        ProgramCaptureState unaligned;
        check(unaligned.Observe(Instruction{{0xff007947, 0x44U | modifier, 0x03800000, 0x000fea00}}, 0) ==
                  ProgramCaptureState::Result::InvalidTarget,
              "unaligned branch");
    }
    // CALL.REL.NOINC to a function after the main EXIT: the capture runs on to the callee's RET.
    {
        ProgramCaptureState capture;
        // CALL.REL.NOINC +0x20 (bit 86 set) at 0: target 0x30 (index 3)
        const Instruction call{{0x00007944, 0x20, 0x03c00000 | 0x400000, 0x000fea00}};
        const Instruction ret{{0x14007950, 0xffffffc0, 0x03ffffff, 0x000fea00}};
        check(capture.Observe(call, 0) == ProgramCaptureState::Result::Continue, "noinc call");
        check(capture.Observe(Nop, 1) == ProgramCaptureState::Result::Continue, "nop");
        check(capture.Observe(Exit, 2) == ProgramCaptureState::Result::Continue, "main exit before the callee");
        check(capture.Observe(Nop, 3) == ProgramCaptureState::Result::Continue, "callee");
        check(capture.Observe(ret, 4) == ProgramCaptureState::Result::Complete, "callee return ends the capture");
    }
    if (failed) {
        std::fprintf(stderr, "lower_branch_modes: %d failures\n", failed);
        return 1;
    }
    std::printf("PASS: BRA convergence modes and NOINC calls capture and lower\n");
    return 0;
}
