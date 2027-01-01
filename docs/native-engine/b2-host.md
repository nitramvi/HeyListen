# b2-host: cheaper host helpers behind ranks 2, 3, 4, 7, 35

Ranks (HOT40): 2 0x80084de0, 3 0x8008fc00, 4 0x800998a0, 7 0x80365f00, 35 0x806688c0. Their time is in our host
helpers (NVN recording, native gfx prepare, readback rings), not in the translated body. Code and game-free tests
only; nothing was built or run in the game. The integrator builds once and re-takes hashes.

Each cut below: the named cost, the cut, why it is exact, the switch, the risk, the integrator check.

## 1. PrepareOutputs split + read_fresh (native gfx prepare)
- Cost: hl_gfx_prep_apply zeroed a whole PrepareInputs/PrepareHandles/PrepareOutputs (12 binds, 30 textures) per
  draw, then Prepare::decide returned the struct by value (copy).
- Cut: `PrepareOutputs` = `PrepareOutputsHead` (scalars, state, defaults) + `binds[12]` + `textures[30]` without
  initializers. `Prepare::decide_into(in, state_step, out)` resets only the head and claims an entry when it writes
  it (`d = Texture{}`; bind entries are fully assigned). `GfxBridge::read_fresh` skips the zeroing that `read()`
  does. `decide()` by value and `read()` stay as wrappers.
- Exact: a frozen copy of the old decide is in engine/native/tests/prep_b2host_test.cpp; 3,000,000 random inputs
  compare every head field and every claimed bind/texture entry with the arrays pre-filled with garbage. All 12
  routes, binds, textures, deferred and tail binds are asserted reached. gfx_test checks read_fresh == read and
  decide_into == decide.
- Switch: none (same results). Risk: a reader of an unclaimed entry (index >= count) would now see garbage;
  consumers use the counts (tested).
- Integrator check: gfx check build, HL_GFX_PREP=check.

## 2. Tally counters (cache-line ping-pong)
- Cost: shared `std::atomic` histogram counters in hl_gfx.cpp (g_state_*, g_draw_*, g_prep_*, g_var_*) are written
  by six recording threads on every draw: one cache line bounced between cores.
- Cut: `hl::mem::Tally` (engine/native/include/hl/mem/Tally.h): 16 cache-line-aligned shards, thread-local
  round-robin shard, `fetch_add` and `load()` (sum). g_var_method stays atomic (compare_exchange).
- Exact: counters are statistics only; the sum equals the atomic total (40-thread test in prep_b2host_test).
- Risk: load() is not a snapshot while threads add; the reports tolerate it.
- Integrator check: counter totals of the once-a-minute report match the before build in magnitude.

## 3. hl_report throttle (host/hl_gfx.c)
- Cost: hl_report read the clock on every gate crossing (log_on is forced on by var_init).
- Cut: a `_Thread_local` counter; only every 256th crossing per thread goes on.
- Exact: affects only when the periodic report line is printed (at most 255 crossings late per thread); no guest
  state or result is touched.
- Integrator check: the report still prints once a minute in the log.

## 4. Per-thread spare recording segment (host/nvn_native.c)
- Cost: cmd_release returned the segment to the pool (lock) and cmd_reserve_rec took one back (lock, plus the
  64 KiB start and doubling); every recording thread pays it per command buffer, with the pool lock shared.
- Cut: a one-slot `_Thread_local` spare (<= 4 MiB). cmd_release keeps the larger of the two as spare (else
  pool_put); cmd_reserve_rec takes the spare when `need + OP_RESERVE <= cap` and no segment is set.
- Exact: the segment is raw recording memory; the bytes recorded and their order do not change. Counters
  (seg_count, seg_bytes) are kept consistent.
- Switch: HL_REC_SPARE_SEG=0 turns it off. Risk: up to 4 MiB held per thread.
- Test: engine/tests/test_nvn_host_tables.py runs with spare off and on (new spare, replacement, reserve checks).
- Integrator check: HL_REC_LOCK_STAT (pool lock waits drop), check8, DRAW_CHECK.

## 5. Host-cached readback ring memory (vk_hostread.h)
- Cost: the readback rings (RX_VK_RB_EARLY, HL_RB_LAG, HL_EXPO_GPU) took the first host-visible coherent memory
  type, which may be write-combined: CPU reads are uncached and slow (this is the guest's read of GPU-written
  blocks, rank 7's copy wait tail).
- Cut: `host_read_memory_type` prefers HOST_VISIBLE|HOST_CACHED|HOST_COHERENT non-device-local, then the old
  choice, then any. Logs the type chosen.
- Exact: only the memory type; contents are identical.
- Switch: RX_VK_HOST_READ_CACHED=0 restores the old order. Risk: a driver without a cached coherent type falls
  back unchanged.
- Test: test_rb_early, test_rb_ring, test_meter_pace, test_order_rb_join, test_frames_in_flight pass.
- Integrator check: RX_VK_RB_EARLY=2 (ring type in the log), RX_VK_DRAW_CHECK, A/B on Market.

## Not cut, with reasons
- Rank 4 (0x800998a0): about 91 % of its samples are waits (wait functions are dropped by HOT40 but the remainder is
  the wait's tail); nothing to make cheaper in a helper.
- Rank 7 (0x80365f00): the remaining time is the wait for the order thread and the GPU copy; only the ring memory
  type (cut 5) can help.
- check_handle (live_handles hash): the cost is the first-touch cache miss on a 2 MB table, not instructions.
- copy_lock free-outside-lock: small, unmeasurable offline, and the tests extract that region; left for a measured pass.
- HOS_NVN_CALL_REF: stays off (measured not a lever).
- Pool lock sharding: not needed after the spare segment; revisit with HL_REC_LOCK_STAT.
- KeyLoopBridge classify/run and PrepareBridge::read first-touch loads: guest-memory cache misses.

## Integrator steps
1. Merge, one check build; re-take hashes only if a gated function changed (none gated here).
2. Run HL_REC_LOCK_STAT, RX_VK_DRAW_CHECK, check8, HL_GFX_PREP check, then the A/B.
3. Tests: engine/native/tests (prep_b2host_test, gfx_test), engine/tests (nvn_host_tables and the rb tests).
