-- The measurements of architecture.md 8.2, run as an mbt command:
--   mbt run measure -- [all|setup|1|2|...|7|table]
-- mbt owns the connection and hands the script the target and the token of
-- its mvsMF session in the environment (measure/mvsmf.py).

mbt.command { name = "measure",
  description = "measure/measure.py: the prototype measurements on the target (a throw-away container)",
  run = function(ctx)
    local tg = ctx.target()
    local argv = { "python3", "measure/measure.py" }
    for _, a in ipairs(ctx.args) do argv[#argv + 1] = a end
    argv.env = {
      MEAS_URL      = tg.mvsmf.url,
      MEAS_USER     = tg.mvsmf.user or "",
      MEAS_TOKEN    = ctx.mvs.token(),
      MEAS_HLQ      = tg.hlq or "",
      MEAS_VOLUME   = tg.volume or "",
      MEAS_JOBCLASS = tg.jobclass or "",
      MEAS_MSGCLASS = tg.msgclass or "",
      MEAS_LINKLIB  = ctx.project.deploy_target or "ROHR370.DEV.LINKLIB",
    }
    ctx.exec(argv)
  end }
