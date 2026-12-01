# ROHR/370: architecture

First edition, 2026-12-01. This is the concept the product is built from.
It is a design, not a status: nothing described here exists yet. Every
statement about the other products of the mvslovers ecosystem cites the
file and line it rests on; statements about the model, CMS Pipelines, come
from its public documentation (§7). Where the author is not sure, the text
says so.

## 0. Summary

- **Dispatcher:** coroutines with one stack per stage, all in one task,
  without threads. The context switch is an assembler routine of about 30
  lines; everything else is cc370 C. State machines are ruled out because
  they make REXX stages impossible (§1.3). The libc370 runtime model (a
  next-available-byte stack anchored at `76(R13)`, no limit check) allows
  the stack switch without any change to cc370 or libc370; the template
  already exists in libc370 (§1.2).
- **Storage:** the core without REXX takes under 200 KB of working storage
  for a typical pipeline of four stages, plus a load module estimated at
  350 to 450 KB. Per record in flight: 0 bytes, because the core passes
  pointers. The largest item is the QSAM buffers of the file stages, not
  the core (§2).
- **REKX/370:** integration is feasible, but REKX/370 today has neither host
  command dispatch nor IRXSUBCM nor IRXEXCOM (§5.2). The list of what it
  must provide is in §5.4 and belongs in its roadmap before the host
  environments are built there.
- **BREXX/370:** no REXX stages through BREXX. `PIPE` is reachable from BREXX
  today as a TSO command; more is not worth it (§6).
- **Name:** ROHR/370 (repository `rohr370`, high-level qualifier `ROHR`,
  FMID `TROH…`), command verb `PIPE` for compatibility with alias `ROHR`
  (§7.3).
- **Order:** a prototype of about three engineer weeks without any REXX
  dependency, with fixed measurement targets in a throwaway container (§8).
  It needs nothing from the REKX/370 work and can run beside it.

## 1. Dispatcher model

### 1.1 Terms from the model that we adopt

A pipeline is a sequence of stages separated by `|`. Each stage reads
records from its input stream and writes records to its output stream. A
record is a byte string of any length, including 0; trailing blanks are
part of the record. The record is **not copied**: the producer keeps the
buffer, the consumer receives address and length (locate mode). From this
follows the rhythm of the whole thing:

- The producer's `output` returns only when the consumer has **consumed**
  the record (`readto`). Until then the producer must not change the
  buffer. This is **zero record delay**: a stage that "does not delay the
  record" writes its output before it consumes its input.
- `peekto` shows the consumer the record without consuming it; `readto`
  consumes it. A consumer that wants to keep the record beyond its `readto`
  must copy.
- **Commit levels:** all stages start at a negative level, check their
  arguments and open their resources there, then call `commit 0`. Records
  flow only when every stage is at 0. A stage that ends with an error
  before that stops the pipeline before it starts. Visible consequence:
  `< does.not.exist | ... | > output` does not create `output` and destroys
  nothing.
- **End of stream:** when a stage ends (returns from its main routine), its
  streams are severed. The consumer gets return code 12 (end) on its next
  `readto`/`peekto`. The producer gets 12 on `output` when the consumer is
  gone, and normally ends itself. So `< big | take 10 | console` reads only
  until `take` is done, not the whole file.
- **Stall:** when no stage can run and none waits on an external event (in
  version 1 only the console is one), the pipeline is deadlocked. The
  dispatcher reports each stage's state (waiting for input, waiting for
  its output to be consumed) and ends the pipeline with an error.
- **Return code of the pipeline:** the highest return code of any stage;
  errors of the core (syntax, stall) are negative. The exact values used by
  the model will be checked against its manual during the prototype; the
  author is not sure of the numbers.

### 1.2 Design: coroutines in one task

**Control blocks** (all from the heap; sizes are targets):

| Block | Contents | Size |
|---|---|---|
| Pipeline | specification, options, list of stages, return code, state, nesting depth | ~256 B |
| Stage | saved registers (16 words), stack base and length, state (ready, blocked on input/output/commit, ended), commit level, return code, pointers to input and output stream, name, argument string, stage function | ~256 B |
| Stream | pointers to producer and consumer, current record (address, length), state (empty, offered, consumed, severed by producer, severed by consumer) | ~64 B |

In version 1 each stage has one input and one output stream, but they are
arrays indexed by stream number, so that several streams later need no
change to the core.

**Dispatcher:** one ready list. A stage runs until it blocks (`output`,
until the consumer has consumed; `readto`/`peekto`, until a record is
offered; `commit`, until all stages have reached the level) or ends.
Blocking means: set the state, put the partner on the ready list, switch
to the dispatcher. There are no priorities and no time slices; it is
cooperative. The dispatcher runs on its own stack (16 KB), not on the
caller's, because as a host command from REXX it would otherwise run on
the 64 KB pool of IRXEXEC (`rekx370/asm/irxexec.asm:125-142`).

**Context switch:** each stage gets its own stack by GETMAIN, with a header
in the format libc370 itself uses for threads: an 18-word save area,
`76(R13)` = next available byte (NAB), data from offset 88
(`libc370/src/mvs/thread/@@cthrd.asm:37-49` and `:121-127`). The prologue of
every cc370 function takes its frame from `76(,13)` and stores the new NAB
back (`cc370/macros/pdpprlg.macro:46-59`); it checks **no limit**
(`libc370/src/mvs/crt/@@crt0.asm:51-53`). A switch is therefore: save the
registers in the stage block, load the other stage's R13, load its
registers, branch back. `@@SETJ`/`@@LONGJ` save exactly R0 to R14 including
R13 (`libc370/src/setjmp/@@setj.asm:12-15`), which proves that such a
switch is compatible with the runtime. We still write the routine
ourselves (`PIPSWAP`, RENT, REUS), because the first entry into a stage
needs a frame that setjmp has never seen.

Three things must hold so that libc370 notices nothing (derived, not
documented):

1. The word `prev` (offset 4) of the bottom frame of every stage stack
   points back into the dispatcher's frame. Then the traceback
   (`libc370/src/mvs/wto/@@wtotb.c:47`, which walks until `crt->crtsave`)
   and `@@EXITA` keep working.
2. `crt->crtsave` stays untouched; the dispatcher frees the stage stacks
   itself, not `@@EXITA` (`crt.h: ppastkln` describes only the CRT0 block).
3. What lives per TCB rather than per stack is shared by all stages:
   `errno` (`libc370/src/errno/@@errno.c:9-13`), the `strtok` state, the
   `ctime` buffer. With cooperative switching that is harmless as long as a
   stage does not block between a call and its reading of `errno`; the
   stage API (`pipe_output` and friends) is the only place that switches,
   and it does not set `errno`.

**Stack guard:** because cc370 checks no limit, the dispatcher places a
guard word at the upper end of every stage stack and checks it at every
switch and at the stage's end. An overflow thus becomes a pipeline error
with a stage number, not an S0C4 in somebody else's GETMAIN storage (which
is exactly what happened to REKX/370 with an 8 KB pool,
`rekx370/asm/irxexec.asm:361-368`). For development, a debug build paints
the stacks and reports the high-water mark per stage, as REKX/370's
`TSTSTK` does (`rekx370/test/tststk.c:1-30`).

**Storage for records:** the core allocates nothing per record. `malloc`
in libc370 is one GETMAIN per call with an 8-byte header and rounding to 64
bytes (`libc370/src/mvs/storage/@@getm.asm:29-32`, `:66-69`, `:82-88`), so
one SVC per record if done wrong. Therefore: stages that change records
(`change`, `specs`, `xlate`, `join`) hold **one** output buffer that grows
on demand (doubling, capped at 32 KB), and the core manages a small pool
for control blocks itself, as REKX/370 does for its strings
(`rekx370/src/irx#lstr.c:78-104`).

**Nesting** (`callpipe`, `addpipe` from REXX stages, later): the stages of
the subpipeline join the same ready list; the calling stage is blocked
until the subpipeline ends. The dispatcher does not recurse; depth costs
only the stacks and blocks of the additional stages. An administrative
limit (proposal: 32 levels) turns runaway recursion into a message.

**Abends:** the dispatcher establishes an ESTAE. An abend in a stage ends
the pipeline in order: sever all streams, close files, free stacks, issue a
message with the stage number, return a negative code. This is a risk the
prototype must show (ESTAE retry on a different stack from the one the
abend happened on).

### 1.3 Why not state machines

A stage as a state machine (the dispatcher calls `step()` per record)
saves the stage stacks (about 48 KB for four stages) and the assembler
routine. Against it:

- **REXX stages become impossible.** A REXX program that calls `readto`
  stands deep in the interpreter's C stack. Without its own stack the only
  alternatives are a subtask per REXX stage (ATTACH, an ECB handshake per
  record) or an interpreter that saves its own state. REKX/370's VM is a
  `for(;;)` loop over local C variables (`rekx370/src/irx#bvm.c`); nobody
  changes that for us.
- **Every C stage gets harder to write.** `join`, `specs` with a counter,
  `take LAST` keep state across records; as a coroutine that is a loop with
  local variables, as a state machine an explicit state field per stage.
  The model describes stages as coroutines; whoever reads its documentation
  expects that model for their own stages too.
- The saving is small: 8 KB per simple stage against 56 KB of QSAM buffers
  of a single file stage (§2).

**Mixed form** means here: the context switch, the entry as a TSO command
and as a host command routine in assembler (under 200 lines together), the
rest in C. We need no more assembler than that.

### 1.4 What must follow the model exactly

For existing pipelines to run, these points are not negotiable:

1. Zero record delay for the stages the model documents as "does not
   delay", and the reading order `peekto`, then `output`, then `readto` in
   filter stages. Pipelines with timing dependencies (`fanout`, `gate`,
   later) depend on it.
2. Return codes 0 and 12 from `readto`/`peekto`/`output`; `output` returns
   only after consumption.
3. Commit: data flows only when all stages are at 0; an error before that
   starts nothing.
4. End propagation in both directions (§1.1).
5. Syntax: `|` as separator, options in parentheses at the start
   (`(end ? …)`), delimited strings (`/text/`, `x'…'`, `b'…'`), column
   ranges (`n.m`, `n-m`, `n;m`, `*`), keywords independent of case with the
   documented minimum abbreviations, stage names and synonyms
   (`cons`/`console`, `spec`/`specs`).
6. Records are byte strings of length 0 to 32 767; trailing blanks stay. A
   deviation we must document: `<` on a RECFM=F data set yields padded
   records; CMS files do not have that. `strip` behind it or an option on
   `<` is the way.
7. `take` and `drop` without a number mean 1; `locate` is case-sensitive by
   default, `anycase` switches.

We need not reproduce: message texts and numbers (own prefix), the order in
which the dispatcher picks ready stages (not guaranteed by the model, as
far as the author knows its documentation), and the output of help and
query commands.

## 2. Storage budget

All numbers are estimates from documented sizes of comparable parts; the
prototype measures them (§8.2). Target environment: a TSO region below
16 MB on TK5; the region size the TK5 logon procedures give has not been
looked up and will be recorded by the prototype. REKX/370 serves as a
reference: `%exec` under the TMP needs a region of at least 448 KB
(`rekx370/internals/architecture.md:313-317`).

**Load module.** FTPD has 12 242 lines of C and a load module of 382 KB (a
local build of FTPD 1.3.x), including the statically linked libc370 part. A
version 1 with core, parser, 25 stages and messages is estimated at 10 000
to 12 000 lines, so a **load module of 350 to 450 KB**, RENT and REUS so
that one copy per TSO address space suffices. Splitting the stages into
separately loaded modules is possible, but not for version 1.

**Fixed part per run.**

| Item | Size | Source |
|---|---|---|
| libc370 stack of the main program | 256 KB default; we set `__stklen` to 32 KB, because dispatcher and stages have their own stacks | `libc370/src/mvs/crt/@@crt0.asm:218`, `docs/startup.md:102-103` |
| PPA, CRT, GRT | under 1 KB | `libc370/include/mvs/crt.h` |
| Dispatcher stack | 16 KB | design |
| Pipeline block, copy of the specification | 256 B + length of the specification | design |

**Per stage.**

| Stage class | Stack | Buffers | Total |
|---|---|---|---|
| Filter without stdio (`locate`, `take`, `count`, `literal`, `hole`) | 8 KB | 0 | ~8.5 KB |
| Filter with output buffer (`change`, `specs`, `xlate`, `join`, `split`) | 8 KB | 1 × maximum record length, initially 256 B | ~9 KB to 40 KB |
| File stage (`<`, `>`, `>>`, `sysout`) | 16 KB (libc370 stdio frames) | QSAM: BUFNO × BLKSIZE, e.g. 2 × 27 920 B for half-track FB 80 | ~72 KB |
| `console` | 16 KB | 1 line | ~17 KB |
| REXX stage (REKX/370, §5) | 8 KB own stack; plus IRXEXEC pool 64 KB, ENVBLOCK 320 B, work block, bytecode, variable pool | ~80 to 120 KB |

The QSAM buffers are the largest item. An option `BUFNO 1` on the file
stages halves it at the cost of throughput; the prototype measures both.

**Per record in flight: 0 bytes.** The stream holds address and length
(8 B, part of the stream block). The producer owns the buffer; only
changing stages copy, into their one output buffer.

**Example** `< in.file | locate /x/ | change /a/b/ | > out.file`: about 2 KB
of blocks, 48 KB of stacks, 112 KB of QSAM buffers, 256 B change buffer,
**under 170 KB** in total, plus the load module and the 32 KB libc370 stack.
The same with two REXX stages: plus about 200 to 240 KB and the IRXEXEC load
module of 300 KB once per address space
(`rekx370/internals/architecture.md:722-735`).

**Nesting:** per level the stages of the subpipeline, nothing else. Ten
levels of three simple filters each are about 260 KB. The limit of 32
levels is a safeguard, not a storage limit.

**Stack depth:** the 8 and 16 KB are starting values. REKX/370 measured a
high-water mark of 16.2 KB on 64 KB with 14 nested expressions
(`rekx370/asm/irxexec.asm:361-368`); our stages call no recursive parsers,
only stdio. The painted stack in the prototype gives the numbers that then
go into the product as constants per stage class.

## 3. Stage list for version 1

**Core, one stream (required):**
`<`, `>`, `>>`, `literal`, `console` (synonym `cons`), `locate`, `nlocate`,
`take` (FIRST/LAST), `drop` (FIRST/LAST), `change`, `strip`, `chop`, `split`,
`join`, `count`, `hole`, `xlate`, `specs` (subset: input ranges by columns,
words and fields, literals, `nextword`/`next`/column as output position,
`recno`, `left`/`right`/`center`, `pad`; without conversions and without
counters).

**Added because nearly free and often needed:** `reverse`, `duplicate`,
`pad`, `buffer` (collects all records and emits them at the end; needs
storage proportional to the data and is the base for `sort`).

**Specific to MVS:**
- File stages: `<`, `>`, `>>` take a data set name (fully qualified in
  quotes, otherwise prefixed), optionally `(member)`, or `DD:name`. Below
  them is libc370: `fopen` understands `dd:NAME(MEMBER)` and data set names
  with dynamic allocation (`libc370/src/stdio/@@fpopn.c:68-128`), the mode
  `,record` returns one record per call (`include/stdio.h:32-39`),
  RECFM/LRECL/BLKSIZE are fields of the `FILE` (`stdio.h:69-91`). `>`
  inherits RECFM/LRECL from its input or takes them as options.
- `members` (names of the members of a PDS), `listpds` (directory entries
  raw, with ISPF statistics where present): read the BPAM directory; the
  BLDL/FIND traps recorded in the knowledge base (`MVS-BLDL-0001`,
  `MVS-FIND-0001`) apply.
- `sysout` (writes to a SYSOUT class): libc370 opens `*NAME` as SYSOUT by
  dynamic allocation (`@@fpopn.c:95-112`), so it is small.
- `vtoc`: the format-1 DSCBs of a volume as records. mvsMF has a VTOC
  reader; the volume limits in `MVS-DASD-0001` apply. Own code from the
  ecosystem, no foreign code.
- `listcat`: **deferred to version 1.1.** A generic listing of the catalog
  on MVS 3.8j (CVOL and VSAM catalog) is more work than the other stages
  together; whether mvsMF's catalog code can be reused will be checked once
  the prototype stands.
- `var`, `stem` (REXX variables as source or sink): only meaningful when
  the pipeline is called from REXX and the interpreter offers variable
  access; see §5 and §6. Included in version 1, with "not available" as
  the message when no interpreter with variable access is active.

**Later (several streams):** `fanout`, `faninany`, `fanin`, `lookup`, `sort`
(on top of `buffer`), `gate`, `juxtapose`, plus `callpipe` and `addpipe` in
full, stream identifiers (`*.input:`) and labels.

## 4. Invocation

1. **TSO command `PIPE`.** A command processor with a CPPL; libc370
   recognises the CPPL at startup (BREXX/370 relies on exactly that,
   `brexx370/internals/tso-integration.md:117-124`). Messages through
   PUTLINE (`libc370/src/stdio/@@fpput.c:9-35`), console input through TGET
   (`@@fgetc.c:157-176`); not TPUT, which does nothing in the background TMP
   (knowledge base `MVS-TSO-0001`). So the same command also runs under
   IKJEFT01 in batch with SYSTSIN/SYSTSPRT.
2. **`EXEC PGM=PIPE` in batch.** PARM carries the specification (100
   characters at most). If PARM is empty, the specification is read from
   `SYSIN` (records concatenated). Messages go to `SYSPRINT`; `console`
   does not read `SYSIN` but reports "no console", so that the
   specification is not read as data.
3. **From REXX.** Three ways, in ascending order of dependency:
   - `ADDRESS TSO "PIPE …"` or a bare `"PIPE …"` under TSO: the interpreter
     LINKs the command processor with the CPPL. BREXX/370 does that today
     (`brexx370/src/hostenv.c:105-150`, length limited by the CPPL buffer);
     REKX/370 as soon as it dispatches host commands (§5.2).
   - `ADDRESS PIPE "…"` as its own host environment: faster (no load per
     call, specification without the CPPL length limit) and the
     prerequisite for `var`/`stem` and for REXX stages. Needs REKX/370
     (§5.4).
   - A REXX stage (`rexx member` or `member` as a stage name) runs as a
     coroutine in the dispatcher; its default host environment is the
     stage commands (`readto`, `peekto`, `output`, `callpipe`, …).

Entry as a host command routine: an assembler stub that goes through
`CCALL` to `@@CCALL`, because the caller (IRXEXEC) has no C runtime
(`libc370/maclib/ccall.macro:15-21`, `rekx370/asm/irxexec.asm:70-96`).
`@@CCALL` builds a runtime once on this TCB; our module sets `__stklen`
small, because the 256 KB default applies there too
(`libc370/src/mvs/crt/@@ccall.asm:384`).

## 5. Integration with REKX/370

### 5.1 What the product needs from REXX

(a) **REXX stages:** an interpreter that (1) starts a program with an
argument and returns its return code, (2) passes commands to a host
environment we supply (TSO/E convention: R1 points to five addresses:
environment name, command string, length, user token, return code; R0 =
ENVBLOCK), (3) lets us register that environment as the default
`ADDRESS`, (4) lets us read and set variables (`readto VAR`, `peekto VAR`,
`var`/`stem`), (5) holds no state outside its ENVBLOCK, so that several
instances coexist in one task, (6) may be suspended inside a host command.

(b) **`ADDRESS PIPE`:** (2) and a registration by our module (IRXSUBCM
ADD), (4) for `var`/`stem`.

### 5.2 What REKX/370 offers today

State of `rekx370` 1.0.0-dev, commit 1e5d941 of 2026-10-19, no CI yet.

| Service | State | Source |
|---|---|---|
| IRXINIT, IRXTERM, IRXJCL, exec load routine | implemented | `project.toml:112-137`, `asm/irxjcl.asm:75` |
| IRXEXEC | implemented, without EVALBLOCK, without multiple arguments | `include/irxexec.h:75-104`, `internals/ROADMAP.md:233-236` |
| Host command dispatch | **missing**: `ADDRESS env cmd` discards the command, a command clause is evaluated and discarded | `src/irx#bcom.c:3849-3851`, `src/irx#pars.c:5172-5186` |
| Calling convention of a host routine | **undefined**; only an unused placeholder | `include/irx.h:663-670` |
| SUBCOMTB | overwritten at every IRXINIT with three entries (`MVS`, `TSO`, `LINK`, routine `IRXSTAM`, which does not exist); `initial` is never read | `src/irx#init.c:186-239`, `:264-282` |
| IRXSUBCM | **missing** (work package 43 open) | `include/irxfunc.h:137-138`, `src/irx#init.c:598-600`, `internals/workpackages.md:41` |
| IRXEXCOM | **missing**; moreover the running variable pool is a C local, unreachable from the ENVBLOCK | `src/irx#bvm.c:1314`, `src/irx#exec.c:641`, `include/irxwkblk.h:137` (never written) |
| Function packages, external functions | layouts exist, nothing reads them | `include/irx.h:477-536`, no hit for `packtb` in `src/` |
| Reentrancy | no global state (rule), all modules RENT/REUS, several ENVBLOCKs per task tested | `rekx370/CLAUDE.md:53-72`, `test/tstaddr.c:483-500` |
| Own stack per IRXEXEC | 64 KB GETMAIN per call, 16 KB guard, error 11 instead of overflow | `asm/irxexec.asm:125-142`, `include/irxpars.h:61,70` |
| IRXANCHR | 64 slots per address space; `free_slot` does **not** release the slot | `include/irxanchr.h:102`, `:191-193` |

### 5.3 Assessment: coroutines and REKX/370 fit together

A first look held "suspending inside a host command" to be impossible,
because the VM keeps its state in local C variables on the IRXEXEC pool.
That is exactly what the coroutine solves: if IRXEXEC runs entirely on the
stage's stack, the whole call path (our stage function, IRXEXEC, the VM,
our host routine) stays put across a switch, including the 64 KB pool,
which is just another GETMAIN piece in that chain. Prerequisites that
REKX/370 already meets or must guarantee:

- no mutable state outside the ENVBLOCK (rule in `rekx370/CLAUDE.md:53-72`);
  the save and restore of `wkbi_stack_end` and friends around nested
  IRXEXEC calls (`src/irx#exec.c:277-287`) is per ENVBLOCK and therefore
  harmless if **every REXX stage gets its own ENVBLOCK** (one IRXINIT per
  stage, 320 B plus blocks; load modules are shared).
- the host routine receives the ENVBLOCK (R0), so we never search by TCB;
  REKX/370's own TCB searches (`irx_anchor_find_by_tcb`) must cope with
  several environments on one TCB.
- IRXANCHR slots must be reusable: ten REXX stages per pipeline exhaust 64
  slots after six pipelines in one TSO session.

Fallback if a guarantee cannot be kept: one TCB per REXX stage (ATTACH)
with an ECB handshake per record. The stage API does not change, only
`PIPSWAP` is replaced by WAIT/POST; the cost is a subtask and an SVC pair
per record. We do not plan for it.

### 5.4 What REKX/370 must deliver, in this order

| No. | Work | Corresponds in REKX |
|---|---|---|
| R1 | Host command dispatch: pass a command clause and `ADDRESS env cmd` to a routine from the SUBCOMTB, set RC, raise ERROR/FAILURE | WP-33, WP-CPS-09a-FU (`ROADMAP.md:216-217`) |
| R2 | Calling convention of the host routine per TSO/E (five addresses in R1, ENVBLOCK in R0, RC in R15), loading the routine by its name from the SUBCOMTB, passing the user token | new; replace `irx.h:663-670` |
| R3 | IRXSUBCM ADD/DELETE/UPDATE/QUERY; honour a caller-supplied SUBCOMTB and `initial` at IRXINIT instead of overwriting them | WP-43 |
| R4 | IRXEXCOM over the live variable pool: publish the pool in the work block (innermost scope, both engines), SHVBLOCK codes F/S/D/N | new |
| R5 | IRXANCHR: release the slot at IRXTERM; TCB searches tolerant of several environments per TCB | roadmap axis 4 (`ROADMAP.md:367-374`) |
| R6 | IRXEXEC: arguments and EVALBLOCK complete | WP-CPS-06b |
| R7 | Function packages (optional; `STREAMSTATE()` as a function instead of a command) | new |

**Consequences for the order in which REKX/370 is built:** R1 to R4 sit on
axis 3 (completeness) of the REKX roadmap and are standard TSO/E, not a
pipeline special case; they make `ADDRESS` and variable access usable for
every product, including httprexx, which already misses IRXEXCOM
(`httprexx/doc/rexx370-bindings.md:234-237`). Recommendation: axis 2
(retire the token walk) before R1, so that dispatch is built only once;
then R1 to R4 before the performance work (axis 1). The pipeline side needs
none of it for the prototype and for version 1 without REXX stages.

## 6. Integration with BREXX/370

Findings (`brexx370` 3.0.0, released 2026-11-02, `TODO.md:1-8`):

- Host environments are compiled in (`src/rxmvs.c:1937-1949`), all run
  through the C router `BRXSTAM`; there is no registration from outside,
  only an undocumented gap in the table (10 slots, 5 to 7 used,
  `src/rxmvs.c:76`) that the router would LINK to.
- No IRXINIT/IRXEXEC/IRXTERM, no entry other than `main()` with a command
  buffer (`CLAUDE.md:128-131`, `src/brexx.c:89-190`).
- Neither reentrant nor reusable: `rent = false`, `reus = false` with
  reasons (`mbt.toml:63-72`); every instance is its own copy of the 875 KB
  load module plus a 256 KB libc370 stack.
- Variable access in the IRXEXCOM convention through ECTENVBK: only from
  the unreleased 3.1.0 on (`CHANGELOG.md:19-31`), only while an exec runs,
  only under TSO.
- Maintenance mode: no new language functions; a change outside that scope
  is a question for the maintainer.

**Weighing the three ways:**

1. **REXX stages through BREXX:** no. A pipeline with three REXX stages
   would need three copies of 875 KB plus 768 KB of stacks, over 3 MB
   before a record flows. Plus a new interface in a product in maintenance
   mode. Technically it would work with coroutines (each copy on its own
   stack), but it contradicts the purpose of the product, which is to save
   storage.
2. **`ADDRESS PIPE` inside BREXX:** no. It needs a table change in BREXX;
   the gain over `ADDRESS TSO "PIPE …"` is one load per call saved and the
   CPPL length limit. For existing users the TSO way is enough.
3. **No integration, refer to REKX/370:** yes, with a small addition that
   lies on our side: `var`/`stem` work from a running BREXX exec (3.1.0 or
   later) if `PIPE` finds the published ENVBLOCK through ECTENVBK and uses
   its IRXEXCOM entry. The rules from the knowledge base (`MVS-TSO-0003`)
   apply: ECTENVBK is a hint, not proof; the pointer is checked against
   something we know (BREXX's eyecatcher and the plausibility of the
   IRXEXTE) before it is dereferenced. That costs us about 200 lines and
   BREXX nothing.

Recommendation: way 3. Existing users of BREXX/370 call `PIPE` as a TSO
command and get `var`/`stem` from BREXX/370 3.1.0 on; REXX stages exist
only with REKX/370. The product documentation says so.

## 7. Provenance, license and name

### 7.1 Sources we use (public documentation of the behaviour)

- IBM, *CMS Pipelines User's Guide and Reference* (z/VM, SC24-6252, and
  its predecessor editions). Public in the z/VM library.
- John P. Hartmann, *CMS/TSO Pipelines Author's Edition* (SL26-0018),
  public on IBM's VM Pipelines page. Describes the semantics of dispatcher,
  commit, record delay and the stage commands for authors. The author of
  this document is fairly, not entirely, sure of the number.
- John P. Hartmann, *CMS Pipelines Explained* (paper, several versions).
- Melinda Varian, *Plunging into Pipes* (SHARE paper), and the CMSPIP-L
  list archives (Marist) for questions of practice.
- Wikipedia, *CMS Pipelines*, for the terms.

All describe behaviour. None describes implementation in a way we could
adopt; the IBM product is not open source.

### 7.2 Rules

1. **Read no other implementation.** Neither IBM's (not accessible) nor the
   open-source re-implementations (NetRexx Pipelines/njPipes, the REXX
   pipes samples in ooRexx, others). Whoever works on the product confirms
   that on their first contribution. This also applies to tools: a task
   names the permitted sources and nothing else.
2. **No copied text.** Our documentation comes from our tests, in our
   words, with our syntax notation. No syntax diagrams, examples or
   sentences from the manuals. Examples in the book and the tests use our
   own data.
3. **Own messages.** Own prefix (`ROH`), own numbers, own texts; no IBM
   message numbers, not even as a reference.
4. **Stage names and keywords stay**, because they are the functional
   interface without which existing pipelines do not run; they are short
   English words. That is the same situation as REKX/370 towards the REXX
   language, or any Unix re-implementation.
5. **Provenance log** in `internals/provenance.md`: per behaviour the public
   source with the date it was consulted, as the knowledge base keeps it
   for HTTPD (`ECO-0002`). What we cannot source we document as our own
   decision.
6. **Wording in public:** "modelled on", "follows the conventions of";
   never "compatible with CMS Pipelines" without the maintainer's decision.
   IBM's product names (CMS Pipelines, CMS/TSO Pipelines, BatchPipes) appear
   only in the sentence "modelled on", never as part of our name, never in
   module, data set or file names.
7. **Command verb `PIPE`:** a verb, not a product name, and necessary for
   compatibility. Plus an alias with the product name, so that an
   installation that has `PIPE` taken is not blocked.

### 7.3 Name

Pattern in the ecosystem: product name `NAME/370`, repository `name370`,
high-level qualifier and FMID from three letters (`T` + three + version).

| Product | Repository | HLQ | FMID V1 | Note |
|---|---|---|---|---|
| **ROHR/370** | `rohr370` | `ROHR` | `TROH100` | German for "pipe", clearly not an IBM name, in the style of REKX/370 |
| DUCT/370 | `duct370` | `DUCT` | `TDUC100` | English, plain |
| FLUME/370 | `flume370` | `FLUME` | `TFLU100` | a channel; five letters, HLQ fits |

Decided: ROHR/370 (maintainer, 2026-12-01). Book area ML10 (the highest
assigned is ML09); the entry in the book registry is made before the first
book commit. Whether any of the names is taken as a trademark was not
checked by the author.

## 8. Effort, prototype and order

### 8.1 Rough estimate

| Phase | Contents | Effort | Dependency |
|---|---|---|---|
| 0 Prototype | dispatcher, `PIPSWAP`, streams, parser for `|` and arguments, stages `literal`, `<`, `locate`, `count`, `console`, `>`; measurement harness | 2 to 3 engineer weeks (10 to 15 issues) | none; cc370, libc370, mbt 3 |
| 1 Version 1 without REXX stages | 25 stages, `specs` subset, TSO and batch, messages, tests (dispatcher and filters as host tests with `mbt test`, file stages on MVS), SMP package, book ML10, QA | 3 to 4 months with one engineer, QA and the technical writer | phase 0 accepted |
| 2 REXX | `rexx` stages, `var`/`stem`, `ADDRESS PIPE`, stage commands | 1 to 2 months after R1 to R6 | REKX/370 R1 to R6 (themselves 1 to 2 months of REKX work) |
| 3 Several streams | stream numbers, labels, `fanout`, `faninany`, `lookup`, `sort`, full `callpipe`/`addpipe` | 2 to 3 months | phase 1 |

The numbers are experience values from FTPD and OFTPD (similar size in C),
not measurements.

### 8.2 Prototype as a feasibility study

Goal: show that coroutines run stably on the libc370 stack model, and
measure storage and throughput. Only in a throwaway container, never on a
shared system. The prototype needs no release packaging; a working
directory with `mbt.toml` is enough until the maintainer releases
version 1.

Measurements, each with its criterion fixed beforehand:

| Measurement | Method | Criterion |
|---|---|---|
| Throughput | 100 000 records FB 80 (two files, BLKSIZE 27 920): `< a | locate /x/ | count | console` and `< a | > b`; CPU time of the job step from the job log (IEF374I), not wall-clock time, because Hercules varies | `< a | > b` no slower than twice an IEBGENER copy of the same file |
| Storage | GETMAIN high-water mark per run (difference of free region before and after, plus painted stacks with high-water mark per stage) | four stages under 256 KB without QSAM buffers, under 512 KB with |
| Leaks | 1 000 pipelines in a row in one TSO session in the batch TMP | high-water mark after run 10 equals that after run 1 000 |
| Stall | `literal x | hole` without a consumer and a constructed cycle (two stages that both read first) | message with stage states, no hang, negative return code |
| End | `< big | take 10 | console` | reads at most one block past the tenth record (QSAM counter) |
| Abend in a stage | a stage with a deliberate S0C4 | orderly end, all files closed, no follow-on abend |
| Context switch | 1 000 000 records from a `literal` loop through three `hole`-like pass-through stages | CPU time per record and per switch as a number for §2 |

QA accepts against this table; the numbers go into the second edition of
this document.

### 8.3 Place in the priorities

- BREXX/370 3.0.0 has been released since 2026-11-02 (`brexx370/TODO.md:1-8`).
  REKX/370 is the next large undertaking of the ecosystem.
- The prototype touches REKX/370 in no way and can run in parallel; it ties
  up one engineer for three weeks. The list R1 to R7 goes into the REKX
  roadmap as a requirement, so that host environments are built there in
  the TSO/E form that we and httprexx need.
- **Version 1 without REXX stages stands on its own:** it replaces
  IEBGENER/SORT/IEBPTPCH chains and `EXECIO` loops in batch and TSO and is
  callable from both REXX interpreters as a TSO command. REXX stages come
  when REKX/370 has R1 to R6, without version 1 waiting for them.

### 8.4 Open points for the second edition

1. Measured numbers from §8.2 instead of the estimates in §2.
2. Region sizes of the TK5 logon procedures and the share that load module
   and QSAM buffers take of them.
3. Exact return codes and commit levels of the model from its manual, with
   an entry in the provenance log.
4. Whether `listcat` can use mvsMF's catalog code.
5. ESTAE behaviour on an abend on a stage stack (§8.2, row "Abend").

## Appendix A: stage API in C (sketch, for discussion)

```c
/* Returns 0 = ok, 12 = end of stream, <0 = pipeline error. */
int pipe_peekto(STAGE *s, int stream, const char **rec, int *len);
int pipe_readto(STAGE *s, int stream, const char **rec, int *len);
int pipe_output(STAGE *s, int stream, const char *rec, int len);
int pipe_commit(STAGE *s, int level);
void pipe_sever(STAGE *s, int side, int stream);

/* A filter stage with zero record delay: */
static int stage_locate(STAGE *s)
{
    const char *rec; int len, rc;
    if ((rc = pipe_commit(s, 0)) != 0) return rc;
    while ((rc = pipe_peekto(s, 0, &rec, &len)) == 0) {
        if (matches(s, rec, len) && (rc = pipe_output(s, 0, rec, len)) != 0) break;
        if ((rc = pipe_readto(s, 0, &rec, &len)) != 0) break;
    }
    return rc == 12 ? 0 : rc;
}
```

`pipe_output` is the only place where the producer blocks; the buffer `rec`
belongs to the producer until it returns. The host tests check the
dispatcher with a host version of `PIPSWAP` (setjmp/longjmp on the host);
the file stages run only on MVS.

## Appendix B: facts from the ecosystem this document rests on

- Stack: `cc370/cc370/gcc/config/i370/i370.h:340-359` (R13 stack and
  frame, R12 base, R11 arguments), `cc370/macros/pdpprlg.macro:46-59`,
  `cc370/macros/pdpepil.macro:19-24`, `cc370/macros/pdptop.copy:68-89`
  (DSA, NAB at 76). No limit check, no extension:
  `libc370/src/mvs/crt/@@crt0.asm:51-53`. No `alloca`.
- Runtime anchors without a register: `libc370/src/mvs/crt/@@crtget.c:17-36`,
  `@@grtget.c:11-14`; one GRT per load module instance: knowledge base
  `ECO-0006`.
- Threads are subtasks (ATTACH): `libc370/src/mvs/thread/@@ctcrtx.c:100-107`;
  no coroutines in libc370: `libc370/internals/dignus-ideen.md:63`, `:531-545`.
- `fopen` names and modes: `libc370/src/stdio/@@fpopn.c:68-128`,
  `@@fpmode.c:42-58`; QSAM/BSAM choice: `@@aopen.asm:187-241`.
- Calling convention C and assembler:
  `libc370/docs/books/guide/pg-asm.typ:65-139`, `:164-186`, `:224-253`.
- REKX/370: see table §5.2; httprexx as a consumer:
  `httprexx/doc/rexx370-bindings.md`, `httprexx/src/httprexx.c:278-328`.
- BREXX/370: see §6; TSO commands by LINK with the CPPL:
  `brexx370/src/hostenv.c:105-150`.
