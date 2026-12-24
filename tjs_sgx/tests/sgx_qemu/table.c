#define SGX_DF(n) extern void n(void);
#define SGX_DFR(n) SGX_DF(n)
#include "sgx_dfuncs.inc"
#include "sgx_cfuncs.inc"
#undef SGX_DF
#define SGX_DF(n) (const void *)n,
static const void *const dtab[] = {
#include "sgx_dfuncs.inc"
#include "sgx_cfuncs.inc"
};
const void *const *a_dfuncs(unsigned *c) { *c = sizeof dtab / sizeof dtab[0]; return dtab; }
