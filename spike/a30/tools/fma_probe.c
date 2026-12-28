// fma_probe.c — does scalar ARM VMLA.F32 (what -ffp-contract=off emits for
// a*b+c under -march=armv7-a -mfpu=neon-vfpv4) round like x86's mulss+addss
// (two roundings) or like FMA (one rounding)?
//
// The expression lives in a __noinline__ function called once per triple, so
// the loop cannot vectorize and the expression compiles to the scalar form
// (verified by disassembly). Deterministic xorshift triples, identical on
// every platform; prints FNV-1a hashes so x86 and qemu-ARM runs compare:
//   H_expr : the noinline a*b+c function  (x86: mulss+addss; ARM/qemu: VMLA)
//   H_fma  : (float)fma((double)a,(double)b,(double)c) — fused reference,
//            x86 build only (the ARM build prints it too but it is a libm
//            call, not the instruction under test)
//   H_muladd: statement-separated mul-then-add with a volatile barrier
// Build x86:  gcc -O2 -ffp-contract=off fma_probe.c -lm -o fp_x86
// Build ARM:  arm-linux-gnueabihf-gcc -O2 -ffp-contract=off -march=armv7-a
//             -mtune=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard fma_probe.c
//             -lm -o fp_arm   (run: qemu-arm-static -L /opt/a30sysroot ./fp_arm)
#include <stdio.h>
#include <stdint.h>
#include <math.h>

static uint32_t rs = 0x12345678u;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }

__attribute__((noinline)) static float expr(float a, float b, float c) { return a * b + c; }

static uint32_t fnv(const float* v, int n) {
  uint32_t h = 2166136261u;
  for (int i = 0; i < n; i++) { const unsigned char* p = (const unsigned char*)&v[i]; for (int k = 0; k < 4; k++) h = (h ^ p[k]) * 16777619u; }
  return h;
}

int main(void) {
  enum { N = 20000 };
  static float a[N], b[N], c[N], r_expr[N], r_fma[N], r_muladd[N];
  int adversarial = 0;
  for (int i = 0; i < N; i++) {
    a[i] = 0.5f + (float)(rnd() % 1000000) / 1000000.0f;          // [0.5, 1.5)
    b[i] = 0.5f + (float)(rnd() % 1000000) / 1000000.0f;
    c[i] = -1.0f + (float)(rnd() % 2000000) / 1000000.0f;         // [-1, 1)
    r_expr[i] = expr(a[i], b[i], c[i]);
    float p = a[i] * b[i];
    volatile float q = p;                                          // barrier: the add sees the rounded product
    r_muladd[i] = q + c[i];
    r_fma[i] = (float)fma((double)a[i], (double)b[i], (double)c[i]);
    if (r_fma[i] != r_muladd[i]) adversarial++;
  }
  printf("H_expr   %08x\n", fnv(r_expr, N));
  printf("H_muladd %08x\n", fnv(r_muladd, N));
  printf("H_fma    %08x\n", fnv(r_fma, N));
  printf("adversarial (fma != muladd): %d of %d\n", adversarial, N);
  int exprDiff = 0;
  for (int i = 0; i < N; i++) if (r_expr[i] != r_muladd[i]) exprDiff++;
  printf("expr != muladd: %d of %d\n", exprDiff, N);
  return 0;
}
