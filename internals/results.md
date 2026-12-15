# Prototype measurements: results

Results of the measurements of architecture.md section 8.2 against the
criteria in `internals/measurements.md`, which were fixed before the first
run and are not changed here. Harness: `mbt run measure` (`measure/`), which
submits batch jobs, reads the job log and takes CPU time from IEF374I. The
numbers come from one throw-away target container on a shared host; the
host is noisy (single runs of one and the same step vary by a factor of two
to three), so every figure is the median of several runs in one job, with
the range given where it matters.

## Table

| # | Measurement | Result | Criterion | |
|---|---|---|---|---|
| 1 | Throughput, 100 000 records FB 80 | `< a \| > b` 1.60 s, IEBGENER 0.31 s (medians of 7): ratio 5.2. `< a \| locate \| count` 3.81 s | at most 2x IEBGENER | **not met** |
| 2 | Storage | five stages (the criterion's four plus the `console` sink) 90 112 bytes taken without file buffers; with the two file stages and QSAM/RFILE buffers 143 360 bytes; stack high water 0.5 to 1.7 KB of 8 KB (16 KB for file stages) | under 256 KB / under 512 KB | met |
| 3 | Leaks | free region after run 1, 10, 100 and 1 000 identical (8 007 649 bytes), all pools empty | high water after run 10 equals run 1 000 | met |
| 4 | Stall | `rohcommit 1 \| copy \| hole`: message with the state of all three stages, the stream each waits on and a cycle report, return code -3, no hang; further stall and cycle cases in TSTDISP (30 of 30) | message, no hang, negative return code | met |
| 5 | End | `< big \| take 10 \| console`: one block read, the same as `take 0`; `take 349` two blocks, `take 699` three | at most one block past the tenth record | met |
| 6 | Abend in a stage | S0C4 and S0C9 in a stage: pipeline ends with ROH_E_ABEND and a message naming the code, control blocks freed, files closed and scratched, no allocation left, next pipeline runs, 20 abends in a row (TSTABEND 13 of 13) | orderly end, files closed, no follow-on abend | met |
| 7 | Context switch, 1 000 000 records through three `copy` stages | 8 switches per record. Best of 5 runs 26.5 us per record and 3.3 us per switch; median 33.4 us per record and 4.2 us per switch. A bare machine switch (two coroutines, no dispatcher) costs 0.4 to 0.8 us | a number | measured |

## Row 1: what the numbers say

The row is a real failure against the fixed criterion. It is not caused by
one defect that can be fixed in the file stages; it is a property of
record-at-a-time coroutines with a switch of 3 to 4 us on this target.

CPU seconds for 100 000 records, medians of 7 runs in one job:

| Step | CPU |
|---|---|
| IEBGENER (the criterion) | 0.31 |
| Baseline program, read and write through RFILE, no pipeline | 0.73 |
| Baseline program, read and write through stdio record mode | 1.29 |
| `rohloop \| hole`: two stages, no I/O | 1.01 |
| `< a \| hole` | 1.28 |
| `rohloop \| > b` | 1.78 |
| `< a \| > b` (the measured pair) | 1.60 to 1.76 |

- The criterion allows 0.62 s. The record-by-record copy through the libc370
  I/O interface (RFILE, no pipeline) took 0.73 s in the job above; measured
  interleaved with IEBGENER in the QA run it came to about 1.5 to 2x
  IEBGENER (single ratios 0.7 to 2.3 on this noisy host). So the gap to the
  criterion is not in the file interface: it lies in the pipeline layer
  (3.6x and more against IEBGENER for the same copy).
- A pipeline with two stages and no I/O costs about 1.0 s, 10 us per
  record, two to four switches per record.
- Before this work the same pair took about 8 times IEBGENER. Three changes
  brought it to 5: the dispatcher hands over directly from stage to stage
  (16 to 8 switches per record in row 7), the file stages use RFILE instead
  of stdio record mode, and the build uses -O2.
- Whether the criterion can be met, by passing blocks between adjacent
  file stages or by cutting the cost of the switch path, or has to be stated
  as an absolute number per record, was left to the second edition; the
  criterion in `internals/measurements.md` is unchanged. The answer is
  below ("Row 1: second pass") and in architecture.md §9: block passing
  meets the row, the switch path alone does not. About 3 us of each switch
  was C code around the assembler switch; the bare machine switch is 0.4 to
  0.8 us (row 7).

## Row 6: how an abend in a stage is handled

The pipeline runs under one ESTAE-style retry guard that lives on the
caller's stack: `roh_guard(run_body, pl)` (`src/roh#disp.c:307`) calls
`try()` (`src/roh#swp.c:93`) there. A stage abends on its own stack or on the
dispatcher stack, both obtained by GETMAIN. The retry does not resume on
the failing stack: `try()` returns on the caller's stack with the abend code, and the stage and
dispatcher stacks are abandoned. The dispatcher marks all stages ended,
issues the message with the code and the stage that was running, and runs
the cleanup routines of the stages (closing and scratching files) on the
caller's stack. `roh_pl_free` then frees the stacks and control blocks
(`src/roh#run.c:11`, `src/roh#ctl.c:110`). Nothing on an abandoned stack is
used after the return.

## Deviations from the method

- Row 2 takes the storage of a run as the drop of the largest free block
  of the region (to 256 bytes) and adds the painted stack high water per
  stage; it is a GETMAIN high-water figure of the run, not an RMF value.
- Row 4 constructs the stall with `rohcommit 1 | copy | hole`, because
  `literal x | hole` ends normally in the prototype (the literal stage
  ends, `hole` sees end of stream). The constructed cycle of two stages that
  both read first is covered by TSTDISP.
- Row 5 counts I/O of the unit of the big file in the job log (I/O COUNT of
  the step). `take 0` already shows one block, the block the first read
  fetches; `take 10` shows the same number.
- Row 7 has a start-up part (a pipeline of one record, 0.06 to 0.12 s)
  that is subtracted.
- The throughput figures of row 1 are from the final build; an earlier
  3-run median in the log of the work (ratio 1.5) was an outlier of a noisy
  period and is not a result.

## Row 1: second pass (2026-12-15)

The investigation for the second edition of the concept
(architecture.md §9) measured where the time of row 1 goes, what block
passing between adjacent file stages gains, and what a leaner switch path
brings. Same method as above: one throwaway container, CPU from IEF374I,
medians of seven steps interleaved in one job, range given; the host was
noisier than in the first pass (load 2 to 9 on four cores), so the
absolute figures differ from the table above and only ratios within one
job are compared. Harness: `mbt run measure -- 1 1a 1b 7 --runs 7`.

### Block passing and its controls (`1b`), prototype as merged

| Step | CPU, median of 7 | Range | Ratio to IEBGENER |
|---|---|---|---|
| IEBGENER | 0.25 s | 0.20 to 0.47 | 1.00 |
| `ROHCOPY RFILE`: record copy through libc370, no pipeline | 0.42 s | 0.31 to 0.74 | 1.68 |
| `ROHCOPY BLOCK`: block copy through libc370, no pipeline (both DDs RECFM=U) | 0.11 s | 0.07 to 0.26 | 0.44 |
| `< a \| > b`, records | 1.34 s | 1.02 to 1.87 | 5.36 |
| `< a \| > b`, blocks (both DDs overridden to RECFM=U, BLKSIZE 27 920) | 0.19 s | 0.12 to 0.23 | **0.76** |
| `rohloop 100000 \| hole` | 0.73 s | 0.56 to 1.02 | 2.92 |

The block-passed copy was written once more to a catalogued data set and
read back with the FB attributes: 100 000 records, 8 000 000 bytes.

### The same job with the leaner switch path

Variant: `roh_block` inlined into the stage API, `readto` blocks in place,
`rohloop` measures its text once, `>` hands an F record to `rwrite` as it
is. MVS tests of the variant: 314 assertions passed.

| Step | CPU, median of 7 | Range | Ratio to IEBGENER |
|---|---|---|---|
| IEBGENER | 0.24 s | 0.21 to 0.29 | 1.00 |
| `ROHCOPY RFILE` | 0.42 s | 0.36 to 0.56 | 1.75 |
| `ROHCOPY BLOCK` | 0.11 s | 0.11 to 0.14 | 0.46 |
| `< a \| > b`, records | 1.10 s | 1.00 to 1.53 | 4.58 |
| `< a \| > b`, blocks | 0.19 s | 0.14 to 0.23 | 0.79 |
| `rohloop 100000 \| hole` | 0.45 s | 0.39 to 0.64 | 1.88 |
| `rohloop 1 \| hole` (start-up) | 0.07 s | 0.06 to 0.09 | 0.29 |
| IEFBR14 step | 0.00 s | 0.00 | 0.00 |

### Decomposition (`1a`) and row 7 with the leaner switch path

| Step | Prototype as merged (this pass) | Leaner switch path |
|---|---|---|
| `ROHCOPY STDIO` | 1.44 s | 0.86 s |
| `ROHCOPY RFILE` | 0.78 s | 0.41 s |
| `rohloop 100000 \| hole` | 1.14 s | 0.56 s |
| `< a \| hole` | 1.59 s | 0.70 s |
| `rohloop 100000 \| > b` | 2.37 s | 0.75 s |
| `< a \| > b` | 2.35 s | 1.00 s |
| `rohloop 1 \| hole` | 0.08 s | 0.08 s |
| `ROHSWB`: 2 000 000 bare switches | 0.98 s | 0.64 s |
| `ROHSWB`: 2 000 000 calls | 1.45 s | 1.03 s |

The two `ROHSWB` steps run code the variant did not touch and differ by
35 and 29 per cent: this table shows the host's load at the two times as
much as the variant. The pair of `1b` jobs above, whose controls agree to
0.01 s, is the comparison; this one is kept for the decomposition. In
every job the call of a one-line function cost 1.5 to 1.7 times the bare
switch (0.52 to 0.73 us against 0.32 to 0.49 us).

Row 7 (1 000 000 records through three `copy` stages, 8 switches per
record): 14.6 us per record and 1.83 us per switch (median of 7 runs, 14.4 to 16.6 s net for 1 000 000 records; prototype: 26.5 to 33.4 s, 3.3 to 4.2 us per switch). The row has no control in its job; the bare switch in the `1a` jobs of the two passes was 0.42 and 0.32 us, so about a quarter of the difference is the host and the rest the variant: a switch through the dispatcher cost ten bare switches in the prototype and 5.7 now.

### Reading

- The record interface of libc370 alone is 1.7 times IEBGENER: no pipeline
  that moves one record per `rread`/`rwrite` can meet row 1.
- Block passing between `<` and `>` meets row 1 with room (0.76); what is
  left above the plain block copy is the start-up of the program
  (0.07 s for a pipeline of one record against 0.00 s for an
  IEFBR14 step), not per-record work.
- The leaner switch path takes 36 per cent off the pipeline without I/O
  and 15 per cent off the record copy; it does not reach the criterion on
  its own.
- The profile of the switch path (instruction counts on the listing, cost
  per call and per switch) is in architecture.md §9.2.

## Reproduce

Against a throw-away target container NAME, in this order:

1. `mbt build --all`
2. `mbt deploy --target NAME --reallocate`
3. `mbt test --mvs --target NAME` (rows 4 and 6 need the test programs
   TSTDISP and TSTABEND on the target)
4. `mbt run measure --target NAME -- setup` (once; creates the big file)
5. `mbt run measure --target NAME -- 1 2 3 4 5 6 7 --runs 5`
6. `mbt run measure --target NAME -- 1a 1b 7 --runs 7` (the second pass of
   row 1: switch cost, block passing, switches per record)
