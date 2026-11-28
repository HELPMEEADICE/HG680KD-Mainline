// SPDX-License-Identifier: BSD-2-Clause-Patent

#include <AsmMacroLib.h>

ASM_FUNC(_ModuleEntryPoint)
  // Sample the BL31 handoff before changing the exception masks or stack.
  mrs x0, CurrentEL
  mov x1, sp
  mrs x2, daif
  msr daifset, #15
  cmp x0, #4
  b.eq .Lel1
  cmp x0, #8
  b.ne .Lstop

  mrs x3, sctlr_el2
  adr x4, .Lvectors
  msr vbar_el2, x4
  b .Lstack

.Lel1:
  mrs x3, sctlr_el1
  adr x4, .Lvectors
  msr vbar_el1, x4

.Lstack:
  msr spsel, #1
  ldr x4, =FixedPcdGet64 (PcdSystemMemoryBase)
  ldr x5, =FixedPcdGet64 (PcdSystemMemorySize)
  add x4, x4, x5
  mov sp, x4
  mov x29, xzr
  isb
  // GCC uses FP/SIMD instructions in C and library code.
  mov x19, x0
  mov x20, x1
  mov x21, x2
  mov x22, x3
  bl ASM_PFX(ArmEnableVFP)
  mov x0, x19
  mov x1, x20
  mov x2, x21
  mov x3, x22
  bl ASM_PFX(Hg680kdSecMain)

.Lstop:
  wfe
  b .Lstop

  .ltorg
  .balign 2048
.Lvectors:
  .set VectorOffset, 0
  .rept 16
  mov x0, #VectorOffset
  b .Lexception
  .balign 128
  .set VectorOffset, VectorOffset + 0x80
  .endr

.Lexception:
  mrs x4, CurrentEL
  cmp x4, #8
  b.eq .LexceptionEl2
  mrs x1, esr_el1
  mrs x2, elr_el1
  mrs x3, far_el1
  b .Lreport
.LexceptionEl2:
  mrs x1, esr_el2
  mrs x2, elr_el2
  mrs x3, far_el2
.Lreport:
  bl ASM_PFX(Hg680kdSecException)
  b .Lstop
