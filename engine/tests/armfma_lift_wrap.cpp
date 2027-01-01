// Copyright (C) 2026 Sacrappy

// (C entry for tests/armfma_lift_cmp.c)
#include "hl/math/ArmFma.h"
extern "C" uint32_t arm_fmadd32_c(uint32_t a, uint32_t n, uint32_t m, int fz, int dn, uint32_t *flags){ return hl::math::arm_fmadd32(a,n,m,fz!=0,dn!=0,flags); }
