"""The prototype measurements of architecture.md 8.2 (issue #1).

    mbt run measure --target NAME -- [setup|1|1a|1b|2|3|4|5|6|7|all] [--runs N]

Each measurement submits its jobs through mvsMF, keeps the raw spool in
build/measure/ and prints the numbers it takes from it.  The criteria are
in internals/measurements.md and are not touched here: this script
reports the value and says whether it meets them.  The data sets live on
a volume of their own (BIGVOL, unit BIGUNIT) so that the I/O count of
the unit of the big file counts nothing else."""
import json
import os
import re
import statistics
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mvsmf import Client, MvsMFError  # noqa: E402

BIGVOL = os.environ.get("MEAS_BIGVOL", "PUB001")
BIGUNIT = os.environ.get("MEAS_BIGUNIT", "190")
OUTDIR = "build/measure"
RECS = 100000
TEXT = "ROHR/370 prototype measurement record 0123456789 abcdefghijklmn x"  # 64, SYSIN card limit
assert len("rohloop 100000 " + TEXT) <= 80
DCB = "DCB=(RECFM=FB,LRECL=80,BLKSIZE=27920)"
BLOCK_RECS = 27920 // 80

c = Client()
HLQ = c.hlq
TESTLIB = f"{HLQ}.ROHR370.V0R1M0D.TESTLIB"
DS_A = f"{HLQ}.ROHR.MEAS.A"


def jobcard(name):
    return (f"//{name} JOB (1),'ROHR MEAS',CLASS={c.jobclass},"
            f"MSGCLASS={c.msgclass},REGION=8M\n")


def steplib(test=False):
    if test:
        return f"//STEPLIB  DD DSN={TESTLIB},DISP=SHR\n//         DD DSN={c.linklib},DISP=SHR\n"
    return f"//STEPLIB  DD DSN={c.linklib},DISP=SHR\n"


def sysout():
    return ("//SYSPRINT DD SYSOUT=*\n//SYSTERM  DD SYSOUT=*\n"
            "//SYSTSPRT DD SYSOUT=*\n//SYSUDUMP DD SYSOUT=*\n")


def pipe_step(step, spec, dds="", pgm="PIPE"):
    """EXEC of PIPE (or PIPEDBG) with the specification in SYSIN."""
    return (f"//{step} EXEC PGM={pgm}\n" + steplib() + sysout() + dds
            + "//SYSIN    DD *\n" + spec + "\n/*\n")


def temp_out(dd="OUT"):
    return (f"//{dd} DD DSN=&&O,DISP=(NEW,DELETE),\n"
            f"//         UNIT=SYSDA,VOL=SER={BIGVOL},\n"
            f"//         SPACE=(CYL,(12,2)),{DCB}\n")


def in_dd(dd="IN", dsn=None):
    return f"//{dd} DD DSN={dsn or DS_A},DISP=SHR\n"


# ---- reading the spool ------------------------------------------------------------

STEP_RE = re.compile(
    r"IEF374I STEP /(\S+)\s*/ STOP\s+\S+ CPU\s+(\d+)MIN (\d+\.\d+)SEC "
    r"SRB\s+(\d+)MIN (\d+\.\d+)SEC VIRT\s+(\d+)K SYS\s+(\d+)K")
BANNER_RE = re.compile(r"STEP NAME:\s+(\S+)")
PAIR_RE = re.compile(r"(\b[0-9A-F]{3})/(\w{4,6})\s+(\d+)")


def parse(text):
    """{step: {cpu, srb, virt, io{unit: count}, out}}"""
    steps = {}
    for m in STEP_RE.finditer(text):
        steps[m.group(1)] = {
            "cpu": int(m.group(2)) * 60 + float(m.group(3)),
            "srb": int(m.group(4)) * 60 + float(m.group(5)),
            "virt": int(m.group(6)), "io": {}, "out": ""}
    for chunk in text.split("STEP NUMBER:")[1:]:
        bm = BANNER_RE.search(chunk)
        if not bm or bm.group(1) not in steps:
            continue
        io = {}
        for line in chunk.splitlines():
            if line.startswith("*"):
                for u, t, n in PAIR_RE.findall(line):
                    io[f"{u}/{t}"] = int(n)
        steps[bm.group(1)]["io"] = io
    names = "|".join(re.escape(n) for n in steps)
    hdr = re.compile(rf"^--- ((?:{names}) (?:SYSPRINT|SYSTERM|SYSTSPRT)|[A-Z0-9#$@]+ [A-Z0-9#$@]+) ---$", re.M)
    pos = list(hdr.finditer(text))
    for i, m in enumerate(pos):
        body = text[m.end() + 1:pos[i + 1].start() if i + 1 < len(pos) else len(text)]
        parts = m.group(1).split()
        if parts[0] in steps and parts[1] in ("SYSPRINT", "SYSTERM", "SYSTSPRT"):
            steps[parts[0]]["out"] += body
    return steps


def run(name, body, label):
    in_data = False
    for line in body.splitlines():
        if line.startswith("//"):
            in_data = line.rstrip().endswith(" *")
        elif line.startswith("/*"):
            in_data = False
        if (line.startswith("//") and len(line) > 71) or (in_data and len(line) > 80):
            raise SystemExit(f"card too long for the reader: {line}")
    _, jid, text = c.submit(jobcard(name) + body)
    os.makedirs(OUTDIR, exist_ok=True)
    with open(f"{OUTDIR}/{label}.txt", "w") as f:
        f.write(text)
    print(f"  job {name} {jid}: {label}")
    return parse(text), text


def msg(out, num):
    return re.findall(rf"^ROH{num}[A-Z]\b.*$", out, flags=re.M)


def numbers(out):
    return [l.strip() for l in out.splitlines() if l.strip().isdigit()]


def all_passed(out):
    m = re.search(r"=== \w+: (\d+)/(\d+) passed ===", out)
    return bool(m) and m.group(1) == m.group(2)


def med(xs):
    return statistics.median(xs)


# ---- setup --------------------------------------------------------------------------

def setup():
    print("setup: the big file")
    body = (
        "//DEL     EXEC PGM=IEFBR14\n"
        f"//A DD DSN={DS_A},DISP=(MOD,DELETE),\n"
        "//         UNIT=SYSDA,SPACE=(TRK,1)\n"
        + pipe_step("GEN", f"rohloop {RECS} {TEXT}\n| > DD:OUT",
                    f"//OUT DD DSN={DS_A},DISP=(NEW,CATLG,DELETE),\n"
                    f"//         UNIT=SYSDA,VOL=SER={BIGVOL},\n"
                    f"//         SPACE=(CYL,(12,2)),{DCB}\n")
        + pipe_step("CNT", "< DD:IN | count | console", in_dd()))
    st, _ = run("ROHSET", body, "setup")
    n = numbers(st["CNT"]["out"])
    ok = bool(n) and int(n[0]) == RECS
    print(f"  GEN cpu {st['GEN']['cpu']:.2f}s; records in the file: {n[0] if n else '?'}"
          f" {'ok' if ok else 'WRONG'}")
    return ok


# ---- 1: throughput ----------------------------------------------------------------

def m1(runs):
    print("1 Throughput")
    body = ""
    for k in range(runs):
        body += pipe_step(f"P{k}", "< DD:IN | > DD:OUT", in_dd() + temp_out())
        body += (f"//G{k} EXEC PGM=IEBGENER\n//SYSPRINT DD SYSOUT=*\n"
                 f"//SYSUT1 DD DSN={DS_A},DISP=SHR\n"
                 f"//SYSUT2 DD DSN=&&O,DISP=(NEW,DELETE),\n"
                 f"//         UNIT=SYSDA,VOL=SER={BIGVOL},\n"
                 f"//         SPACE=(CYL,(12,2)),{DCB}\n//SYSIN DD DUMMY\n")
        body += pipe_step(f"L{k}", "< DD:IN | locate /x/ | count | console", in_dd())
    st, _ = run("ROHM1", body, "m1-throughput")
    pc = [st[f"P{k}"]["cpu"] for k in range(runs)]
    gc = [st[f"G{k}"]["cpu"] for k in range(runs)]
    lc = [st[f"L{k}"]["cpu"] for k in range(runs)]
    n = numbers(st["L0"]["out"])
    r = {"pipe_copy_cpu": pc, "iebgener_cpu": gc, "locate_count_cpu": lc,
         "locate_count_records": n[0] if n else None,
         "ratio": med(pc) / med(gc) if med(gc) else None}
    r["pass"] = r["ratio"] is not None and r["ratio"] <= 2.0
    print(f"  < a | > b            cpu {pc}  median {med(pc):.2f}s")
    print(f"  IEBGENER             cpu {gc}  median {med(gc):.2f}s")
    print(f"  < a | locate | count cpu {lc}  median {med(lc):.2f}s  records {r['locate_count_records']}")
    print(f"  ratio {r['ratio']:.2f} (criterion: at most 2.00)  -> {'PASS' if r['pass'] else 'FAIL'}")
    return r


def m1a(runs):
    """Where the CPU of row 1 goes (not a row of the table)."""
    print("1a Throughput, decomposed")
    out = temp_out()
    parts = [
        ("copy_stdio", "ROHCOPY", "STDIO", in_dd() + out),
        ("copy_rfile", "ROHCOPY", "RFILE", in_dd() + out),
        ("rohloop_hole", "PIPE", "rohloop 100000 | hole", ""),
        ("read_hole", "PIPE", "< DD:IN | hole", in_dd()),
        ("rohloop_write", "PIPE", f"rohloop 100000 {TEXT}\n| > DD:OUT", out),
        ("read_write", "PIPE", "< DD:IN | > DD:OUT", in_dd() + out),
        ("empty", "PIPE", "rohloop 1 | hole", ""),
        ("swap_bare", "ROHSWB", "'1000000'", ""),
        ("calls_bare", "ROHSWB", "'1000000,C'", ""),
        ("swap_empty", "ROHSWB", "'1'", ""),
    ]
    body = ""
    for k in range(runs):
        for i, (tag, pgm, spec, dds) in enumerate(parts):
            step = f"A{i}K{k}"
            if pgm in ("ROHCOPY", "ROHSWB"):
                body += f"//{step} EXEC PGM={pgm},PARM={spec}\n" + steplib() + sysout() + dds
            else:
                body += pipe_step(step, spec, dds, pgm=pgm)
    st, _ = run("ROHM1A", body, "m1a-decomposed")
    r = {}
    for i, (tag, _, _, _) in enumerate(parts):
        cpu = [st[f"A{i}K{k}"]["cpu"] for k in range(runs)]
        r[tag] = cpu
        print(f"  {tag:14} cpu {cpu}  median {med(cpu):.2f}s")
    return r


UDCB = "DCB=(RECFM=U,BLKSIZE=27920)"
DS_B = f"{HLQ}.ROHR.MEAS.B"


def m1b(runs):
    """Block passing between adjacent file stages (not a row of the table):
    the same copy with both DDs overridden to RECFM=U, so that < offers a
    whole block as one record and > writes it as one block.  Controls in
    the same job: IEBGENER, the record copy and the block copy through
    libc370 without a pipeline, and the pipeline without I/O."""
    print("1b Throughput, block passing")
    u_in = f"//IN DD DSN={DS_A},DISP=SHR,{UDCB}\n"
    fb_in = f"//IN DD DSN={DS_B},DISP=SHR,\n//         {DCB}\n"
    u_out = (f"//OUT DD DSN=&&O,DISP=(NEW,DELETE),\n"
             f"//         UNIT=SYSDA,VOL=SER={BIGVOL},\n"
             f"//         SPACE=(CYL,(12,2)),{UDCB}\n")
    parts = [
        ("iebgener", "IEBGENER", None, None),
        ("copy_rfile", "ROHCOPY", "RFILE", in_dd() + temp_out()),
        ("copy_block", "ROHCOPY", "BLOCK", u_in + u_out),
        ("pipe_records", "PIPE", "< DD:IN | > DD:OUT", in_dd() + temp_out()),
        ("pipe_blocks", "PIPE", "< DD:IN | > DD:OUT", u_in + u_out),
        ("rohloop_hole", "PIPE", "rohloop 100000 | hole", ""),
        ("pipe_empty", "PIPE", "rohloop 1 | hole", ""),
        ("step_floor", "IEFBR14", None, None),
    ]
    body = ""
    for k in range(runs):
        for i, (tag, pgm, spec, dds) in enumerate(parts):
            step = f"B{i}K{k}"
            if pgm == "IEFBR14":
                body += f"//{step} EXEC PGM=IEFBR14\n"
            elif pgm == "IEBGENER":
                body += (f"//{step} EXEC PGM=IEBGENER\n//SYSPRINT DD SYSOUT=*\n"
                         f"//SYSUT1 DD DSN={DS_A},DISP=SHR\n"
                         f"//SYSUT2 DD DSN=&&O,DISP=(NEW,DELETE),\n"
                         f"//         UNIT=SYSDA,VOL=SER={BIGVOL},\n"
                         f"//         SPACE=(CYL,(12,2)),{DCB}\n//SYSIN DD DUMMY\n")
            elif pgm == "ROHCOPY":
                body += f"//{step} EXEC PGM={pgm},PARM={spec}\n" + steplib() + sysout() + dds
            else:
                body += pipe_step(step, spec, dds)
    # the block-passed copy must still hold 100 000 records of 80 bytes:
    # write it once to a catalogued data set and count it as FB again
    body += ("//DELB EXEC PGM=IEFBR14\n"
             f"//B DD DSN={DS_B},DISP=(MOD,DELETE),\n"
             "//         UNIT=SYSDA,SPACE=(TRK,1)\n"
             + pipe_step("VWRITE", "< DD:IN | > DD:OUT",
                         u_in + f"//OUT DD DSN={DS_B},DISP=(NEW,CATLG,DELETE),\n"
                         f"//         UNIT=SYSDA,VOL=SER={BIGVOL},\n"
                         f"//         SPACE=(CYL,(12,2)),{UDCB}\n")
             + pipe_step("VCOUNT", "< DD:IN | count chars | console", fb_in)
             + pipe_step("VLINES", "< DD:IN | count | console", fb_in)
             + "//DELB2 EXEC PGM=IEFBR14\n"
             f"//B DD DSN={DS_B},DISP=(MOD,DELETE),\n"
             "//         UNIT=SYSDA,SPACE=(TRK,1)\n")
    st, _ = run("ROHM1B", body, "m1b-blocks")
    r = {}
    g = [st[f"B0K{k}"]["cpu"] for k in range(runs)]
    for i, (tag, _, _, _) in enumerate(parts):
        cpu = [st[f"B{i}K{k}"]["cpu"] for k in range(runs)]
        r[tag] = {"cpu": cpu, "median": med(cpu), "min": min(cpu), "max": max(cpu),
                  "ratio": med(cpu) / med(g) if med(g) else None}
        print(f"  {tag:13} cpu {cpu}  median {med(cpu):.2f}s  range {min(cpu):.2f}-{max(cpu):.2f}"
              f"  x{r[tag]['ratio']:.2f} IEBGENER")
    chars = numbers(st["VCOUNT"]["out"])
    lines = numbers(st["VLINES"]["out"])
    r["verify"] = {"chars": chars[0] if chars else None, "lines": lines[0] if lines else None,
                   "ok": bool(chars) and bool(lines) and int(chars[0]) == RECS * 80
                   and int(lines[0]) == RECS}
    print(f"  block-passed copy read back as FB: {r['verify']['lines']} records, "
          f"{r['verify']['chars']} bytes  {'ok' if r['verify']['ok'] else 'WRONG'}")
    r["pass"] = r["verify"]["ok"] and r["pipe_blocks"]["ratio"] is not None \
        and r["pipe_blocks"]["ratio"] <= 2.0
    print(f"  pipe_blocks x{r['pipe_blocks']['ratio']:.2f} (row 1 criterion: at most 2.00)"
          f"  -> {'PASS' if r['pass'] else 'FAIL'}")
    return r


# ---- 2: storage ---------------------------------------------------------------------

def m2():
    print("2 Storage")
    body = (
        pipe_step("NOFILE", "rohloop 1000 | rohprobe | locate /x/ | count\n| console",
                  pgm="PIPEDBG")
        + pipe_step("FILES", "< DD:IN | rohprobe | locate /x/\n| > DD:OUT",
                    in_dd() + temp_out(), pgm="PIPEDBG")
        + pipe_step("PLAIN", "< DD:IN | rohprobe | locate /x/\n| > DD:OUT",
                    in_dd() + temp_out()))
    st, _ = run("ROHM2", body, "m2-storage")
    r = {}
    for name, limit in (("NOFILE", 256 * 1024), ("FILES", 512 * 1024)):
        o = st[name]["out"]
        taken = re.findall(r"ROH092I.* (\d+) taken", o)
        r[name] = {"taken": int(taken[0]) if taken else None, "limit": limit,
                   "stacks": msg(o, "090"), "virt_k": st[name]["virt"]}
        r[name]["pass"] = bool(taken) and int(taken[0]) < limit
        print(f"  {name}: taken {taken} bytes (limit {limit}), VIRT {st[name]['virt']}K")
        for l in r[name]["stacks"]:
            print(f"     {l}")
    pt = re.findall(r"ROH092I.* (\d+) taken", st["PLAIN"]["out"])
    r["PLAIN"] = {"taken": int(pt[0]) if pt else None}
    print(f"  FILES without painted stacks: taken {pt}")
    r["pass"] = r["NOFILE"]["pass"] and r["FILES"]["pass"]
    print(f"  -> {'PASS' if r['pass'] else 'FAIL'}")
    return r


# ---- 3: leaks -------------------------------------------------------------------------

def m3():
    print("3 Leaks")
    body = ("//S1 EXEC PGM=IKJEFT01,DYNAMNBR=50\n" + steplib() + sysout()
            + "//SYSTSIN  DD *\n PIPELEAK 1000 rohloop 20 | copy | locate /x/ | count | hole\n/*\n")
    st, _ = run("ROHM3", body, "m3-leaks")
    lines = msg(st["S1"]["out"], "093")
    for l in lines:
        print(f"  {l}")
    free = {}
    for l in lines:
        m = re.search(r"after run (\d+): free (\d+) bytes", l)
        if m:
            free[int(m.group(1))] = int(m.group(2))
    r = {"lines": lines, "free": free, "cpu": st["S1"]["cpu"]}
    r["pass"] = all(k in free for k in (1, 10, 1000)) and free[10] == free[1000]
    print(f"  cpu {st['S1']['cpu']:.2f}s; after run 10: {free.get(10)}, after run 1000: "
          f"{free.get(1000)}  -> {'PASS' if r['pass'] else 'FAIL'}")
    return r


# ---- 4: stall ---------------------------------------------------------------------------

def m4():
    print("4 Stall")
    body = (pipe_step("STALL", "rohcommit 1 | copy | hole")
            + "//DISP EXEC PGM=TSTDISP\n" + steplib(True) + sysout())
    st, _ = run("ROHM4", body, "m4-stall")
    o = st["STALL"]["out"]
    for l in o.strip().splitlines():
        print(f"  {l}")
    rc = re.findall(r"return code (-?\d+)", o)
    d = st["DISP"]["out"]
    print("  TSTDISP: " + (d.strip().splitlines()[-1] if d.strip() else "(no output)"))
    r = {"messages": o.strip().splitlines(), "rc": rc, "tstdisp": d.strip().splitlines()[-3:],
         "tstdisp_pass": all_passed(d)}
    r["pass"] = bool(rc) and int(rc[0]) < 0 and "ROH002E" in o and r["tstdisp_pass"]
    print(f"  -> {'PASS' if r['pass'] else 'FAIL'}")
    return r


# ---- 5: end -------------------------------------------------------------------------------

def m5():
    print("5 End")
    takes = (0, 10, BLOCK_RECS, BLOCK_RECS + 1, 2 * BLOCK_RECS + 1)
    body = "".join(pipe_step(f"T{t}", f"< DD:IN | take {t} | console", in_dd()) for t in takes)
    st, _ = run("ROHM5", body, "m5-end")
    r = {"blocks": {}}
    for t in takes:
        io = st[f"T{t}"]["io"]
        n = sum(v for k, v in io.items() if k.startswith(BIGUNIT + "/"))
        r["blocks"][t] = {"io": io, "count": n}
        print(f"  take {t}: I/O COUNT {io}")
    b0, b10 = r["blocks"][0]["count"], r["blocks"][10]["count"]
    r["pass"] = b10 <= b0 + 1
    print(f"  take 0: {b0}, take 10: {b10} (the tenth record is in block 1, so at most"
          f" {b0 + 1} are allowed)  -> {'PASS' if r['pass'] else 'FAIL'}")
    return r


# ---- 6: abend -------------------------------------------------------------------------------

def m6():
    print("6 Abend in a stage")
    body = "//ABEND EXEC PGM=TSTABEND\n" + steplib(True) + sysout()
    st, text = run("ROHM6", body, "m6-abend")
    o = st["ABEND"]["out"]
    for l in o.strip().splitlines()[-6:]:
        print(f"  {l}")
    r = {"tail": o.strip().splitlines()[-6:],
         "abend_lines": re.findall(r"IEA995I[^\n]*|IEF450I[^\n]*", text)}
    r["pass"] = all_passed(o)
    print(f"  -> {'PASS' if r['pass'] else 'FAIL'}")
    return r


# ---- 7: context switch -------------------------------------------------------------------------

def m7(runs):
    print("7 Context switch")
    n = 1000000
    body = ""
    for k in range(runs):
        body += pipe_step(f"B{k}", "rohloop 1 | copy | copy | copy | hole")
        body += pipe_step(f"M{k}", f"rohloop {n} | copy | copy | copy | hole")
    st, _ = run("ROHM7", body, "m7-switch")
    res = []
    for k in range(runs):
        base, big = st[f"B{k}"]["cpu"], st[f"M{k}"]["cpu"]
        sw = re.findall(r"(\d+) switches", st[f"M{k}"]["out"])
        res.append({"base": base, "cpu": big, "switches": int(sw[0]) if sw else 0})
        print(f"  run {k}: cpu {big:.2f}s, start-up {base:.2f}s, switches {res[-1]['switches']}")
    cpu = med([x["cpu"] - x["base"] for x in res])
    sw = res[0]["switches"]
    r = {"runs": res, "net_cpu": cpu, "records": n, "us_per_record": cpu / n * 1e6,
         "us_per_switch": cpu / sw * 1e6 if sw else None, "pass": sw > 0}
    print(f"  net {cpu:.2f}s: {r['us_per_record']:.2f} us per record"
          + (f", {r['us_per_switch']:.3f} us per switch" if sw else ""))
    return r


def main():
    argv = sys.argv[1:]
    runs = 3
    if "--runs" in argv:
        i = argv.index("--runs")
        runs = int(argv[i + 1])
        del argv[i:i + 2]
    what = argv or ["all"]
    table = {"1": lambda: m1(runs), "1a": lambda: m1a(runs), "1b": lambda: m1b(runs),
             "2": m2, "3": m3, "4": m4, "5": m5, "6": m6, "7": lambda: m7(runs)}
    res = {}
    if "setup" in what or "all" in what:
        if not setup():
            raise SystemExit("setup failed")
    for k, fn in table.items():
        if k in what or ("all" in what and k not in ("1a", "1b")):
            try:
                res[k] = fn()
            except MvsMFError as e:
                print(f"  ERROR: {e}")
                res[k] = {"error": str(e), "pass": False}
    os.makedirs(OUTDIR, exist_ok=True)
    with open(f"{OUTDIR}/results.json", "w") as f:
        json.dump(res, f, indent=1)
    print("\nrow  result")
    for k, v in res.items():
        print(f"{k:>3}  {'PASS' if v.get('pass') else 'FAIL'}")


if __name__ == "__main__":
    main()
