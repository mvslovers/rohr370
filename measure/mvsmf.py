"""A small mvsMF client for the measurement script: submit JCL, wait,
read the spool back.  The session token comes from mbt (see mbt/init.lua)."""
import http.client
import json
import os
import time
import urllib.error
import urllib.parse
import urllib.request

# mvsMF answers HTTP/1.1 requests without a length; use HTTP/1.0.
http.client.HTTPConnection._http_vsn = 10
http.client.HTTPConnection._http_vsn_str = "HTTP/1.0"


class MvsMFError(Exception):
    pass


class Client:
    def __init__(self):
        env = os.environ
        if "MEAS_URL" not in env or not env.get("MEAS_TOKEN"):
            raise SystemExit("no target in the environment: run this as 'mbt run measure'")
        self.base = env["MEAS_URL"].rstrip("/") + "/zosmf"
        self.token = env["MEAS_TOKEN"]
        self.hlq = env.get("MEAS_HLQ") or env.get("MEAS_USER", "").upper()
        self.volume = env.get("MEAS_VOLUME", "")
        self.jobclass = env.get("MEAS_JOBCLASS") or "A"
        self.msgclass = env.get("MEAS_MSGCLASS") or "H"
        self.linklib = env.get("MEAS_LINKLIB", "ROHR370.DEV.LINKLIB")

    def _request(self, method, path, body=None, ctype="application/json",
                 accept="application/json", timeout=60):
        url = self.base + urllib.parse.quote(path, safe="/?=&()")
        req = urllib.request.Request(url, method=method)
        req.add_header("Cookie", f"LtpaToken2={self.token}")
        req.add_header("Accept", accept)
        if body is not None:
            req.add_header("Content-Type", ctype)
            req.data = body
        try:
            with urllib.request.urlopen(req, timeout=timeout) as resp:
                return resp.read()
        except urllib.error.HTTPError as e:
            raise MvsMFError(f"HTTP {e.code} for {method} {path}")
        except (urllib.error.URLError, OSError, http.client.HTTPException) as e:
            raise MvsMFError(f"{method} {path}: {e}")

    def submit(self, jcl, timeout=1800):
        """Submit inline JCL; returns (jobname, jobid, spool text)."""
        raw = self._request("PUT", "/restjobs/jobs", jcl.encode("utf-8"), ctype="text/plain")
        resp = json.loads(raw)
        name, jid = resp["jobname"], resp["jobid"]
        waited, delay = 0, 1
        while waited < timeout:
            time.sleep(delay)
            waited += delay
            delay = min(delay + 1, 5)
            try:
                data = json.loads(self._request("GET", f"/restjobs/jobs/{name}/{jid}"))
            except MvsMFError:
                continue
            if data.get("status") == "OUTPUT":
                break
        else:
            raise MvsMFError(f"job {name} {jid} did not end in {timeout}s")
        listing = json.loads(self._request("GET", f"/restjobs/jobs/{name}/{jid}/files"))
        listing = listing if isinstance(listing, list) else listing.get("items", [])
        parts = []
        for f in listing:
            text = self._request("GET", f"/restjobs/jobs/{name}/{jid}/files/{f['id']}/records",
                                 accept="text/plain")
            parts.append(f"--- {f.get('stepname') or 'JES2'} {f.get('ddname')} ---\n"
                         + text.decode("utf-8", errors="replace").replace("\r", ""))
        return name, jid, "\n".join(parts)
