#ifndef TJSV3_H
#define TJSV3_H

/*
 * tjsv3.h — Standard Intrinsic & Runtime Declarations for TJS V3-ISA (sgtcc3)
 * Pure 12-trit balanced ternary RISC: int range = [-265720, +265720].
 */

/* I/O & System Services */
void tjs_exit(int code);
void tjs_putc(int ch);
int  tjs_getc(void);
void tjs_puti(int val);
void tjs_putt(int val);
void tjs_puts(const char *s);
void tjs_nl(void);
void tjs_sys_call(int sys_num);
void tjs_halt(void);

/* Trap, Interrupt & 8-Bank Context */
void tjs_trap(int code);
void tjs_set_trap_handler(int addr);
int  tjs_get_trap_handler(void);
void tjs_ret_trap(void);
void tjs_irq_en(void);
void tjs_irq_dis(void);
int  tjs_ctx_get_epc(void);
int  tjs_ctx_get_sp(void);
int  tjs_ctx_get_cause(void);
void tjs_ctx_set_epc(int pc);
void tjs_ctx_set_sp(int sp_pack);
void tjs_ctx_set_ret(int val);

/* Pure-Ternary 12-Trit ALU Intrinsics */
int  tjs_err(void);
int  tjs_abs(int a);
trit tjs_sgn(int a);
trit tjs_is_err(int a);
int  tjs_trit_len(int a);
int  tjs_ctz3(int a);
int  tjs_divl(int a, int b);
int  tjs_add_c(int a, int b, int cin, int *cout_out);
int  tjs_mul2(int a, int b, int *hi_out);
int  tjs_madd(int a, int b, int c, int *hi_out);
int  tjs_divmod(int a, int b, int *rem_out);

/* Pure-Ternary 12-Trit TLA & Barrel Shift Intrinsics */
int  tla_neg(int a);
int  tla_min(int a, int b);
int  tla_max(int a, int b);
int  tla_mul(int a, int b);
int  tla_cons(int a, int b);
int  tla_add3(int a, int b);
int  tla_detp(int a, int width_trits);
int  tla_detn(int a, int width_trits);

int  tjs_shl_t(int a, int k);
int  tjs_shr_t(int a, int k);
int  tjs_shl_t1(int a);
int  tjs_shr_t1(int a);
int  tjs_shl_m(int a, int k_tribbles);
int  tjs_shr_m(int a, int k_tribbles);

/* Direct Memory & Stack Inspection */
int  tjs_load_w(int adr);
void tjs_store_w(int adr, int val);
int  tjs_load_t(int tadr);
void tjs_store_t(int tadr, int trib);
int  tjs_depth(void);

/* Hot-Alias Control (C-plan: memory save/restore, no slot tag, table preserved on PUSHALL) */
void tjs_alias_unmap(void);
void tjs_alias_swap(int slot_a, int slot_b);
void tjs_alias_push(int slot, int *buf_word);
void tjs_alias_pop(int slot, int *buf_word);
void tjs_alias_pushall(int *buf_27words);
void tjs_alias_popall(int *buf_27words);

#endif /* TJSV3_H */
