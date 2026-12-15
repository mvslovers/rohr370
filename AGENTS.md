# rohr370 — project context

Extends the root `CLAUDE.md` of the mvslovers workspace (`~/repos/mvs/CLAUDE.md`),
which always applies first; nothing here overrides it. `CLAUDE.md` in this
repository only includes this file, so every tool reads the same text.

The design, the plan and the reasons behind them:
[internals/architecture.md](internals/architecture.md). Read it before you
change anything in this repository; a change that contradicts it either
updates the document in the same PR or does not happen.

## Status

**Prototype.** The feasibility prototype of architecture.md §8.2 is merged
and was accepted as a feasibility study on 2026-12-15: dispatcher, parser, a
small set of stages and the measurement harness (`mbt run measure`). Results
are in `internals/results.md`, the throughput findings in architecture.md
§9. It is not version 1. The maintainer releases each further step separately;
do not start version 1 without that release, and do not open GitHub issues
for work that has not been released.

## Names

| What | Name |
|---|---|
| Product name (prose, titles, books, release pages) | ROHR/370 |
| Repository, config, paths, anything a machine reads | `rohr370` |
| Data set high-level qualifier | `ROHR` |
| SMP FMID of version 1 | `TROH100` (one FMID per minor release, `TROH` + major + minor + `0`) |
| Command verb | `PIPE` (compatibility with existing pipelines), alias `ROHR` |
| Message prefix | `ROH` |
| Book area | ML10 |

First mention in a document: "ROHR/370 (rohr370)". The product is "modelled
on" CMS Pipelines; it is never called "CMS Pipelines", "CMS/TSO Pipelines",
"BatchPipes" or "compatible with" any of them. Those are IBM's names and
appear only in the sentence that says what the model is.

## Clean-room rules

ROHR/370 is an independent implementation written from public documentation
of the behaviour. These rules bind every contributor and every tool:

- **Read only public documentation of the behaviour**: the sources listed in
  architecture.md §7.1. Read no implementation of a pipeline processor, not
  IBM's and not any open-source re-implementation in any language. A task
  that needs to know how something behaves consults the manual and then
  tests it; it never consults code.
- **Copy no text.** Our documentation is written from our own tests, in our
  own words, with our own syntax notation. No syntax diagrams, examples or
  sentences from the manuals; examples use our own data.
- **Own messages**: prefix `ROH`, our own numbers, our own texts. No IBM
  message numbers, also not as a reference.
- **Stage names and option keywords stay** as the model documents them,
  because they are the functional interface without which existing
  pipelines do not run.
- **Provenance log**: `internals/provenance.md` records, per behaviour, the
  public source it was taken from and the date it was consulted. A
  behaviour we cannot source is recorded as our own decision.
- A contributor's first PR states that they have read no other
  implementation.

## Dispatcher and storage principles

The target's hard limits in the root `CLAUDE.md` apply (storage first,
24-bit addressing, C99 without VLAs, EBCDIC, no POSIX, static linking).
On top of them:

- **Stages are coroutines**, each with its own stack, all in one task.
  No threads, no subtasks per stage. The context switch is one assembler
  routine (RENT, REUS); everything else is C.
- **Records are not copied.** The producer owns the buffer until `output`
  returns; the consumer sees address and length. A stage that changes a
  record copies into its one output buffer, which grows on demand and is
  capped at 32 KB. The core allocates nothing per record.
- **Every stage stack carries a guard word** that the dispatcher checks at
  every switch and at the stage's end, because cc370's prologue checks no
  stack limit. Stack sizes are constants per stage class, taken from
  measurements with painted stacks, not guesses.
- **No `malloc` in a per-record path.** libc370's `malloc` is one GETMAIN
  per call; control blocks come from a small pool the core manages.
- **The dispatcher runs on its own stack**, never on the caller's, so that
  it also works when called as a host command from a REXX interpreter whose
  stack is small.
- **Semantics that must match the model exactly** (zero record delay,
  return codes 0 and 12, commit before data flows, end-of-stream
  propagation in both directions, the specification syntax) are listed in
  architecture.md §1.4. A deviation is documented as such.

## REXX interpreters

- **REKX/370 (rekx370)** is the REXX partner. REXX stages and `ADDRESS PIPE`
  need from it the items R1 to R7 in architecture.md §5.4 (host command
  dispatch, the TSO/E host command routine convention, IRXSUBCM, IRXEXCOM
  over the live variable pool, IRXANCHR slot reuse, complete IRXEXEC,
  optionally function packages). Each REXX stage gets its own ENVBLOCK.
  rohr370 never links against rekx370 and never declares it as a
  dependency; it resolves `IRX*` entry points at run time, as httprexx does.
- **BREXX/370 (brexx370)**: no REXX stages, no host environment inside
  BREXX. `PIPE` is reachable from BREXX as a TSO command (`ADDRESS TSO`);
  `var` and `stem` work from a running BREXX exec through its published
  IRXEXCOM-convention routine (BREXX/370 3.1.0 or later), with the
  ECTENVBK pointer validated against something we know before it is
  dereferenced. Nothing in brexx370 changes for rohr370.

## Order of work

1. **Prototype** (architecture.md §8.2): dispatcher, context switch,
   streams, the stages `literal`, `<`, `locate`, `count`, `console`, `>`,
   and the measurement harness. Every measurement in the table has its
   acceptance criterion written down before the run; QA accepts against
   that table. Measurements run in a throwaway container, never on a
   shared system; CPU time from the job log, not wall-clock time.
2. **Version 1 without REXX stages**: the stage list in architecture.md §3,
   TSO command and batch program, messages, host tests for the dispatcher
   and the filters, MVS tests for the file stages, SMP package, book ML10.
3. **REXX**: stages, `var`/`stem`, `ADDRESS PIPE`, once rekx370 has R1–R6.
4. **Several streams**: `fanout`, `faninany`, `lookup`, `sort`, full
   `callpipe`/`addpipe`.

## Branches and pull requests

- Work goes to `main` by feature branch and PR; `Fixes #n` closes the issue.
  Only the initial commit went to `main` directly.
- Commit messages in English, saying what and why. No tool trailers, no
  mention of any tool that helped write code or text.
- Every GitHub issue gets a milestone when it is opened.
