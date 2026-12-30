/* FCE Ultra - NES/Famicom Emulator
 *
 * Copyright notice for this file:
 *  Copyright (C) 2002 Xodnizel
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 */

#include "types.h"
#include "x6502.h"
#include "fceu.h"
#include "debug.h"
#include "sound.h"
#ifdef _S9XLUA_H
#include "fceulua.h"
#endif

#include "x6502abbrev.h"

#include <cstring>
X6502 X;
uint32 timestamp;
uint32 soundtimestamp;
void (*MapIRQHook)(int a);

#define ADDCYC(x) \
{                 \
 int __x=x;       \
 _tcount+=__x;    \
 _count-=__x*48;  \
 timestamp+=__x;  \
 if(!overclocking) soundtimestamp+=__x; \
}

static X6502_MemHook* readMemHook = nullptr;
static X6502_MemHook* writeMemHook = nullptr;
static X6502_MemHook* execMemHook = nullptr;

void X6502_MemHook::Add(enum X6502_MemHook::Type type, void (*func)(unsigned int address, unsigned int value, void *userData), void *userData )
{
	X6502_MemHook** hookStart = nullptr;

	switch (type)
	{
		case Read:
			hookStart = &readMemHook;
		break;
		case Write:
			hookStart = &writeMemHook;
		break;
		case Exec:
			hookStart = &execMemHook;
		break;
	}
	if (hookStart == nullptr)
	{
		return;
	}

	if (*hookStart != nullptr)
	{
		X6502_MemHook* hook = *hookStart;

		while (hook->next != nullptr)
		{
			if ((hook->func == func) && (hook->userData == userData))
			{
				// Already registered
				//printf("LUA MemHook Already Registered\n");
				hook->refCount++;
				return;
			}
			hook = hook->next;
		}
		X6502_MemHook* newHook = new X6502_MemHook();
		newHook->type = type;
		newHook->func = func;
		newHook->userData = userData;
		newHook->refCount = 1;
		hook->next = newHook;
	}
	else
	{
		X6502_MemHook* newHook = new X6502_MemHook();
		newHook->type = type;
		newHook->func = func;
		newHook->userData = userData;
		newHook->refCount = 1;
		*hookStart = newHook;
	}
	//printf("LUA MemHook Added: %p\n", func);
}

void X6502_MemHook::Remove(enum X6502_MemHook::Type type, void (*func)(unsigned int address, unsigned int value, void *userData), void *userData )
{
	X6502_MemHook** hookStart = nullptr;

	switch (type)
	{
		case Read:
			hookStart = &readMemHook;
		break;
		case Write:
			hookStart = &writeMemHook;
		break;
		case Exec:
			hookStart = &execMemHook;
		break;
	}
	if (hookStart == nullptr)
	{
		return;
	}

	if (*hookStart != nullptr)
	{
		X6502_MemHook* hook = *hookStart;
		X6502_MemHook* prev =  nullptr;

		while (hook != nullptr)
		{
			if ((hook->func == func) && (hook->userData == userData))
			{
				hook->refCount--;
				
				if (hook->refCount <= 0)
				{
					if (prev != nullptr)
					{
						prev->next = hook->next;
					}
					else
					{
						*hookStart = hook->next;
					}
					delete hook;
					//printf("LUA MemHook Removed: %p\n", func);
				}
				return;
			}
			prev = hook;
			hook = hook->next;
		}
	}
}

// Clock individual CPU bus accesses; debugger reads remain non-clocked.
static bool clockBusAccess = false;
static int instructionBusCycles = 0;
static bool lastReadStalled = false;
// 0: no branch override, 1: no IRQ sampled, 2: IRQ latched.
uint8 X6502_BranchIRQPoll = 0;
uint8 X6502_PpuNmiLine = 0;
uint8 X6502_NMIDeferred = 0;
static bool nmiBeforeCycle = false;
static bool interruptInstruction = false;
static bool branchNmiPolled = false, branchNmiPending = false;
extern bool FCEUPPU_SampleNMI();
static INLINE void SamplePPUNMI()
{
 const bool line = FCEUPPU_SampleNMI();
 if(line && !X6502_PpuNmiLine) TriggerNMI();
 X6502_PpuNmiLine = line;
}
static INLINE unsigned int SelectInterruptVector()
{
 // BRK/IRQ have already pushed their own status; only the vector changes.
 SamplePPUNMI();
 if(_IRQlow & FCEU_IQNMI)
 {
  _IRQlow &= ~FCEU_IQNMI;
  X6502_NMIDeferred = 0;
  return 0xFFFA;
 }
 return 0xFFFE;
}
static INLINE void PollBranchIRQ()
{
 SamplePPUNMI();
 branchNmiPolled = true;
 if(_IRQlow & FCEU_IQNMI) branchNmiPending = true;
 if (!(_P&I_FLAG) && (_IRQlow & ~(FCEU_IQRESET|FCEU_IQNMI|FCEU_IQNMI2)))
  X6502_BranchIRQPoll=2;
 else if(!X6502_BranchIRQPoll) X6502_BranchIRQPoll=1;
}
static unsigned int dmaHaltedAddress = 0;
static bool dmcDmaAccess = false;
// $4014 requests DMA; the CPU can only be halted on a read cycle.
uint8 X6502_OAMDMAPending = 0;
uint8 X6502_OAMDMAPage = 0;
static void RunOAMDMA(unsigned int address);

static INLINE void ClockBusCycle()
{
 SamplePPUNMI();
 nmiBeforeCycle = (_IRQlow & FCEU_IQNMI) != 0;
 ADDCYC(1);
 if(!overclocking) FCEU_SoundCPUHook(1);
}

static INLINE void ClockCpuAccess(bool read, unsigned int address)
{
 if(!clockBusAccess) return;
 lastReadStalled = false;
 // An aborted reload pulses RDY for only one cycle, unlike a normal
 // DMA request. A write cycle cannot be halted by RDY.
 if(!overclocking && FCEU_DMCConsumeReloadHalt() && read && !X6502_OAMDMAPending)
 {
  lastReadStalled = true;
  ClockBusCycle();
  if(!PAL)
  {
   const uint8 v=ARead[address](address);
   if(address!=0x4015) _DB=v;
   if(readMemHook) readMemHook->call(address,v);
  }
 }
 if(read && X6502_OAMDMAPending)
 {
  RunOAMDMA(address);
  lastReadStalled = true;
 }
 if(read && !overclocking && FCEU_DMCReady())
 {
  lastReadStalled = true;
  const int stalls = ((timestampbase + timestamp) & 1) ? 4 : 3;
  for(int i=0;i<stalls-1 && FCEU_DMCReady();i++)
  {
   ClockBusCycle();
   if(!PAL && (address < 0x4000 || address > 0x401F || i == 0))
    {
     const uint8 v = ARead[address](address);
     if(address != 0x4015) _DB = v;
     if(readMemHook) readMemHook->call(address, v);
    }
  }
  dmaHaltedAddress=address;
  dmcDmaAccess=true;
  FCEU_DMCFetch();
  dmcDmaAccess=false;
 }
 ClockBusCycle();
 ++instructionBusCycles;
}

//normal memory read
static INLINE uint8 RdMem(unsigned int A)
{
 if (!newppu) {
 _DB=ARead[A](A);
 if (readMemHook)
 {
	 readMemHook->call(A, _DB);
 }
 return(_DB);

 }

 ClockCpuAccess(true, A);
 const uint8 value = ARead[A](A);
 // $4015 is internal to the CPU/APU and does not drive the external data bus.
 X.internalDB = value;
 if (A != 0x4015) _DB = value;
 if (readMemHook)
 {
	 readMemHook->call(A, value);
 }
 return value;
}

//normal memory write
static INLINE void WrMem(unsigned int A, uint8 V)
{
 if (!newppu) {
	BWrite[A](A,V);
 	if (writeMemHook)
 	{
 	        writeMemHook->call(A, V);
 	}
	_DB = V;

  return;
 }

	ClockCpuAccess(false, A);
	_DB = V;
	X.internalDB = V;
	BWrite[A](A,V);
 	if (writeMemHook)
 	{
 	        writeMemHook->call(A, V);
 	}
}

// A memory RMW writes the old value one cycle before the final write.
static bool rmwDummyWrite = false;

bool X6502_IsRMWDummyWrite(void)
{
 return rmwDummyWrite;
}

static INLINE void WrMemRMW(unsigned int A, uint8 V)
{
 rmwDummyWrite = true;
 WrMem(A,V);
 rmwDummyWrite = false;
}

void X6502_OAMDMARequest(uint8 page)
{
 X6502_OAMDMAPage = page;
 X6502_OAMDMAPending = 1;
}

// OAM owns put cycles and DMC has priority on get cycles. A DMC halt
// and its dummy/alignment cycles may overlap a running OAM transfer.
// Keep the transfer synchronous within this CPU read, as the existing
// interpreter cannot suspend an instruction in the middle of execution.
static void RunOAMDMA(unsigned int address)
{
 dmaHaltedAddress = address;
 const unsigned int page = X6502_OAMDMAPage << 8;
 X6502_OAMDMAPending = 0;
 unsigned int offset = 0;
 uint8 data = 0;
 bool oamHalt = true;
 bool haveData = false;
 bool dmcPending = false;
 bool dmcHalt = false;
 bool first = true;
 while(offset < 256 || dmcPending)
 {
  // The OAM transfer already holds RDY during an aborted reload.
  if(!overclocking) FCEU_DMCConsumeReloadHalt();
  if(!dmcPending && !overclocking && FCEU_DMCReady())
  {
   dmcPending = true;
   dmcHalt = true;
  }
  const bool get = !((timestampbase + timestamp) & 1);
  if(dmcPending && !FCEU_DMCReady()) dmcPending = false;
  if(get && dmcPending && !dmcHalt)
  {
   dmcDmaAccess = true;
   FCEU_DMCFetch();
   dmcDmaAccess = false;
   dmcPending = false;
  }
  else if(get && !oamHalt && offset < 256)
  {
   data = X6502_DMR(page | offset);
   haveData = true;
  }
  else if(!get && haveData)
  {
   X6502_DMW(0x2004, data);
   ++offset;
   haveData = false;
  }
  else
  {
   ClockBusCycle();
   if(!PAL && (address < 0x4000 || address > 0x401F || first))
   {
    const uint8 v = ARead[address](address);
    if(address != 0x4015) _DB = v;
    if(readMemHook) readMemHook->call(address, v);
   }
  }
  if(get) dmcHalt = false;
  oamHalt = false;
  first = false;
 }
}

static INLINE uint8 RdRAM(unsigned int A)
{
  ClockCpuAccess(true, A);
  _DB=ARead[A](A);
  X.internalDB = _DB;
  if (readMemHook)
  {
          readMemHook->call(A, _DB);
  }
  //bbit edited: this was changed so cheat substituion would work
  // return(_DB=RAM[A]);
  return(_DB);
}

static INLINE void WrRAM(unsigned int A, uint8 V)
{
	ClockCpuAccess(false, A);
	RAM[A]=V;
 	if (writeMemHook)
 	{
 	        writeMemHook->call(A, V);
 	}
	_DB = V;
	X.internalDB = V;
}

uint8 X6502_DMR(uint32 A)
{
 if (!newppu) {
 ADDCYC(1);
 _DB=ARead[A](A);
  if (readMemHook)
  {
          readMemHook->call(A, _DB);
  }
 return(_DB);

 }

 if(clockBusAccess) ClockBusCycle();
 else ADDCYC(1);
 // Internal APU registers are selected by the halted CPU address, not
 // by the DMA address. External memory still drives the external bus.
 if(!clockBusAccess || A < 0x4000 || A >= 0x4020) _DB=ARead[A](A);
 uint8 value=_DB;
 if(clockBusAccess && (dmaHaltedAddress & 0xFFE0)==0x4000)
 {
  const unsigned int internalAddress=0x4000 | (A & 0x1F);
  if(internalAddress==0x4015)
  {
   const uint8 previous=X.internalDB;
   X.internalDB=_DB;
   value=ARead[internalAddress](internalAddress);
   X.internalDB=previous;
  }
  else if(internalAddress==0x4016 || internalAddress==0x4017)
  {
   if(!(PAL && dmcDmaAccess && (dmaHaltedAddress==0x4016 || dmaHaltedAddress==0x4017) && internalAddress!=dmaHaltedAddress))
   {
    const uint8 port=ARead[internalAddress](internalAddress);
    if(dmcDmaAccess || (A>=0x4000 && A<0x8000)) _DB=value=port;
   }
  }
 }
 if (readMemHook) readMemHook->call(A,value);
 return value;
}

void X6502_DMW(uint32 A, uint8 V)
{
 if(clockBusAccess) ClockBusCycle();
 else ADDCYC(1);
 BWrite[A](A,V);
 if (writeMemHook)
 {
         writeMemHook->call(A, V);
 }
 _DB = V;
}

#define PUSH(V) \
{       \
 uint8 VTMP=V;  \
 WrRAM(0x100+_S,VTMP);  \
 _S--;  \
}

#define POP() RdRAM(0x100+(++_S))

static uint8 ZNTable[256];
/* Some of these operations will only make sense if you know what the flag
   constants are. */

#define X_ZN(zort)      _P&=~(Z_FLAG|N_FLAG);_P|=ZNTable[zort]
#define X_ZNT(zort)  _P|=ZNTable[zort]

#define JR_Legacy(cond);  \
{    \
 if(cond)  \
 {  \
  uint32 tmp;  \
  int32 disp;  \
  disp=(int8)RdMem(_PC);  \
  _PC++;  \
  ADDCYC(1);  \
  tmp=_PC;  \
  _PC+=disp;  \
  if((tmp^_PC)&0x100)  \
  ADDCYC(1);  \
 }  \
 else _PC++;  \
}
#define JR_Accurate(cond);  \
{  \
 PollBranchIRQ();  \
 const int8 disp = (int8)RdMem(_PC++);  \
 if (cond)  \
 {  \
  const uint16 base = _PC;  \
  RdMem(base);  \
  _PC = base + disp;  \
  if ((base ^ _PC) & 0x100)  \
  {  \
   PollBranchIRQ();  \
   RdMem((base & 0xFF00) | (_PC & 0xFF));  \
   }  \
 }  \
}
#define JR(cond) { if(accurateTiming) { JR_Accurate(cond); } else { JR_Legacy(cond); } }

#define LDA     _A=x;X_ZN(_A)
#define LDX     _X=x;X_ZN(_X)
#define LDY  _Y=x;X_ZN(_Y)

/*  All of the freaky arithmetic operations. */
#define AND  _A&=x;X_ZN(_A)
#define BIT  _P&=~(Z_FLAG|V_FLAG|N_FLAG);_P|=ZNTable[x&_A]&Z_FLAG;_P|=x&(V_FLAG|N_FLAG)
#define EOR  _A^=x;X_ZN(_A)
#define ORA  _A|=x;X_ZN(_A)

#define ADC  {  \
        uint32 l=_A+x+(_P&1);  \
        _P&=~(Z_FLAG|C_FLAG|N_FLAG|V_FLAG);  \
        _P|=((((_A^x)&0x80)^0x80) & ((_A^l)&0x80))>>1;  \
        _P|=(l>>8)&C_FLAG;  \
        _A=l;  \
        X_ZNT(_A);  \
       }

#define SBC  {  \
        uint32 l=_A-x-((_P&1)^1);  \
        _P&=~(Z_FLAG|C_FLAG|N_FLAG|V_FLAG);  \
        _P|=((_A^l)&(_A^x)&0x80)>>1;  \
        _P|=((l>>8)&C_FLAG)^C_FLAG;  \
        _A=l;  \
        X_ZNT(_A);  \
       }

#define CMPL(a1,a2) {  \
         uint32 t=a1-a2;  \
         X_ZN(t&0xFF);  \
         _P&=~C_FLAG;  \
         _P|=((t>>8)&C_FLAG)^C_FLAG;  \
		    }

/* Special undocumented operation.  Very similar to CMP. */
#define AXS      {  \
                     uint32 t=(_A&_X)-x;    \
                     X_ZN(t&0xFF);      \
                     _P&=~C_FLAG;       \
         _P|=((t>>8)&C_FLAG)^C_FLAG;  \
         _X=t;  \
        }

#define CMP    CMPL(_A,x)
#define CPX    CMPL(_X,x)
#define CPY          CMPL(_Y,x)

/* The following operations modify the byte being worked on. */
#define DEC         x--;X_ZN(x)
#define INC    x++;X_ZN(x)

#define ASL  _P&=~C_FLAG;_P|=x>>7;x<<=1;X_ZN(x)
#define LSR  _P&=~(C_FLAG|N_FLAG|Z_FLAG);_P|=x&1;x>>=1;X_ZNT(x)

/* For undocumented instructions, maybe for other things later... */
#define LSRA  _P&=~(C_FLAG|N_FLAG|Z_FLAG);_P|=_A&1;_A>>=1;X_ZNT(_A)

#define ROL  {  \
     uint8 l=x>>7;  \
     x<<=1;  \
     x|=_P&C_FLAG;  \
     _P&=~(Z_FLAG|N_FLAG|C_FLAG);  \
     _P|=l;  \
     X_ZNT(x);  \
    }
#define ROR  {  \
     uint8 l=x&1;  \
     x>>=1;  \
     x|=(_P&C_FLAG)<<7;  \
     _P&=~(Z_FLAG|N_FLAG|C_FLAG);  \
     _P|=l;  \
     X_ZNT(x);  \
		}

/* Icky icky thing for some undocumented instructions.  Can easily be
   broken if names of local variables are changed.
*/

/* Absolute */
#define GetAB(target)   \
{  \
 target=RdMem(_PC);  \
 _PC++;  \
 target|=RdMem(_PC)<<8;  \
 _PC++;  \
}

/* Absolute Indexed(for reads) */
#define GetABIRD_Legacy(target, i)  \
{  \
 unsigned int tmp;  \
 GetAB(tmp);  \
 target=tmp;  \
 target+=i;  \
 if((target^tmp)&0x100)  \
 {  \
  target&=0xFFFF;  \
  RdMem(target^0x100);  \
  ADDCYC(1);  \
 }  \
}
#define GetABIRD_Accurate(target, i)  \
{  \
 unsigned int tmp;  \
 GetAB(tmp);  \
 target=tmp;  \
 target=(target+i)&0xFFFF;  \
 if((target^tmp)&0x100)  \
 {  \
  target&=0xFFFF;  \
  RdMem((target & 0xFF) | (tmp & 0xFF00));  \
 }  \
}
#define GetABIRD(target, i) { if(accurateTiming) { GetABIRD_Accurate(target, i); } else { GetABIRD_Legacy(target, i); } }

/* Absolute Indexed(for writes and rmws) */
#define GetABIWR(target, i)  \
{  \
 unsigned int rt;  \
 GetAB(rt);  \
 target=rt;  \
 target+=i;  \
 target&=0xFFFF;  \
 RdMem((target&0x00FF)|(rt&0xFF00));  \
}

/* Zero Page */
#define GetZP(target)  \
{  \
 target=RdMem(_PC);   \
 _PC++;  \
}

/* Zero Page Indexed */
#define GetZPI_Legacy(target,i)  \
{  \
 target=i+RdMem(_PC);  \
 _PC++;  \
}
#define GetZPI_Accurate(target,i)  \
{  \
 uint8 base=RdMem(_PC);  \
 _PC++;  \
 RdRAM(base);  \
 target=i+base;  \
}
#define GetZPI(target,i) { if(accurateTiming) { GetZPI_Accurate(target,i); } else { GetZPI_Legacy(target,i); } }

/* Indexed Indirect */
#define GetIX_Legacy(target)  \
{  \
 uint8 tmp;  \
 tmp=RdMem(_PC);  \
 _PC++;  \
 tmp+=_X;  \
 target=RdRAM(tmp);  \
 tmp++;    \
 target|=RdRAM(tmp)<<8;  \
}
#define GetIX_Accurate(target)  \
{  \
 uint8 tmp;  \
 tmp=RdMem(_PC);  \
 _PC++;  \
 RdRAM(tmp);  \
 tmp+=_X;  \
 target=RdRAM(tmp);  \
 tmp++;    \
 target|=RdRAM(tmp)<<8;  \
}
#define GetIX(target) { if(accurateTiming) { GetIX_Accurate(target); } else { GetIX_Legacy(target); } }

/* Indirect Indexed(for reads) */
#define GetIYRD_Legacy(target)  \
{  \
 unsigned int rt;  \
 uint8 tmp;  \
 tmp=RdMem(_PC);  \
 _PC++;  \
 rt=RdRAM(tmp);  \
 tmp++;  \
 rt|=RdRAM(tmp)<<8;  \
 target=rt;  \
 target+=_Y;  \
 if((target^rt)&0x100)  \
 {  \
  target&=0xFFFF;  \
  RdMem(target^0x100);  \
  ADDCYC(1);  \
 }  \
}
#define GetIYRD_Accurate(target)  \
{  \
 unsigned int rt;  \
 uint8 tmp;  \
 tmp=RdMem(_PC);  \
 _PC++;  \
 rt=RdRAM(tmp);  \
 tmp++;  \
 rt|=RdRAM(tmp)<<8;  \
 target=rt;  \
 target=(target+_Y)&0xFFFF;  \
 if((target^rt)&0x100)  \
 {  \
  target&=0xFFFF;  \
  RdMem((target & 0xFF) | (rt & 0xFF00));  \
 }  \
}
#define GetIYRD(target) { if(accurateTiming) { GetIYRD_Accurate(target); } else { GetIYRD_Legacy(target); } }

/* Indirect Indexed(for writes and rmws) */
#define GetIYWR(target)  \
{  \
 unsigned int rt;  \
 uint8 tmp;  \
 tmp=RdMem(_PC);  \
 _PC++;  \
 rt=RdRAM(tmp);  \
 tmp++;  \
 rt|=RdRAM(tmp)<<8;  \
 target=rt;  \
 target+=_Y;  \
 target&=0xFFFF; \
 RdMem((target&0x00FF)|(rt&0xFF00));  \
}

// Unstable stores drive the masked data on A8-A15 when crossing a page.
// A DMC halt during the dummy read suppresses the high-byte mask.
static INLINE void StoreUnstable(unsigned int address, uint8 index, uint8 value)
{
 const uint16 base = (uint16)(address - index);
 const uint8 data = lastReadStalled ? value : (value & ((base >> 8) + 1));
 if ((base ^ address) & 0x100)
  address = (address & 0xFF) | (data << 8);
 WrMem(address, data);
}

/* Now come the macros to wrap up all of the above stuff addressing mode functions
   and operation macros.  Note that operation macros will always operate(redundant
   redundant) on the variable "x".
*/

#define RMW_A_Legacy(op) {uint8 x=_A; op; _A=x; break; } /* Meh... */
#define RMW_A_Accurate(op) {RdMem(_PC); uint8 x=_A; op; _A=x; break; } /* Meh... */
#define RMW_A(op) { if(accurateTiming) { RMW_A_Accurate(op); } else { RMW_A_Legacy(op); } }
#define RMW_AB_Legacy(op) {unsigned int A; uint8 x; GetAB(A); x=RdMem(A); WrMem(A,x); op; WrMem(A,x); break; }
#define RMW_AB_Accurate(op) {unsigned int A; uint8 x; GetAB(A); x=RdMem(A); WrMemRMW(A,x); op; WrMem(A,x); break; }
#define RMW_AB(op) { if(accurateTiming) { RMW_AB_Accurate(op); } else { RMW_AB_Legacy(op); } }
#define RMW_ABI_Legacy(reg,op) {unsigned int A; uint8 x; GetABIWR(A,reg); x=RdMem(A); WrMem(A,x); op; WrMem(A,x); break; }
#define RMW_ABI_Accurate(reg,op) {unsigned int A; uint8 x; GetABIWR(A,reg); x=RdMem(A); WrMemRMW(A,x); op; WrMem(A,x); break; }
#define RMW_ABI(reg,op) { if(accurateTiming) { RMW_ABI_Accurate(reg,op); } else { RMW_ABI_Legacy(reg,op); } }
#define RMW_ABX(op)  RMW_ABI(_X,op)
#define RMW_ABY(op)  RMW_ABI(_Y,op)
#define RMW_IX_Legacy(op)  {unsigned int A; uint8 x; GetIX(A); x=RdMem(A); WrMem(A,x); op; WrMem(A,x); break; }
#define RMW_IX_Accurate(op)  {unsigned int A; uint8 x; GetIX(A); x=RdMem(A); WrMemRMW(A,x); op; WrMem(A,x); break; }
#define RMW_IX(op) { if(accurateTiming) { RMW_IX_Accurate(op); } else { RMW_IX_Legacy(op); } }
#define RMW_IY_Legacy(op)  {unsigned int A; uint8 x; GetIYWR(A); x=RdMem(A); WrMem(A,x); op; WrMem(A,x); break; }
#define RMW_IY_Accurate(op)  {unsigned int A; uint8 x; GetIYWR(A); x=RdMem(A); WrMemRMW(A,x); op; WrMem(A,x); break; }
#define RMW_IY(op) { if(accurateTiming) { RMW_IY_Accurate(op); } else { RMW_IY_Legacy(op); } }
#define RMW_ZP_Legacy(op)  {uint8 A; uint8 x; GetZP(A); x=RdRAM(A); op; WrRAM(A,x); break; }
#define RMW_ZP_Accurate(op)  {uint8 A; uint8 x; GetZP(A); x=RdRAM(A); WrRAM(A,x); op; WrRAM(A,x); break; }
#define RMW_ZP(op) { if(accurateTiming) { RMW_ZP_Accurate(op); } else { RMW_ZP_Legacy(op); } }
#define RMW_ZPX_Legacy(op) {uint8 A; uint8 x; GetZPI(A,_X); x=RdRAM(A); op; WrRAM(A,x); break;}
#define RMW_ZPX_Accurate(op) {uint8 A; uint8 x; GetZPI(A,_X); x=RdRAM(A); WrRAM(A,x); op; WrRAM(A,x); break;}
#define RMW_ZPX(op) { if(accurateTiming) { RMW_ZPX_Accurate(op); } else { RMW_ZPX_Legacy(op); } }

#define LD_IM(op)  {uint8 x; x=RdMem(_PC); _PC++; op; break;}
#define LD_ZP(op)  {uint8 A; uint8 x; GetZP(A); x=RdRAM(A); op; break;}
#define LD_ZPX(op)  {uint8 A; uint8 x; GetZPI(A,_X); x=RdRAM(A); op; break;}
#define LD_ZPY(op)  {uint8 A; uint8 x; GetZPI(A,_Y); x=RdRAM(A); op; break;}
#define LD_AB(op)  {unsigned int A; FCEU_MAYBE_UNUSED uint8 x; GetAB(A); x=RdMem(A); op; break; }
#define LD_ABI(reg,op)  {unsigned int A; FCEU_MAYBE_UNUSED uint8 x; GetABIRD(A,reg); x=RdMem(A); op; break;}
#define LD_ABX(op)  LD_ABI(_X,op)
#define LD_ABY(op)  LD_ABI(_Y,op)
#define LD_IX(op)  {unsigned int A; uint8 x; GetIX(A); x=RdMem(A); op; break;}
#define LD_IY(op)  {unsigned int A; uint8 x; GetIYRD(A); x=RdMem(A); op; break;}

#define ST_ZP(r)  {uint8 A; GetZP(A); WrRAM(A,r); break;}
#define ST_ZPX(r)  {uint8 A; GetZPI(A,_X); WrRAM(A,r); break;}
#define ST_ZPY(r)  {uint8 A; GetZPI(A,_Y); WrRAM(A,r); break;}
#define ST_AB(r)  {unsigned int A; GetAB(A); WrMem(A,r); break;}
#define ST_ABI(reg,r)  {unsigned int A; GetABIWR(A,reg); WrMem(A,r); break; }
#define ST_ABX(r)  ST_ABI(_X,r)
#define ST_ABY(r)  ST_ABI(_Y,r)
#define ST_IX(r)  {unsigned int A; GetIX(A); WrMem(A,r); break; }
#define ST_IY(r)  {unsigned int A; GetIYWR(A); WrMem(A,r); break; }

static uint8 CycTable[256] =
{
/*0x00*/ 7,6,2,8,3,3,5,5,3,2,2,2,4,4,6,6,
/*0x10*/ 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
/*0x20*/ 6,6,2,8,3,3,5,5,4,2,2,2,4,4,6,6,
/*0x30*/ 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
/*0x40*/ 6,6,2,8,3,3,5,5,3,2,2,2,3,4,6,6,
/*0x50*/ 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
/*0x60*/ 6,6,2,8,3,3,5,5,4,2,2,2,5,4,6,6,
/*0x70*/ 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
/*0x80*/ 2,6,2,6,3,3,3,3,2,2,2,2,4,4,4,4,
/*0x90*/ 2,6,2,6,4,4,4,4,2,5,2,5,5,5,5,5,
/*0xA0*/ 2,6,2,6,3,3,3,3,2,2,2,2,4,4,4,4,
/*0xB0*/ 2,5,2,5,4,4,4,4,2,4,2,4,4,4,4,4,
/*0xC0*/ 2,6,2,8,3,3,5,5,2,2,2,2,4,4,6,6,
/*0xD0*/ 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
/*0xE0*/ 2,6,3,8,3,3,5,5,2,2,2,2,4,4,6,6,
/*0xF0*/ 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
};

int X6502_GetOpcodeCycles( int op )
{
	return CycTable[op];
}

void X6502_IRQBegin(int w)
{
 _IRQlow|=w;
}

void X6502_IRQEnd(int w)
{
 _IRQlow&=~w;
}

void TriggerNMI(void)
{
 _IRQlow|=FCEU_IQNMI;
}

void TriggerNMI2(void)
{
 _IRQlow|=FCEU_IQNMI2;
}

void X6502_Reset(void)
{
 _IRQlow=FCEU_IQRESET;
 X6502_BranchIRQPoll=0;
 X6502_OAMDMAPending=X6502_OAMDMAPage=0;
 X6502_PpuNmiLine=X6502_NMIDeferred=0;
}
/**
* Initializes the 6502 CPU
**/
void X6502_Init(void)
{
	unsigned int i;

	// Initialize the CPU structure
	memset((void *)&X,0,sizeof(X));

	for(i = 0; i < sizeof(ZNTable); i++)
	{
		if(!i)
		{
			ZNTable[i] = Z_FLAG;
		}
		else if ( i & 0x80 )
		{
			ZNTable[i] = N_FLAG;
		}
		else
		{
			ZNTable[i] = 0;
		}
	}
}

extern int StackAddrBackup;
void X6502_Power(void)
{
 _count=_tcount=_IRQlow=_PC=_A=_X=_Y=_P=_PI=_DB=_jammed=0;
 X.internalDB=0;
 _S=0xFD;
 timestamp=soundtimestamp=0;
 X6502_Reset();
 StackAddrBackup = -1;
}

// Preserve the original interpreter scheduling for legacy PPU/movie behavior.
static void RunLegacy(int32 cycles)
{
  const bool accurateTiming = false;
  if(PAL)
   cycles*=15;    // 15*4=60
  else
   cycles*=16;    // 16*4=64

  _count+=cycles;
extern int test; test++;
  while(_count>0)
  {
   int32 temp;
   uint8 b1;

   if(_IRQlow)
   {
    if(_IRQlow&FCEU_IQRESET)
    {
	 DEBUG( if(debug_loggingCD) LogCDVectors(0xFFFC); )
     _PC=RdMem(0xFFFC);
     _PC|=RdMem(0xFFFD)<<8;
     _jammed=0;
     _PI=_P=I_FLAG;
     _IRQlow&=~FCEU_IQRESET;
    }
    else if(_IRQlow&FCEU_IQNMI2)
     {
     _IRQlow&=~FCEU_IQNMI2;
     _IRQlow|=FCEU_IQNMI;
    }
    else if(_IRQlow&FCEU_IQNMI)
    {
     if(!_jammed)
     {
      ADDCYC(7);
      PUSH(_PC>>8);
      PUSH(_PC);
      PUSH((_P&~B_FLAG)|(U_FLAG));
      _P|=I_FLAG;
	  DEBUG( if(debug_loggingCD) LogCDVectors(0xFFFA) );
      _PC=RdMem(0xFFFA);
      _PC|=RdMem(0xFFFB)<<8;
      _IRQlow&=~FCEU_IQNMI;
     }
    }
    else
    {
     if(!(_PI&I_FLAG) && !_jammed)
     {
      ADDCYC(7);
      PUSH(_PC>>8);
      PUSH(_PC);
      PUSH((_P&~B_FLAG)|(U_FLAG));
      _P|=I_FLAG;
	  DEBUG( if(debug_loggingCD) LogCDVectors(0xFFFE) );
      _PC=RdMem(0xFFFE);
      _PC|=RdMem(0xFFFF)<<8;
     }
    }
    _IRQlow&=~(FCEU_IQTEMP);
    if(_count<=0)
    {
     _PI=_P;
     return;
     } //Should increase accuracy without a
              //major speed hit.
   }

	//will probably cause a major speed decrease on low-end systems
   DEBUG( DebugCycle() );

   IncrementInstructionsCounters();

   _PI=_P;
   b1=RdMem(_PC);

   ADDCYC(CycTable[b1]);

   temp=_tcount;
   _tcount=0;
   if(MapIRQHook) MapIRQHook(temp);
   
   if (!overclocking)
    FCEU_SoundCPUHook(temp);
   if (execMemHook)
   {
           execMemHook->call(_PC, 0);
   }
   _PC++;
   switch(b1)
   {
    #include "ops.inc"
   }
  }

}

static void RunAccurate(int32 cycles)
{
  const bool accurateTiming = true;
  if(PAL)
   cycles*=15;    // 15*4=60
  else
   cycles*=16;    // 16*4=64

  _count+=cycles;
extern int test; test++;
  while(_count>0)
  {
   int32 temp;
   uint8 b1;

   const uint8 branchPoll=X6502_BranchIRQPoll;
   const bool deferNMI = X6502_NMIDeferred != 0;
   X6502_BranchIRQPoll=0;
   X6502_NMIDeferred=0;
   if(_IRQlow || branchPoll==2)
   {
    if(_IRQlow&FCEU_IQRESET)
    {
	 DEBUG( if(debug_loggingCD) LogCDVectors(0xFFFC); )
     _PC=RdMem(0xFFFC);
     _PC|=RdMem(0xFFFD)<<8;
     _jammed=0;
     _PI=_P=I_FLAG;
     _IRQlow&=~FCEU_IQRESET;
    }
    else if(_IRQlow&FCEU_IQNMI2)
     {
     _IRQlow&=~FCEU_IQNMI2;
     _IRQlow|=FCEU_IQNMI;
    }
    else if((_IRQlow&FCEU_IQNMI) && !deferNMI)
    {
     if(!_jammed)
     {
      _IRQlow&=~FCEU_IQNMI;
      clockBusAccess=true;
      RdMem(_PC); RdMem(_PC);
      PUSH(_PC>>8);
      PUSH(_PC);
      PUSH((_P&~B_FLAG)|(U_FLAG));
      _P|=I_FLAG;
	  DEBUG( if(debug_loggingCD) LogCDVectors(0xFFFA) );
      _PC=RdMem(0xFFFA);
      _PC|=RdMem(0xFFFB)<<8;
      clockBusAccess=false;
     }
    }
    else
    {
     if((branchPoll==2 || (!branchPoll && !(_PI&I_FLAG) && (_IRQlow & ~(FCEU_IQNMI|FCEU_IQNMI2)))) && !_jammed)
     {
      clockBusAccess=true;
      RdMem(_PC); RdMem(_PC);
      PUSH(_PC>>8);
      PUSH(_PC);
      const unsigned int vector = SelectInterruptVector();
      PUSH((_P&~B_FLAG)|(U_FLAG));
      _P|=I_FLAG;
	  DEBUG( if(debug_loggingCD) LogCDVectors(vector) );
      _PC=RdMem(vector);
      _PC|=RdMem(vector+1)<<8;
      SamplePPUNMI();
      // An edge arriving after vector selection cannot preempt the first
      // instruction of the interrupt handler, even across a Run boundary.
      X6502_NMIDeferred = (_IRQlow & FCEU_IQNMI) != 0;
      clockBusAccess=false;
     }
    }
    _IRQlow&=~(FCEU_IQTEMP);
    if(_count<=0)
    {
     _PI=_P;
     return;
     } //Should increase accuracy without a
              //major speed hit.
   }

	//will probably cause a major speed decrease on low-end systems
   DEBUG( DebugCycle() );

   IncrementInstructionsCounters();

   _PI=_P;
   instructionBusCycles=0;
   branchNmiPolled=branchNmiPending=false;
   interruptInstruction=false;
   clockBusAccess=true;
   b1=RdMem(_PC);
   if (execMemHook)
   {
           execMemHook->call(_PC, 0);
   }
   _PC++;
   if(((b1 & 0x0F) == 0x08 && (b1 >= 0x88 || (b1 & 0x10))) ||
      ((b1 & 0x0F) == 0x0A && b1 >= 0x80) ||
      ((b1 & 0x1F)==0x1A)) RdMem(_PC);
   switch(b1)
   {
    #include "ops.inc"
   }
   while(instructionBusCycles < CycTable[b1]) { ClockBusCycle(); ++instructionBusCycles; }
   SamplePPUNMI();
   X6502_NMIDeferred = (_IRQlow & FCEU_IQNMI) && (interruptInstruction || !(branchNmiPolled ? branchNmiPending : nmiBeforeCycle));
   clockBusAccess=false;
   temp=_tcount;
   _tcount=0;
   if(MapIRQHook) MapIRQHook(temp);
  }
}

// Reinitialize accuracy-only state when changing the PPU mode.
// A power cycle is still recommended for deterministic cross-mode behavior.
void X6502_AccuracyModeChanged()
{
 clockBusAccess=false;
 X6502_BranchIRQPoll=X6502_PpuNmiLine=X6502_NMIDeferred=0;
 X6502_OAMDMAPending=X6502_OAMDMAPage=0;
 X.internalDB=X.DB;
}

void X6502_Run(int32 cycles)
{
 if (newppu) RunAccurate(cycles);
 else RunLegacy(cycles);
}

//--------------------------
//---Called from debuggers
void FCEUI_NMI(void)
{
 _IRQlow|=FCEU_IQNMI;
}

void FCEUI_IRQ(void)
{
 _IRQlow|=FCEU_IQTEMP;
}

void FCEUI_GetIVectors(uint16 *reset, uint16 *irq, uint16 *nmi)
{
 fceuindbg=1;

 *reset=RdMem(0xFFFC);
 *reset|=RdMem(0xFFFD)<<8;
 *nmi=RdMem(0xFFFA);
 *nmi|=RdMem(0xFFFB)<<8;
 *irq=RdMem(0xFFFE);
 *irq|=RdMem(0xFFFF)<<8;
 fceuindbg=0;
}

//the opsize table is used to quickly grab the instruction sizes (in bytes)
const uint8 opsize[256] = {
#ifdef BRK_3BYTE_HACK
/*0x00*/	3, //BRK
#else
/*0x00*/	1, //BRK
#endif
/*0x01*/      2,0,0,0,2,2,0,1,2,1,0,0,3,3,0,
/*0x10*/	2,2,0,0,0,2,2,0,1,3,0,0,0,3,3,0,
/*0x20*/	3,2,0,0,2,2,2,0,1,2,1,0,3,3,3,0,
/*0x30*/	2,2,0,0,0,2,2,0,1,3,0,0,0,3,3,0,
/*0x40*/	1,2,0,0,0,2,2,0,1,2,1,0,3,3,3,0,
/*0x50*/	2,2,0,0,0,2,2,0,1,3,0,0,0,3,3,0,
/*0x60*/	1,2,0,0,0,2,2,0,1,2,1,0,3,3,3,0,
/*0x70*/	2,2,0,0,0,2,2,0,1,3,0,0,0,3,3,0,
/*0x80*/	0,2,0,0,2,2,2,0,1,0,1,0,3,3,3,0,
/*0x90*/	2,2,0,0,2,2,2,0,1,3,1,0,0,3,0,0,
/*0xA0*/	2,2,2,0,2,2,2,0,1,2,1,0,3,3,3,0,
/*0xB0*/	2,2,0,0,2,2,2,0,1,3,1,0,3,3,3,0,
/*0xC0*/	2,2,0,0,2,2,2,0,1,2,1,0,3,3,3,0,
/*0xD0*/	2,2,0,0,0,2,2,0,1,3,0,0,0,3,3,0,
/*0xE0*/	2,2,0,0,2,2,2,0,1,2,1,0,3,3,3,0,
/*0xF0*/	2,2,0,0,0,2,2,0,1,3,0,0,0,3,3,0
};


//the optype table is a quick way to grab the addressing mode for any 6502 opcode
//
//  0 = Implied\Accumulator\Immediate\Branch\NULL
//  1 = (Indirect,X)
//  2 = Zero Page
//  3 = Absolute
//  4 = (Indirect),Y
//  5 = Zero Page,X
//  6 = Absolute,Y
//  7 = Absolute,X
//  8 = Zero Page,Y
//
const uint8 optype[256] = {
/*0x00*/	0,1,0,1,2,2,2,2,0,0,0,0,3,3,3,3,
/*0x10*/	0,4,0,3,5,5,5,5,0,6,0,6,7,7,7,7,
/*0x20*/	0,1,0,1,2,2,2,2,0,0,0,0,3,3,3,3,
/*0x30*/	0,4,0,3,5,5,5,5,0,6,0,6,7,7,7,7,
/*0x40*/	0,1,0,1,2,2,2,2,0,0,0,0,3,3,3,3,
/*0x50*/	0,4,0,3,5,5,5,5,0,6,0,6,7,7,7,7,
/*0x60*/	0,1,0,1,2,2,2,2,0,0,0,0,3,3,3,3,
/*0x70*/	0,4,0,3,5,5,5,5,0,6,0,6,7,7,7,7,
/*0x80*/	0,1,0,1,2,2,2,2,0,0,0,0,3,3,3,3,
/*0x90*/	0,4,0,3,5,5,8,8,0,6,0,6,7,7,6,6,
/*0xA0*/	0,1,0,1,2,2,2,2,0,0,0,0,3,3,3,3,
/*0xB0*/	0,4,0,3,5,5,8,8,0,6,0,6,7,7,6,6,
/*0xC0*/	0,1,0,1,2,2,2,2,0,0,0,0,3,3,3,3,
/*0xD0*/	0,4,0,3,5,5,5,5,0,6,0,6,7,7,7,7,
/*0xE0*/	0,1,0,1,2,2,2,2,0,0,0,0,3,3,3,3,
/*0xF0*/	0,4,0,3,5,5,5,5,0,6,0,6,7,7,7,7,
};

// the opwrite table aids in predicting the value written for any 6502 opcode
//
//  0 = No value written
//  1 = Write from A
//  2 = Write from X
//  3 = Write from Y
//  4 = Write from P
//  5 = ASL (SLO)
//  6 = LSR (SRE)
//  7 = ROL (RLA)
//  8 = ROR (RRA)
//  9 = INC (ISC)
// 10 = DEC (DCP)
// 11 = (SAX)
// 12 = (AHX)
// 13 = (SHY)
// 14 = (SHX)
// 15 = (TAS)

const uint8 opwrite[256] = {
/*0x00*/	 0, 0, 0, 5, 0, 0, 5, 5, 4, 0, 0, 0, 0, 0, 5, 5,
/*0x10*/	 0, 0, 0, 5, 0, 0, 5, 5, 0, 0, 0, 5, 0, 0, 5, 5,
/*0x20*/	 0, 0, 0, 7, 0, 0, 7, 7, 0, 0, 7, 0, 0, 0, 7, 7,
/*0x30*/	 0, 0, 0, 7, 0, 0, 7, 7, 0, 0, 0, 7, 0, 0, 7, 7,
/*0x40*/	 0, 0, 0, 6, 0, 0, 6, 6, 1, 0, 6, 0, 0, 0, 6, 6,
/*0x50*/	 0, 0, 0, 6, 0, 0, 6, 6, 0, 0, 0, 6, 0, 0, 6, 6,
/*0x60*/	 0, 0, 0, 8, 0, 0, 8, 8, 0, 0, 8, 0, 0, 0, 8, 8,
/*0x70*/	 0, 0, 0, 8, 0, 0, 8, 8, 0, 0, 0, 8, 0, 0, 8, 8,
/*0x80*/	 0, 1, 0,11, 3, 1, 2,11, 0, 0, 0, 0, 3, 1, 2,11,
/*0x90*/	 0, 1, 0,12, 3, 1, 2,11, 0, 1, 0,15,13, 1,14,12,
/*0xA0*/	 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
/*0xB0*/	 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
/*0xC0*/	 0, 0, 0,10, 0, 0,10,10, 0, 0, 0, 0, 0, 0,10,10,
/*0xD0*/	 0, 0, 0,10, 0, 0,10,10, 0, 0, 0,10, 0, 0,10,10,
/*0xE0*/	 0, 0, 0, 9, 0, 0, 9, 9, 0, 0, 0, 0, 0, 0, 9, 9,
/*0xF0*/	 0, 0, 0, 9, 0, 0, 9, 9, 0, 0, 0, 9, 0, 0, 9, 9,
};
