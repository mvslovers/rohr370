# ROHR/370

ROHR/370 (rohr370) is a pipeline processor for MVS 3.8j, modelled on the
conventions of CMS Pipelines: a `PIPE` command whose stages pass records
from one to the next by pointer, in one task, without intermediate files.
Where today a job chains IEBGENER, SORT and IEBPTPCH, or a REXX exec loops
over EXECIO, a pipeline does it in one command and in little storage. It is
written in C99 and S/370 assembler for the cc370 toolchain, like the other
products of the mvslovers ecosystem.

Status: **prototype, a feasibility study; nothing to install yet.** The
architecture and the plan are in
[internals/architecture.md](internals/architecture.md), the measurements of
the prototype in [internals/results.md](internals/results.md). The product
is an independent implementation written from public documentation of the
behaviour; it contains no code and no text from any other implementation.

## License

MIT, see `LICENSE`.
