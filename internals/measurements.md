# Prototype measurements: criteria

The criteria of architecture.md section 8.2, copied here before the first
measured run so that a later edit of this file shows in the history. The
numbers are the criteria of the concept; nothing in this file may be
loosened after a run. Method details and results are added below the table
in later commits (results in `internals/results.md`).

| # | Measurement | Method | Criterion |
|---|---|---|---|
| 1 | Throughput | 100 000 records FB 80 (two files, BLKSIZE 27 920): `< a \| locate /x/ \| count \| console` and `< a \| > b`; CPU time of the job step from the job log (IEF374I), not wall-clock time | `< a \| > b` no slower than twice an IEBGENER copy of the same file |
| 2 | Storage | GETMAIN high-water mark per run (difference of free region before and after, plus painted stacks with high-water mark per stage) | four stages under 256 KB without QSAM buffers, under 512 KB with |
| 3 | Leaks | 1 000 pipelines in a row in one TSO session in the batch TMP | high-water mark after run 10 equals that after run 1 000 |
| 4 | Stall | `literal x \| hole` without a consumer and a constructed cycle (two stages that both read first) | message with stage states, no hang, negative return code |
| 5 | End | `< big \| take 10 \| console` | reads at most one block past the tenth record (QSAM counter) |
| 6 | Abend in a stage | a stage with a deliberate S0C4 | orderly end, all files closed, no follow-on abend |
| 7 | Context switch | 1 000 000 records from a `literal` loop through three `hole`-like pass-through stages | CPU time per record and per switch as a number for section 2 |
