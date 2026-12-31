#pragma once
#include "cpu.h"

typedef void (*rt_cloth_guest_fn)(Cpu *c);

int rt_cloth_step(Cpu *c, rt_cloth_guest_fn fn_dba0, rt_cloth_guest_fn fn_sim, rt_cloth_guest_fn fn_writeback);
void cloth_step_interp_mat4x4(float out[16], const float a[16], const float b[16], float alpha);
void cloth_step_reset_all(void);   // for tests/cloth_step_test.c; the game's own resets drop an entry by its age and flags

#ifdef CLOTH_STEP_TEST
extern int cloth_step_test_xcx60_on;
#endif
