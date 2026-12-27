Local-only differential harness for engine/native/src/bridge/ContactJac.cpp (not built by anything).
It needs from a local lift (never committed): f_81779980 cut out into f_oracle.c (with "#include a64.h" on top and "void f_81707300(Ctx*);"),
the runtime header dir build/rt64, the lift a64_suyu.c, plus stubs.c (a64_lookup, a64_icall_site, a64_ijump_site, a64_slog_call, a64_slog_on,
hos_fpcr_follow, f_81707300 trap) and ctxinfo.c (sizeof/offsetof of Ctx). Run: jac_diff.exe <cases> <seed> (JAC_NAN=1 injects NaN/subnormal/inf).
