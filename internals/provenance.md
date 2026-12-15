# Provenance log

One line per behaviour of the prototype: where it comes from and when it was
consulted (architecture.md section 7.2, rule 5). No other implementation of a
pipeline dispatcher was read for the prototype; the only sources are the
concept itself (architecture.md, which summarises the public documentation
listed in section 7.1) and the libc370 headers and sources of this ecosystem.
The public documents of section 7.1 were not consulted again while the
prototype was written; the behaviours below that the concept states come from
the concept's text, dated 2026-12-01. What neither source states is recorded
as our own decision.

| Behaviour | Source | Date |
|---|---|---|
| Zero record delay: a record offered is consumed before the producer continues | architecture.md 1.1, 1.4 | 2026-12-01 |
| Commit levels, `commit(level)`, a stage waits until all others reached the level | architecture.md 1.1, 1.4 | 2026-12-01 |
| `peekto`, `readto`, `output` return codes: 0 ok, 12 end of stream or not connected | architecture.md 1.1, Appendix A | 2026-12-01 |
| Severing an input or output stream | architecture.md 1.1, Appendix A | 2026-12-01 |
| Stage names `<`, `>`, `console`, `count`, `locate`, `take`, `hole`, `literal`, `copy`, with abbreviations | architecture.md 3 | 2026-12-01 |
| One stack per stage and one machine-level switch, the rest in C | architecture.md 1.2, 2 | 2026-12-01 |
| A stage that returns without having committed commits level 0 implicitly | own decision | 2026-12-01 |
| An unconnected output stream returns 12 from `output` | own decision | 2026-12-01 |
| Literal text is trimmed of blanks around the delimiters | own decision | 2026-12-01 |
| The specification is split at the separator before the delimited strings are looked at | own decision | 2026-12-01 |
| The return code of a pipeline is the first pipeline error (negative), else the largest positive stage return code | own decision | 2026-12-01 |
| `>>` is parsed and rejected as not defined in the prototype | own decision | 2026-12-01 |
| `>` creates a new data set with space cyl(5,20) and takes RECFM, LRECL and BLKSIZE from the first file read in the pipeline | own decision | 2026-12-01 |
| The host build has no file stages | own decision | 2026-12-01 |
| File stages read and write through the libc370 RFILE interface where the DD carries attributes, otherwise through stdio in record mode; BLKSIZE of a new file is derived from LRECL (largest multiple not above 27 920 for fixed, 27 998 for variable) | own decision, from the libc370 headers | 2026-12-01 |
| Stall: when no stage is ready and not all have ended, the dispatcher writes the stage states and the stream each waits on, looks for a cycle among the waiting streams and ends the pipeline with return code -3 | own decision | 2026-12-01 |
| The dispatcher hands the processor directly from a blocking stage to the next ready stage and runs only when nothing is ready or a stage has ended | own decision | 2026-12-01 |
| The count of switches is the count of machine-level context switches | own decision | 2026-12-01 |
| Region storage of a run is the drop of the largest free block of the region, measured to 256 bytes | own decision | 2026-12-01 |
| Messages with the prefix `ROH` (numbers 001 to 015, 020, 030 to 035, 090 to 094): own numbers and texts | own decision | 2026-12-01 |
| A `<` whose consumer takes blocks offers each block as one record; `>` writes it as one block (block passing between adjacent file stages, architecture.md 9.3) | own decision | 2026-12-15 |
| A RECFM=U data set is read and written as blocks of their own length, through RFILE and stdio alike: a record is the block; a record of 0 bytes cannot be written to it (`ROH035E`) | own decision, from the libc370 headers | 2026-12-15 |
| The stage API blocks without a call but the machine switch; a waiting `readto` blocks in place | own decision | 2026-12-15 |
