*---------------------------------------------------------------------*
* PIPSWAP -- coroutine switch of ROHR/370.  RENT, REUS: no writable
* storage, only registers.
*
*   void PIPSWAP(ROHSW *from, ROHSW *to)
*
* Called like any C function: R1 = list of argument values, R13 = frame
* of the caller, R14 = return address.  The caller's registers R14 to
* R12 go to the save area of the caller's own frame (12(,R13)), which
* is where every cc370 prologue puts them; a ROHSW therefore holds only
* the stack pointer (R13).  The switch is: save, store R13, load the
* other R13, restore, return.  What returns is the other coroutine's
* call of PIPSWAP, with R15 = 0.
*
* PIPSTART is the return address planted in the save area of the bottom
* frame of a new stack (roh_swinit in src/roh#swp.c), so that the first
* switch to a stage "returns" here: R13 = that frame, R2 = function,
* R3 = its one argument.  It calls function(arg) as C does; a stage
* entry never returns, so what follows the call is an operation
* exception.
*---------------------------------------------------------------------*
PIPSWAP  CSECT
         ENTRY PIPSTART
R0       EQU   0
R1       EQU   1
R2       EQU   2
R3       EQU   3
R12      EQU   12
R13      EQU   13
R14      EQU   14
R15      EQU   15
         STM   R14,R12,12(R13)     caller registers R14,R15,R0-R12
         L     R14,0(,R1)          from: A(ROHSW)
         L     R15,4(,R1)          to:   A(ROHSW)
         ST    R13,0(,R14)         from->sp = our caller's frame
         L     R13,0(,R15)         switch stacks
         LM    R14,R12,12(R13)     the other side's registers
         SR    R15,R15             PIPSWAP returns 0
         BR    R14
*
PIPSTART DS    0H
         BALR  R12,0
         USING *,R12
         ST    R3,88(,R13)         argument list: one word
         LA    R1,88(,R13)
         LR    R15,R2
         BALR  R14,R15             function(arg)
         DC    H'0'                never returns
         END
