/* what compiled code can call: helpers first, in the order of the enum in gen.c, then the builtins */
#include "hc.h"

#define H(n) I64 n();
#define B(n) I64 n(I64 *);
H(hc_dmod) H(hc_div) H(hc_divu) H(hc_mod) H(hc_modu) H(hc_shl) H(hc_shr) H(hc_shru) H(hc_div32) H(hc_mod32) H(hc_try) H(hc_untry)
void hc_undefined(void);
extern struct task *hc_fs;
B(hcl_throw) B(hcl_Print) B(hcl_StrPrint) B(hcl_CatPrint) B(hcl_PutChars) B(hcl_GetChar) B(hcl_GetStr) B(hcl_MAlloc) B(hcl_CAlloc)
B(hcl_Free) B(hcl_MSize) B(hcl_StrLen) B(hcl_StrCpy) B(hcl_StrCat) B(hcl_StrCmp) B(hcl_StrICmp) B(hcl_StrNCmp) B(hcl_StrNew)
B(hcl_StrMatch) B(hcl_Str2I64) B(hcl_Str2F64) B(hcl_MemCpy) B(hcl_MemMove) B(hcl_MemSet) B(hcl_MemCmp) B(hcl_ToUpper) B(hcl_ToLower)
B(hcl_same) B(hcl_ToBool) B(hcl_AbsI64) B(hcl_SignI64) B(hcl_MinI64) B(hcl_MaxI64) B(hcl_MinU64) B(hcl_MaxU64) B(hcl_ClampI64)
B(hcl_SqrI64) B(hcl_Bt) B(hcl_Bts) B(hcl_Btr) B(hcl_Btc) B(hcl_Bsf) B(hcl_Bsr) B(hcl_BCnt) B(hcl_Seed) B(hcl_RandU16) B(hcl_RandU32)
B(hcl_RandI64) B(hcl_Rand) B(hcl_Trunc) B(hcl_Floor) B(hcl_Ceil) B(hcl_Round) B(hcl_Abs) B(hcl_Sign) B(hcl_Min) B(hcl_Max)
B(hcl_Sqr) B(hcl_Sqrt) B(hcl_Sin) B(hcl_Cos) B(hcl_Tan) B(hcl_ATan) B(hcl_Exp) B(hcl_Ln) B(hcl_Log2) B(hcl_Log10) B(hcl_Pow)
B(hcl_Sleep) B(hcl_tS) B(hcl_Exit) B(hcl_Uf) B(hcl_Who) B(hcl_MemRep)

#ifdef HC_NET
B(hcl_NetListen) B(hcl_NetAccept) B(hcl_NetConnect) B(hcl_NetSend) B(hcl_NetRecv) B(hcl_NetClose)
#endif

#define E(n) { #n, (void *)n, 0 }
#define P(n, p) { "hcl_" #n, (void *)hcl_##n, p }
struct rt rt_table[] = {
	E(hc_dadd), E(hc_dsub), E(hc_dmul), E(hc_ddiv), E(hc_dmod), E(hc_dlt), E(hc_dle), E(hc_deq), E(hc_itod), E(hc_dtoi),
	E(hc_div), E(hc_divu), E(hc_mod), E(hc_modu), E(hc_shl), E(hc_shr), E(hc_shru), E(hc_div32), E(hc_mod32),
	E(hc_try), E(hc_untry), E(hc_undefined), E(hc_utod),
	{ "", 0, "class CTask{I64 except_ch;I32 catch_except,pad;};" },
	{ "hc_fs", &hc_fs, "CTask *Fs;" },
	P(throw, "U0 throw(I64 ch=0);"),
	P(Print, "U0 Print(U8 *fmt,...);"),
	P(StrPrint, "U8 *StrPrint(U8 *dst,U8 *fmt,...);"),
	P(CatPrint, "U8 *CatPrint(U8 *dst,U8 *fmt,...);"),
	P(PutChars, "U0 PutChars(U64 ch);"),
	P(GetChar, "I64 GetChar();"),
	P(GetStr, "U8 *GetStr(U8 *msg=NULL);"),
	P(MAlloc, "U0 *MAlloc(I64 size);"),
	P(CAlloc, "U0 *CAlloc(I64 size);"),
	P(Free, "U0 Free(U0 *addr);"),
	P(MSize, "I64 MSize(U0 *addr);"),
	P(StrLen, "I64 StrLen(U8 *st);"),
	P(StrCpy, "U8 *StrCpy(U8 *dst,U8 *src);"),
	P(StrCat, "U8 *StrCat(U8 *dst,U8 *src);"),
	P(StrCmp, "I64 StrCmp(U8 *st1,U8 *st2);"),
	P(StrICmp, "I64 StrICmp(U8 *st1,U8 *st2);"),
	P(StrNCmp, "I64 StrNCmp(U8 *st1,U8 *st2,I64 n);"),
	P(StrNew, "U8 *StrNew(U8 *st);"),
	P(StrMatch, "U8 *StrMatch(U8 *needle,U8 *haystack);"),
	P(Str2I64, "I64 Str2I64(U8 *st,I64 radix=10);"),
	P(Str2F64, "F64 Str2F64(U8 *st);"),
	P(MemCpy, "U0 *MemCpy(U0 *dst,U0 *src,I64 cnt);"),
	P(MemMove, "U0 *MemMove(U0 *dst,U0 *src,I64 cnt);"),
	P(MemSet, "U0 *MemSet(U0 *dst,I64 val,I64 cnt);"),
	P(MemCmp, "I64 MemCmp(U0 *ptr1,U0 *ptr2,I64 cnt);"),
	P(ToUpper, "I64 ToUpper(I64 ch);"),
	P(ToLower, "I64 ToLower(I64 ch);"),
	P(same, "I64 ToI64(I64 x);"),
	P(same, "F64 ToF64(F64 x);"),
	P(ToBool, "Bool ToBool(I64 x);"),
	P(AbsI64, "I64 AbsI64(I64 i);"),
	P(SignI64, "I64 SignI64(I64 i);"),
	P(MinI64, "I64 MinI64(I64 n1,I64 n2);"),
	P(MaxI64, "I64 MaxI64(I64 n1,I64 n2);"),
	P(MinU64, "U64 MinU64(U64 n1,U64 n2);"),
	P(MaxU64, "U64 MaxU64(U64 n1,U64 n2);"),
	P(ClampI64, "I64 ClampI64(I64 num,I64 lo,I64 hi);"),
	P(SqrI64, "I64 SqrI64(I64 i);"),
	P(Bt, "Bool Bt(U8 *bit_field,I64 bit);"),
	P(Bts, "Bool Bts(U8 *bit_field,I64 bit);"),
	P(Btr, "Bool Btr(U8 *bit_field,I64 bit);"),
	P(Btc, "Bool Btc(U8 *bit_field,I64 bit);"),
	P(Bsf, "I64 Bsf(I64 bits);"),
	P(Bsr, "I64 Bsr(I64 bits);"),
	P(BCnt, "I64 BCnt(I64 bits);"),
	P(Seed, "U0 Seed(I64 seed=0);"),
	P(RandU16, "U16 RandU16();"),
	P(RandU32, "U32 RandU32();"),
	P(RandI64, "I64 RandI64();"),
	P(Rand, "F64 Rand();"),
	P(Trunc, "F64 Trunc(F64 d);"),
	P(Floor, "F64 Floor(F64 d);"),
	P(Ceil, "F64 Ceil(F64 d);"),
	P(Round, "F64 Round(F64 d);"),
	P(Abs, "F64 Abs(F64 d);"),
	P(Sign, "F64 Sign(F64 d);"),
	P(Min, "F64 Min(F64 n1,F64 n2);"),
	P(Max, "F64 Max(F64 n1,F64 n2);"),
	P(Sqr, "F64 Sqr(F64 d);"),
	P(Sqrt, "F64 Sqrt(F64 d);"),
	P(Sin, "F64 Sin(F64 d);"),
	P(Cos, "F64 Cos(F64 d);"),
	P(Tan, "F64 Tan(F64 d);"),
	P(ATan, "F64 ATan(F64 d);"),
	P(Exp, "F64 Exp(F64 d);"),
	P(Ln, "F64 Ln(F64 d);"),
	P(Log2, "F64 Log2(F64 d);"),
	P(Log10, "F64 Log10(F64 d);"),
	P(Pow, "F64 Pow(F64 base,F64 power);"),
	P(Sleep, "U0 Sleep(I64 mS);"),
	P(tS, "F64 tS();"),
	P(Exit, "U0 Exit(I64 status=0);"),
	P(Uf, "U0 Uf(U8 *st);"),		/* these three in the JIT only */
	P(Who, "U0 Who();"),
	P(MemRep, "U0 MemRep();"),
#ifdef HC_NET
	P(NetListen, "I64 NetListen(I64 port);"),	/* these give 0, or -1 */
	P(NetAccept, "I64 NetAccept();"),
	P(NetConnect, "I64 NetConnect(U8 *addr,I64 port);"),
	P(NetSend, "I64 NetSend(U8 *buf,I64 len);"),
	P(NetRecv, "I64 NetRecv(U8 *buf,I64 size);"),
	P(NetClose, "U0 NetClose();"),
#endif
	{ 0, 0, 0 }
};
