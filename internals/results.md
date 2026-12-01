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
  as an absolute number per record, is a decision for the architect and is
  left to the second edition; the criterion in `internals/measurements.md`
  is unchanged. About 3 us of each switch is C code around the assembler
  switch (blocking, output, counters); the bare machine switch is 0.4 to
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

## Reproduce

Against a throw-away target container NAME, in this order:

1. `mbt build --all`
2. `mbt deploy --target NAME --reallocate`
3. `mbt test --mvs --target NAME` (rows 4 and 6 need the test programs
   TSTDISP and TSTABEND on the target)
4. `mbt run measure --target NAME -- setup` (once; creates the big file)
5. `mbt run measure --target NAME -- 1 2 3 4 5 6 7 --runs 5`
